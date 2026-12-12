#include "net.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <charconv>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
typedef int socklen_t;
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace hg2 {

namespace {
constexpr uint32_t kMagic = 0x4e324748;  // "HG2N"
constexpr uint8_t kVersion = 1;
constexpr uint8_t kDuelCapability = 1, kScoreCapability = 2;
constexpr uint8_t kBeaconCapability = 4, kFlagCapability = 8;
constexpr uint8_t kStrategicCapability = 16;
constexpr uint8_t kTeamChoice = 32, kGearSystems = 128;
constexpr uint8_t kCombatStatsCapability = 64;
constexpr uint8_t kWireUseFrags = 254, kWireDraw = 255;
constexpr size_t kRecentFireLimit = 8;
constexpr uint64_t kRecentFireMs = 150;
constexpr uint16_t kDefaultAmmo = 65535;

bool hasStartingAmmo(const NetGear& gear) {
    return !gear.weapons.empty() && gear.startingAmmo.size() == gear.weapons.size() &&
           std::any_of(gear.startingAmmo.begin(), gear.startingAmmo.end(), [](int rounds) { return rounds >= 0 && rounds < kDefaultAmmo; });
}

#ifdef _WIN32
struct WsaInit {
    bool ok = false;
    WsaInit() {
        WSADATA w;
        ok = WSAStartup(MAKEWORD(2, 2), &w) == 0;
    }
    ~WsaInit() {
        if (ok) WSACleanup();
    }
};
void ensureWsa() { static WsaInit w; }
#else
void ensureWsa() {}
#endif

// packet writer / reader (little endian)
struct W {
    std::vector<uint8_t> b;
    void u8(uint8_t v) { b.push_back(v); }
    void u16(uint16_t v) { u8(uint8_t(v)), u8(uint8_t(v >> 8)); }
    void u32(uint32_t v) { u16(uint16_t(v)), u16(uint16_t(v >> 16)); }
    void i32(int32_t v) { u32(uint32_t(v)); }
    void f32(float v) {
        uint32_t u;
        memcpy(&u, &v, 4);
        u32(u);
    }
    void vec(const Vec3& v) { f32(v.x), f32(v.y), f32(v.z); }
    void str(const std::string& s) {
        u8(uint8_t(std::min<size_t>(s.size(), 255)));
        b.insert(b.end(), s.begin(), s.begin() + long(std::min<size_t>(s.size(), 255)));
    }
    void gear(const NetGear& g) {
        i32(g.chassis), i32(g.armor), i32(g.fireControl);
        u8(uint8_t(std::min<size_t>(g.weapons.size(), 16)));
        for (size_t i = 0; i < g.weapons.size() && i < 16; i++) u8(uint8_t(g.weapons[i].first)), u16(uint16_t(g.weapons[i].second));
    }
    void systems(const NetGear& g) { i32(g.sensors), i32(g.maneuver), u32(g.perks), u32(g.flaws); }
    void ammo(const NetGear& g) {
        for (size_t i = 0; i < g.weapons.size() && i < 16; ++i) {
            const int rounds = g.startingAmmo[i];
            u16(rounds >= 0 && rounds < kDefaultAmmo ? uint16_t(rounds) : kDefaultAmmo);
        }
    }
    void fire(const NetFire& f) {
        vec(f.muzzle), vec(f.aim), u16(uint16_t(f.weapon)), u8(f.target >= 0 ? uint8_t(f.target) : 255);
    }
};
struct R {
    const uint8_t* p;
    size_t n, i = 0;
    bool bad = false;
    R(const uint8_t* d, size_t len) : p(d), n(len) {}
    uint8_t u8() {
        if (i >= n) return bad = true, 0;
        return p[i++];
    }
    uint16_t u16() { uint16_t a = u8(); return uint16_t(a | u8() << 8); }
    uint32_t u32() { uint32_t a = u16(); return a | uint32_t(u16()) << 16; }
    int32_t i32() { return int32_t(u32()); }
    float f32() {
        uint32_t u = u32();
        float f;
        memcpy(&f, &u, 4);
        if (!std::isfinite(f)) bad = true;
        return f;
    }
    Vec3 vec() { float x = f32(), y = f32(); return Vec3(x, y, f32()); }
    std::string str() {
        size_t l = u8();
        if (i + l > n) return bad = true, std::string();
        std::string s(reinterpret_cast<const char*>(p + i), l);
        i += l;
        return s;
    }
    NetGear gear() {
        NetGear g;
        g.chassis = i32(), g.armor = i32(), g.fireControl = i32();
        int k = u8();
        if (k > 16) bad = true;
        for (int j = 0; j < k && !bad; j++) {
            int slot = u8();
            g.weapons.push_back({slot, int(u16())});
        }
        return g;
    }
    void systems(NetGear& g) {
        g.sensors = i32(), g.maneuver = i32(), g.perks = u32(), g.flaws = u32();
        g.hasSystems = !bad;
    }
    void ammo(NetGear& g) {
        if (g.weapons.empty() || n - i < 2 * g.weapons.size()) {
            bad = true;
            return;
        }
        g.startingAmmo.reserve(g.weapons.size());
        for (size_t j = 0; j < g.weapons.size(); ++j) {
            const uint16_t rounds = u16();
            g.startingAmmo.push_back(rounds == kDefaultAmmo ? -1 : int(rounds));
        }
    }
    NetFire fire(int sender) {
        NetFire f{sender, vec(), Vec3()};
        f.aim = vec();
        if (i < n) f.weapon = u16();
        if (i < n) {
            const int target = u8();
            f.target = target == 255 ? -1 : target;
        }
        return f;
    }
};
W header(uint8_t type, int sender) {
    W w;
    w.u32(kMagic), w.u8(kVersion), w.u8(type), w.u8(uint8_t(sender));
    return w;
}
uint64_t nowMs() { return SDL_GetTicks(); }
}  // namespace

// ---------------------------------------------------------------- socket
UdpSocket::~UdpSocket() { close(); }

bool UdpSocket::open(uint16_t port) {
    ensureWsa();
    close();
    intptr_t s = intptr_t(socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    if (s < 0) return false;
    sockaddr_in a{};
    a.sin_family = AF_INET, a.sin_port = htons(port), a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(decltype(socket(0, 0, 0))(s), reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
#ifdef _WIN32
        closesocket(SOCKET(s));
#else
        ::close(int(s));
#endif
        return false;
    }
#ifdef _WIN32
    u_long nb = 1;
    ioctlsocket(SOCKET(s), FIONBIO, &nb);
#else
    fcntl(int(s), F_SETFL, fcntl(int(s), F_GETFL, 0) | O_NONBLOCK);
#endif
    fd_ = s;
    return true;
}

bool UdpSocket::enableBroadcast() {
    if (fd_ < 0) return false;
    const int enabled = 1;
    return setsockopt(decltype(socket(0, 0, 0))(fd_), SOL_SOCKET, SO_BROADCAST,
                      reinterpret_cast<const char*>(&enabled), sizeof enabled) == 0;
}

void UdpSocket::close() {
    if (fd_ < 0) return;
#ifdef _WIN32
    closesocket(SOCKET(fd_));
#else
    ::close(int(fd_));
#endif
    fd_ = -1;
}

bool UdpSocket::sendTo(uint32_t ip, uint16_t port, const void* data, size_t n) {
    if (fd_ < 0) return false;
    sockaddr_in a{};
    a.sin_family = AF_INET, a.sin_port = htons(port), a.sin_addr.s_addr = ip;
    return sendto(decltype(socket(0, 0, 0))(fd_), reinterpret_cast<const char*>(data), int(n), 0, reinterpret_cast<sockaddr*>(&a), sizeof a) ==
           int(n);
}

bool UdpSocket::sendTo(const std::string& host, uint16_t port, const void* data, size_t n) {
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET, hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res) return false;
    uint32_t ip = reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr.s_addr;
    freeaddrinfo(res);
    return sendTo(ip, port, data, n);
}

bool UdpSocket::recv(std::vector<uint8_t>& out, uint32_t& ip, uint16_t& port) {
    if (fd_ < 0) return false;
    uint8_t buf[2048];
    sockaddr_in a{};
    socklen_t len = sizeof a;
    auto n = recvfrom(decltype(socket(0, 0, 0))(fd_), reinterpret_cast<char*>(buf), sizeof buf, 0, reinterpret_cast<sockaddr*>(&a), &len);
    if (n <= 0) return false;
    out.assign(buf, buf + n);
    ip = a.sin_addr.s_addr, port = ntohs(a.sin_port);
    return true;
}

// ---------------------------------------------------------------- game
const NetPlayer* NetGame::player(int id) const {
    for (auto& p : players_)
        if (p.id == id) return &p;
    return nullptr;
}

const char* NetGame::modeName(Mode mode) {
    switch (mode) {
        case Mode::DuelDeath: return "DUELIST: DEATH";
        case Mode::DuelCritical: return "DUELIST: FIRST CRITICAL";
        case Mode::DuelTimed: return "DUELIST: TIME LIMIT";
        case Mode::Beacon: return "STEAL THE BEACON";
        case Mode::CaptureFlag: return "CAPTURE THE FLAG";
        case Mode::Strategic: return "STRATEGIC";
        default: return "DEATHMATCH";
    }
}

bool NetGame::host(const std::string& name, const NetGear& gear, uint16_t port) {
    stop();
    if (!sock_.open(port)) {
        status = "Could not open UDP port " + std::to_string(port) + ".";
        return false;
    }
    isHost_ = true, myId_ = 0, phase_ = Phase::Lobby, nextId_ = 1;
    myName_ = name.substr(0, 40), myGear_ = gear;
    players_.push_back({0, myName_, gear});
    seed = uint32_t(SDL_GetTicks()) | 1;
    status = "Hosting on port " + std::to_string(port) + ". Waiting for players.";
    startWorker();
    return true;
}

bool NetGame::join(const std::string& address, const std::string& name, const NetGear& gear) {
    stop();
    std::string h = address;
    uint16_t port = kPort;
    const size_t c = h.rfind(':');
    if (c != std::string::npos) {
        unsigned value = 0;
        const char* end = h.data() + h.size();
        const auto parsed = std::from_chars(h.data() + c + 1, end, value);
        if (c == 0 || parsed.ec != std::errc{} || parsed.ptr != end || value == 0 || value > 65535) {
            status = "Enter a host and a port between 1 and 65535.";
            return false;
        }
        port = uint16_t(value);
        h.resize(c);
    }
    if (!sock_.open(0)) {
        status = "Could not open a UDP socket.";
        return false;
    }
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET, hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(h.c_str(), nullptr, &hints, &res) != 0 || !res) {
        status = "Unknown host " + h + ".";
        sock_.close();
        return false;
    }
    hostIp_ = reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr.s_addr, hostPort_ = port;
    freeaddrinfo(res);
    isHost_ = false, myId_ = -1, phase_ = Phase::Lobby;
    myName_ = name.substr(0, 40), myGear_ = gear;
    lastHeard_ = nowMs();
    status = "Contacting " + address + "...";
    startWorker();
    return true;
}

