// Heavy Gear II port — entry point: finds the game data, opens the window and GPU renderer, then runs the
// shell (menus, campaign, historical, training, instant action). --mission starts one mission directly.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <atomic>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "app.h"
#include "icon_rgba.h"
#include "game/session.h"
#include "net/net.h"
#include "shell/gamedata.h"
#include "shell/shell.h"

using namespace hg2;

static void usage() {
    printf("usage: hg2 [--data <dir>] [--mission S01] [--music <dir>] [--window WxH] [--fullscreen] [--no-movies]\n"
           "       [--host <players> | --join <address>] [--name <name>] [--gear <chassis>]   network match\n"
           "       [--duel death|critical|time | --beacon | --ctf | --strategic] [--match-seconds <seconds>]\n"
           "  <dir> is your Heavy Gear II folder (the one with simpack.prj and hg2sim.dll), or the CD's\n"
           "  Setup\\data folder. The HG2_DATA environment variable works too; without either, the folder\n"
           "  next to the program (or a 'data' folder there) is used.\n"
           "  --mission starts a mission directly, skipping the menus.\n"
           "test options: --screenshot out.png [--shell <screen>] [--mouse x,y] [--cam x,y,z,yaw,pitch] [--nofog]\n"
           "  [--drive frames] [--fire frames] [--nav-drive] [--external] [--side] [--input f:action,...]\n"
           "  [--start x,z,yaw] [--size WxH] [--verbose-scripts] [--squad n] [--waves n]\n");
}

static bool looksLikeData(const std::string& d) {
    int count = 0;
    char** files = SDL_GlobDirectory(d.c_str(), "simpack.*", SDL_GLOB_CASEINSENSITIVE, &count);
    bool project = false, index = false;
    for (int i = 0; files && i < count; ++i) {
        const std::string name = lower(files[i]);
        SDL_PathInfo info;
        if (!SDL_GetPathInfo((d + "/" + files[i]).c_str(), &info) || info.type != SDL_PATHTYPE_FILE) continue;
        if (name == "simpack.prj") project = true;
        if (name == "simpack.map") index = true;
    }
    SDL_free(files);
    return project && index;
}

