#include "../src/net/net.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

using namespace hg2;

static void require(bool ok, const char* failure) {
    if (ok) return;
    std::fprintf(stderr, "%s\n", failure);
    std::exit(1);
}

// Relay one guest through the loopback socket and lose selected datagrams deterministically.
struct Link {
    UdpSocket toGuest, toHost;
    uint32_t guestIp = 0;
    uint16_t guestPort = 0, hostPort = 0;
    int starts = 0, ends = 0, welcomeDrops = 0;
    int deathReports = 0, leaveDrops = 0;
    int firesUp = 0, firesDown = 0;
    bool silent = false, degrade = true, delayReady = false;

    bool open(NetGame& client, const NetGear& gear, const std::string& name, uint16_t firstPort) {
        if (!toHost.open(0)) return false;
        for (uint16_t port = firstPort; port < firstPort + 100; ++port) {
            if (toGuest.open(port)) return client.join("127.0.0.1:" + std::to_string(port), name, gear);
        }
        return false;
    }

    void pump() {
        std::vector<uint8_t> packet;
        uint32_t ip;
        uint16_t port;
        while (toGuest.recv(packet, ip, port)) {
            guestIp = ip, guestPort = port;
            if (silent) continue;
            if (delayReady && packet.size() > 5 && packet[5] == 10) continue;
            if (degrade && packet.size() > 5 && packet[5] == 6 && ++firesUp == 1) continue;
            const bool death = degrade && packet.size() > 5 && packet[5] == 7;
            if (death && ++deathReports == 1) continue;
            toHost.sendTo("127.0.0.1", hostPort, packet.data(), packet.size());
            if (death) toHost.sendTo("127.0.0.1", hostPort, packet.data(), packet.size());
        }
        while (toHost.recv(packet, ip, port)) {
            if (silent || guestPort == 0 || port != hostPort || packet.size() < 7) continue;
            const uint8_t type = packet[5];
            if (degrade) {
                if (type == 2 && starts == 0) { ++welcomeDrops; continue; }
                if (type == 4 && ++starts <= 3) continue;
                if (type == 9 && ++ends <= 3) continue;
                if (type == 8) { ++leaveDrops; continue; }
                if (type == 6 && ++firesDown == 1) continue;
            }
            toGuest.sendTo(guestIp, guestPort, packet.data(), packet.size());
        }
    }
};