void NetGame::stop() {
    if (sock_.isOpen() && phase_ != Phase::Idle) {
        W w = header(LEAVE, myId_ < 0 ? 255 : myId_);
        send(w.b);
    }
    stopWorker();
    sock_.close();
    players_.clear();
    phase_ = Phase::Idle, myId_ = -1, isHost_ = false;
    states.clear(), fires.clear(), deaths.clear(), left.clear();
    startReceived = endReceived = false;
    mode = Mode::Deathmatch;
    flags_ = {};
    teamScore_ = teamCaptures_ = {};
    destroyedBuildings_.clear();
    winner_ = kUseFrags;
    playerLimit_ = kMaxPlayers;
    gameName_.clear();
    preferredTeam_ = -1;
    chat_.clear();
    hostSupportsScores_ = false;
    hostSupportsStats_ = false;
    scoreRevision_ = nextDeath_ = 0;
    deathRetryAt_ = 0;
    pendingDeaths_.clear();
    recentFire_.clear();
    nextFire_ = 0;
    fireHistory_ = {};
}

void NetGame::setMyGear(const NetGear& g) {
    if (phase_ != Phase::Lobby) return;
    myGear_ = g;
    for (auto& p : players_)
        if (p.id == myId_) p.gear = g;
    if (isHost_) refreshHostKeepalive();
    else send(helloPacket());
}

void NetGame::setCapacity(int seats) {
    if (!isHost_ || phase_ != Phase::Lobby) return;
    const int limit = std::clamp(seats, std::max(2, int(players_.size())), kMaxPlayers);
    if (playerLimit_ == limit) return;
    playerLimit_ = limit;
    refreshHostKeepalive();
}

