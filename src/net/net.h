// Network play for the port: a small UDP protocol of its own (the original's ANet / DirectPlay sessions are not
// compatible with anything still around). One player hosts, the others join by address; the host relays every
// packet, so clients only talk to the host.
//
// Each machine simulates its own gear and sends its state 20 times a second; the other gears are drawn from those
// states. Shots are sent as they're fired and replayed on every machine; a gear only takes damage on its owner's
// machine (from the replayed shots there), so every player is the authority on their own armour. Deaths carry the
// killer for the frag count.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <string>
#include <vector>

#include "../core/math.h"

namespace hg2 {

class UdpSocket {
public:
    ~UdpSocket();
    bool open(uint16_t port);  // 0: any port
    bool enableBroadcast();
    void close();
    bool sendTo(const std::string& host, uint16_t port, const void* data, size_t n);
    bool sendTo(uint32_t ip, uint16_t port, const void* data, size_t n);  // ip in network order
    // Non-blocking receive; false when nothing is waiting.
    bool recv(std::vector<uint8_t>& out, uint32_t& ip, uint16_t& port);
    bool isOpen() const { return fd_ >= 0; }

private:
    intptr_t fd_ = -1;
};

struct NetGear {           // a player's gear as the shell chose it
    int chassis = -1;
    std::vector<std::pair<int, int>> weapons;
    int armor = 0, fireControl = 0;
    bool hasSystems = false;
    int sensors = 0, maneuver = 0;
    uint32_t perks = 0, flaws = 0;
    bool hasLoadout = false;  // An empty refit must not fall back to the chassis weapons.
    std::vector<int> startingAmmo;  // One value per mount, or empty for legacy defaults.
};
struct NetPlayer {
    int id = -1;           // 0 = host
    std::string name;
    NetGear gear;
    uint32_t ip = 0;       // host side: where the player is
    uint16_t port = 0;
    uint64_t lastHeard = 0;  // ticks (ms)
    int kills = 0, deaths = 0;
    uint32_t shots = 0, hits = 0;
    int beaconScore = 0;
    int team = -1;         // assigned at launch in team modes
    int preferredTeam = -1;
    bool inMatch = false;   // host has received match traffic from this peer
    uint8_t capabilities = 0;
    uint32_t deathSequence = 0;
};
struct NetState {          // one gear's state
    int id = -1;
    uint32_t seq = 0;
    Vec3 pos;
    float yaw = 0, twist = 0, throttle = 0, turn = 0, strafe = 0;
    float pitch = 0, roll = 0;
    uint8_t run = 0, posture = 1, skates = 0, airborne = 0, alive = 1;
    uint8_t sensors = 1;    // active, ECM on, and five disabled sensor bits
    float hp = 1;          // 0..1
    bool duelOut = false;   // local pilot reached the duel's defeat condition
    uint32_t shots = 0, hits = 0;
};
struct NetFire { int id; Vec3 muzzle, aim; int weapon = -1, target = -1; };
struct NetDeath { int victim, killer; };
struct NetBeacon { int carrier = -1; Vec3 position; bool active = false; };
struct NetChat { std::string name, text; bool team = false; uint64_t receivedAt = 0; };

class NetGame {
public:
    static constexpr uint16_t kPort = 47250;
    static constexpr int kMaxPlayers = 10;
    enum class Phase { Idle, Lobby, Playing, Ended };
    enum class Mode : uint8_t { Deathmatch, DuelDeath, DuelCritical, DuelTimed, Beacon, CaptureFlag, Strategic };
    static constexpr int kDraw = -1, kUseFrags = -2;
    static const char* modeName(Mode mode);
    static bool isDuel(Mode mode) { return mode >= Mode::DuelDeath && mode <= Mode::DuelTimed; }
    static bool hasFlags(Mode mode) { return mode == Mode::Beacon || mode == Mode::CaptureFlag; }
    static bool hasTeams(Mode mode) { return mode == Mode::CaptureFlag || mode == Mode::Strategic; }

    ~NetGame() { stop(); }
    bool host(const std::string& name, const NetGear& gear, uint16_t port = kPort);
    bool join(const std::string& address, const std::string& name, const NetGear& gear);  // "host[:port]"
    void stop();
    bool isHost() const { return isHost_; }
    int myId() const { return myId_; }
    Phase phase() const { return phase_; }
    const std::vector<NetPlayer>& players() const { return players_; }
    const NetPlayer* player(int id) const;
    std::string status;     // last lobby message for the screen

    // lobby (host): the match settings, sent with the player list; start() begins the match everywhere
    std::string arena = "D01";
    Mode mode = Mode::Deathmatch;
    int fragLimit = 0, timeLimit = 0;  // seconds, 0 is unlimited
    int beaconLimit = 20;
    int captureLimit = 0;
    int livesLimit = 0;
    bool friendlyFire = false;
    uint32_t seed = 1;
    void setMyGear(const NetGear& g);
    int capacity() const { return isDuel(mode) ? 2 : playerLimit_; }
    void setCapacity(int seats);
    const std::string& gameName() const { return gameName_; }
    void setGameName(const std::string& name);
    void setPreferredTeam(int team);
    int preferredTeam() const { return preferredTeam_; }
    bool sendChat(const std::string& text, bool teamOnly);
    const std::deque<NetChat>& chat() const { return chat_; }
    bool canStart() const;
    void start();

    // Called every frame: reads packets, keeps the lobby alive, relays (host). Returns false if the connection
    // dropped (client: nothing from the host for 30 s).
    bool poll();