int main() {
    NetGame host, guest, observer, disconnectedGuest;
    NetDiscovery discovery;
    Link link, disconnectedLink;
    NetGear gear;
    gear.chassis = 0;
    gear.hasSystems = true;
    gear.sensors = 2;
    gear.maneuver = 3;
    gear.perks = 0x12;
    gear.flaws = 0x24;
    require(!guest.join("127.0.0.1:65536", "Guest", gear) && guest.phase() == NetGame::Phase::Idle,
            "Out-of-range destination port wrapped into a different port");
    for (uint16_t port = 49000; port < 49100; ++port) {
        if (!host.host("Host", gear, port)) continue;
        link.hostPort = port;
        break;
    }
    require(link.hostPort != 0, "Could not bind test host");
    host.arena = "D01";
    require(discovery.start(link.hostPort, false), "Could not start LAN browser");
    NetGear stripped = gear;
    stripped.hasLoadout = true;
    require(link.open(guest, stripped, "Guest", 49100), "Could not open packet relay");
    disconnectedLink.hostPort = link.hostPort;
    disconnectedLink.degrade = false;
    require(disconnectedLink.open(disconnectedGuest, gear, "Disconnects", 49200), "Could not open second packet relay");
    NetGear stocked = gear;
    stocked.weapons = {{1, 27}, {2, 45}, {2, 61}};
    stocked.startingAmmo = {451, 0, -1};
    require(observer.join("127.0.0.1:" + std::to_string(link.hostPort), "Observer", stocked), "Could not open observer");

    auto wait = [&](auto condition, Uint64 timeoutMs, const char* failure) {
        const Uint64 begin = SDL_GetTicks();
        while (!condition()) {
            require(SDL_GetTicks() - begin < timeoutMs, failure);
            link.pump();
            disconnectedLink.pump();
            host.poll();
            guest.poll();
            observer.poll();
            disconnectedGuest.poll();
            discovery.poll();
            SDL_Delay(5);
        }
    };

    wait([&] { return host.players().size() == 4 && observer.myId() > 0 && disconnectedGuest.myId() > 0 && link.welcomeDrops > 0; }, 4000,
         "Roster did not form through relay");
    wait([&] { return !discovery.games().empty(); }, 4000, "LAN browser did not find the host");
    const auto& offer = discovery.games().front();
    require(offer.name == "Host" && offer.arena == "D01" && offer.capacity == NetGame::kMaxPlayers &&
            offer.address == "127.0.0.1:" + std::to_string(link.hostPort), "LAN offer did not describe the host");
    require(guest.myId() == -1, "Guest received WELCOME before starting");
    link.delayReady = true;
    host.start();
    wait([&] { return guest.startReceived && observer.startReceived; }, 7000, "Match start did not recover after packet loss");
    const int guestId = guest.myId();
    require(guestId > 0 && guest.player(guestId) && guest.arena == "D01" && link.starts > 3, "Guest started without a valid roster");
    for (const NetGear* received : {&guest.player(0)->gear, &host.player(guestId)->gear}) {
        require(received->hasSystems && received->sensors == 2 && received->maneuver == 3 &&
                received->perks == 0x12 && received->flaws == 0x24, "Customized gear systems did not reach both pilots");
    }
    for (const NetGame* peer : {&host, &guest, &observer}) {
        require(peer->player(guestId) && peer->player(guestId)->gear.hasLoadout &&
                peer->player(guestId)->gear.weapons.empty(), "Explicit empty refit did not reach every pilot");
        require(peer->player(0) && !peer->player(0)->gear.hasLoadout,
                "Legacy gear without a weapon list was marked as an empty refit");
        const auto* inventory = peer->player(observer.myId());
        require(inventory && inventory->gear.weapons == stocked.weapons && inventory->gear.startingAmmo == stocked.startingAmmo,
                "Starting ammunition did not stay aligned with the mounts across the lobby and launch");
    }
    std::puts("Match start recovered after losing WELCOME and three START packets");

    guest.sendDeath(0);
    wait([&] { return host.player(0)->kills == 1 && observer.player(0)->kills == 1; }, 6000,
         "An unconfirmed START blocked score updates for a ready pilot");
    require(!host.player(guestId)->inMatch, "The relay did not exercise a delayed START acknowledgement");
    link.delayReady = false;
    wait([&] { return host.player(guestId)->inMatch && guest.player(0)->kills == 1; }, 6000,
         "Score did not recover after losing a death report");
    require(link.deathReports >= 2 && host.player(guestId)->deaths == 1 && guest.player(guestId)->deaths == 1,
            "Duplicated death reports changed the score");

    guest.sendFire({1, 2, 3}, {4, 5, 6}, 27, 0);
    guest.sendFire({2, 3, 4}, {5, 6, 7}, 45, observer.myId());
    wait([&] { return host.fires.size() == 1 && observer.fires.size() == 1; }, 2000,
         "The relay did not deliver the newer shot first");
    require(host.fires[0].weapon == 45 && observer.fires[0].weapon == 45, "The relay did not lose the first shot");
    host.sendFire({3, 4, 5}, {6, 7, 8}, 65535, -1);
    NetState fireState;
    fireState.seq = 8;
    guest.sendState(fireState);
    host.sendState(fireState);
    wait([&] { return host.fires.size() == 2 && guest.fires.size() == 1 && observer.fires.size() == 3; }, 2000,
         "State traffic did not recover a lost shot");
    for (const auto* peer : {&host, &observer}) {
        const auto& shot = peer->fires.back();
        require(shot.id == guestId && shot.weapon == 27 && shot.target == 0 && shot.muzzle.x == 1 && shot.aim.z == 6,
                "Recovered shot changed its sender, weapon, target, or trajectory");
    }
    require(guest.fires[0].weapon == 65535 && guest.fires[0].target == -1, "Recovered bare-handed strike changed weapon or target");
    require(link.firesUp == 2 && link.firesDown == 1, "Did not exercise shot loss in both directions");
    guest.sendState(fireState);
    host.sendState(fireState);
    wait([&] { return host.states.size() >= 2 && guest.states.size() >= 2; }, 2000, "Test state packet did not arrive");
    require(host.fires.size() == 2 && guest.fires.size() == 1 && observer.fires.size() == 3, "A copied shot replayed twice");
    std::puts("Lost shots recovered from state traffic without replaying repeated copies");

    NetState latest;
    latest.seq = 10;
    latest.shots = 12;
    latest.hits = 8;
    latest.pitch = -0.25f;
    latest.roll = 1.5f;
    latest.sensors = 0x46;
    guest.sendState(latest);
    NetState older;
    older.seq = 9;
    older.shots = 10;
    older.hits = 6;
    guest.sendState(older);
    wait([&] { return observer.player(guestId)->shots == 12 && observer.player(guestId)->hits == 8; }, 4000,
         "Combat statistics did not survive older state packets");
    for (const auto* peer : {&host, &observer}) {
        bool sawState = false;
        for (const auto& state : peer->states) {
            if (state.id != guestId || state.seq != latest.seq) continue;
            sawState = state.pitch == latest.pitch && state.roll == latest.roll && state.sensors == latest.sensors;
        }
        require(sawState, "Gear orientation or sensor settings were lost in transit");
    }
    std::puts("All peers agreed on the score after a lost report and duplicate retry");
    wait([&] { return discovery.games().empty(); }, 5000, "LAN browser kept listing a match in progress");
    std::puts("LAN browser listed a waiting host and expired its offer after match start");

    const int disconnectedId = disconnectedGuest.myId();
    wait([&] { return disconnectedGuest.startReceived && host.player(disconnectedId)->inMatch; }, 3000,
         "Second guest never entered the match");
    disconnectedLink.silent = true;
    wait([&] { return !host.player(disconnectedId) && !observer.player(disconnectedId) && !guest.player(disconnectedId); }, 33000,
         "A timed-out player remained in a peer roster");
    require(link.leaveDrops > 0, "LEAVE loss was not exercised");
    std::puts("All peers removed the timed-out player, including the peer that missed LEAVE");

    host.sendDeath(guestId);
    host.endMatch();
    wait([&] { return guest.endReceived && observer.endReceived; }, 4000, "Match end did not recover after packet loss");
    require(link.ends > 3, "Test relay did not exercise END retransmission");
    require(guest.player(guestId)->kills == 1 && guest.player(0)->deaths == 1, "End packet omitted the final score");
    const int observerId = observer.myId();
    observer.stop();
    const Uint64 resultDeadline = SDL_GetTicks() + 150;
    wait([&] { return SDL_GetTicks() >= resultDeadline; }, 500, "Results check did not finish");
    require(host.player(observerId) && host.players().size() == guest.players().size(),
            "A departing pilot disappeared from the host's final scoreboard");
    require(guest.player(guestId)->shots == 12 && guest.player(guestId)->hits == 8, "End packet omitted combat statistics");
    std::puts("Match end recovered after losing three END packets");

    guest.stop();
    observer.stop();
    disconnectedGuest.stop();
    require(host.host("Host", gear, link.hostPort), "Could not rehost duel");
    host.mode = NetGame::Mode::DuelCritical;
    require(!host.canStart(), "A duel allowed a solo start");
    require(guest.join("127.0.0.1:" + std::to_string(link.hostPort), "Guest", gear), "Could not join duel");
    wait([&] { return host.canStart() && guest.myId() > 0; }, 4000, "Duelist capability did not reach host");
    host.start();
    wait([&] { return guest.startReceived; }, 4000, "Duel did not start");
    require(guest.mode == NetGame::Mode::DuelCritical, "Guest did not receive first-critical rules");
    NetState lost;
    lost.duelOut = true;
    guest.sendState(lost);
    wait([&] { return !host.states.empty(); }, 4000, "Host did not receive duel state");
    require(host.states.back().alive && host.states.back().duelOut, "First critical was conflated with a kill");
    host.endMatch(0);
    wait([&] { return guest.endReceived; }, 4000, "Duel result did not reach guest");
    require(guest.winner() == 0, "Guest did not receive the host's winner decision");
    std::puts("Duel rules, first-critical state and the winner survived a fresh lobby and match");

    guest.stop();
    require(host.host("Host", gear, link.hostPort), "Could not rehost Steal the Beacon");
    host.arena = "D05";
    host.mode = NetGame::Mode::Beacon;
    host.beaconLimit = 15;
    require(guest.join("127.0.0.1:" + std::to_string(link.hostPort), "Guest", gear), "Could not join Steal the Beacon");
    wait([&] { return host.canStart() && guest.myId() > 0; }, 4000, "Beacon capability did not reach host");
    host.start();
    wait([&] { return guest.startReceived && host.player(guest.myId())->inMatch; }, 4000, "Beacon match did not start");
    require(guest.mode == NetGame::Mode::Beacon && guest.beaconLimit == 15, "Guest did not receive beacon rules");
    host.setBeacon(guest.myId(), Vec3(2004.f, 57.f, 1976.f));
    host.scoreBeaconHold();
    host.sendDeath(guest.myId());
    wait([&] { return guest.beacon().carrier == guest.myId() && guest.player(guest.myId())->beaconScore == 6; },
         4000, "Beacon carrier or holding bonuses did not reach guest");
    guest.sendDeath(0);
    wait([&] { return host.player(0)->beaconScore == 10; }, 4000, "Host omitted the bonus for killing the carrier");
    host.setBeacon(-1, Vec3(1996.f, 58.f, 1970.f));
    host.endMatch(0);
    wait([&] { return guest.endReceived; }, 4000, "Beacon result did not reach guest");
    require(guest.winner() == 0 && guest.beacon().active && guest.beacon().carrier == -1 &&
            guest.beacon().position.x == 1996.f && guest.player(0)->beaconScore == 10,
            "Final beacon position and score did not reach guest");
    std::puts("Beacon rules, scoring bonuses and drop position agreed on both peers");

    guest.stop();
    require(host.host("Host", gear, link.hostPort), "Could not rehost Capture the Flag");
    host.mode = NetGame::Mode::CaptureFlag;
    host.arena = "M02";
    host.beaconLimit = 200;
    host.captureLimit = 3;
    host.friendlyFire = true;
    host.setPreferredTeam(1);
    require(guest.join("127.0.0.1:" + std::to_string(link.hostPort), "Guest", gear), "Could not join Capture the Flag");
    guest.setPreferredTeam(1);
    wait([&] { return guest.myId() > 0 && host.player(guest.myId()) && host.player(guest.myId())->preferredTeam == 1; }, 4000,
         "CTF team selection did not reach host");
    require(!host.canStart(), "A team match launched with every pilot on one team");
    host.setPreferredTeam(0);
    require(observer.join("127.0.0.1:" + std::to_string(link.hostPort), "Observer", gear), "Could not join as a CTF teammate");
    observer.setPreferredTeam(1);
    wait([&] { return observer.myId() > 0 && observer.players().size() == 3 && guest.players().size() == 3; }, 4000,
         "CTF teammate did not reach the lobby");
    NetGear refit = gear;
    refit.sensors = 4;
    guest.setMyGear(refit);
    wait([&] { return host.player(guest.myId())->gear.sensors == 4 && observer.player(guest.myId())->gear.sensors == 4; },
         4000, "A lobby refit did not reach the host and the other pilot");
    require(host.sendChat("Ready to play?", false), "Could not send public lobby chat");
    wait([&] { return !guest.chat().empty() && !observer.chat().empty(); }, 4000, "Public lobby chat did not reach all peers");
    require(guest.sendChat("Our team only", true), "Could not send team lobby chat");
    wait([&] { return observer.chat().size() == 2 && guest.chat().size() == 2; }, 4000, "Team lobby chat did not reach both teammates");
    require(host.chat().size() == 1 && observer.chat().back().team && observer.chat().back().name == "Guest",
            "Team lobby chat leaked to the other team or lost its sender");
    wait([&] { return host.canStart() && guest.myId() > 0; }, 4000, "CTF capability did not reach host");
    host.start();
    wait([&] { return guest.startReceived && observer.startReceived && host.player(guest.myId())->inMatch; }, 4000, "CTF game did not start");
    require(guest.mode == NetGame::Mode::CaptureFlag && guest.captureLimit == 3 && guest.beaconLimit == 200 &&
            guest.friendlyFire && guest.player(guest.myId())->team == 1 && host.player(guest.myId())->team == 1,
            "CTF settings or team assignments differed between peers");
    require(host.chat().empty() && guest.chat().empty() && observer.chat().empty(), "Lobby chat carried over into the match");
    require(host.sendChat("Flags are live", false), "Could not send public chat during a match");
    wait([&] { return guest.chat().size() == 1 && observer.chat().size() == 1; }, 4000, "Public match chat did not reach all pilots");
    require(guest.sendChat("Defend the flag", true), "Could not send team chat during a match");
    wait([&] { return guest.chat().size() == 2 && observer.chat().size() == 2; }, 4000, "Team match chat did not reach both teammates");
    require(host.chat().size() == 1 && observer.chat().back().team && observer.chat().back().text == "Defend the flag",
            "Team match chat leaked to the opposing pilot");
    std::puts("Public and team chat worked during the match using fixed teams");
    host.setBeacon(guest.myId(), Vec3(1583.f, 27.f, 1659.f), 0);
    host.setBeacon(0, Vec3(2445.f, 27.f, 2415.f), 1);
    guest.sendDeath(0);
    wait([&] { return host.teamScore(0) == 21; }, 4000, "CTF did not award both carrier kill bonuses");
    host.scoreFlagDelivery(0, true);
    host.scoreFlagDelivery(0, false);
    host.endMatch(0);
    wait([&] { return guest.endReceived; }, 4000, "CTF match result did not reach guest");
    require(guest.winner() == 0 && guest.teamScore(0) == 121 && guest.teamScore(1) == 0 && guest.teamCaptures(0) == 1 &&
            guest.beacon(0).carrier == guest.myId() && guest.beacon(1).carrier == 0,
            "CTF final objective state or team scores did not reach guest");
    std::puts("Capture the Flag synchronized teams, both flags, score, captures and the winning team");

    observer.stop();
    guest.stop();
    require(host.host("Host", gear, link.hostPort), "Could not rehost Strategic");
    host.mode = NetGame::Mode::Strategic;
    host.arena = "M02";
    host.livesLimit = 2;
    host.friendlyFire = true;
    require(guest.join("127.0.0.1:" + std::to_string(link.hostPort), "Guest", gear), "Could not join Strategic");
    wait([&] { return host.canStart() && guest.myId() > 0; }, 4000, "Strategic capability did not reach host");
    host.start();
    wait([&] { return guest.startReceived && host.player(guest.myId())->inMatch; }, 4000, "Strategic game did not start");
    require(guest.mode == NetGame::Mode::Strategic && guest.livesLimit == 2 && guest.friendlyFire &&
            guest.player(guest.myId())->team == 1, "Strategic settings differed between peers");
    host.recordBuildingDestroyed(14);
    host.recordBuildingDestroyed(18);
    wait([&] { return guest.destroyedBuildings() == std::vector<int>{14, 18}; }, 4000, "Guest did not receive destroyed buildings");
    host.recordBuildingDestroyed(18);
    host.recordBuildingDestroyed(41);
    host.endMatch(0);
    wait([&] { return guest.endReceived; }, 4000, "Strategic result did not reach guest");
    require(guest.winner() == 0 && guest.destroyedBuildings() == std::vector<int>{14, 18, 41},
            "Strategic final building state or winning team did not reach guest");
    std::puts("Strategic synchronized lives, team rules and all destroyed buildings through match end");

    guest.stop();
    require(host.host("Host", gear, link.hostPort), "Could not rehost Deathmatch");
    std::vector<std::unique_ptr<NetGame>> players;
    const std::string address = "127.0.0.1:" + std::to_string(link.hostPort);
    for (int i = 1; i < NetGame::kMaxPlayers; ++i) {
        auto player = std::make_unique<NetGame>();
        require(player->join(address, "Pilot " + std::to_string(i), gear), "Could not open another pilot socket");
        players.push_back(std::move(player));
    }
    wait([&] {
        for (const auto& player : players) player->poll();
        return host.players().size() == NetGame::kMaxPlayers;
    }, 6000, "Original ten-player roster did not fill");
    host.start();
    wait([&] {
        bool allStarted = true;
        for (const auto& player : players) {
            player->poll();
            allStarted = allStarted && player->startReceived;
        }
        return allStarted;
    }, 5000, "Some pilots missed the ten-player match start");
    for (const auto& player : players)
        require(player->players().size() == NetGame::kMaxPlayers && player->fragLimit == 0 && player->timeLimit == 0,
                "A pilot received different rosters or default limits");
    std::puts("All ten Deathmatch pilots launched with the original unlimited defaults");

    players.clear();
    require(host.host("Host", gear, link.hostPort), "Could not rehost with a two-player limit");
    host.setCapacity(2);
    host.setGameName("Bastion");
    require(discovery.start(link.hostPort, false), "Could not look up the limited lobby");
    require(guest.join(address, "Guest", gear), "Could not join the limited lobby");
    wait([&] { return guest.myId() > 0 && guest.capacity() == 2 && guest.gameName() == "Bastion" && !discovery.games().empty() &&
                      discovery.games().front().capacity == 2 && discovery.games().front().name == "Bastion"; },
         4000, "Lobby or LAN browser omitted the name or two-player limit");
    require(observer.join(address, "Observer", gear), "Could not try the full lobby");
    wait([&] { return observer.phase() == NetGame::Phase::Idle; }, 2500, "A full lobby kept the third pilot waiting");
    require(observer.status == "The lobby is full." && host.players().size() == 2, "A full lobby did not reject the third pilot");
    host.setCapacity(3);
    require(observer.join(address, "Observer", gear), "Could not rejoin after the player limit was raised");
    wait([&] { return observer.myId() > 0 && guest.capacity() == 3 && host.players().size() == 3; }, 4000,
         "Raising the player limit did not free a seat");
    host.setCapacity(2);
    require(host.capacity() == 3, "Lowering the limit discarded a pilot already in the lobby");
    host.start();
    wait([&] { return guest.startReceived && observer.startReceived && observer.capacity() == 3 &&
                      observer.gameName() == "Bastion"; }, 4000, "The lobby name or player limit was lost at match start");
    require(disconnectedGuest.join(address, "Too late", gear), "Could not try to join an active match");
    wait([&] { return disconnectedGuest.phase() == NetGame::Phase::Idle; }, 2500, "An active match kept a late pilot waiting");
    require(disconnectedGuest.status == "The match has already started.", "An active match did not report why the pilot could not join");
    std::puts("The host enforced the chosen capacity and reported full lobbies and active matches");

    observer.stop();
    require(host.host("Host", gear, link.hostPort), "Could not rehost the lobby exit test");
    require(guest.join(address, "Guest", gear), "Could not join the lobby exit test");
    wait([&] { return guest.myId() > 0; }, 4000, "Guest did not reach the closing lobby");
    host.stop();
    wait([&] { return guest.phase() == NetGame::Phase::Idle; }, 2500, "A closed lobby left its guest waiting for a timeout");
    require(guest.status == "The host left.", "A closed lobby did not report the host's departure");
    std::puts("Guests were notified immediately when the host closed the lobby");
}