void NetGame::setGameName(const std::string& name) {
    if (!isHost_ || phase_ != Phase::Lobby) return;
    const std::string title = name.substr(0, 40);
    if (gameName_ == title) return;
    gameName_ = title;
    refreshHostKeepalive();
}

void NetGame::setPreferredTeam(int team) {
    if (phase_ != Phase::Lobby || team < -1 || team > 1) return;
    preferredTeam_ = team;
    if (isHost_) {
        players_.front().preferredTeam = team;
        refreshHostKeepalive();
    } else send(helloPacket());
}

bool NetGame::sendChat(const std::string& text, bool teamOnly) {
    if ((phase_ != Phase::Lobby && phase_ != Phase::Playing) || myId_ < 0 || text.empty()) return false;
    teamOnly = teamOnly && hasTeams(mode);
    if (isHost_) relayChat(myId_, text.substr(0, 120), teamOnly);
    else {
        W packet = header(CHAT, myId_);
        packet.u8(teamOnly), packet.str(text.substr(0, 120));
        send(packet.b);
    }
    return true;
}

void NetGame::addChat(int sender, const std::string& text, bool teamOnly) {
    const NetPlayer* author = player(sender);
    if (!author || text.empty()) return;
    std::string line = text.substr(0, 120);
    for (char& c : line) if (uint8_t(c) < 32 || c == 127) c = ' ';
    if (line.find_first_not_of(' ') == std::string::npos) return;
    if (chat_.size() == 32) chat_.pop_front();
    chat_.push_back({author->name, std::move(line), teamOnly, nowMs()});
}

void NetGame::relayChat(int sender, const std::string& text, bool teamOnly) {
    W packet = header(CHAT, sender);
    packet.u8(teamOnly), packet.str(text);
    if (!teamOnly) {
        addChat(sender, text, false);
        send(packet.b);
        return;
    }
    const auto teams = lobbyTeams();
    const size_t author = size_t(player(sender) - players_.data());
    for (size_t i = 0; i < players_.size(); ++i) {
        if (teams[i] != teams[author]) continue;
        const auto& target = players_[i];
        if (target.id == 0) addChat(sender, text, true);
        else sock_.sendTo(target.ip, target.port, packet.b.data(), packet.b.size());
    }
}

void NetGame::send(const std::vector<uint8_t>& pkt) {
    if (isHost_) {
        for (auto& p : players_)
            if (p.id != 0 && p.ip) sock_.sendTo(p.ip, p.port, pkt.data(), pkt.size());
    } else if (hostIp_) {
        sock_.sendTo(hostIp_, hostPort_, pkt.data(), pkt.size());
    }
}

void NetGame::sendExcept(const std::vector<uint8_t>& pkt, int exceptId) {
    for (auto& p : players_)
        if (p.id != 0 && p.id != exceptId && p.ip) sock_.sendTo(p.ip, p.port, pkt.data(), pkt.size());
}

std::vector<uint8_t> NetGame::helloPacket() const {
    W w = header(HELLO, myId_ < 0 ? 255 : myId_);
    w.str(myName_), w.gear(myGear_);
    w.u8(kDuelCapability | kBeaconCapability | kFlagCapability | kStrategicCapability | kTeamChoice |
         (myGear_.hasSystems ? kGearSystems : 0));
    if (myGear_.hasSystems) w.systems(myGear_);
    w.u8(preferredTeam_ < 0 ? 255 : uint8_t(preferredTeam_));
    if (myGear_.hasLoadout && myGear_.weapons.empty()) w.u8(1);
    if (hasStartingAmmo(myGear_)) w.ammo(myGear_);
    return w.b;
}

void NetGame::lobbyPacket(std::vector<uint8_t>& out) const {
    W w = header(LOBBY, 0);
    w.str(arena), w.i32(fragLimit), w.i32(timeLimit), w.u32(seed);
    w.u8(uint8_t(players_.size()));
    for (auto& p : players_) {
        w.u8(uint8_t(p.id)), w.str(p.name), w.gear(p.gear);
        w.i32(p.kills), w.i32(p.deaths);
    }
    const auto systems = std::count_if(players_.begin(), players_.end(), [](const auto& p) { return p.gear.hasSystems; });
    static_assert(kMaxPlayers <= 16, "The empty loadout mask has one bit per roster slot.");
    uint16_t emptyLoadouts = 0;
    uint16_t startingAmmo = 0;
    for (size_t i = 0; i < players_.size(); ++i) {
        const NetGear& gear = players_[i].gear;
        if (gear.hasLoadout && gear.weapons.empty()) emptyLoadouts |= uint16_t(1u << i);
        if (hasStartingAmmo(gear)) startingAmmo |= uint16_t(1u << i);
    }
    const bool lobbyDetails = (!isDuel(mode) && playerLimit_ < kMaxPlayers) || !gameName_.empty() || emptyLoadouts || startingAmmo;
    if (mode != Mode::Deathmatch || systems > 0 || lobbyDetails) w.u8(uint8_t(mode));
    if (systems > 0 || hasFlags(mode) || hasTeams(mode) || lobbyDetails) {
        w.u8(uint8_t(systems));
        for (const auto& p : players_) if (p.gear.hasSystems) w.u8(uint8_t(p.id)), w.systems(p.gear);
    }
    if (hasFlags(mode)) w.i32(beaconLimit);
    if (mode == Mode::CaptureFlag) w.i32(captureLimit), w.u8(friendlyFire);
    if (mode == Mode::Strategic) w.i32(livesLimit), w.u8(friendlyFire);
    if (hasTeams(mode)) {
        const auto teams = lobbyTeams();
        for (size_t i = 0; i < players_.size(); ++i) w.u8(uint8_t(teams[i]));
    }
    if (lobbyDetails) {
        w.u8(uint8_t(playerLimit_));
        if (!gameName_.empty() || emptyLoadouts || startingAmmo) w.str(gameName_);
        if (emptyLoadouts || startingAmmo) w.u16(emptyLoadouts);
        if (startingAmmo) {
            w.u16(startingAmmo);
            for (size_t i = 0; i < players_.size(); ++i)
                if (startingAmmo & (1u << i)) w.ammo(players_[i].gear);
        }
    }
    out = w.b;
}

std::vector<uint8_t> NetGame::endPacket() const {
    W w = header(END, 0);
    w.u8(winner_ == kUseFrags ? kWireUseFrags : winner_ == kDraw ? kWireDraw : uint8_t(winner_));
    writeScores(w.b);
    return w.b;
}