int main(int argc, char** argv) {
    AppContext app;
    std::string missionName, shot, shellScreen;
    TestOptions test;
    float mouseX = 320, mouseY = 240;
    int squadTest = 0, wavesTest = 0;
    bool forceFull = false, noMovies = false;
    int mpHost = 0;
    int mpSeconds = -1;
    NetGame::Mode mpMode = NetGame::Mode::Deathmatch;
    std::string mpJoin, mpName = "Player", mpChassis = "Jaguar";
    if (const char* e = SDL_getenv("HG2_DATA")) app.data = e;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "--data") app.data = next();
        else if (a == "--mission") missionName = next();
        else if (a == "--screenshot") shot = next();
        else if (a == "--shell") shellScreen = next();
        else if (a == "--mouse") sscanf(next().c_str(), "%f,%f", &mouseX, &mouseY);
        else if (a == "--nofog") test.noFog = true;
        else if (a == "--verbose-scripts") test.verboseScripts = true;
        else if (a == "--drive") test.driveFrames = atoi(next().c_str());
        else if (a == "--fire") test.fireFrames = atoi(next().c_str());
        else if (a == "--nav-drive") test.navDrive = true;
        else if (a == "--external") test.external = true;
        else if (a == "--side") test.sideView = true;
        else if (a == "--music") app.musicDir = next();
        else if (a == "--squad") squadTest = atoi(next().c_str());
        else if (a == "--waves") wavesTest = atoi(next().c_str());
        else if (a == "--fullscreen") forceFull = true;
        else if (a == "--no-movies") noMovies = true;
        else if (a == "--host") mpHost = std::max(1, atoi(next().c_str()));
        else if (a == "--join") mpJoin = next();
        else if (a == "--name") mpName = next();
        else if (a == "--gear") mpChassis = next();
        else if (a == "--beacon") mpMode = NetGame::Mode::Beacon;
        else if (a == "--ctf") mpMode = NetGame::Mode::CaptureFlag;
        else if (a == "--strategic") mpMode = NetGame::Mode::Strategic;
        else if (a == "--duel") {
            const std::string condition = next();
            if (condition == "death") mpMode = NetGame::Mode::DuelDeath;
            else if (condition == "critical") mpMode = NetGame::Mode::DuelCritical;
            else if (condition == "time") mpMode = NetGame::Mode::DuelTimed;
            else { fprintf(stderr, "Unknown duel condition: %s\n", condition.c_str()); return 1; }
        } else if (a == "--match-seconds") {
            const std::string value = next();
            const char* end = value.data() + value.size();
            auto parsed = std::from_chars(value.data(), end, mpSeconds);
            if (parsed.ec != std::errc{} || parsed.ptr != end || mpSeconds < 1 || mpSeconds > 3600) {
                fprintf(stderr, "Match length must be between 1 and 3600 seconds.\n");
                return 1;
            }
        } else if (a == "--input") {
            std::string list = next();
            for (size_t q = 0; q < list.size();) {
                size_t e = list.find(',', q);
                if (e == std::string::npos) e = list.size();
                std::string item = list.substr(q, e - q);
                size_t c = item.find(':');
                if (c != std::string::npos) test.inputScript.push_back({atoi(item.c_str()), item.substr(c + 1)});
                q = e + 1;
            }
        } else if (a == "--start") sscanf(next().c_str(), "%f,%f,%f", &test.startX, &test.startZ, &test.startYaw);
        else if (a == "--size" || a == "--window") sscanf(next().c_str(), "%dx%d", &app.width, &app.height);
        else if (a == "--cam") {
            if (sscanf(next().c_str(), "%f,%f,%f,%f,%f", &test.cam[0], &test.cam[1], &test.cam[2], &test.cam[3], &test.cam[4]) == 5)
                test.camSet = true;
        } else {
            usage();
            return a == "--help" || a == "-h" ? 0 : 1;
        }
    }
    if (mpHost > NetGame::kMaxPlayers) {
        fprintf(stderr, "A lobby supports up to %d players.\n", NetGame::kMaxPlayers);
        return 1;
    }
    if ((NetGame::isDuel(mpMode) && mpHost != 2) || ((NetGame::hasFlags(mpMode) || NetGame::hasTeams(mpMode)) && mpHost < 2) ||
        (mpSeconds >= 0 && mpHost == 0)) {
        fprintf(stderr, "A duel requires --host 2. Flag and team modes require at least two pilots. Match length is set by the host.\n");
        return 1;
    }
    if (const char* pref = SDL_GetPrefPath("BatMahn", "HG2Port")) {
        app.prefDir = pref;
        SDL_free(const_cast<char*>(pref));
    }
    app.settings.load(app.prefDir + "settings.cfg");
    // the game folder: --data / HG2_DATA, else the folder picked last time, else next to the program, else ask
    auto resolve = [](const std::string& d) -> std::string {  // the folder itself, or the CD's / an image's layout
        if (d.empty()) return {};
        for (const std::string& c : {d, d + "/Setup/data", d + "/setup/data", d + "/data"})
            if (looksLikeData(c)) return c;
        return {};
    };
    if (!app.data.empty()) {
        if (std::string r = resolve(app.data); !r.empty()) app.data = r;
    } else if (std::string r = resolve(app.settings.dataDir); !r.empty()) {
        app.data = r;
    } else {
        const char* base = SDL_GetBasePath();
        std::string b = base ? base : "./";
        for (const std::string& c : {b + "data", b, b + "../Resources/data", std::string("data"), std::string(".")})
            if (looksLikeData(c)) {
                app.data = c;
                break;
            }
    }
    if (app.data.empty() && shot.empty()) {
        // first start: ask for the folder with the system's folder picker and remember it
        SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Heavy Gear II",
                                 "Choose your Heavy Gear II game folder: the one with simpack.prj (see the README's "
                                 "\"Setting up the game folder\"), or the Heavy Gear II CD itself.",
                                 nullptr);
        for (;;) {
            struct Pick { std::atomic<bool> done{false}; std::string path; } pick;
            const char* home = SDL_getenv("HOME");
            SDL_ShowOpenFolderDialog(
                [](void* ud, const char* const* list, int) {
                    auto* p = static_cast<Pick*>(ud);
                    if (list && list[0]) p->path = list[0];
                    p->done.store(true, std::memory_order_release);
                },
                &pick, nullptr, home, false);
            while (!pick.done.load(std::memory_order_acquire)) {
                SDL_Event ev;
                while (SDL_PollEvent(&ev)) {}
                SDL_Delay(20);
            }
            if (pick.path.empty()) break;  // cancelled
            if (std::string r = resolve(pick.path); !r.empty()) {
                app.data = r;
                app.settings.dataDir = r;
                app.settings.save(app.prefDir + "settings.cfg");
                break;
            }
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Heavy Gear II",
                                     ("No Heavy Gear II data in\n" + pick.path +
                                      "\n\nPick the folder that holds simpack.prj and simpack.map (the CD's Setup\\data, "
                                      "or a copy of it).").c_str(),
                                     nullptr);
        }
    }
    if (app.data.empty()) {
        usage();
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Heavy Gear II",
                                 "Heavy Gear II data not found.\nStart the game again and pick your Heavy Gear II folder, "
                                 "or use --data <folder> / HG2_DATA.",
                                 nullptr);
        return 1;
    }
    if (!app.fs.mount(app.data)) {
        fprintf(stderr, "Could not find Heavy Gear II data (simpack.prj/simpack.map) in %s\n", app.data.c_str());
        return 1;
    }
    if (forceFull) app.settings.fullscreen = true;
    app.offscreen = !shot.empty();
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    if (!app.offscreen) {
        app.joysticks.init();
        SDL_WindowFlags fl = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (app.settings.fullscreen ? SDL_WINDOW_FULLSCREEN : 0);
        app.win = SDL_CreateWindow("Heavy Gear II", app.width, app.height, fl);
        SDL_HideCursor();  // the shell and the pause menu draw the game's own pointer
        if (SDL_Surface* icon = SDL_CreateSurfaceFrom(kIconW, kIconH, SDL_PIXELFORMAT_RGBA32, const_cast<uint8_t*>(kIconRgba), kIconW * 4)) {
            SDL_SetWindowIcon(app.win, icon);  // title bar / taskbar / dock while running (Linux has no bundle icon)
            SDL_DestroySurface(icon);
        }
        if (!app.win) {
            fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
            return 1;
        }
    }
    std::string err;
    if (!app.r.init(app.win, app.offscreen, app.width, app.height, &err)) {
        fprintf(stderr, "renderer: %s\n", err.c_str());
        return 1;
    }
    SDL_Log("GPU driver: %s", app.r.driverName());
    app.r.setSamples(app.offscreen ? 1 : app.settings.msaa);
    app.r.setTrilinear(app.settings.trilinear);
    if (!app.offscreen && app.audio.init(app.fs)) {
        app.audioOk = true;
        app.applyVolumes();
        if (app.musicDir.empty()) app.musicDir = app.data + "/music";
        if (!app.audio.startMusic(app.musicDir)) app.audio.startMusic(app.data + "/../music");
    }
    int rc = 0;
    if (!shellScreen.empty() || (missionName.empty() && app.offscreen)) {
        Shell shell(app);
        if (!shell.init() || !shell.screenshot(shellScreen.empty() ? "main" : shellScreen, shot, mouseX, mouseY)) rc = 1;
        else printf("wrote %s\n", shot.c_str());
    } else if (mpHost > 0 || !mpJoin.empty()) {
        // network match from the command line: --host <players> or --join <address>, the arena from --mission
        GameData gd;
        gd.load(app.fs);
        const Chassis* ch = gd.findChassis(mpChassis);
        NetGear gear;
        gear.chassis = ch ? ch->index : 0;
        if (ch)  // its first variant's weapons and stats
            for (auto& v : ch->variants) {
                VarRecord rec;
                if (v.hidden || !gd.variantRecord(v.file, rec)) continue;
                for (auto& w : rec.weapons) {
                    if (int idx = gd.weaponIndex(w.wpn); idx >= 0) {
                        gear.weapons.push_back({w.slot, idx});
                        gear.startingAmmo.push_back(gd.startingRounds(w));
                    }
                }
                gear.hasLoadout = rec.weapons.empty();
                gear.armor = rec.armor, gear.fireControl = rec.fireControl;
                gear.hasSystems = true, gear.sensors = rec.sensors, gear.maneuver = rec.maneuver;
                gear.perks = rec.perks, gear.flaws = rec.flaws;
                break;
            }
        NetGame net;
        bool ok = mpHost > 0 ? net.host(mpName, gear) : net.join(mpJoin, mpName, gear);
        if (!missionName.empty()) net.arena = missionName;
        if (net.isHost()) {
            net.mode = mpMode;
            if (missionName.empty() && mpMode == NetGame::Mode::Beacon) net.arena = "D05";
            if (mpMode == NetGame::Mode::CaptureFlag) {
                if (missionName.empty()) net.arena = "M02";
                net.beaconLimit = 100;
            }
            if (missionName.empty() && mpMode == NetGame::Mode::Strategic) net.arena = "M02";
            if (mpSeconds >= 0) net.timeLimit = mpSeconds;
            else if (mpMode == NetGame::Mode::DuelTimed) net.timeLimit = 600;
        }
        printf("%s\n", net.status.c_str());
        Uint64 t0 = SDL_GetTicks();
        while (ok && !net.startReceived && SDL_GetTicks() - t0 < 120000) {
            SDL_Event ev;
            while (SDL_PollEvent(&ev)) {
                app.joysticks.event(ev);
                if (ev.type == SDL_EVENT_QUIT) ok = false;
            }
            if (!net.poll()) ok = false;
            if (net.isHost() && int(net.players().size()) >= mpHost && net.canStart()) net.start();
            SDL_Delay(10);
        }
        if (!ok || !net.startReceived) {
            fprintf(stderr, "network: %s\n", net.status.c_str());
            rc = 1;
        } else {
            MissionSetup setup;
            setup.mission = net.arena;
            setup.player.chassis = gear.chassis, setup.player.weapons = gear.weapons;
            setup.player.hasLoadout = gear.hasLoadout;
            setup.player.startingAmmo = gear.startingAmmo;
            setup.player.armor = gear.armor, setup.player.fireControl = gear.fireControl;
            setup.player.hasSystems = gear.hasSystems, setup.player.sensors = gear.sensors, setup.player.maneuver = gear.maneuver;
            setup.player.perks = gear.perks, setup.player.flaws = gear.flaws;
            setup.net = &net;
            MissionResult r = runMission(app, setup, &test);
            if (r.outcome == MissionResult::Error) {
                fprintf(stderr, "%s\n", r.error.c_str());
                rc = 1;
            } else {
                printf("match over: %s\n", r.outcome == MissionResult::Success ? "won" : r.outcome == MissionResult::Alternate ? "draw" : "lost");
                if (net.mode == NetGame::Mode::CaptureFlag)
                    printf("  Team 1 %d points (%d captures) / Team 2 %d points (%d captures)\n",
                           net.teamScore(0), net.teamCaptures(0), net.teamScore(1), net.teamCaptures(1));
                for (auto& p : net.players()) {
                    printf("  %s %d/%d", p.name.c_str(), p.kills, p.deaths);
                    if (NetGame::hasFlags(net.mode)) printf("  %d %s points", p.beaconScore,
                                                          net.mode == NetGame::Mode::Beacon ? "beacon" : "flag");
                    printf("\n");
                }
            }
            net.stop();
        }
    } else if (!missionName.empty()) {
        MissionSetup setup;
        setup.mission = missionName;
        // Use the briefing for this .ANN, as the shell does for the mission title and space flag.
        {
            std::string id = upper(missionName);
            if (id.size() > 4 && id.substr(id.size() - 4) == ".ANN") id.resize(id.size() - 4);
            Bytes b;
            MsnInfo m;
            bool found = app.fs.read(id + ".MSN", b) && parseMsn(b, m) && upper(m.id) == id;
            if (!found)
                for (auto& n : app.fs.shell().names()) {
                    if (n.size() < 4 || upper(n.substr(n.size() - 4)) != ".MSN") continue;
                    MsnInfo k;
                    if (app.fs.read(n, b) && parseMsn(b, k) && upper(k.id) == id) { m = k, found = true; break; }
                }
            if (found) {
                setup.space = m.space;
                const std::string title = lower(m.title);
                if (title != "temp title" && title != "none") setup.title = m.title;
                if (m.space) SDL_Log("mission %s: space (from its briefing record)", id.c_str());
            }
        }
        // test: squad mates / instant-action waves on any mission
        for (int i = 0; i < squadTest; i++) setup.squad.push_back({"Mate " + std::to_string(i + 1), {}});
        if (wavesTest > 0) {
            setup.waves = wavesTest;
            setup.enemies.push_back({"Enemy 1", {36, {}}});
            setup.enemies.push_back({"Enemy 2", {13, {}}});
        }
        if (app.offscreen) test.screenshot = shot;
        MissionResult r = runMission(app, setup, &test);
        if (r.outcome == MissionResult::Error) {
            fprintf(stderr, "%s\n", r.error.c_str());
            rc = 1;
        }
        static const char* kOutcome[] = {"failure", "success", "alternate", "aborted", "quit", "error"};
        printf("mission over: %s after %.0f s\n", kOutcome[r.outcome], r.time);
        if (!app.offscreen) app.settings.save(app.prefDir + "settings.cfg");
    } else {
        Shell shell(app);
        if (!shell.init()) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Heavy Gear II",
                                     "The shell data was not found (hg2shell.prj and the shell artwork: Shell\\shellart\\*.zfs "
                                     "in an installed game, or Setup\\zip\\zfs.zip on the CD).\n"
                                     "Missions can still be started with --mission <name>.",
                                     app.win);
            rc = 1;
        } else {
            shell.setMovies(!noMovies);
            shell.run();
        }
    }
    app.audio.shutdown();
    app.joysticks.shutdown();
    app.r.shutdown();
    if (app.win) SDL_DestroyWindow(app.win);
    SDL_Quit();
    return rc;
}