    // in a match
    void sendState(const NetState& s);
    void sendFire(const Vec3& muzzle, const Vec3& aim, int weapon, int target);
    void sendDeath(int killer);
    const NetBeacon& beacon(int slot = 0) const { return flags_[size_t(slot)]; }
    void setBeacon(int carrier, const Vec3& position, int slot = 0);
    void scoreBeaconHold();
    void scoreFlagDelivery(int pilot, bool capture);
    int teamScore(int team) const { return teamScore_[size_t(team)]; }
    int teamCaptures(int team) const { return teamCaptures_[size_t(team)]; }
    const std::vector<int>& destroyedBuildings() const { return destroyedBuildings_; }
    void recordBuildingDestroyed(int object);
    void endMatch(int winner = kUseFrags);  // host: the match is over
    int winner() const { return winner_; }
    std::vector<NetState> states;     // received since the last call (consumed by the game)
    std::vector<NetFire> fires;
    std::vector<NetDeath> deaths;
    std::vector<int> left;            // players who left
    bool startReceived = false, endReceived = false;

private:
    friend class NetDiscovery;
    enum Type : uint8_t { HELLO = 1, WELCOME, LOBBY, START, STATE, FIRE, DEATH, LEAVE, END, PING, DISCOVER, OFFER, CHAT, REJECT };
    void send(const std::vector<uint8_t>& pkt);  // client: to host; host: to every client
    void sendExcept(const std::vector<uint8_t>& pkt, int exceptId);
    std::vector<uint8_t> helloPacket() const;
    void lobbyPacket(std::vector<uint8_t>& out) const;
    std::vector<uint8_t> endPacket() const;
    void writeScores(std::vector<uint8_t>& pkt) const;
    void readScores(const uint8_t* p, size_t n);
    void recordDeath(int victim, int killer);
    void receiveFire(NetFire fire, uint32_t sequence);
    void updateCombatStats(int pilot, uint32_t shots, uint32_t hits);
    void addFlagPoints(NetPlayer& player, int points);
    bool readLobby(const uint8_t* p, size_t n, bool starting);
    std::array<int, kMaxPlayers> lobbyTeams() const;
    void removePlayer(size_t index, const char* reason);
    void relayChat(int sender, const std::string& text, bool teamOnly);
    void addChat(int sender, const std::string& text, bool teamOnly);
    void refreshHostKeepalive();
    void handle(const std::vector<uint8_t>& pkt, uint32_t ip, uint16_t port);

    // A worker thread reads the socket and sends the keep-alive packet (lobby / hello / ping) on its own, so a
    // stalled frame (an arena loading, a hidden window) doesn't drop anyone; packets are handled in poll().
    void startWorker();
    void stopWorker();
    void setKeepalive(const std::vector<uint8_t>& pkt, uint32_t intervalMs, const std::vector<uint8_t>& start = {});
    struct Inbound { std::vector<uint8_t> pkt; uint32_t ip; uint16_t port; };
    std::thread worker_;
    std::mutex mx_;
    std::deque<Inbound> inbox_;
    std::vector<uint8_t> keepalive_, startKeepalive_;
    uint32_t keepaliveMs_ = 1000;
    struct Target { uint32_t ip; uint16_t port; bool waitingForStart; };
    std::vector<Target> targets_;
    std::atomic<bool> running_{false};
    UdpSocket sock_;
    bool isHost_ = false;
    int myId_ = -1;
    Phase phase_ = Phase::Idle;
    std::vector<NetPlayer> players_;
    std::string gameName_;
    uint32_t hostIp_ = 0;
    uint16_t hostPort_ = 0;
    uint64_t lastHeard_ = 0;
    std::string myName_;
    NetGear myGear_;
    int nextId_ = 1;
    int playerLimit_ = kMaxPlayers;
    int preferredTeam_ = -1;
    std::deque<NetChat> chat_;
    int winner_ = kUseFrags;
    std::array<NetBeacon, 2> flags_{};
    std::array<int, 2> teamScore_{}, teamCaptures_{};
    std::vector<int> destroyedBuildings_;
    bool hostSupportsScores_ = false;
    bool hostSupportsStats_ = false;
    uint32_t scoreRevision_ = 0, nextDeath_ = 0;
    uint64_t deathRetryAt_ = 0;
    struct PendingDeath { uint32_t seq; std::vector<uint8_t> packet; };
    std::deque<PendingDeath> pendingDeaths_;
    struct RecentFire { NetFire fire; uint32_t sequence; uint64_t sentAt; };
    std::deque<RecentFire> recentFire_;
    uint32_t nextFire_ = 0;
    struct FireHistory { uint32_t newest = 0; uint64_t seen = 0; };
    std::array<FireHistory, 256> fireHistory_{};
};

struct LanGame {
    std::string address, name, arena;
    NetGame::Mode mode = NetGame::Mode::Deathmatch;
    int players = 0, capacity = 0;
    uint64_t lastSeen = 0;
};

class NetDiscovery {
public:
    bool start(uint16_t port = NetGame::kPort, bool broadcast = true);
    void stop();
    void poll();
    bool active() const { return socket_.isOpen(); }
    const std::vector<LanGame>& games() const { return games_; }

private:
    UdpSocket socket_;
    std::vector<LanGame> games_;
    uint32_t query_ = 0;
    uint64_t nextQuery_ = 0;
    uint16_t port_ = NetGame::kPort;
    bool broadcast_ = true;
};

}  // namespace hg2