void NetGame::writeScores(std::vector<uint8_t>& pkt) const {
    W w;
    w.u32(scoreRevision_);
    w.u8(uint8_t(players_.size()));
    for (const auto& p : players_) {
        w.u8(uint8_t(p.id));
        w.i32(p.kills), w.i32(p.deaths);
        w.u32(p.deathSequence);
        if (hasFlags(mode)) w.i32(p.beaconScore);
    }
    const int flagCount = mode == Mode::CaptureFlag ? 2 : mode == Mode::Beacon ? 1 : 0;
    for (int i = 0; i < flagCount; ++i) {
        const NetBeacon& flag = flags_[size_t(i)];
        w.u8(flag.carrier < 0 ? 255 : uint8_t(flag.carrier)), w.vec(flag.position);
        w.u8(flag.active);
    }
    if (flagCount == 2)
        for (size_t i = 0; i < 2; ++i) w.i32(teamScore_[i]), w.i32(teamCaptures_[i]);
    if (mode == Mode::Strategic) {
        w.u8(uint8_t(destroyedBuildings_.size()));
        for (int object : destroyedBuildings_) w.u16(uint16_t(object));
    }
    for (const auto& p : players_) w.u32(p.shots), w.u32(p.hits);
    pkt.insert(pkt.end(), w.b.begin(), w.b.end());
}

void NetGame::readScores(const uint8_t* p, size_t n) {
    R r(p, n);
    const uint32_t revision = r.u32();
    const int count = r.u8();
    const int flagCount = mode == Mode::CaptureFlag ? 2 : mode == Mode::Beacon ? 1 : 0;
    const size_t entrySize = flagCount ? 17 : 13;
    const size_t fixed = r.i + size_t(count) * entrySize + 14 * flagCount + (flagCount == 2 ? 16 : 0);
    if (r.bad || revision < scoreRevision_ || count < 1 || count > kMaxPlayers) return;
    const size_t statsBytes = hostSupportsStats_ ? 8 * size_t(count) : 0;
    if (mode == Mode::Strategic) {
        if (n <= fixed || n != fixed + 1 + 2 * size_t(p[fixed]) + statsBytes) return;
    } else if (n != fixed + statsBytes) return;
    std::array<bool, 256> current{};
    std::array<int, kMaxPlayers> rosterIds{};
    for (int i = 0; i < count; ++i) {
        const int id = r.u8();
        rosterIds[size_t(i)] = id;
        current[size_t(id)] = true;
        const int kills = r.i32(), deaths = r.i32();
        const uint32_t ack = r.u32();
        const int points = flagCount ? r.i32() : 0;
        for (auto& peer : players_)
            if (peer.id == id) peer.kills = kills, peer.deaths = deaths, peer.beaconScore = points;
        if (id == myId_)
            while (!pendingDeaths_.empty() && pendingDeaths_.front().seq <= ack) pendingDeaths_.pop_front();
    }
    for (int i = 0; i < flagCount; ++i) {
        NetBeacon& flag = flags_[size_t(i)];
        const int carrier = r.u8();
        flag.carrier = carrier == 255 ? -1 : carrier;
        flag.position = r.vec();
        flag.active = r.u8() != 0;
    }
    if (flagCount == 2)
        for (size_t i = 0; i < 2; ++i) teamScore_[i] = r.i32(), teamCaptures_[i] = r.i32();
    if (mode == Mode::Strategic) {
        const int buildings = r.u8();
        destroyedBuildings_.clear();
        for (int i = 0; i < buildings; ++i) destroyedBuildings_.push_back(r.u16());
    }
    if (hostSupportsStats_)
        for (int i = 0; i < count; ++i) {
            const uint32_t shots = r.u32(), hits = r.u32();
            updateCombatStats(rosterIds[size_t(i)], shots, hits);
        }
    for (auto it = players_.begin(); it != players_.end();) {
        if (it->id == 0 || it->id == myId_ || current[size_t(it->id)]) {
            ++it;
        } else {
            left.push_back(it->id);
            it = players_.erase(it);
        }
    }
    scoreRevision_ = revision;
}

void NetGame::updateCombatStats(int pilot, uint32_t shots, uint32_t hits) {
    for (auto& p : players_) {
        if (p.id != pilot) continue;
        if (shots > p.shots || hits > p.hits) {
            p.shots = std::max(p.shots, shots);
            p.hits = std::max(p.hits, hits);
            if (isHost_) ++scoreRevision_;
        }
        break;
    }
}

void NetGame::recordDeath(int victim, int killer) {
    deaths.push_back({victim, killer});
    const NetPlayer* fallen = player(victim);
    for (auto& p : players_) {
        if (p.id == victim) p.deaths++;
        if (p.id == killer && killer != victim) {
            p.kills++;
            if (isHost_ && mode == Mode::Beacon) {
                addFlagPoints(p, (flags_[0].carrier == killer ? 5 : 0) + (flags_[0].carrier == victim ? 10 : 0));
            } else if (isHost_ && mode == Mode::CaptureFlag && fallen && p.team != fallen->team) {
                const auto& friendly = flags_[size_t(p.team)];
                const auto& enemy = flags_[size_t(fallen->team)];
                addFlagPoints(p, 1 + (enemy.carrier == killer ? 10 : 0) + (friendly.carrier == victim ? 10 : 0));
            }
        }
    }
    if (isHost_) ++scoreRevision_;
}

void NetGame::addFlagPoints(NetPlayer& pilot, int points) {
    pilot.beaconScore += points;
    if (pilot.team >= 0) teamScore_[size_t(pilot.team)] += points;
}

void NetGame::setBeacon(int carrier, const Vec3& position, int slot) {
    if (!isHost_ || !hasFlags(mode) || phase_ != Phase::Playing) return;
    flags_[size_t(slot)] = {carrier, position, true};
    ++scoreRevision_;
}

void NetGame::scoreBeaconHold() {
    if (!isHost_ || mode != Mode::Beacon || phase_ != Phase::Playing) return;
    for (auto& p : players_)
        if (p.id == flags_[0].carrier) addFlagPoints(p, 1), ++scoreRevision_;
}

void NetGame::scoreFlagDelivery(int pilot, bool capture) {
    if (!isHost_ || mode != Mode::CaptureFlag || phase_ != Phase::Playing) return;
    for (auto& p : players_) {
        if (p.id != pilot) continue;
        addFlagPoints(p, capture ? 75 : 25);
        if (capture) ++teamCaptures_[size_t(p.team)];
        ++scoreRevision_;
        break;
    }
}

void NetGame::recordBuildingDestroyed(int object) {
    if (!isHost_ || mode != Mode::Strategic || phase_ != Phase::Playing || object < 0 || object > 65535 ||
        destroyedBuildings_.size() >= 255 || std::find(destroyedBuildings_.begin(), destroyedBuildings_.end(), object) != destroyedBuildings_.end()) return;
    destroyedBuildings_.push_back(object);
    ++scoreRevision_;
}

bool NetGame::readLobby(const uint8_t* p, size_t n, bool starting) {
    R r(p, n);
    std::string nextArena = r.str();
    const int nextFragLimit = r.i32(), nextTimeLimit = r.i32();
    const uint32_t nextSeed = r.u32();
    const int k = r.u8();
    if (k < 1 || k > kMaxPlayers || nextArena.empty()) return false;
    std::vector<NetPlayer> ps;
    for (int i = 0; i < k && !r.bad; i++) {
        NetPlayer q;
        q.id = r.u8(), q.name = r.str(), q.gear = r.gear();
        q.kills = r.i32(), q.deaths = r.i32();
        if (q.id == 255 || (i == 0) != (q.id == 0) ||
            std::any_of(ps.begin(), ps.end(), [&](const NetPlayer& p) { return p.id == q.id; })) return false;
        ps.push_back(std::move(q));
    }
    const uint8_t rule = r.i < r.n ? r.u8() : 0;
    if (r.i < r.n) {
        const int systems = r.u8();
        if (systems > k) return false;
        for (int i = 0; i < systems && !r.bad; ++i) {
            const int id = r.u8();
            auto player = std::find_if(ps.begin(), ps.end(), [&](const NetPlayer& q) { return q.id == id; });
            if (player == ps.end() || player->gear.hasSystems) return false;
            r.systems(player->gear);
        }
    }
    const Mode nextMode = Mode(rule);
    const int nextBeaconLimit = hasFlags(nextMode) ? r.i32() : 0;
    const int nextCaptureLimit = nextMode == Mode::CaptureFlag ? r.i32() : 0;
    const int nextLivesLimit = nextMode == Mode::Strategic ? r.i32() : 0;
    const bool nextFriendlyFire = hasTeams(nextMode) && r.u8() != 0;
    if (r.bad || rule > uint8_t(Mode::Strategic) || (starting && isDuel(nextMode) && k != 2) ||
        (starting && std::none_of(ps.begin(), ps.end(), [&](const NetPlayer& q) { return q.id == myId_; })))
        return false;
    if (hasTeams(nextMode)) {
        if (r.n - r.i < ps.size()) return false;
        for (size_t i = 0; i < ps.size(); ++i) {
            const int team = r.u8();
            if (team > 1) return false;
            ps[i].team = team;
        }
    }
    const int nextCapacity = r.i < r.n ? r.u8() : kMaxPlayers;
    std::string nextGameName = r.i < r.n ? r.str() : std::string{};
    if (r.n - r.i >= 2) {
        const uint16_t emptyLoadouts = r.u16();
        for (size_t i = 0; i < ps.size(); ++i)
            if (emptyLoadouts & (1u << i)) ps[i].gear.hasLoadout = ps[i].gear.weapons.empty();
    }
    if (r.n - r.i >= 2) {
        const uint16_t startingAmmo = r.u16();
        for (size_t i = 0; i < ps.size() && !r.bad; ++i)
            if (startingAmmo & (1u << i)) r.ammo(ps[i].gear);
    }
    if (r.bad || nextCapacity < std::max(2, k) || nextCapacity > kMaxPlayers || nextGameName.size() > 40) return false;
    arena = std::move(nextArena), fragLimit = nextFragLimit, timeLimit = nextTimeLimit, seed = nextSeed;
    players_ = std::move(ps);
    mode = nextMode;
    playerLimit_ = nextCapacity;
    gameName_ = std::move(nextGameName);
    if (hasFlags(mode)) beaconLimit = nextBeaconLimit;
    captureLimit = nextCaptureLimit, livesLimit = nextLivesLimit, friendlyFire = nextFriendlyFire;
    return true;
}

std::array<int, NetGame::kMaxPlayers> NetGame::lobbyTeams() const {
    std::array<int, kMaxPlayers> teams{};
    int count[2] = {};
    for (size_t i = 0; i < players_.size(); ++i) {
        const int team = phase_ == Phase::Lobby ? players_[i].preferredTeam : players_[i].team;
        teams[i] = team;
        if (team >= 0) ++count[team];
    }
    for (size_t i = 0; i < players_.size(); ++i) {
        if (teams[i] >= 0) continue;
        const int team = count[0] <= count[1] ? 0 : 1;
        teams[i] = team;
        ++count[team];
    }
    return teams;
}

bool NetGame::canStart() const {
    if (!isHost_ || phase_ != Phase::Lobby) return false;
    if (mode == Mode::Deathmatch) return true;
    if (isDuel(mode)) return players_.size() == 2 && (players_[1].capabilities & kDuelCapability);
    if (players_.size() < 2) return false;
    if (hasTeams(mode)) {
        const auto teams = lobbyTeams();
        if (std::none_of(teams.begin() + 1, teams.begin() + players_.size(), [&](int t) { return t != teams[0]; })) return false;
    }
    const uint8_t capability = mode == Mode::Strategic ? kStrategicCapability :
                               mode == Mode::CaptureFlag ? kFlagCapability : kBeaconCapability;
    return std::all_of(players_.begin() + 1, players_.end(), [&](const auto& p) {
        return (p.capabilities & capability) != 0;
    });
}

void NetGame::start() {
    if (!canStart()) return;
    if (hasTeams(mode)) {
        const auto teams = lobbyTeams();
        for (size_t i = 0; i < players_.size(); ++i) players_[i].team = teams[i];
    }
    phase_ = Phase::Playing;
    chat_.clear();
    startReceived = true;
    std::vector<uint8_t> pkt;
    lobbyPacket(pkt);
    pkt[5] = START;
    setKeepalive(pkt, 250);
    send(pkt);
}

void NetGame::removePlayer(size_t index, const char* reason) {
    const int id = players_[index].id;
    status = players_[index].name + reason;
    players_.erase(players_.begin() + long(index));
    ++scoreRevision_;
    left.push_back(id);
    send(header(LEAVE, id).b);
}

void NetGame::handle(const std::vector<uint8_t>& pkt, uint32_t ip, uint16_t port) {
    if (getenv("HG2_DEBUG") && pkt.size() > 5) SDL_Log("net: packet type %u, %zu bytes from %08x:%u", pkt[5], pkt.size(), ip, port);
    if (pkt.size() < 7) return;
    R h(pkt.data(), pkt.size());
    if (h.u32() != kMagic || h.u8() != kVersion) return;
    uint8_t type = h.u8();
    int sender = h.u8();
    const uint8_t* body = pkt.data() + 7;
    size_t bn = pkt.size() - 7;
    if (isHost_) {
        if (type == DISCOVER) {
            if (phase_ != Phase::Lobby || bn != 4 || players_.size() > size_t(capacity())) return;
            R r(body, bn);
            W offer = header(OFFER, 0);
            offer.u32(r.u32());
            offer.str(gameName_.empty() ? myName_ : gameName_), offer.str(arena);
            offer.u8(uint8_t(players_.size())), offer.u8(uint8_t(capacity())), offer.u8(uint8_t(mode));
            sock_.sendTo(ip, port, offer.b.data(), offer.b.size());
            return;
        }
        NetPlayer* from = nullptr;
        for (auto& p : players_)
            if (p.ip == ip && p.port == port && p.id != 0) from = &p;
        if (type == HELLO) {
            R r(body, bn);
            std::string name = r.str();
            name.resize(std::min<size_t>(40, name.size()));
            NetGear g = r.gear();
            const uint8_t capabilities = r.i < r.n ? r.u8() : 0;
            int team = -1;
            if (capabilities & kTeamChoice) {
                if (capabilities & kGearSystems) r.systems(g);
                const int choice = r.u8();
                if (choice <= 1) team = choice;
                if (g.weapons.empty() && r.i < r.n) g.hasLoadout = r.u8() == 1;
                if (!g.weapons.empty() && r.i < r.n) r.ammo(g);
            } else if (r.i < r.n) r.systems(g);
            if (r.bad) return;
            if (!from) {
                if (phase_ != Phase::Lobby || players_.size() >= size_t(capacity())) {
                    W reject = header(REJECT, 0);
                    reject.u8(phase_ == Phase::Lobby ? 0 : 1);
                    sock_.sendTo(ip, port, reject.b.data(), reject.b.size());
                    return;
                }
                while (player(nextId_)) nextId_ = nextId_ % 253 + 1;
                players_.push_back({nextId_, name, g, ip, port});
                nextId_ = nextId_ % 253 + 1;
                from = &players_.back();
                status = name + " joined.";
            }
            if (phase_ == Phase::Lobby) {
                from->name = name, from->gear = g;
                from->capabilities = capabilities;
                from->preferredTeam = team;
            }
            from->lastHeard = nowMs();
            W w = header(WELCOME, 0);
            w.u8(uint8_t(from->id));
            w.u8(kScoreCapability | kCombatStatsCapability);
            sock_.sendTo(ip, port, w.b.data(), w.b.size());
            return;
        }
        if (!from) return;
        from->lastHeard = nowMs();
        if (type == CHAT && (phase_ == Phase::Lobby || phase_ == Phase::Playing)) {
            R r(body, bn);
            const bool teamOnly = r.u8() != 0 && hasTeams(mode);
            const std::string text = r.str();
            if (!r.bad && text.size() <= 120) relayChat(from->id, text, teamOnly);
            return;
        }
        if (type == LEAVE) {
            if (phase_ != Phase::Ended) removePlayer(size_t(from - players_.data()), " left.");
            return;
        }
        if (phase_ != Phase::Playing) return;
        if (sender == from->id && (type == STATE || type == PING)) from->inMatch = true;
        if (type == DEATH) {
            R r(body, bn);
            const int killer = r.i32();
            const bool numbered = r.i < r.n;
            const uint32_t seq = numbered ? r.u32() : 0;
            if (r.bad || (numbered && seq != from->deathSequence + 1)) return;
            if (numbered) from->deathSequence = seq;
            recordDeath(from->id, killer);
            W death = header(DEATH, from->id);
            death.i32(killer);
            sendExcept(death.b, from->id);
            return;
        }
        if (type == STATE || type == FIRE) {
            // relay to the others with the sender's real id, then handle it here too
            std::vector<uint8_t> fwd = pkt;
            fwd[6] = uint8_t(from->id);
            sendExcept(fwd, from->id);
            sender = from->id;
        }
    } else {
        if (ip != hostIp_ || port != hostPort_) return;
        lastHeard_ = nowMs();
        if (type == WELCOME) {
            R r(body, bn);
            int id = r.u8();
            const uint8_t caps = r.i < r.n ? r.u8() : 0;
            if (!r.bad && phase_ == Phase::Lobby && sender == 0 && id > 0 && id < 255) {
                hostSupportsScores_ = (caps & kScoreCapability) != 0;
                hostSupportsStats_ = (caps & kCombatStatsCapability) != 0;
                if (myId_ != id) myId_ = id, status = "Joined. Waiting for the host to start.";
            }
            return;
        }
        if (type == LOBBY) {
            if (phase_ == Phase::Lobby && sender == 0) readLobby(body, bn, false);
            return;
        }
        if (type == LEAVE && phase_ == Phase::Lobby && sender == 0) {
            status = "The host left.";
            phase_ = Phase::Idle;
            return;
        }
        if (type == REJECT && phase_ == Phase::Lobby && myId_ < 0 && sender == 0 && bn == 1 && body[0] <= 1) {
            status = body[0] == 0 ? "The lobby is full." : "The match has already started.";
            phase_ = Phase::Idle;
            return;
        }
        if (type == CHAT && (phase_ == Phase::Lobby || phase_ == Phase::Playing)) {
            R r(body, bn);
            const bool teamOnly = r.u8() != 0;
            const std::string text = r.str();
            if (!r.bad) addChat(sender, text, teamOnly);
            return;
        }
        if (type == START && phase_ == Phase::Lobby) {
            if (sender == 0 && readLobby(body, bn, true)) {
                phase_ = Phase::Playing;
                chat_.clear();
                startReceived = true;
            }
            return;
        }
        if (type == END) {
            if (sender != 0 || phase_ != Phase::Playing) return;
            if (bn > 0) {
                winner_ = body[0] == kWireUseFrags ? kUseFrags : body[0] == kWireDraw ? kDraw : int(body[0]);
                if (hostSupportsScores_) readScores(body + 1, bn - 1);
            }
            endReceived = true, phase_ = Phase::Ended;
            return;
        }
        if (phase_ != Phase::Playing) return;
        if (type == PING && sender == 0 && hostSupportsScores_) {
            readScores(body, bn);
            return;
        }
        if (type == LEAVE) {
            for (size_t i = 0; i < players_.size(); i++)
                if (players_[i].id == sender) players_.erase(players_.begin() + long(i)), left.push_back(sender);
            if (sender == 0) {
                status = "The host left.", endReceived = true, phase_ = Phase::Ended;
                if (hasTeams(mode) && player(myId_)) winner_ = player(myId_)->team;
                else if (mode != Mode::Deathmatch) winner_ = myId_;
            }
            return;
        }
    }
    R r(body, bn);
    if (type == STATE) {
        NetState s;
        s.id = sender, s.seq = r.u32(), s.pos = r.vec(), s.yaw = r.f32(), s.twist = r.f32();
        s.throttle = r.f32(), s.turn = r.f32(), s.strafe = r.f32();
        s.run = r.u8(), s.posture = r.u8(), s.skates = r.u8(), s.airborne = r.u8(), s.alive = r.u8();
        s.hp = r.f32();
        if (r.i < r.n) s.duelOut = r.u8() != 0;
        if (r.i < r.n) s.shots = r.u32(), s.hits = r.u32();
        if (r.i < r.n) s.pitch = r.f32(), s.roll = r.f32();
        if (r.i < r.n) s.sensors = r.u8();
        if (!r.bad && sender != myId_) {
            if (isHost_) updateCombatStats(sender, s.shots, s.hits);
            states.push_back(s);
            if (r.i < r.n) {
                const size_t count = r.u8();
                constexpr size_t fireRecordSize = 31;  // two vectors, weapon, target, sequence
                if (count <= kRecentFireLimit && r.n - r.i == count * fireRecordSize) {
                    for (size_t i = 0; i < count; ++i) {
                        const NetFire fire = r.fire(sender);
                        const uint32_t sequence = r.u32();
                        if (sequence != 0 && !r.bad) receiveFire(fire, sequence);
                    }
                }
            }
        }
    } else if (type == FIRE) {
        const NetFire fire = r.fire(sender);
        const uint32_t sequence = r.i < r.n ? r.u32() : 0;
        if (!r.bad && sender != myId_) receiveFire(fire, sequence);
    } else if (type == DEATH) {
        NetDeath d{sender, r.i32()};
        if (!r.bad) {
            if (hostSupportsScores_) deaths.push_back(d);
            else recordDeath(d.victim, d.killer);
        }
    }
}

void NetGame::receiveFire(NetFire fire, uint32_t sequence) {
    // Earlier releases sent only the unnumbered FIRE datagram.
    if (!player(fire.id)) return;
    if (sequence != 0) {
        auto& history = fireHistory_[size_t(fire.id)];
        const uint32_t forward = sequence - history.newest;
        if (history.seen == 0 || (forward != 0 && forward < 0x80000000u)) {
            history.seen = forward >= 64 ? 1 : (history.seen << forward) | 1;
            history.newest = sequence;
        } else {
            const uint32_t behind = history.newest - sequence;
            if (behind >= 64 || (history.seen & (uint64_t(1) << behind))) return;
            history.seen |= uint64_t(1) << behind;
        }
    }
    fires.push_back(fire);
}

void NetGame::startWorker() {
    stopWorker();
    running_ = true;
    worker_ = std::thread([this]() {
        std::vector<uint8_t> pkt;
        uint32_t ip;
        uint16_t port;
        uint64_t lastKeep = 0;
        while (running_) {
            bool got = false;
            for (int i = 0; i < 256 && sock_.recv(pkt, ip, port); i++) {
                std::lock_guard<std::mutex> g(mx_);
                if (inbox_.size() < 4096) inbox_.push_back({pkt, ip, port});
                got = true;
            }
            const uint64_t t = nowMs();
            {
                std::lock_guard<std::mutex> g(mx_);
                if (!keepalive_.empty() && t - lastKeep >= keepaliveMs_) {
                    for (const auto& target : targets_) {
                        const auto& packet = target.waitingForStart ? startKeepalive_ : keepalive_;
                        sock_.sendTo(target.ip, target.port, packet.data(), packet.size());
                    }
                    lastKeep = t;
                }
            }
            if (!got) SDL_Delay(4);
        }
    });
}

void NetGame::stopWorker() {
    running_ = false;
    if (worker_.joinable()) worker_.join();
    std::lock_guard<std::mutex> g(mx_);
    inbox_.clear(), keepalive_.clear(), startKeepalive_.clear(), targets_.clear();
}

void NetGame::setKeepalive(const std::vector<uint8_t>& pkt, uint32_t intervalMs, const std::vector<uint8_t>& start) {
    std::vector<Target> t;
    if (isHost_) {
        for (auto& p : players_)
            if (p.id != 0 && p.ip) t.push_back({p.ip, p.port, !start.empty() && !p.inMatch});
    } else if (hostIp_) {
        t.push_back({hostIp_, hostPort_, false});
    }
    std::lock_guard<std::mutex> g(mx_);
    keepalive_ = pkt, startKeepalive_ = start, keepaliveMs_ = intervalMs, targets_ = std::move(t);
}

bool NetGame::poll() {
    if (!sock_.isOpen()) return false;
    std::deque<Inbound> in;
    {
        std::lock_guard<std::mutex> g(mx_);
        in.swap(inbox_);
    }
    for (auto& p : in) handle(p.pkt, p.ip, p.port);
    if (phase_ == Phase::Idle) return false;
    uint64_t t = nowMs();
    // what the worker repeats while this thread may be busy: the lobby (host), our introduction (client in the
    // lobby), or a ping (in a match)
    if (isHost_) {
        // drop clients not heard from for 30 s
        for (size_t i = 1; phase_ != Phase::Ended && i < players_.size();)
            if (players_[i].lastHeard && t - players_[i].lastHeard > 30000) {
                removePlayer(i, " timed out.");
            } else {
                i++;
            }
        refreshHostKeepalive();
        return true;
    }
    if (phase_ == Phase::Lobby) {
        setKeepalive(helloPacket(), 1000);
    } else {
        setKeepalive(header(PING, myId_).b, 1000);
        if (phase_ == Phase::Playing && t >= deathRetryAt_ && !pendingDeaths_.empty()) {
            for (const auto& pending : pendingDeaths_) send(pending.packet);
            deathRetryAt_ = t + 250;
        }
    }
    if (t - lastHeard_ > 30000) {
        status = "Lost the connection to the host.";
        return false;
    }
    return true;
}

void NetGame::refreshHostKeepalive() {
    std::vector<uint8_t> pkt;
    if (phase_ == Phase::Lobby) {
        const auto teams = lobbyTeams();
        for (size_t i = 0; i < players_.size(); ++i) players_[i].team = hasTeams(mode) ? teams[i] : -1;
        lobbyPacket(pkt);
        setKeepalive(pkt, 500);
    } else if (phase_ == Phase::Ended) {
        setKeepalive(endPacket(), 250);
    } else {
        pkt = header(PING, 0).b;
        writeScores(pkt);
        std::vector<uint8_t> start;
        if (std::any_of(players_.begin() + 1, players_.end(), [](const NetPlayer& p) { return !p.inMatch; })) {
            lobbyPacket(start);
            start[5] = START;
        }
        setKeepalive(pkt, start.empty() ? 500 : 250, start);
    }
}

void NetGame::sendState(const NetState& s) {
    W w = header(STATE, myId_);
    w.u32(s.seq), w.vec(s.pos), w.f32(s.yaw), w.f32(s.twist), w.f32(s.throttle), w.f32(s.turn), w.f32(s.strafe);
    w.u8(s.run), w.u8(s.posture), w.u8(s.skates), w.u8(s.airborne), w.u8(s.alive);
    w.f32(s.hp);
    w.u8(s.duelOut);
    w.u32(s.shots), w.u32(s.hits);
    w.f32(s.pitch), w.f32(s.roll);
    w.u8(s.sensors);
    const uint64_t now = nowMs();
    while (!recentFire_.empty() && now - recentFire_.front().sentAt > kRecentFireMs) recentFire_.pop_front();
    if (!recentFire_.empty()) {
        w.u8(uint8_t(recentFire_.size()));
        for (const auto& shot : recentFire_) w.fire(shot.fire), w.u32(shot.sequence);
    }
    if (isHost_) updateCombatStats(myId_, s.shots, s.hits);
    send(w.b);
}

void NetGame::sendFire(const Vec3& muzzle, const Vec3& aim, int weapon, int target) {
    if (phase_ != Phase::Playing || weapon < 0 || weapon > 65535) return;
    if (++nextFire_ == 0) ++nextFire_;
    const NetFire fire{myId_, muzzle, aim, weapon, target >= 0 && target < 255 ? target : -1};
    W w = header(FIRE, myId_);
    w.fire(fire), w.u32(nextFire_);
    if (recentFire_.size() == kRecentFireLimit) recentFire_.pop_front();
    recentFire_.push_back({fire, nextFire_, nowMs()});
    send(w.b);
}

void NetGame::sendDeath(int killer) {
    if (phase_ != Phase::Playing) return;
    W w = header(DEATH, myId_);
    w.i32(killer);
    if (!isHost_ && hostSupportsScores_) {
        const uint32_t seq = ++nextDeath_;
        w.u32(seq);
        pendingDeaths_.push_back({seq, w.b});
        deaths.push_back({myId_, killer});
        deathRetryAt_ = nowMs() + 250;
    } else {
        recordDeath(myId_, killer);
    }
    send(w.b);
}

void NetGame::endMatch(int winner) {
    if (!isHost_ || phase_ != Phase::Playing) return;
    winner_ = winner;
    const auto pkt = endPacket();
    for (int i = 0; i < 3; i++) send(pkt);
    phase_ = Phase::Ended, endReceived = true;
    refreshHostKeepalive();
}

bool NetDiscovery::start(uint16_t port, bool broadcast) {
    stop();
    if (!socket_.open(0) || (broadcast && !socket_.enableBroadcast())) {
        stop();
        return false;
    }
    query_ = uint32_t(nowMs()) ^ uint32_t(SDL_GetPerformanceCounter());
    port_ = port;
    broadcast_ = broadcast;
    return true;
}

void NetDiscovery::stop() {
    socket_.close();
    games_.clear();
    nextQuery_ = 0;
}

void NetDiscovery::poll() {
    if (!active()) return;
    const uint64_t now = nowMs();
    if (now >= nextQuery_) {
        W query = header(NetGame::DISCOVER, 255);
        query.u32(query_);
        const uint32_t address = htonl(broadcast_ ? INADDR_BROADCAST : INADDR_LOOPBACK);
        socket_.sendTo(address, port_, query.b.data(), query.b.size());
        nextQuery_ = now + 1000;
    }
    std::vector<uint8_t> packet;
    uint32_t ip;
    uint16_t port;
    for (int i = 0; i < 64 && socket_.recv(packet, ip, port); ++i) {
        R r(packet.data(), packet.size());
        if (r.u32() != kMagic || r.u8() != kVersion || r.u8() != NetGame::OFFER ||
            r.u8() != 0 || r.u32() != query_) continue;
        LanGame offer;
        offer.name = r.str(), offer.arena = r.str();
        offer.players = r.u8(), offer.capacity = r.u8();
        const uint8_t mode = r.u8();
        if (r.bad || offer.name.empty() || offer.arena.empty() || offer.players < 1 || offer.capacity < 2 ||
            offer.players > offer.capacity || offer.capacity > NetGame::kMaxPlayers || mode > uint8_t(NetGame::Mode::Strategic)) continue;
        offer.mode = NetGame::Mode(mode);
        char address[INET_ADDRSTRLEN];
        if (!inet_ntop(AF_INET, &ip, address, sizeof address)) continue;
        offer.address = address;
        if (port != NetGame::kPort) offer.address += ":" + std::to_string(port);
        offer.lastSeen = now;
        auto found = std::find_if(games_.begin(), games_.end(), [&](const LanGame& g) { return g.address == offer.address; });
        if (found != games_.end()) *found = std::move(offer);
        else if (games_.size() < 32) games_.push_back(std::move(offer));
    }
    games_.erase(std::remove_if(games_.begin(), games_.end(), [&](const LanGame& g) { return now - g.lastSeen > 3500; }),
                 games_.end());
}

}  // namespace hg2
