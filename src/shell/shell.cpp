#include "shell.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>
#include <string_view>

#include "../assets/gear.h"
#include "../assets/mission.h"
#include "avi.h"

namespace hg2 {

namespace {
const char* kSplashArt = "SBksplsh.TGA";   // hg2_asset_strings string0..4
const char* kCharArt = "Sbkchrtr.TGA";
const char* kTrideoArt = "Sbackgnd.TGA";
const char* kTacticalArt = "SBAKTACT.TGA";

std::vector<std::string> split(const std::string& s, char sep, bool keepEmpty = false) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == sep) {
            if (keepEmpty || !cur.empty()) out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (keepEmpty || !cur.empty()) out.push_back(cur);
    return out;
}
std::string join(const std::vector<std::string>& v, char sep) {
    std::string s;
    for (auto& x : v) s += (s.empty() ? "" : std::string(1, sep)) + x;
    return s;
}
std::string trimNl(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}
std::string nowString() {
    time_t t = time(nullptr);
    char buf[32];
    strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", localtime(&t));
    return buf;
}
std::string hhmmss(float secs) {
    int s = int(secs);
    char b[16];
    snprintf(b, sizeof b, "%02d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60);
    return b;
}
// the campaign's mission order (S2J "Defection" opens; MSN next ids continue it)
const char* kCampaignStart = "S2J";
constexpr float kShellHumLevel = 0.35f;

bool replaceProfileText(const std::string& name, std::string_view contents) {
    auto path = std::filesystem::u8path(name);
    std::error_code error;
    if (std::filesystem::is_symlink(path, error)) {
        path = std::filesystem::canonical(path, error);
        if (error) return false;
    }
    auto pending = path;
    pending += "." + std::to_string(SDL_GetPerformanceCounter()) + ".tmp";
    std::ofstream file(pending);
    if (!file) return false;
    file << contents;
    file.close();
    if (file) {
        const auto old = std::filesystem::status(path, error);
        error.clear();
        if (std::filesystem::is_regular_file(old)) std::filesystem::permissions(pending, old.permissions(), error);
        if (!error && SDL_RenamePath(pending.u8string().c_str(), path.u8string().c_str())) return true;
    }
    std::filesystem::remove(pending, error);
    return false;
}
}  // namespace

// ---------------------------------------------------------------- settings
bool Settings::load(const std::string& path) {
    std::ifstream f(std::filesystem::u8path(path));
    if (!f) return false;
    std::string line;
    bindings.setDefaults();
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq);
        const std::string value = line.substr(eq + 1);
        if (key == "data") {
            dataDir = value;
            continue;
        }
        if (key == "bind" || (key == "bindings" && value == "empty")) {
            if (!bindings.loaded()) bindings.beginLoad();
            if (key == "bind") bindings.loadLine(value);
            continue;
        }
        char* end = nullptr;
        const float v = std::strtof(value.c_str(), &end);
        if (end == value.c_str() || !std::isfinite(v)) continue;
        while (*end == ' ' || *end == '\t' || *end == '\r') ++end;
        if (*end) continue;
        if (key == "effects") effects = std::clamp(v, 0.f, 1.f);
        else if (key == "dialog") dialog = std::clamp(v, 0.f, 1.f);
        else if (key == "music") music = std::clamp(v, 0.f, 1.f);
        else if (key == "shell") shell = std::clamp(v, 0.f, 1.f);
        else if (key == "external") externalView = v != 0;
        else if (key == "invert") invertMouse = v != 0;
        else if (key == "particles") particles = int(std::clamp(v, 0.f, 2.f));
        else if (key == "fullscreen") fullscreen = v != 0;
        else if (key == "trilinear") trilinear = v != 0;
        else if (key == "msaa") msaa = v >= 8 ? 8 : v >= 4 ? 4 : v >= 2 ? 2 : 1;
        else if (key == "moviefilter") movieFilter = int(std::clamp(v, 0.f, 2.f));
        else if (key == "movie43") movie43 = v != 0;
    }
    return true;
}

bool Settings::save(const std::string& path) const {
    std::ostringstream f;
    f << "effects=" << effects << "\ndialog=" << dialog << "\nmusic=" << music << "\nshell=" << shell << "\nexternal=" << externalView
      << "\ninvert=" << invertMouse << "\nparticles=" << particles << "\nfullscreen=" << fullscreen
      << "\ntrilinear=" << trilinear << "\nmsaa=" << msaa << "\nmoviefilter=" << movieFilter << "\nmovie43=" << movie43 << "\n";
    if (!dataDir.empty()) f << "data=" << dataDir << "\n";
    if (bindings.list.empty()) f << "bindings=empty\n";
    for (const std::string& b : bindings.serialize()) f << "bind=" << b << "\n";
    if (replaceProfileText(path, f.str())) return true;
    SDL_Log("Unable to save settings");
    return false;
}

// ---------------------------------------------------------------- setup
bool Shell::init() {
    if (!data_.load(app_.fs)) SDL_Log("shell: GRINVTRY.TXT missing (hg2shell.prj)");
    if (!ui_.init(app_.r, app_.fs, app_.audioOk ? &app_.audio : nullptr)) {
        SDL_Log("shell: layouts or artwork missing; the shell needs hg2shell.prj and the shell art (rim565.zfs or zfs.zip)");
        return false;
    }
    loadRoster();
    if (getenv("HG2_THREAT"))
        for (auto& ch : data_.chassis)
            for (auto& v : ch.variants) {
                VarRecord r;
                if (!data_.variantRecord(v.file, r)) continue;
                Threat t = data_.threat(r);
                SDL_Log("THREAT %-16s %-14s %5d  off %5d def %4d misc %4d  (sens %d fc %d arm %d size %d man %d mp %d/%d perks %08x flaws %08x w %zu)",
                        ch.name.c_str(), v.name.c_str(), t.total, t.offensive, t.defensive, t.misc, r.sensors, r.fireControl, r.armor,
                        r.size, r.maneuver, r.move1, r.move2, r.perks, r.flaws, r.weapons.size());
                std::vector<std::string> pk, fl;
                data_.perksAndFlaws(r, pk, fl);
                SDL_Log("   perks: %s | flaws: %s", join(pk, ',').c_str(), join(fl, ',').c_str());
            }
    if (getenv("HG2_LISTMSN")) {
        std::vector<std::string> ids = {"S2J"};
        for (size_t i = 0; i < ids.size() && i < 200; i++) {
            MsnInfo m;
            if (!data_.msn(ids[i], m)) continue;
            SDL_Log("MSN %s intro=%s outro=%s movie=%s next=%s alt=%s threat=%d..%d squad=%d", m.id.c_str(), m.introMovie.c_str(), m.outroMovie.c_str(), m.movie.c_str(), m.nextId.c_str(), m.altId.c_str(), m.threatMin, m.threatMax, m.squadMax);
            for (auto& n : {m.nextId, m.altId})
                if (!n.empty() && std::find(ids.begin(), ids.end(), upper(n.substr(0, n.find('.')))) == ids.end()) ids.push_back(upper(n.substr(0, n.find('.'))));
        }
        for (const char* p : {"H", "T"})
            for (int i = 1; i <= 10; i++) {
                MsnInfo m;
                char id[8];
                snprintf(id, sizeof id, "%s%02d", p, i);
                if (data_.msn(id, m)) SDL_Log("MSN %s intro=%s outro=%s", id, m.introMovie.c_str(), m.outroMovie.c_str());
            }
    }
    iaSquad_.assign(5, Slot{});
    iaEnemies_.assign(5, Slot{});
    const char* squadNames[] = {"", "Kage", "Pinter", "Temple", "Mailliaux"};
    auto pick = [&](const std::string& name) {
        const Chassis* chassis = data_.findChassis(name);
        return chassis ? chassis->index : 0;
    };
    const int cheetah = pick("Dark Cheetah");
    for (int i = 0; i < 5; i++) {
        Slot& ally = iaSquad_[size_t(i)];
        ally.pilot = squadNames[i];
        const Pilot* pilot = data_.findPilot(ally.pilot);
        ally.chassis = pilot ? pick(pilot->chassis) : cheetah;
        ally.variant = defaultVariant(ally.chassis);
        ally.used = i == 0;
        Slot& enemy = iaEnemies_[size_t(i)];
        enemy.pilot = "Enemy " + std::to_string(i + 1);
        enemy.chassis = cheetah;
        enemy.variant = defaultVariant(cheetah);
        enemy.used = i == 0;
    }
    mpPlayer_.chassis = pick("Jaguar");
    loadInstantSetup();
    return true;
}

void Shell::go(Scr s) {
    if (scr_ == Scr::Multi && s != Scr::Multi) {
        mpDiscovery_.stop();
        if (app_.win) SDL_StopTextInput(app_.win);
    }
    threatDlg_.clear();
    if (movie_.m && !movie_.fullscreen) stopMovie();
    if (app_.audioOk) app_.audio.flushDialog();
    ui_.clearOverrides();
    popup_ = Popup{};
    ammoEditor_.reset();
    scr_ = s;
    if (scr_ == Scr::Sound || scr_ == Scr::Graphics) optionsBefore_ = app_.settings;
    if (scr_ == Scr::Squad) squadDraft_ = squad_;
    if (scr_ == Scr::Gear) gearDraft_ = selectedGearSlot();
    if (scr_ == Scr::Multi && app_.win) SDL_StartTextInput(app_.win);
    briefScroll_ = bioScroll_ = 0;
}

void Shell::background(const std::string& tga) { ui_.image(tga, 0, 0, 640, 480); }

void Shell::title(const std::string& t, float y) {
    TextStyle st;
    st.font = "s017016d.ttf", st.size = 10, st.just = "center", st.color = 0x4c8ef8ffu;
    ui_.textBox(t, {0, y, 640, 20}, st, st.color);
}

// ---------------------------------------------------------------- main loop
void Shell::run() {
    SDL_Window* win = app_.win;
    lastTick_ = SDL_GetTicksNS();
    // test automation: HG2_AUTOPLAY="frame:click:x,y;frame:key:name;frame:quit" (x, y in 640x480 units)
    std::vector<std::pair<int, std::string>> autoplay;
    if (const char* ap = getenv("HG2_AUTOPLAY"))
        for (auto& item : split(ap, ';')) {
            size_t c = item.find(':');
            if (c != std::string::npos) autoplay.push_back({atoi(item.c_str()), item.substr(c + 1)});
        }
    if (!autoplay.empty() && !getenv("HG2_MOVIES")) moviesEnabled_ = false;  // test runs skip the movies
    queueMovie("title.avi");
    int frameNo = 0;
    while (!quit_ && !app_.quit) {
        SDL_Event ev;
        float density = SDL_GetWindowPixelDensity(win);
        for (auto& [f, act] : autoplay) {
            if (f != frameNo) continue;
            int ww = 0, wh = 0;
            SDL_GetWindowSize(win, &ww, &wh);
            float sc = std::min(float(ww) / 640.f, float(wh) / 480.f), ox = (float(ww) - 640.f * sc) * 0.5f, oy = (float(wh) - 480.f * sc) * 0.5f;
            if (act.rfind("click:", 0) == 0) {
                float x = 0, y = 0;
                sscanf(act.c_str() + 6, "%f,%f", &x, &y);
                SDL_Event e{};
                e.type = SDL_EVENT_MOUSE_MOTION, e.motion.x = ox + x * sc, e.motion.y = oy + y * sc;
                SDL_PushEvent(&e);
                SDL_Event d{};
                d.type = SDL_EVENT_MOUSE_BUTTON_DOWN, d.button.button = SDL_BUTTON_LEFT;
                SDL_PushEvent(&d);
            } else if (act.rfind("up", 0) == 0) {
                SDL_Event u{};
                u.type = SDL_EVENT_MOUSE_BUTTON_UP, u.button.button = SDL_BUTTON_LEFT;
                SDL_PushEvent(&u);
            } else if (act.rfind("text:", 0) == 0) {
                ui_.textInput(act.substr(5));
            } else if (act == "enter") {
                ui_.key(SDLK_RETURN);
            } else if (act == "quit") {
                quit_ = true;
            } else if (act.rfind("shot:", 0) == 0) {  // X11 test runs: grab the screen with ImageMagick
#if !defined(_WIN32) && !defined(__APPLE__)
                std::string cmd = "import -window root " + act.substr(5);
                if (system(cmd.c_str()) != 0) SDL_Log("autoplay: screenshot failed");
#endif
            }
        }
        frameNo++;
        while (SDL_PollEvent(&ev)) {
            app_.joysticks.event(ev);
            if (bindCapture_ && captureBinding(ev)) continue;  // the controls screen waits for a key or button
            switch (ev.type) {
                case SDL_EVENT_QUIT: quit_ = true; break;
                case SDL_EVENT_MOUSE_MOTION: ui_.mouseMove(ev.motion.x * density, ev.motion.y * density); break;
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                    if (ev.button.button == SDL_BUTTON_LEFT) ui_.mouseDown();
                    break;
                case SDL_EVENT_MOUSE_BUTTON_UP:
                    if (ev.button.button == SDL_BUTTON_LEFT) ui_.mouseUp();
                    break;
                case SDL_EVENT_MOUSE_WHEEL: ui_.wheel(ev.wheel.y); break;
                case SDL_EVENT_KEY_DOWN:
                    ui_.key(int(ev.key.key));
                    if (ev.key.key == SDLK_RETURN && (ev.key.mod & SDL_KMOD_ALT)) {
                        app_.settings.fullscreen = (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) == 0;
                        SDL_SetWindowFullscreen(win, app_.settings.fullscreen);
                        if (scr_ == Scr::Graphics) optionsBefore_.fullscreen = app_.settings.fullscreen;
                    }
                    break;
                case SDL_EVENT_TEXT_INPUT: ui_.textInput(ev.text.text); break;
                default: break;
            }
        }
        if (quit_) break;
        if (app_.audioOk) {
            app_.audio.effectsVolume = app_.settings.shell;
            app_.audio.dialogVolume = app_.settings.dialog;
            app_.audio.update();
            if (!shellHum_ && !(movie_.m && movie_.fullscreen) && movieQueue_.empty()) {  // hg2_asset_strings string6
                shellHum_ = app_.audio.startLoop("SHELHUM3.WAV", app_.settings.shell > 0 ? kShellHumLevel : 0.f);
            }
        }
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(win, &w, &h);
        ui_.begin(w, h);
        // A dropdown owns the frame input until it closes.
        ui_.blockInput(popup_.open || ammoEditor_.has_value());
        frame();
        ui_.blockInput(false);
        drawPopup();
        drawAmmoEditor();
        if (!(movie_.m && movie_.fullscreen)) ui_.cursor();
        ui_.end();
        FrameParams fp;
        fp.clearColor = Vec3(0, 0, 0);
        if (app_.r.beginFrame(fp)) app_.r.endFrame();
    }
    saveRoster();
    if (mode_ == Mode::Instant && (scr_ == Scr::Instant || scr_ == Scr::Gear)) saveInstantSetup();
    discardOptionEdits();
    app_.settings.save(app_.prefDir + "settings.cfg");
}

bool Shell::screenshot(const std::string& screen, const std::string& png, float mx, float my) {
    auto parts = split(screen, ':');
    std::string s = parts.empty() ? "main" : parts[0];
    std::string arg = parts.size() > 1 ? parts[1] : "";
    if (s == "main") go(Scr::Main);
    else if (s == "single") go(Scr::Single);
    else if (s == "options") go(Scr::Options);
    else if (s == "sound") go(Scr::Sound);
    else if (s == "graphics") go(Scr::Graphics);
    else if (s == "controls") bindCat_ = std::clamp(atoi(arg.c_str()), 0, 3), go(Scr::Controls);  // controls:<category>
    else if (s == "credits") go(Scr::Credits), creditScroll_ = 0;
    else if (s == "pilots") {
        if (roster_.empty()) roster_.push_back({"Grey Hawk", "Dark Cheetah"}), cur_ = 0;
        registering_ = arg == "new";
        go(Scr::Pilots);
    } else if (s == "load") {
        if (roster_.empty()) roster_.push_back({"Grey Hawk", "Dark Cheetah"});
        cur_ = 0;
        roster_[0].saves = {{"S2J", 'L', "2026-11-11 10:00", {}}, {"S2J", 'R', "2026-11-11 10:30", {}}, {"S1J", 'L', "2026-11-11 10:31", {}}};
        go(Scr::Load);
    } else if (s == "missions") {
        openMissionList(arg == "historical" ? Mode::Historical : Mode::Training);
    } else if (s == "briefing" || s == "squad" || s == "gear" || s == "debrief") {
        mode_ = arg.empty() || arg[0] == 'S' ? Mode::Campaign : arg[0] == 'H' ? Mode::Historical : Mode::Training;
        if (mode_ == Mode::Campaign) {
            if (roster_.empty()) roster_.push_back({"Grey Hawk", "Dark Cheetah"});
            cur_ = 0;
        }
        openMission(arg.empty() ? "S01" : arg);
        if (s == "debrief") {
            result_ = MissionResult{};
            result_.outcome = parts.size() > 2 ? MissionResult::Outcome(atoi(parts[2].c_str())) : MissionResult::Success;
            result_.kills = 7, result_.shots = 120, result_.hits = 66, result_.time = 754;
            haveResult_ = true;
        }
        go(s == "briefing" ? Scr::Briefing : s == "squad" ? Scr::Squad : s == "gear" ? Scr::Gear : Scr::Debrief);
    } else if (s == "multi") {
        mode_ = Mode::Multi, go(Scr::Multi);
    } else if (s == "instant") {
        mode_ = Mode::Instant;
        go(Scr::Instant);
    }
    int w = app_.r.width(), h = app_.r.height();
    if (parts.size() > 2 && parts[2] == "play" && startMovie(msn_.movie, true, false))
        movie_.t0 -= Uint64(atof(parts.size() > 3 ? parts[3].c_str() : "5") * 1e9);  // briefing:<msn>:play:<seconds>
    else if (s == "movie" && startMovie(arg, false, true))
        movie_.t0 -= Uint64(atof(parts.size() > 2 ? parts[2].c_str() : "5") * 1e9);  // movie:<file>:<seconds>
    // two frames: the first creates textures and fonts, the second draws with hover state settled
    for (int i = 0; i < 2; i++) {
        ui_.begin(w, h);
        ui_.mouseMove(mx * ui_.scale() + (float(w) - 640.f * ui_.scale()) * 0.5f, my * ui_.scale() + (float(h) - 480.f * ui_.scale()) * 0.5f);
        ui_.blockInput(popup_.open || ammoEditor_.has_value());
        frame();
        ui_.blockInput(false);
        drawPopup();
        drawAmmoEditor();
        if (!(movie_.m && movie_.fullscreen)) ui_.cursor();
        ui_.end();
    }
    FrameParams fp;
    fp.clearColor = Vec3(0, 0, 0);
    if (!app_.r.beginFrame(fp)) return false;
    app_.r.endFrame();
    std::vector<uint8_t> px;
    int pw, ph;
    if (!app_.r.readback(px, pw, ph)) return false;
    return writePngFile(png, px, pw, ph);
}

void Shell::frame() {
    Uint64 now = SDL_GetTicksNS();
    float dt = std::min(0.1f, float(now - lastTick_) * 1e-9f);
    lastTick_ = now;
    creditT_ += dt;
    if (fullscreenMovie()) return;
    switch (scr_) {
        case Scr::Main: mainMenu(); break;
        case Scr::Single: singleMenu(); break;
        case Scr::Options: options(); break;
        case Scr::Sound: soundOptions(); break;
        case Scr::Graphics: graphicsOptions(); break;
        case Scr::Controls: controls(); break;
        case Scr::Credits: credits(); break;
        case Scr::Pilots: pilots(); break;
        case Scr::Load: loadGame(); break;
        case Scr::Missions: missionList(); break;
        case Scr::Briefing: briefing(); break;
        case Scr::Squad: squad(); break;
        case Scr::Gear: gear(); break;
        case Scr::Debrief: debrief(); break;
        case Scr::Instant: instantAction(); break;
        case Scr::Multi: multiplayer(); break;
    }
}

// ---------------------------------------------------------------- menus
void Shell::mainMenu() {
    background(kSplashArt);
    for (const char* w : {"splash_all_singles", "splash_multi_player", "splash_options", "splash_credit", "exit"}) ui_.window(w);
    if (ui_.clicked("splash_all_singles.btn")) go(Scr::Single);
    else if (ui_.clicked("splash_multi_player.enter")) mode_ = Mode::Multi, go(Scr::Multi);
    else if (ui_.clicked("splash_options.escape")) back_ = Scr::Main, go(Scr::Options);
    else if (ui_.clicked("splash_credit.btn")) creditScroll_ = 0, creditT_ = 0, go(Scr::Credits);
    else if (ui_.clicked("exit.exit")) quit_ = true;
}

void Shell::singleMenu() {
    background(kSplashArt);
    for (const char* w : {"splash_single_player", "splash_single_historical", "splash_training", "splash_instant_action", "splash_back"}) ui_.window(w);
    if (ui_.clicked("splash_single_player.enter")) mode_ = Mode::Campaign, registering_ = roster_.empty(), go(Scr::Pilots);
    else if (ui_.clicked("splash_single_historical.enter")) openMissionList(Mode::Historical);
    else if (ui_.clicked("splash_training.btn")) openMissionList(Mode::Training);
    else if (ui_.clicked("splash_instant_action.enter")) mode_ = Mode::Instant, go(Scr::Instant);
    else if (ui_.clicked("splash_back.btn") || ui_.keyPressed(SDLK_ESCAPE)) go(Scr::Main);
}

void Shell::options() {
    ui_.window("escape");
    if (ui_.clicked("escape.bkgnd.splash") || ui_.keyPressed(SDLK_ESCAPE)) go(back_ == Scr::Options ? Scr::Main : back_ == Scr::Main ? Scr::Main : back_);
    else if (ui_.clicked("escape.bkgnd.graphics")) go(Scr::Graphics);
    else if (ui_.clicked("escape.bkgnd.sound")) go(Scr::Sound);
    else if (ui_.clicked("escape.bkgnd.control_config")) go(Scr::Controls);
    else if (ui_.clicked("escape.bkgnd.exit")) quit_ = true;
}

bool Shell::slider(const UiRect& r, float& v) {
    // HORIZSCROLLBAR art: track SSBR006X, arrows SSAR003/004, thumb SSBT002
    float before = v;
    ui_.image("SSBR006X.TGA", r.x + 12, r.y, r.w - 24, 12, 0xffffffffu, "tile");
    UiRect dec{r.x, r.y, 12, 12}, inc{r.x + r.w - 12, r.y, 12, 12}, track{r.x + 12, r.y - 4, r.w - 24, 20};
    ui_.image(dec.contains(ui_.mouseX(), ui_.mouseY()) ? "SSAR003M.TGA" : "SSAR003U.TGA", dec.x, dec.y);
    ui_.image(inc.contains(ui_.mouseX(), ui_.mouseY()) ? "SSAR004M.TGA" : "SSAR004U.TGA", inc.x, inc.y);
    std::string id = "#slider" + std::to_string(int(r.x)) + "," + std::to_string(int(r.y));
    if (ui_.mousePressed() && track.contains(ui_.mouseX(), ui_.mouseY())) dragging_ = id;
    if (!ui_.mouseHeld() && !ui_.mousePressed()) {
        if (dragging_ == id) ui_.playSound("scrollbar.wav");
        if (dragging_ == id) dragging_.clear();
    }
    if (dragging_ == id) v = std::clamp((ui_.mouseX() - track.x - 5.5f) / std::max(1.f, track.w - 11.f), 0.f, 1.f);
    if (ui_.mousePressed() && dec.contains(ui_.mouseX(), ui_.mouseY())) v = std::max(0.f, v - 0.05f), ui_.playSound("scrollbar.wav");
    if (ui_.mousePressed() && inc.contains(ui_.mouseX(), ui_.mouseY())) v = std::min(1.f, v + 0.05f), ui_.playSound("scrollbar.wav");
    ui_.image("SSBT002U.TGA", track.x + v * (track.w - 11.f), r.y);
    return v != before;
}

void Shell::applyShellVolumes() {
    app_.applyVolumes();
    app_.audio.effectsVolume = app_.settings.shell;
    if (shellHum_) app_.audio.setLoop(*shellHum_, kShellHumLevel);
}

void Shell::discardOptionEdits() {
    if (scr_ == Scr::Sound) {
        app_.settings.music = optionsBefore_.music;
        app_.settings.dialog = optionsBefore_.dialog;
        app_.settings.effects = optionsBefore_.effects;
        app_.settings.shell = optionsBefore_.shell;
        applyShellVolumes();
    } else if (scr_ == Scr::Graphics) {
        app_.settings.particles = optionsBefore_.particles;
        app_.settings.fullscreen = optionsBefore_.fullscreen;
        app_.settings.msaa = optionsBefore_.msaa;
        app_.settings.trilinear = optionsBefore_.trilinear;
        app_.settings.movieFilter = optionsBefore_.movieFilter;
        app_.settings.movie43 = optionsBefore_.movie43;
    } else if (scr_ == Scr::Controls && bindEditing_) {
        app_.settings.bindings = bindSaved_;
        app_.settings.invertMouse = invertSaved_;
        bindEditing_ = bindCapture_ = false;
    }
}

void Shell::soundOptions() {
    for (const char* k : {"music", "dialog", "effects", "shell_volume"}) ui_.hidden[std::string("escape_sound_window.bkgnd.") + k + "_ranger"] = true;
    for (const char* k : {"shell_volume_1", "shell_volume_2", "shell_volume_3", "shell_volume_4"}) ui_.hidden[std::string("escape_sound_window.bkgnd.") + k] = true;
    struct Row { const char* key; float* v; };
    Row rows[] = {{"music", &app_.settings.music}, {"dialog", &app_.settings.dialog}, {"effects", &app_.settings.effects}, {"shell_volume", &app_.settings.shell}};
    for (auto& row : rows) ui_.text[std::string("escape_sound_window.bkgnd.") + row.key + "_value"] = std::to_string(int(std::lround(*row.v * 100)));
    ui_.window("escape_sound_window");
    for (auto& row : rows) {
        UiRect r = ui_.rectOf(std::string("escape_sound_window.bkgnd.") + row.key + "_ranger");
        if (r.w < 20) r.w = 200, r.x = 220;
        r.h = 12;
        if (slider(r, *row.v)) applyShellVolumes();
    }
    if (ui_.clicked("escape_sound_window.bkgnd.accept")) {
        app_.settings.save(app_.prefDir + "settings.cfg");
        go(Scr::Options);
    } else if (ui_.clicked("escape_sound_window.bkgnd.cancel") || ui_.keyPressed(SDLK_ESCAPE)) {
        discardOptionEdits();
        go(Scr::Options);
    }
}

void Shell::graphicsOptions() {
    const std::string b = "escape_graphics_window.bkgnd.";
    // effects that exist in this port: particle density and the window mode
    for (const char* k : {"shadows_title", "shadows_off", "shadows_reduce", "shadows_full", "shadows_ranger", "detail_texture_title",
                          "detail_texture_off", "detail_texture_on", "detail_texture_ranger", "trilinear_filtering_title",
                          "trilinear_filtering_off", "trilinear_filtering_on", "trilinear_filtering_ranger", "dynamic_lighting_title",
                          "dynamic_lighting_off", "dynamic_lighting_on", "dynamic_lighting_ranger", "run_profiler_dropdown", "run_profiler_text",
                          "32_bit_color_warning", "particles_ranger", "screen_resolution_dropdown"})
        ui_.hidden[b + k] = true;
    ui_.text[b + "screen_resolution_text"] = "DISPLAY MODE";
    ui_.window("escape_graphics_window");
    UiRect pr = ui_.rectOf(b + "particles_ranger");
    if (pr.w < 20) pr = {120, 130, 200, 12};
    pr.h = 12;
    float v = float(app_.settings.particles) / 2.f;
    if (slider(pr, v)) app_.settings.particles = int(std::lround(v * 2.f));
    v = float(app_.settings.particles) / 2.f;
    UiRect dr = ui_.rectOf(b + "screen_resolution_dropdown");
    if (dr.w < 20) dr = {240, 380, 160, 20};
    dr.h = 20;
    std::vector<std::string> modes = {"WINDOW", "FULL SCREEN"};
    TextStyle st;
    st.font = "s017016d.ttf", st.size = 8, st.just = "center", st.vcenter = true;
    ui_.image("SBTN026U.TGA", dr.x, dr.y, dr.w, dr.h, 0xffffffffu, "stretch");
    ui_.textBox(modes[app_.settings.fullscreen ? 1 : 0], dr, st, 0x8cc8ffffu);
    if (ui_.mouseReleased() && dr.contains(ui_.mouseX(), ui_.mouseY())) {
        app_.settings.fullscreen = !app_.settings.fullscreen;
        ui_.playSound("general.wav");
    }
    // the port's own options (right column): anti-aliasing, the movie filter, the movies' 4:3 screen
    {
        TextStyle hs;
        hs.font = "s017016d.ttf", hs.size = 8, hs.just = "center", hs.color = 0x4c8ef8ffu;
        auto option = [&](float y, const char* title, const std::string& value, auto onClick) {
            UiRect tr{400, y, 170, 14}, br{400, y + 16, 170, 20};
            ui_.textBox(title, tr, hs, hs.color);
            ui_.image("SBTN026U.TGA", br.x, br.y, br.w, br.h, 0xffffffffu, "stretch");
            ui_.textBox(value, br, st, 0x8cc8ffffu);
            if (ui_.mouseReleased() && br.contains(ui_.mouseX(), ui_.mouseY())) onClick(), ui_.playSound("general.wav");
        };
        int aa = app_.settings.msaa;
        option(120, "ANTI-ALIASING", aa <= 1 ? "OFF" : std::to_string(aa) + "X MSAA",
               [&] { app_.settings.msaa = aa <= 1 ? 2 : aa >= 8 ? 1 : aa * 2; });
        static const char* filters[] = {"OFF", "CRT", "INTERLACED"};
        option(170, "MOVIE FILTER", filters[std::clamp(app_.settings.movieFilter, 0, 2)],
               [&] { app_.settings.movieFilter = (app_.settings.movieFilter + 1) % 3; });
        option(220, "MOVIE SCREEN", app_.settings.movie43 ? "4:3 (ORIGINAL)" : "FILL WINDOW",
               [&] { app_.settings.movie43 = !app_.settings.movie43; });
        option(270, "TRILINEAR FILTERING", app_.settings.trilinear ? "ON" : "OFF",
               [&] { app_.settings.trilinear = !app_.settings.trilinear; });
    }
    if (ui_.clicked(b + "accept")) {
        app_.r.setSamples(app_.settings.msaa);
        app_.r.setTrilinear(app_.settings.trilinear);
        SDL_SetWindowFullscreen(app_.win, app_.settings.fullscreen);
        app_.settings.save(app_.prefDir + "settings.cfg");
        go(Scr::Options);
    } else if (ui_.clicked(b + "cancel") || ui_.keyPressed(SDLK_ESCAPE)) {
        discardOptionEdits();
        go(Scr::Options);
    }
}

void Shell::openBindingProfile(bool save) {
    if (bindDialog_) return;
    bindCapture_ = false;
    bindDialog_ = std::make_shared<BindingDialog>();
    bindDialog_->save = save;
    std::string dir = app_.data + "/Shell/Bindings/";
    SDL_PathInfo info{};
    if (!SDL_GetPathInfo(dir.c_str(), &info) || info.type != SDL_PATHTYPE_DIRECTORY)
        dir = app_.data + "/../data_e/Shell/Bindings/";
    if (!SDL_GetPathInfo(dir.c_str(), &info) || info.type != SDL_PATHTYPE_DIRECTORY)
        dir = app_.prefDir;
    auto callback = [](void* data, const char* const* files, int) {
        std::unique_ptr<std::shared_ptr<BindingDialog>> handle(static_cast<std::shared_ptr<BindingDialog>*>(data));
        BindingDialog& dialog = **handle;
        if (!files) dialog.error = SDL_GetError();
        else if (files[0]) dialog.path = files[0];
        dialog.done.store(true, std::memory_order_release);
    };
    auto* handle = new std::shared_ptr<BindingDialog>(bindDialog_);
    static const SDL_DialogFileFilter filters[] = {{"Binding profiles", "cfg;DFF;dff;DFT;dft"}, {"All files", "*"}};
    if (save) SDL_ShowSaveFileDialog(callback, handle, app_.win, filters, 2, dir.c_str());
    else SDL_ShowOpenFileDialog(callback, handle, app_.win, filters, 2, dir.c_str(), false);
}

void Shell::controls() {
    // bindings_config_window (BINDINGS.LDL; shell.dll string table at 0x101f952c): the four categories, the command /
    // keystroke list, Bind (the next key or mouse button, with Ctrl / Alt / Shift held as its LINK), Undo, Clear
    // Conflict / Selected / All, Reset Default (Shell\Bindings\Defaults.dft), Invert Mouse Y, the sensitivity of the
    // selected axis command, Main Menu (drop the changes) and Accept (keep them; the port saves them in settings.cfg)
    const std::string b = "bindings_config_window.bkgnd.";
    Bindings& bs = app_.settings.bindings;
    if (!bindEditing_) bindSaved_ = bs, invertSaved_ = app_.settings.invertMouse, bindEditing_ = true, bindCapture_ = false;
    if (bindDialog_ && bindDialog_->done.load(std::memory_order_acquire)) {
        const auto dialog = std::move(bindDialog_);
        std::string error = dialog->error;
        if (!dialog->path.empty()) {
            if (dialog->save) {
                std::ostringstream file;
                if (bs.list.empty()) file << "bindings=empty\n";
                else for (const auto& row : bs.serialize()) file << "bind=" << row << '\n';
                if (!replaceProfileText(dialog->path, file.str())) error = "Could not save the binding profile.";
            } else {
                Bytes data;
                if (!readFile(dialog->path, data) || !bs.importProfile(std::string(data.begin(), data.end())))
                    error = "This file contains no recognized bindings.";
            }
        }
        if (!error.empty()) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Binding profiles", error.c_str(), app_.win);
    }
    std::vector<Cmd> cmds;
    for (int i = 0; i < int(Cmd::Count); i++)
        if (Bindings::info(Cmd(i)).category == bindCat_) cmds.push_back(Cmd(i));
    bindSel_ = std::clamp(bindSel_, 0, int(cmds.size()) - 1);
    Cmd sel = cmds[size_t(bindSel_)];
    const bool axis = Bindings::info(sel).axis;
    // the selected command's conflicts: another command on the same control and link
    std::string conflictWith;
    for (const Binding& x : bs.list)
        if (x.cmd == sel)
            for (const Binding& o : bs.list)
                if (o.cmd != sel && Bindings::sameControl(o, x) && o.link == x.link) conflictWith = Bindings::info(o.cmd).name;
    static const char* cats[] = {"movement", "targeting_hud", "squad_network", "misc"};
    for (int i = 0; i < 4; i++) ui_.selected[b + cats[i]] = i == bindCat_;
    ui_.selected[b + "bind_switch.bind"] = bindCapture_;
    ui_.selected[b + "invert_mouse_y"] = app_.settings.invertMouse;
    ui_.hidden[b + "conflict_alert"] = ui_.hidden[b + "conflict_text"] = conflictWith.empty();
    if (!conflictWith.empty()) ui_.text[b + "conflict_text"] = conflictWith;  // the command sharing the key
    ui_.disabled[b + "clear_conflict"] = conflictWith.empty();
    ui_.disabled[b + "clear_selected"] = bs.first(sel) == nullptr;
    ui_.disabled[b + "load"] = ui_.disabled[b + "save"] = bool(bindDialog_);
    ui_.disabled[b + "bindings_keys"] = true;
    // Invert Mouse Y (Target ReticleY), and the Reversed switch of the selected axis command
    ui_.text[b + "invert_mouse_y"] = app_.settings.invertMouse ? "Invert On" : "Invert Off";
    bool reversed = false;
    for (const Binding& x : bs.list)
        if (x.cmd == sel && x.reverse) reversed = true;
    ui_.hidden[b + "invert_switch"] = !axis;
    ui_.text[b + "invert_switch.invert"] = reversed ? "Reversed" : "Not Reversed";
    ui_.selected[b + "invert_switch.invert"] = reversed;
    // the list header: COMMANDS and KEYSTROKE side by side (each 137 wide)
    const std::string hdr = b + "bindingslb.header.";
    ui_.hidden[hdr + "switch0"] = ui_.hidden[hdr + "switch1"] = true;
    for (const char* k : {"sensitivity_command_text", "sensitivity_title", "sensitivity_ranger", "sensitivity_low", "sensitivity_high", "sensitivity_value"})
        ui_.hidden[b + k] = !axis;
    float sens = 0.5f;
    if (const Binding* f = bs.first(sel)) sens = f->sens;
    if (axis) {
        ui_.text[b + "sensitivity_command_text"] = Bindings::info(sel).name;
        ui_.text[b + "sensitivity_value"] = std::to_string(int(std::lround(sens * 100)));
    }
    ui_.window("bindings_config_window");
    if (axis) {
        UiRect sr = ui_.rectOf(b + "sensitivity_ranger");
        if (sr.w < 20) sr = {288, 377, 200, 12};
        sr.h = 12;
        if (slider(sr, sens))
            for (Binding& x : bs.list)
                if (x.cmd == sel) x.sens = sens;
    }
    std::vector<std::string> names, keys;
    for (Cmd c : cmds) {
        names.push_back(Bindings::info(c).name);
        keys.push_back(bindCapture_ && c == sel ? "PRESS OR MOVE" : bs.describe(c));
    }
    {
        UiRect lr = ui_.rectOf(b + "bindingslb");
        const LdlNode* h0 = ui_.ldl().find(hdr + "switch0");
        TextStyle hs = ui_.style(h0);
        float hx = lr.x + 5, hy = lr.y - 5 + 4;  // headeroffsetx / headeroffsety, inside the frame's top
        ui_.textBox("COMMANDS", {hx, hy, 137, 17}, hs, hs.color);
        ui_.textBox("KEYSTROKE", {hx + 137, hy, 137, 17}, hs, hs.color);
    }
    int c = ui_.listbox(b + "bindingslb", names, bindSel_, bindScroll_, "bindings_config_listbox_text", &keys, 137.f);
    if (c >= 0) bindSel_ = c, bindCapture_ = false;
    for (int i = 0; i < 4; i++)
        if (ui_.clicked(b + cats[i])) bindCat_ = i, bindSel_ = 0, bindScroll_ = 0, bindCapture_ = false;
    if (ui_.clicked(b + "bind_switch.bind")) bindCapture_ = !bindCapture_;
    else if (ui_.clicked(b + "invert_mouse_y")) app_.settings.invertMouse = !app_.settings.invertMouse;
    else if (axis && ui_.clicked(b + "invert_switch.invert")) {
        for (Binding& x : bs.list)
            if (x.cmd == sel) x.reverse = !reversed;
    }
    else if (ui_.clicked(b + "load")) openBindingProfile(false);
    else if (ui_.clicked(b + "save")) openBindingProfile(true);
    else if (ui_.clicked(b + "undo")) bs = bindSaved_, app_.settings.invertMouse = invertSaved_;
    else if (ui_.clicked(b + "clear_conflict") && !conflictWith.empty()) {
        std::vector<Binding> keep;
        for (const Binding& o : bs.list) {
            bool clash = false;
            for (const Binding& x : bs.list)
                if (x.cmd == sel && o.cmd != sel && Bindings::sameControl(o, x) && o.link == x.link) clash = true;
            if (!clash) keep.push_back(o);
        }
        bs.list = keep;
    } else if (ui_.clicked(b + "clear_selected")) bs.clear(sel);
    else if (ui_.clicked(b + "clear_all")) bs.list.clear();
    else if (ui_.clicked(b + "reset_default")) bs.setDefaults();
    else if (!bindDialog_ && ui_.clicked(b + "accept")) {
        bindEditing_ = bindCapture_ = false;
        app_.settings.save(app_.prefDir + "settings.cfg");
        go(Scr::Options);
    } else if (!bindDialog_ && (ui_.clicked(b + "main_menu") || (!bindCapture_ && ui_.keyPressed(SDLK_ESCAPE)))) {
        discardOptionEdits();
        go(Scr::Options);
    }
}

bool Shell::captureBinding(const SDL_Event& ev) {
    std::vector<Cmd> cmds;
    for (int i = 0; i < int(Cmd::Count); i++)
        if (Bindings::info(Cmd(i)).category == bindCat_) cmds.push_back(Cmd(i));
    if (bindSel_ < 0 || bindSel_ >= int(cmds.size())) return bindCapture_ = false, true;
    const Cmd sel = cmds[size_t(bindSel_)];
    const bool aimingAxis = sel == Cmd::ReticleX || sel == Cmd::ReticleY;
    Binding nb;
    SDL_Keymod mod = SDL_GetModState();
    if (ev.type == SDL_EVENT_KEY_DOWN) {
        if (ev.key.repeat) return true;
        SDL_Scancode sc = ev.key.scancode;
        if (sc == SDL_SCANCODE_ESCAPE) return bindCapture_ = false, true;
        if (sc == SDL_SCANCODE_LCTRL || sc == SDL_SCANCODE_RCTRL || sc == SDL_SCANCODE_LALT || sc == SDL_SCANCODE_RALT ||
            sc == SDL_SCANCODE_LSHIFT)
            return true;
        nb.kind = Binding::Key, nb.code = int(sc);
        // Right Shift can be the binding itself, or a modifier for another key.
        mod = sc == SDL_SCANCODE_RSHIFT ? SDL_Keymod(ev.key.mod & ~SDL_KMOD_RSHIFT) : ev.key.mod;
    } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button != SDL_BUTTON_LEFT) {
        // the left button picks the screen's buttons; the others bind (1 right, 2 middle, 3 / 4 extra)
        int bt = ev.button.button;
        if (bt < SDL_BUTTON_MIDDLE || bt > SDL_BUTTON_X2) return true;
        nb.kind = Binding::MouseButton, nb.code = bt == SDL_BUTTON_RIGHT ? 1 : bt == SDL_BUTTON_MIDDLE ? 2 : bt == SDL_BUTTON_X1 ? 3 : 4;
    } else if (!app_.joysticks.capture(ev, aimingAxis, nb)) {
        return false;
    }
    nb.link = (mod & SDL_KMOD_CTRL) ? 1 : (mod & SDL_KMOD_ALT) ? 2 : (mod & SDL_KMOD_SHIFT) ? 3 : 0;
    Bindings& bs = app_.settings.bindings;
    nb.cmd = sel;
    if (const Binding* f = bs.first(sel)) nb.sens = f->sens;
    // Capturing a joystick input keeps the keyboard and mouse alternatives, and vice versa.
    const bool joystick = nb.kind >= Binding::JoystickButton;
    std::vector<Binding> keep;
    for (const Binding& o : bs.list)
        if (o.cmd != sel || o.kind == Binding::MouseAxis || (o.kind >= Binding::JoystickButton) != joystick) keep.push_back(o);
    keep.push_back(nb);
    bs.list = keep;
    bindCapture_ = false;
    ui_.playSound("general.wav");
    return true;
}

void Shell::credits() {
    background(kSplashArt);
    // CREDIT.TXT: pages split by <E>; <t:font> <p:size> <c:r,g,b> ... </t> </p> </c> style the lines
    static std::vector<std::string> pages;
    if (pages.empty()) {
        std::string t = data_.text("CREDIT.TXT");
        size_t a = 0;
        while (a < t.size()) {
            size_t e = t.find("<E>", a);
            if (e == std::string::npos) e = t.size();
            pages.push_back(t.substr(a, e - a));
            a = e + 3;
        }
    }
    const float pageTime = 6.5f;
    int page = int(creditT_ / pageTime);
    if (ui_.mouseReleased() && !ui_.rectOf("credit_back").contains(ui_.mouseX(), ui_.mouseY())) creditT_ = float(page + 1) * pageTime, page++;
    if (pages.empty() || page >= int(pages.size())) creditT_ = 0, page = 0;
    float local = creditT_ - float(page) * pageTime;
    float alpha = std::min({1.f, local / 0.6f, (pageTime - local) / 0.6f});
    if (!pages.empty()) {
        TextStyle def;
        def.font = "Eum_____.ttf", def.size = 10, def.color = 0x4c8ef8ffu;
        TextStyle cur = def;
        float y = 40;
        std::string line;
        std::string body = pages[size_t(page)];
        size_t i = 0;
        auto flush = [&]() {
            std::string l = line;
            while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
            uint32_t c = (cur.color & 0xffffff00u) | uint32_t(std::clamp(alpha, 0.f, 1.f) * 255.f);
            if (!l.empty()) ui_.textBox(l, {40, y, 380, 30}, cur, c);
            y += ui_.lineHeight(cur);
            line.clear();
        };
        TextStyle lineStyle = cur;
        bool lineStarted = false;
        while (i < body.size() && y < 440) {
            char ch = body[i];
            if (ch == '<') {
                size_t e = body.find('>', i);
                if (e == std::string::npos) break;
                std::string tag = body.substr(i + 1, e - i - 1);
                i = e + 1;
                if (tag.size() > 2 && tag[0] == 't' && tag[1] == ':') cur.font = tag.substr(2);
                else if (tag.size() > 2 && tag[0] == 'p' && tag[1] == ':') cur.size = atoi(tag.c_str() + 2);
                else if (tag.size() > 2 && tag[0] == 'c' && tag[1] == ':') {
                    int r = 0, g = 0, b = 0;
                    sscanf(tag.c_str() + 2, "%d,%d,%d", &r, &g, &b);
                    cur.color = uint32_t(r) << 24 | uint32_t(g) << 16 | uint32_t(b) << 8 | 0xffu;
                } else if (tag == "/t") cur.font = def.font;
                else if (tag == "/p") cur.size = def.size;
                else if (tag == "/c") cur.color = def.color;
                if (!lineStarted) lineStyle = cur;
                continue;
            }
            if (ch == '\n') {
                TextStyle after = cur;
                cur = lineStyle;
                flush();
                cur = after, lineStyle = cur, lineStarted = false;
                i++;
                continue;
            }
            if (!lineStarted) lineStyle = cur, lineStarted = true;
            line += ch;
            i++;
        }
        if (!line.empty()) cur = lineStyle, flush();
    }
    ui_.window("credit_back");
    if (ui_.clicked("credit_back.btn") || ui_.keyPressed(SDLK_ESCAPE)) go(Scr::Main);
}

// ---------------------------------------------------------------- popup lists
int Shell::dropdown(const std::string& path, const std::vector<std::string>& items, int sel, const std::string& id) {
    if (popup_.picked >= 0 && popup_.id == id) {
        int p = popup_.picked;
        popup_ = Popup{};
        return p;
    }
    if (ui_.clicked(path) && !items.empty()) {
        popup_ = Popup{};
        popup_.id = id, popup_.anchor = ui_.rectOf(path), popup_.items = items, popup_.sel = sel, popup_.open = true;
        popup_.scroll = std::max(0, sel - 4);
    }
    return -1;
}

void Shell::drawPopup() {
    if (!popup_.open) return;
    if (ui_.keyPressed(SDLK_ESCAPE)) {
        popup_ = Popup{};
        return;
    }
    const float ih = 15;
    int visible = std::min<int>(int(popup_.items.size()), 12);
    float w = std::max(popup_.anchor.w, 150.f), h = float(visible) * ih + 6;
    float x = popup_.anchor.x, y = popup_.anchor.y + popup_.anchor.h;
    if (y + h > 470) y = std::max(10.f, popup_.anchor.y - h);
    if (x + w > 630) x = 630 - w;
    ui_.image("Sfra013x.TGA", x, y, w, h, 0xffffffffu, "stretch");
    ui_.rect(x, y, w, h, 0x00081890u);
    ui_.frame(x, y, w, h, 0x3a6eb0ffu);
    TextStyle st;
    st.size = 7, st.font = "eub_____.ttf", st.insetX = 6, st.vcenter = true;
    UiRect area{x, y + 3, w, h - 6};
    int maxScroll = std::max(0, int(popup_.items.size()) - visible);
    const float mouseX = ui_.mouseX(), mouseY = ui_.mouseY();
    if (area.contains(mouseX, mouseY) && ui_.wheelDelta() != 0) popup_.scroll -= ui_.wheelDelta() > 0 ? 1 : -1;
    popup_.scroll = std::clamp(popup_.scroll, 0, maxScroll);
    if (maxScroll > 0) {
        const UiRect track{x + w - 12, area.y, 10, area.h};
        const float thumbTravel = track.h - 14;
        const float thumbY = track.y + thumbTravel * float(popup_.scroll) / float(maxScroll);
        if (ui_.mousePressed() && track.contains(mouseX, mouseY)) {
            popup_.scrolling = true;
            if (mouseY >= thumbY && mouseY < thumbY + 14) popup_.scrollDragOffset = mouseY - thumbY;
            else popup_.scroll = std::clamp(popup_.scroll + (mouseY < thumbY ? -visible : visible), 0, maxScroll);
        }
        if (popup_.scrollDragOffset && (ui_.mouseHeld() || ui_.mouseReleased())) {
            const float fraction = std::clamp((mouseY - track.y - *popup_.scrollDragOffset) / thumbTravel, 0.f, 1.f);
            popup_.scroll = int(std::lround(fraction * float(maxScroll)));
        }
        ui_.rect(track.x, track.y, track.w, track.h, 0x0a1a3080u);
        const float adjustedY = track.y + thumbTravel * float(popup_.scroll) / float(maxScroll);
        ui_.rect(track.x, adjustedY, track.w, 14, 0x3a6eb0ffu);
    }
    for (int i = 0; i < visible; i++) {
        int idx = popup_.scroll + i;
        UiRect r{x + 2, y + 3 + float(i) * ih, w - (maxScroll ? 16.f : 4.f), ih};
        bool hov = !popup_.scrolling && r.contains(mouseX, mouseY);
        if (hov || idx == popup_.sel) ui_.rect(r.x, r.y, r.w, r.h, hov ? 0x2a64c0b0u : 0x1a3c7890u);
        ui_.textBox(popup_.items[size_t(idx)], r, st, hov ? 0xffffffffu : 0x8cc8ffffu);
        if (hov && ui_.mouseReleased()) {
            popup_.picked = idx, popup_.open = false;
            ui_.playSound("general.wav");
            return;
        }
    }
    if (ui_.mouseReleased()) {
        if (!popup_.scrolling && !area.contains(mouseX, mouseY) && !popup_.anchor.contains(mouseX, mouseY)) popup_ = Popup{};
        else {
            popup_.scrolling = false;
            popup_.scrollDragOffset.reset();
        }
    }
}

void Shell::drawAmmoEditor() {
    if (!ammoEditor_) return;
    auto& edit = *ammoEditor_;
    if (ui_.keyPressed(SDLK_ESCAPE)) {
        ammoEditor_.reset();
        return;
    }

    const UiRect panel{202, 168, 236, 144};
    ui_.image("Sfra013x.TGA", panel.x, panel.y, panel.w, panel.h, 0xffffffffu, "stretch");
    ui_.rect(panel.x, panel.y, panel.w, panel.h, 0x000818d0u);
    ui_.frame(panel.x, panel.y, panel.w, panel.h, 0x3a6eb0ffu);
    TextStyle style;
    style.font = "eub_____.ttf", style.size = 8, style.just = "center", style.vcenter = true;
    ui_.textBox("AMMUNITION", {panel.x, panel.y + 8, panel.w, 22}, style, 0x8cc8ffffu);

    const UiRect left{229, 223, 12, 12}, right{399, 223, 12, 12}, track{241, 223, 158, 12};
    const float travel = track.w - 11.f;
    const float position = edit.maximum > 1 ? float(edit.rounds - 1) / float(edit.maximum - 1) : 0.f;
    const UiRect thumb{track.x + travel * position, track.y, 11, 12};
    const float mouse = ui_.mouseX(), mouseY = ui_.mouseY();
    auto step = [&](int amount) {
        edit.rounds = int(std::clamp(int64_t(edit.rounds) + amount, int64_t(1), int64_t(edit.maximum)));
        ui_.playSound("scrollbar.wav");
    };
    if (ui_.mousePressed()) {
        if (left.contains(mouse, mouseY)) step(-1);
        else if (right.contains(mouse, mouseY)) step(1);
        else if (thumb.contains(mouse, mouseY)) edit.dragOffset = mouse - thumb.x;
        else if (track.contains(mouse, mouseY)) step((mouse < thumb.x ? -1 : 1) * std::max(1, edit.maximum / 10));
    }
    if (edit.dragOffset && ui_.mouseHeld()) {
        const double fraction = std::clamp(double((mouse - track.x - *edit.dragOffset) / travel), 0.0, 1.0);
        edit.rounds = 1 + int(std::round(fraction * (edit.maximum - 1)));
    }
    if (ui_.mouseReleased()) edit.dragOffset.reset();

    ui_.image("SSBR006X.TGA", track.x, track.y, track.w, track.h, 0xffffffffu, "tile");
    ui_.image(left.contains(mouse, mouseY) ? "SSAR003M.TGA" : "SSAR003U.TGA", left.x, left.y);
    ui_.image(right.contains(mouse, mouseY) ? "SSAR004M.TGA" : "SSAR004U.TGA", right.x, right.y);
    const float adjusted = edit.maximum > 1 ? float(edit.rounds - 1) / float(edit.maximum - 1) : 0.f;
    ui_.image("SSBT002U.TGA", track.x + travel * adjusted, track.y);
    ui_.textBox("1", {224, 241, 36, 14}, style, 0x8cc8ffffu);
    ui_.textBox(std::to_string(edit.rounds), {283, 241, 74, 14}, style, 0x8cc8ffffu);
    ui_.textBox(std::to_string(edit.maximum), {381, 241, 42, 14}, style, 0x8cc8ffffu);

    auto button = [&](const char* label, UiRect bounds) {
        const bool hot = bounds.contains(mouse, mouseY);
        ui_.image("SBTN026U.TGA", bounds.x, bounds.y, bounds.w, bounds.h, hot ? 0xc0e0ffffu : 0xffffffffu, "stretch");
        ui_.textBox(label, bounds, style, hot ? 0xffffffffu : 0x8cc8ffffu);
        return hot && ui_.mouseReleased();
    };
    if (button("BACK", {221, 276, 87, 22})) {
        ammoEditor_.reset();
        return;
    }
    if (button("ACCEPT", {332, 276, 87, 22})) {
        if (edit.rounds != edit.initial) {
            auto mounts = editableLoadout(gearDraft_);
            if (edit.row < mounts.size() && mounts[edit.row].weapon >= 0) {
                mounts[edit.row].rounds = edit.rounds;
                gearDraft_.weapons = std::move(mounts);
                gearDraft_.refit = gearDraft_.custom = true;
            }
        }
        ui_.playSound("general.wav");
        ammoEditor_.reset();
    }
}

// ---------------------------------------------------------------- campaign: pilots
void Shell::pilots() {
    background(kCharArt);
    std::vector<std::string> squadChassis;
    std::vector<int> squadIdx;
    for (auto& c : data_.chassis)
        if (c.squad) squadChassis.push_back(c.name), squadIdx.push_back(c.index);
    if (squadChassis.empty())
        for (auto& c : data_.chassis) squadChassis.push_back(c.name), squadIdx.push_back(c.index);
    if (!registering_) ui_.window("character_listbox_title");
    if (registering_) {
        if (newChassis_ < 0) {
            auto warrior = std::find(squadChassis.begin(), squadChassis.end(), "Dark Warrior");
            newChassis_ = warrior == squadChassis.end() ? 0 : int(warrior - squadChassis.begin());
        }
        newChassis_ = std::clamp(newChassis_, 0, int(squadIdx.size()) - 1);
        const Chassis& ch = data_.chassis[size_t(squadIdx[size_t(newChassis_)])];
        ui_.hidden["character_register.name_input"] = false;
        ui_.window("character_register");
        UiRect nr = ui_.rectOf("character_register.name_input");
        TextStyle st = ui_.style(ui_.ldl().find("character_register.name_input"));
        bool enter = ui_.textField(newName_, nr, st, 20, true);
        ui_.text["character_initchassis_btn.btn"] = ch.name;
        ui_.window("character_initchassis_btn");
        int pick = dropdown("character_initchassis_btn.btn", squadChassis, newChassis_, "regchassis");
        if (pick >= 0) newChassis_ = pick, notesScroll_ = 0;
        ui_.hidden["character_initchassis_notes.tb"] = false;
        UiRect notes = ui_.rectOf("character_initchassis_notes");
        ui_.image("SDBX016X.TGA", notes.x, notes.y);
        TextStyle bt = ui_.style(ui_.ldl().find("block_text"));
        bt.size = 7, bt.wrap = true, bt.insetX = 6, bt.insetY = 4;
        ui_.scrollText(ch.description, {notes.x, notes.y, 174, 150}, bt, notesScroll_);
        ui_.image(ch.picture, 105, 110, 188, 220);
        ui_.window("back_character_scrn");
        ui_.window("low_register_pilot");
        bool nameOk = !newName_.empty() && std::none_of(roster_.begin(), roster_.end(), [&](const CampaignPilot& p) { return lower(p.name) == lower(newName_); });
        ui_.disabled["low_register_pilot.btn"] = !nameOk;
        if ((ui_.clicked("low_register_pilot.btn") || enter) && nameOk) {
            CampaignPilot p;
            p.name = newName_, p.chassis = ch.name;
            roster_.push_back(p);
            cur_ = int(roster_.size()) - 1;
            newName_.clear();
            registering_ = false;
            saveRoster();
            SDL_StopTextInput(app_.win);
        } else if (ui_.clicked("back_character_scrn.back") || ui_.keyPressed(SDLK_ESCAPE)) {
            registering_ = false;
            SDL_StopTextInput(app_.win);
            if (roster_.empty()) go(Scr::Single);
        }
        if (registering_ && app_.win && !SDL_TextInputActive(app_.win)) SDL_StartTextInput(app_.win);
        return;
    }
    // pilot list
    std::vector<std::string> names;
    for (auto& p : roster_) names.push_back(p.name);
    if (cur_ >= int(roster_.size())) cur_ = int(roster_.size()) - 1;
    if (cur_ < 0 && !roster_.empty()) cur_ = 0;
    ui_.window("character_listbox");
    int c = ui_.listbox("character_listbox.lb_name", names, cur_, pilotScroll_, "character_listbox_text");
    if (c >= 0) cur_ = c;
    CampaignPilot* p = pilot();
    if (p) {
        const Chassis* ch = data_.findChassis(p->chassis);
        if (ch) ui_.image(ch->picture, 105, 110, 188, 220);
        // record: difficulty, sorties, kills, accuracy, times killed
        const std::string b = "character_stats.bg.";
        char buf[32];
        snprintf(buf, sizeof buf, "%d%%", int(std::lround(p->difficulty * 100)));
        ui_.text[b + "diff_val"] = buf;
        ui_.text[b + "kills_val"] = std::to_string(p->kills);
        ui_.text[b + "sorties_val"] = std::to_string(p->sorties);
        ui_.text[b + "killed_val"] = std::to_string(p->deaths);
        snprintf(buf, sizeof buf, "%d%%", p->shots ? int(100.f * float(p->hits) / float(p->shots)) : 0);
        ui_.text[b + "acc_val"] = buf;
    }
    bool started = p && (!p->saves.empty() || p->mission != kCampaignStart);
    for (const char* w : {"back_character_scrn", "low_new_pilot", "low_delete_pilot", "low_load_game"}) ui_.window(w);
    ui_.disabled["low_delete_pilot.btn"] = !p;
    ui_.disabled["low_load_game.btn"] = !p || p->saves.empty();
    if (started) ui_.window("low_continue");
    else ui_.window("low_new_game"), ui_.disabled["low_new_game.btn"] = !p;
    if (confirmDelete_ && p) {
        ui_.text["dlg_delete_pilot.pane.msg"] = "Delete pilot " + p->name + "?";
        ui_.window("dlg_delete_pilot");
        if (ui_.clicked("dlg_delete_pilot.pane.yes")) {
            roster_.erase(roster_.begin() + cur_);
            cur_ = std::min(cur_, int(roster_.size()) - 1);
            confirmDelete_ = false;
            saveRoster();
        } else if (ui_.clicked("dlg_delete_pilot.pane.no") || ui_.keyPressed(SDLK_ESCAPE)) {
            confirmDelete_ = false;
        }
        return;
    }
    if (ui_.clicked("back_character_scrn.back") || ui_.keyPressed(SDLK_ESCAPE)) go(Scr::Single);
    else if (ui_.clicked("low_new_pilot.btn")) registering_ = true, newName_.clear(), newChassis_ = -1;
    else if (ui_.clicked("low_delete_pilot.btn") && p) confirmDelete_ = true;
    else if (ui_.clicked("low_load_game.btn") && p) loadSel_ = int(p->saves.size()) - 1, loadScroll_ = std::max(0, loadSel_ - 10), go(Scr::Load);
    else if ((ui_.clicked("low_new_game.btn") || ui_.clicked("low_continue.btn")) && p) {
        bool fresh = !started || ui_.clicked("low_new_game.btn");
        if (!started) p->mission = kCampaignStart;
        if (openMission(p->mission)) {
            go(Scr::Briefing);
            if (fresh) queueMovie(msn_.introMovie);
        }
    }
}

void Shell::loadGame() {
    background(kCharArt);
    CampaignPilot* p = pilot();
    if (!p || p->saves.empty()) {
        go(Scr::Pilots);
        return;
    }
    std::vector<std::string> items;
    for (auto& s : p->saves) {
        MsnInfo m;
        std::string t = data_.msn(s.mission, m) ? m.title : s.mission;
        items.push_back(std::string(s.kind == 'L' ? "Launch: " : "Return: ") + t);
    }
    ui_.text["missions_past.lb.header.switch0"] = "SAVED GAMES";
    ui_.window("missions_past");
    int c = ui_.listbox("missions_past.lb", items, loadSel_, loadScroll_);
    if (c >= 0) loadSel_ = c;
    loadSel_ = std::clamp(loadSel_, 0, int(p->saves.size()) - 1);
    if (!p->saves.empty()) {
        const Save& s = p->saves[size_t(loadSel_)];
        std::string id = s.mission;
        // stills: SSAVESnn (launch) / SSAVRSnn (return)
        std::string num = id.size() >= 3 ? id.substr(1) : id;
        std::string img = std::string(s.kind == 'L' ? "SSAVES" : "SSAVRS") + num + ".TGA";
        int iw, ih;
        if (!ui_.imageSize(img, iw, ih)) img = "SSAVES" + num + ".TGA";
        ui_.image("SFRA016X.TGA", 262, 58);
        ui_.image(img, 262, 58, 300, 130);
        std::string txt = trimNl(data_.text(id + (s.kind == 'L' ? "LANCH.TXT" : "RETRN.TXT")));
        TextStyle st;
        st.size = 8, st.wrap = true, st.insetX = 10, st.insetY = 8;
        ui_.image("SDBX001X.TGA", 262, 210);
        ui_.textBox(txt + "\n\nSaved " + s.date, {262, 210, 300, 179}, st, 0x4c8ef8ffu);
    }
    ui_.window("back");
    ui_.window("low_dbrf_continue");
    ui_.text["low_dbrf_continue.btn"] = "LOAD GAME";
    ui_.disabled["low_dbrf_continue.btn"] = p->saves.empty();
    if (ui_.clicked("back.back") || ui_.keyPressed(SDLK_ESCAPE)) go(Scr::Pilots);
    else if (ui_.clicked("low_dbrf_continue.btn") && !p->saves.empty()) {
        const Save& s = p->saves[size_t(loadSel_)];
        MsnInfo m;
        // a return save resumes at the next mission's briefing
        std::string id = s.mission;
        if (s.kind == 'R') {
            if (!s.resume.empty()) id = s.resume;
            else if (data_.msn(id, m) && !m.nextId.empty() && lower(m.nextId) != "end") id = m.nextId;
        }
        if (openMission(id, &s)) go(Scr::Briefing);
    }
}

// ---------------------------------------------------------------- mission lists (historical / training)
void Shell::openMissionList(Mode mode) {
    mode_ = mode;
    missions_.clear();
    if (mode == Mode::Training && !data_.trainingMissions.empty()) {
        for (const auto& entry : data_.trainingMissions) {
            MsnInfo info;
            if (data_.msn(entry.id, info))
                missions_.push_back({entry.id, entry.title.empty() ? missionName(info) : entry.title});
        }
    } else {
        const char prefix = mode == Mode::Training ? 'T' : 'H';
        for (int i = 1; i <= 10; ++i) {
            char id[8];
            snprintf(id, sizeof id, "%c%02d", prefix, i);
            MsnInfo info;
            if (data_.msn(id, info)) missions_.push_back({id, missionName(info)});
        }
    }
    listSel_ = listScroll_ = briefScroll_ = 0;
    go(Scr::Missions);
}

std::string Shell::missionName(const MsnInfo& m) const {
    if (!m.title.empty() && m.title != "TEMP TITLE") return m.title;
    if (mode_ == Mode::Historical && !m.ann.empty()) {
        Bytes bytes;
        Mission mission;
        if (app_.fs.read("mission/" + m.ann, bytes) && loadMission(bytes, mission)) {
            const std::string title = lower(mission.title);
            if (!title.empty() && title != "none" && title != "temp title") return mission.title;
        }
    }
    // A custom briefing can still identify an untitled mission by its location.
    std::string b = m.briefing;
    size_t p = b.find("Location");
    if (p != std::string::npos) {
        size_t c = b.find(':', p), e = b.find_first_of("\n,.", c);
        if (c != std::string::npos) {
            std::string loc = b.substr(c + 1, e == std::string::npos ? std::string::npos : e - c - 1);
            while (!loc.empty() && loc[0] == ' ') loc.erase(0, 1);
            if (!loc.empty()) return loc;
        }
    }
    return m.id;
}

void Shell::missionList() {
    background(kTrideoArt);
    bool training = mode_ == Mode::Training;
    std::vector<std::string> items;
    for (const auto& entry : missions_) items.push_back(entry.title);
    std::string lb = training ? "missions_training" : "missions_historical";
    ui_.text[lb + ".lb.header.switch0"] = "MISSIONS";
    ui_.window(lb);
    int c = ui_.listbox(lb + ".lb", items, listSel_, listScroll_);
    if (c >= 0 && c != listSel_) listSel_ = c, briefScroll_ = 0;
    listSel_ = std::clamp(listSel_, 0, std::max(0, int(items.size()) - 1));
    MsnInfo m;
    if (!missions_.empty() && data_.msn(missions_[size_t(listSel_)].id, m)) {
        ui_.image("SFRA016X.TGA", 262, 58);
        ui_.image(m.image, 262, 58, 300, 130);
        ui_.window("ln_brf_summary_title");
        UiRect r = ui_.rectOf("ln_brf_summary");
        ui_.image("SDBX001X.TGA", r.x, r.y);
        TextStyle st;
        st.size = 7, st.wrap = true, st.insetX = 10, st.insetY = 7;
        ui_.scrollText(m.briefing, {r.x, r.y, 300, r.h}, st, briefScroll_);
    }
    ui_.window("back");
    std::string go2 = training ? "low_launch_training" : "low_hist_game";
    ui_.window(go2);
    if (ui_.clicked("back.back") || ui_.keyPressed(SDLK_ESCAPE)) go(Scr::Single);
    else if (ui_.clicked(go2 + ".btn") && !missions_.empty()) {
        if (openMission(missions_[size_t(listSel_)].id)) {
            if (training) launch();
            else go(Scr::Briefing);
        }
    }
}

// ---------------------------------------------------------------- mission preparation
int Shell::defaultVariant(int chassis) const {
    if (chassis < 0 || size_t(chassis) >= data_.chassis.size()) return 0;
    const auto& v = data_.chassis[size_t(chassis)].variants;
    for (size_t i = 0; i < v.size(); i++)
        if (!v[i].hidden) return int(i);
    return 0;
}

int Shell::missionGear(const std::string& id) const {
    Bytes b;
    Mission m;
    if (!app_.fs.read("mission/" + id + ".ANN", b) || !loadMission(b, m)) return -1;
    for (auto& o : m.objects) {
        if (!o.userHeader || o.defIndex < 0 || size_t(o.defIndex) >= m.defs.size()) continue;
        std::string model = lower(m.defs[size_t(o.defIndex)].firstModel);
        for (int i = 0; i < int(data_.chassis.size()); i++) {
            Bytes g;
            if (!masterGear(app_.fs, i, g)) break;
            GearDef d;
            if (parseGearDef(g.data(), g.size(), d) && !d.geometry.empty() && lower(d.geometry[0]) == model) return i;
        }
    }
    return -1;
}

bool Shell::openMission(const std::string& id, const Save* save) {
    MsnInfo m;
    if (!data_.msn(id, m)) {
        SDL_Log("shell: briefing %s.MSN not found", id.c_str());
        return false;
    }
    if (mode_ == Mode::Historical) m.title = missionName(m);
    msn_ = m;
    briefingFromSave_ = save != nullptr;
    user_ = Slot{};
    CampaignPilot* p = pilot();
    if (mode_ == Mode::Campaign && p) {
        user_.pilot = p->name;
        const Chassis* c = data_.findChassis(p->chassis);
        if (save) {
            p->mission = id;
            p->lost = save->lost;
            if (save->loadout) {
                const auto& saved = *save->loadout;
                if (c && std::any_of(c->variants.begin(), c->variants.end(), [&](const Variant& v) {
                        return v.name == saved.variant && !v.hidden;
                    })) {
                    p->variant = saved.variant;
                    p->refit = saved.refit;
                    p->restat = saved.restat;
                }
                p->squad = saved.squad;
            }
        }
        user_.chassis = c ? c->index : -1;
        user_.variant = defaultVariant(user_.chassis);
        if (c)
            for (size_t i = 0; i < c->variants.size(); i++)
                if (c->variants[i].name == p->variant && !c->variants[i].hidden) user_.variant = int(i);
        applyRefit(user_, p->refit);
        applyRestat(user_, p->restat);
    } else {
        user_.pilot = "Commander";
        const Chassis* hunter = mode_ == Mode::Historical ? data_.findChassis("Hunter") : nullptr;
        user_.chassis = hunter ? hunter->index : missionGear(id);
        user_.variant = defaultVariant(user_.chassis);
    }
    if (!m.forcedChassis.empty()) {  // training missions put the user in a set gear
        if (const Chassis* c = data_.findChassis(m.forcedChassis)) {
            user_.chassis = c->index;
            for (size_t i = 0; i < c->variants.size(); i++)
                if (lower(c->variants[i].name) == lower(m.forcedVariant)) user_.variant = int(i);
        }
    }
    // A launch save resumes with the saved squad, including any optional slots left empty.
    defaultSquad(!save || save->kind != 'L' || !save->loadout);
    return true;
}

Shell::Slot Shell::defaultSquadSlot(const std::string& name) const {
    Slot s;
    s.pilot = name;
    if (const Pilot* pp = data_.findPilot(name)) {
        const Chassis* ch = nullptr;
        if (mode_ == Mode::Historical && msn_.fixedSquad) {
            // The historical assignments use standard service gears. The bios describe the campaign assignments.
            static constexpr std::pair<const char*, const char*> gear[] = {
                {"Kage", "Warrior"}, {"Mailliaux", "Snakeeye BM"}, {"Temple", "Chameleon"}, {"Wallis", "Den Mother"},
                {"Vesping", "Sand Cat"}, {"Sobec", "Mad Dog"}, {"Pinter", "Mad Dog"}, {"Pulciano", "Sand Cat"},
                {"Nulf", "Snakeeye BM"}, {"Bray", "Den Mother"}
            };
            for (const auto& [pilotName, chassis] : gear) {
                if (name == pilotName) {
                    ch = data_.findChassis(chassis);
                    break;
                }
            }
        }
        const std::string variant = ch ? "standard" : lower(pp->variant);
        if (!ch) ch = data_.findChassis(pp->chassis);
        if (ch) {
            s.chassis = ch->index;
            s.variant = defaultVariant(ch->index);
            for (size_t i = 0; i < ch->variants.size(); i++)
                if (lower(ch->variants[i].name) == variant) s.variant = int(i);
        }
    }
    if (s.chassis < 0) {
        s.chassis = user_.chassis >= 0 ? user_.chassis : 0;
        s.variant = defaultVariant(s.chassis);
    }
    return s;
}

void Shell::defaultSquad(bool fillVacancies) {
    squad_.clear();
    auto add = [&](const std::string& name) { squad_.push_back(defaultSquadSlot(name)); };
    int room = std::max(0, msn_.squadMax - 1);
    CampaignPilot* p = pilot();
    auto lost = [&](const std::string& n) {
        return p && mode_ == Mode::Campaign && std::find(p->lost.begin(), p->lost.end(), n) != p->lost.end();
    };
    // required pilots first, then the last squad picked, then whoever is available
    for (size_t i = 0; i < msn_.pilots.size(); i++)
        if (i < msn_.pilotRequired.size() && msn_.pilotRequired[i] && !lost(msn_.pilots[i]) && int(squad_.size()) < room) add(msn_.pilots[i]);
    auto have = [&](const std::string& n) {
        return std::any_of(squad_.begin(), squad_.end(), [&](const Slot& s) { return s.pilot == n; });
    };
    if (p && mode_ == Mode::Campaign)
        for (auto& n : p->squad)
            if (int(squad_.size()) < room && !have(n) && !lost(n) && std::find(msn_.pilots.begin(), msn_.pilots.end(), n) != msn_.pilots.end()) add(n);
    if (!fillVacancies) return;
    std::vector<std::string> pool = msn_.pilots;
    if (msn_.fixedSquad && mode_ == Mode::Historical)
        for (auto& pp : data_.pilots) pool.push_back(pp.name);
    for (auto& n : pool)
        if (int(squad_.size()) < room && !have(n) && !lost(n)) add(n);
}

std::string Shell::slotChassisName(const Slot& s) const {
    if (s.chassis < 0 || size_t(s.chassis) >= data_.chassis.size()) return "Mission Gear";
    return data_.chassis[size_t(s.chassis)].name;
}

std::string Shell::slotVariantName(const Slot& s) const {
    if (s.chassis < 0 || size_t(s.chassis) >= data_.chassis.size()) return "Standard";
    const auto& v = data_.chassis[size_t(s.chassis)].variants;
    return s.variant >= 0 && size_t(s.variant) < v.size() ? v[size_t(s.variant)].name : "Standard";
}

bool Shell::slotRecord(const Slot& s, VarRecord& r) const {
    if (s.chassis < 0 || size_t(s.chassis) >= data_.chassis.size()) return false;
    const auto& v = data_.chassis[size_t(s.chassis)].variants;
    if (s.variant < 0 || size_t(s.variant) >= v.size()) return false;
    if (!data_.variantRecord(v[size_t(s.variant)].file, r)) return false;
    if (s.restat) {
        r.armor = s.rec.armor, r.sensors = s.rec.sensors, r.fireControl = s.rec.fireControl, r.maneuver = s.rec.maneuver;
        const uint32_t arms = r.perks & GameData::kManipulatorArmMask;
        r.perks = (s.rec.perks & ~GameData::kManipulatorArmMask) | arms;
        r.flaws = s.rec.flaws;
    }
    if (s.refit) r = data_.withWeapons(r, s.weapons);
    return true;
}

GearChoice Shell::gearChoice(const Slot& s) const {
    GearChoice g;
    g.chassis = s.chassis;
    g.hasLoadout = s.refit;
    VarRecord r;
    if (slotRecord(s, r)) {
        g.hasLoadout = g.hasLoadout || r.weapons.empty();
        for (const auto& w : r.weapons) {
            int index = data_.weaponIndex(w.wpn);
            if (index < 0) continue;
            g.weapons.push_back({w.slot, index});
            g.startingAmmo.push_back(data_.startingRounds(w));
        }
        g.armor = r.armor, g.fireControl = r.fireControl;
        g.hasSystems = true, g.sensors = r.sensors, g.maneuver = r.maneuver, g.perks = r.perks, g.flaws = r.flaws;
    } else if (s.refit) {
        for (const auto& mount : s.weapons)
            if (mount.weapon >= 0) g.weapons.emplace_back(mount.slot, mount.weapon);
    }
    return g;
}

bool Shell::slotThreat(const Slot& s, Threat& out) const {
    VarRecord r;
    if (!slotRecord(s, r)) return false;
    out = data_.threat(r);
    return true;
}

std::string Shell::restatString(const Slot& s) const {
    if (!s.restat) return {};
    char b[96];
    snprintf(b, sizeof b, "%d,%d,%d,%d,%08x,%08x", s.rec.armor, s.rec.sensors, s.rec.fireControl, s.rec.maneuver, s.rec.perks, s.rec.flaws);
    return b;
}

void Shell::applyRestat(Slot& s, const std::string& r) const {
    s.restat = false;
    unsigned p = 0, f = 0;
    if (!r.empty() && sscanf(r.c_str(), "%d,%d,%d,%d,%x,%x", &s.rec.armor, &s.rec.sensors, &s.rec.fireControl, &s.rec.maneuver, &p, &f) == 6)
        s.restat = true, s.rec.perks = p, s.rec.flaws = f;
}

std::vector<int> Shell::weaponsForHardpoint(int slot) {
    if (hardpointWeapons_.empty()) {
        std::map<int, std::set<int>> m;
        for (auto& ch : data_.chassis)
            for (auto& v : ch.variants) {
                std::vector<VarWeapon> l;
                if (!data_.variant(v.file, l)) continue;
                for (auto& w : l)
                    if (int idx = data_.weaponIndex(w.wpn); idx >= 0) m[w.slot].insert(idx);
            }
        for (auto& [k, s] : m) hardpointWeapons_[k].assign(s.begin(), s.end());
        hardpointWeapons_[-1];  // built
    }
    auto it = hardpointWeapons_.find(slot);
    return it == hardpointWeapons_.end() ? std::vector<int>{} : it->second;
}

std::string Shell::refitString(const Slot& s) const {
    if (!s.refit) return {};
    std::string r;
    bool mounted = false;
    for (const auto& mount : s.weapons) {
        if (mount.weapon >= 0 && size_t(mount.weapon) >= data_.weaponFiles.size()) continue;
        r += (r.empty() ? "" : ",") + std::to_string(mount.slot) + ":";
        if (mount.weapon < 0) r += "-";
        else {
            r += data_.weaponFiles[size_t(mount.weapon)];
            if (mount.rounds > 0) r += ",@" + std::to_string(mount.rounds);
            mounted = true;
        }
    }
    return mounted ? r : "-";
}

void Shell::applyRefit(Slot& s, const std::string& r) const {
    s.refit = false, s.weapons.clear();
    if (r.empty()) return;
    bool mounted = false;
    bool previousMount = false;
    for (const auto& entry : split(r, ',')) {
        if (previousMount && entry.front() == '@') {
            int rounds;
            const auto end = entry.data() + entry.size();
            const auto parsed = std::from_chars(entry.data() + 1, end, rounds);
            if (parsed.ec == std::errc{} && parsed.ptr == end && rounds > 0) s.weapons.back().rounds = rounds;
        }
        previousMount = false;
        const size_t delimiter = entry.find(':');
        if (delimiter == std::string::npos) continue;
        const std::string file = entry.substr(delimiter + 1);
        const int slot = atoi(entry.c_str());
        if (file == "-" && slot >= 1 && slot <= 9) s.weapons.push_back({slot, -1});
        else if (const int w = data_.weaponIndex(file); w >= 0) {
            s.weapons.push_back({slot, w});
            mounted = previousMount = true;
        }
    }
    s.refit = r == "-" || mounted;
    if (!s.refit) s.weapons.clear();
}

std::vector<VariantMount> Shell::stockLoadout(const Slot& s) const {
    std::vector<VariantMount> out;
    if (s.chassis < 0 || size_t(s.chassis) >= data_.chassis.size()) return out;
    const auto& v = data_.chassis[size_t(s.chassis)].variants;
    if (s.variant < 0 || size_t(s.variant) >= v.size()) return out;
    std::vector<VarWeapon> l;
    if (!data_.variant(v[size_t(s.variant)].file, l)) return out;
    for (auto& w : l) {
        int idx = data_.weaponIndex(w.wpn);
        if (idx >= 0) out.push_back({w.slot, idx});
    }
    return out;
}

std::vector<VariantMount> Shell::editableLoadout(const Slot& s) const {
    auto rows = stockLoadout(s);
    if (!s.refit) return rows;
    if (rows.size() <= s.weapons.size() && std::equal(rows.begin(), rows.end(), s.weapons.begin(),
            [](const VariantMount& stock, const VariantMount& saved) { return stock.slot == saved.slot; })) return s.weapons;

    // Older refits stored only mounted weapons. Match unchanged weapons before assigning replacements
    // so duplicate hardpoints with different weapons still show the remaining weapon on the right row.
    std::vector<bool> filled(rows.size(), false);
    std::vector<VariantMount> replacements;
    for (const auto& weapon : s.weapons) {
        size_t row = 0;
        while (row < rows.size() && (filled[row] || rows[row].slot != weapon.slot || rows[row].weapon != weapon.weapon)) row++;
        if (row < rows.size()) {
            rows[row] = weapon;
            filled[row] = true;
        } else if (weapon.weapon >= 0) replacements.push_back(weapon);
    }
    for (size_t row = 0; row < rows.size(); row++) {
        if (filled[row]) continue;
        const auto replacement = std::find_if(replacements.begin(), replacements.end(),
                                              [&](const auto& weapon) { return weapon.slot == rows[row].slot; });
        if (replacement == replacements.end()) rows[row].weapon = -1;
        else {
            rows[row] = *replacement;
            replacements.erase(replacement);
        }
    }
    rows.insert(rows.end(), replacements.begin(), replacements.end());
    return rows;
}

void Shell::playBriefingAudio() {
    if (msn_.movie.empty()) return;
    if (startMovie(msn_.movie, true, false)) return;
    // no decodable video: the narration alone
    if (!app_.audioOk) return;
    std::string p = findMovie(msn_.movie, true);
    Bytes b;
    SDL_AudioSpec spec;
    std::vector<uint8_t> pcm;
    if (!p.empty() && readFile(p, b) && aviAudio(b, spec, pcm)) app_.audio.playPcm(spec, pcm.data(), pcm.size(), 1.f);
    else SDL_Log("shell: no soundtrack in %s", msn_.movie.c_str());
}

// ---------------------------------------------------------------- movies
// Briefing movies are Shell\movies\*.avi (found through the data root); the full-screen ones are in the CD's
// Setup\movies (or an installed game's movies folder), next to the data folder.
std::string Shell::findMovie(const std::string& name, bool shellMovie) const {
    if (name.empty()) return {};
    if (shellMovie) return app_.fs.findLoose("shell/movies/" + name);
    std::string p = app_.fs.findLoose("movies/" + name);
    if (!p.empty()) return p;
    std::string root = app_.fs.root();
    while (!root.empty() && (root.back() == '/' || root.back() == '\\')) root.pop_back();
    size_t s = root.find_last_of("/\\");
    std::vector<std::string> dirs = {root + "/movies", root + "/Movies", root + "/MOVIES"};
    if (s != std::string::npos)
        for (const char* d : {"/movies", "/Movies", "/MOVIES"}) dirs.push_back(root.substr(0, s) + d);
    for (auto& d : dirs)
        for (const std::string& n : {name, lower(name), upper(name)}) {
            std::string f = d + "/" + n;
            if (SDL_GetPathInfo(f.c_str(), nullptr)) return f;
        }
    return {};
}

bool Shell::startMovie(const std::string& name, bool shellMovie, bool fullscreen) {
    stopMovie();
    std::string p = findMovie(name, shellMovie);
    if (p.empty()) {
        SDL_Log("shell: movie %s not found", name.c_str());
        return false;
    }
    auto m = std::make_unique<Movie>();
    if (!m->open(p)) {
        SDL_Log("shell: cannot play %s", p.c_str());
        return false;
    }
    movie_.m = std::move(m);
    movie_.shown = -1;
    movie_.fullscreen = fullscreen;
    // the filters (full-screen movies only): interlaced shows the frame as two fields, the woven picture twice the
    // frame's lines; CRT draws its own scanline image
    movie_.interlaced = fullscreen && app_.settings.movieFilter == 2;
    movie_.crtMode = fullscreen && app_.settings.movieFilter == 1;
    movie_.fields = Image{};
    movie_.field = -1, movie_.crtShown = -1, movie_.crtRows = 0;
    movie_.tex = movieTexture(movie_.m->width(), movie_.m->height() * (movie_.interlaced ? 2 : 1));
    if (app_.audioOk && movie_.m->hasAudio()) {
        if (fullscreen) {
            app_.audio.stopAll();
            shellHum_.reset();
        }
        app_.audio.playPcm(movie_.m->audioSpec(), movie_.m->audio().data(), movie_.m->audio().size(), 1.f);
    }
    movie_.t0 = SDL_GetTicksNS();
    return true;
}

void Shell::stopMovie() {
    if (!movie_.m) return;
    if (app_.audioOk) app_.audio.flushDialog();
    movie_.m.reset();
}

int Shell::movieTexture(int w, int h) {
    auto it = movieTex_.find({w, h});
    if (it == movieTex_.end()) {
        Image black;
        black.w = w, black.h = h;
        black.rgba.assign(size_t(w) * h * 4, 0);
        for (size_t i = 3; i < black.rgba.size(); i += 4) black.rgba[i] = 255;
        it = movieTex_.emplace(std::make_pair(w, h), app_.r.createTexture(black, false)).first;
    }
    return it->second;
}

bool Shell::updateMovie() {
    if (!movie_.m) return false;
    double t = double(SDL_GetTicksNS() - movie_.t0) * 1e-9;
    int idx = int(t * movie_.m->fps());
    if (idx >= movie_.m->frames()) {
        stopMovie();
        return false;
    }
    if (idx != movie_.shown && movie_.m->frame(idx, movie_.img)) {
        movie_.shown = idx;
        if (!movie_.interlaced && !movie_.crtMode) app_.r.updateTexture(movie_.tex, movie_.img);
    }
    if (movie_.interlaced && movie_.shown >= 0) {
        // Interlaced video on a progressive display: fields at twice the frame rate, each one rewriting every other
        // line with the newest frame while the other lines keep the last field's (the frame before), so motion
        // combs on one field of two. The older field is a little dimmer, its phosphor fading.
        int f = int(t * movie_.m->fps() * 2.0);
        if (f != movie_.field) {
            const Image& c = movie_.img;
            Image& raw = movie_.fields;
            size_t row = size_t(c.w) * 4;
            bool fresh = raw.w != c.w || raw.h != c.h * 2;
            if (fresh) raw.w = c.w, raw.h = c.h * 2, raw.hasAlpha = false, raw.rgba.assign(row * size_t(raw.h), 255);
            int par = f & 1;
            for (int y = 0; y < c.h; y++)
                for (int p = 0; p < 2; p++)
                    if (fresh || p == par) memcpy(&raw.rgba[size_t(2 * y + p) * row], &c.rgba[size_t(y) * row], row);
            movie_.field = f, movie_.newest = par;
            Image& o = movie_.woven;
            o = raw;
            for (int y = 1 - par; y < o.h; y += 2) {
                uint8_t* q = &o.rgba[size_t(y) * row];
                for (size_t i = 0; i < row; i += 4)
                    q[i] = uint8_t(q[i] * 225 >> 8), q[i + 1] = uint8_t(q[i + 1] * 225 >> 8), q[i + 2] = uint8_t(q[i + 2] * 225 >> 8);
            }
            app_.r.updateTexture(movie_.tex, o);
        }
    }
    return true;
}

namespace {
// The CRT filter's tube: the raster curved (each edge bowing out, the corners pulled in, more along the longer
// edges as on a spherical face), inside a rounded glass opening with a thin bezel. Coordinates: x, y in -1..1 over
// the raster; X, Y in window pixels from the tube's middle.
struct CrtGeom {
    float hw, hh, mx, my, kx, ky, bez, rg, rr;
    CrtGeom(float w, float h) {
        hw = w * 0.5f, hh = h * 0.5f;
        bez = std::round(std::max(3.f, h * 0.011f));
        float gap = std::max(2.f, h * 0.006f);
        mx = 1.f - (bez + gap) / hw, my = 1.f - (bez + gap) / hh;
        float diag = std::sqrt(w * w + h * h), c = 0.042f;
        kx = c * h * h / (w * diag), ky = c * w * w / (h * diag);
        rg = std::min(w, h) * 0.045f, rr = std::min(w, h) * 0.02f;
    }
    void map(float x, float y, float& X, float& Y) const {
        X = hw * mx * x * (1.f - kx * y * y), Y = hh * my * y * (1.f - ky * x * x);
    }
    void unmap(float X, float Y, float& x, float& y) const {
        float a = X / (hw * mx), b = Y / (hh * my);
        x = a, y = b;
        for (int i = 0; i < 8; i++) x = a / (1.f - kx * y * y), y = b / (1.f - ky * x * x);
    }
};
// signed distance to a rounded rectangle (half sizes ax, ay, corner radius r)
float roundRectDist(float x, float y, float ax, float ay, float r) {
    float qx = std::fabs(x) - ax + r, qy = std::fabs(y) - ay + r;
    float ox = std::max(qx, 0.f), oy = std::max(qy, 0.f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.f) - r;
}
float smooth01(float a, float b, float v) {
    float t = std::clamp((v - a) / (b - a), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
}  // namespace

// The CRT filter's picture: each of the frame's lines drawn as a beam `rows` texels tall, wider when bright, the
// gaps between lines dark; softened along the line (the beam's spot) with a glow around bright areas.
void Shell::bakeCrt(int rows, float pitch) {
    const Image& c = movie_.img;
    int W = c.w, H = c.h;
    if (W <= 0 || H <= 0) return;
    std::vector<float> a(size_t(W) * H * 3), g(size_t(W) * H * 3), t(size_t(W) * H * 3);
    for (size_t i = 0, n = size_t(W) * H; i < n; i++)
        for (int k = 0; k < 3; k++) a[i * 3 + k] = float(c.rgba[i * 4 + k]) * (1.f / 255.f);
    // bright pass for the glow
    for (size_t i = 0, n = size_t(W) * H; i < n; i++) {
        float l = 0.3f * a[i * 3] + 0.59f * a[i * 3 + 1] + 0.11f * a[i * 3 + 2];
        float b = std::max(0.f, l - 0.45f) / 0.55f;
        for (int k = 0; k < 3; k++) g[i * 3 + k] = a[i * 3 + k] * b;
    }
    auto boxH = [&](std::vector<float>& src, std::vector<float>& dst, int r) {
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                for (int k = 0; k < 3; k++) {
                    float s = 0;
                    for (int d = -r; d <= r; d++) s += src[(size_t(y) * W + size_t(std::clamp(x + d, 0, W - 1))) * 3 + k];
                    dst[(size_t(y) * W + x) * 3 + k] = s / float(2 * r + 1);
                }
    };
    auto boxV = [&](std::vector<float>& src, std::vector<float>& dst, int r) {
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                for (int k = 0; k < 3; k++) {
                    float s = 0;
                    for (int d = -r; d <= r; d++) s += src[(size_t(std::clamp(y + d, 0, H - 1)) * W + x) * 3 + k];
                    dst[(size_t(y) * W + x) * 3 + k] = s / float(2 * r + 1);
                }
    };
    boxH(g, t, 3), boxH(t, g, 3), boxV(g, t, 1), boxV(t, g, 1);
    // the beam's spot along the line, and the glow added
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            for (int k = 0; k < 3; k++) {
                size_t i = (size_t(y) * W + x) * 3 + k;
                float l = a[(size_t(y) * W + size_t(std::max(x - 1, 0))) * 3 + k], r = a[(size_t(y) * W + size_t(std::min(x + 1, W - 1))) * 3 + k];
                t[i] = std::min(1.f, 0.62f * a[i] + 0.19f * (l + r) + 0.22f * g[i]);
            }
    // beam profile per value and sub-row: the line's own and its two neighbours' gaussians
    static std::vector<float> lut;
    static int lutRows = 0;
    static float lutSoft = 0;
    // on a small window (a few pixels per line) the gaps are softened: sharp ones there only alias
    float soft = std::clamp(4.5f / std::max(pitch, 1.f), 1.f, 1.45f);
    if (lutRows != rows || lutSoft != soft) {
        lut.assign(size_t(rows) * 3 * 256, 0.f);
        for (int r = 0; r < rows; r++)
            for (int j = 0; j < 3; j++)
                for (int v = 0; v < 256; v++) {
                    float d = (float(r) + 0.5f) / float(rows) - 0.5f - float(j - 1);  // distance to line (y + j - 1)
                    float val = float(v) / 255.f, sg = (0.21f + 0.15f * val) * soft;
                    lut[(size_t(r) * 3 + j) * 256 + v] = 1.7f / soft * val * std::exp(-d * d / (2.f * sg * sg));
                }
        lutRows = rows, lutSoft = soft;
    }
    Image& o = movie_.crt;
    o.w = W, o.h = H * rows, o.hasAlpha = false;
    o.rgba.resize(size_t(o.w) * o.h * 4);
    std::vector<uint8_t> q(t.size());
    for (size_t i = 0; i < t.size(); i++) q[i] = uint8_t(t[i] * 255.f + 0.5f);
    for (int y = 0; y < H; y++)
        for (int r = 0; r < rows; r++) {
            uint8_t* out = &o.rgba[(size_t(y) * rows + r) * size_t(W) * 4];
            const float* w0 = &lut[(size_t(r) * 3 + 0) * 256];
            const float* w1 = &lut[(size_t(r) * 3 + 1) * 256];
            const float* w2 = &lut[(size_t(r) * 3 + 2) * 256];
            const uint8_t* l0 = &q[size_t(std::max(y - 1, 0)) * W * 3];
            const uint8_t* l1 = &q[size_t(y) * W * 3];
            const uint8_t* l2 = &q[size_t(std::min(y + 1, H - 1)) * W * 3];
            for (int x = 0; x < W * 3; x++) {
                float v = w0[l0[x]] + w1[l1[x]] + w2[l2[x]];
                out[(x / 3) * 4 + x % 3] = uint8_t(std::min(255.f, v * 255.f + 0.5f));
            }
            for (int x = 0; x < W; x++) out[x * 4 + 3] = 255;
        }
}

// The CRT filter's tube for a w x h pixel screen: the vignette over the raster, the dark glass around it, the
// rounded opening and the bezel.
void Shell::crtMask(int w, int h) {
    if (maskTex_ >= 0 && maskW_ == w && maskH_ == h) return;
    CrtGeom G{float(w), float(h)};
    Image m;
    m.w = w, m.h = h, m.hasAlpha = true;
    m.rgba.assign(size_t(w) * h * 4, 0);
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            float X = float(i) + 0.5f - G.hw, Y = float(j) + 0.5f - G.hh;
            float x, y;
            G.unmap(X, Y, x, y);
            // the raster: darker toward its edges and corners
            float dr = roundRectDist(x * G.hw * G.mx, y * G.hh * G.my, G.hw * G.mx, G.hh * G.my, G.rr);
            float cr = std::clamp(0.5f - dr, 0.f, 1.f);
            float e = std::pow(std::pow(std::fabs(x), 8.f) + std::pow(std::fabs(y), 8.f), 1.f / 8.f);
            float vig = std::min(1.f, 0.6f * smooth01(0.8f, 1.02f, e) + 0.12f * (x * x + y * y) * 0.5f);
            // the glass: nearly black, a faint sheen toward the top
            float sheen = 1.f - std::clamp((Y + G.hh) / (2.f * G.hh), 0.f, 1.f);
            float gl = 7.f + 7.f * sheen * sheen;
            float ia = cr * vig + (1.f - cr), ir = (1.f - cr) * gl;  // premultiplied
            float ig = (1.f - cr) * (gl + 1.f), ib = (1.f - cr) * gl;
            // the bezel outside the glass's rounded opening: a lit lip at the opening, darker plastic outward,
            // the top lit a little more than the bottom
            float dg = roundRectDist(X, Y, G.hw - G.bez, G.hh - G.bez, G.rg);
            float cg = std::clamp(0.5f - dg, 0.f, 1.f);
            float lip = std::exp(-std::max(dg, 0.f) / 1.6f);
            float top = 1.f - 0.18f * Y / G.hh;
            float bz = (20.f + 32.f * lip) * top;
            float oa = cg * ia + (1.f - cg);
            float orr = cg * ir + (1.f - cg) * bz, og = cg * ig + (1.f - cg) * bz, ob = cg * ib + (1.f - cg) * (bz + 2.f);
            uint8_t* p = &m.rgba[(size_t(j) * w + i) * 4];
            if (oa > 0.f) {
                p[0] = uint8_t(std::min(255.f, orr / oa)), p[1] = uint8_t(std::min(255.f, og / oa)), p[2] = uint8_t(std::min(255.f, ob / oa));
            }
            p[3] = uint8_t(std::min(255.f, oa * 255.f + 0.5f));
        }
    if (maskTex_ >= 0 && maskW_ == w && maskH_ == h) app_.r.updateTexture(maskTex_, m);
    else maskTex_ = app_.r.createTexture(m, false);
    maskW_ = w, maskH_ = h;
}

bool Shell::fullscreenMovie() {
    if (!moviesEnabled_) movieQueue_.clear();
    while (!(movie_.m && movie_.fullscreen) && !movieQueue_.empty()) {
        std::string n = movieQueue_.front();
        movieQueue_.erase(movieQueue_.begin());
        startMovie(n, false, true);
    }
    if (!movie_.m || !movie_.fullscreen) return false;
    if (ui_.anyKeyPressed() || ui_.mousePressed()) {
        stopMovie();
        movieQueue_.clear();  // one skip ends the sequence
        return true;          // the key / click is used up by the skip
    }
    if (!updateMovie()) return !movieQueue_.empty();
    // The whole window in UI units, black. The picture (16:9, 320x180) goes either on a 4:3 screen in the middle,
    // letterboxed as the original showed it on a 640x480 display, or as large as the window allows.
    float W = float(app_.r.width()), H = float(app_.r.height()), s = ui_.scale();
    float ox = (W - 640.f * s) * 0.5f / s, oy = (H - 480.f * s) * 0.5f / s;
    float aw = W / s, ah = H / s;
    ui_.rect(-ox, -oy, aw, ah, 0x000000ffu);
    float sx = -ox, sy = -oy, sw = aw, sh = ah;  // the "screen"
    if (app_.settings.movie43) {
        sh = std::min(ah, aw * 0.75f), sw = sh * 4.f / 3.f;
        sx = -ox + (aw - sw) * 0.5f, sy = -oy + (ah - sh) * 0.5f;
    }
    float mw = float(movie_.m->width()), mh = float(movie_.m->height());
    float k = std::min(sw / mw, sh / mh);
    float w = mw * k, h = mh * k, mx = sx + (sw - w) * 0.5f, my = sy + (sh - h) * 0.5f;
    if (movie_.shown < 0) return true;
    if (!movie_.crtMode) {
        ui_.textureQuad(movie_.tex, mx, my, w, h);  // as is, or the interlaced fields woven (updateMovie)
        return true;
    }
    // CRT: the scanline picture on a curved grid, an aperture grille over the tube at the window's pixel scale,
    // and the tube's mask (vignette, glass, rounded opening, bezel)
    float TX = std::round(ui_.pxX(sx)), TY = std::round(ui_.pxY(sy));
    float TW = std::round(ui_.pxX(sx + sw)) - TX, TH = std::round(ui_.pxY(sy + sh)) - TY;
    if (TW < 16 || TH < 16) return true;
    CrtGeom G(TW, TH);
    float cx = TX + TW * 0.5f, cy = TY + TH * 0.5f;
    float x0 = (mx - sx) / sw * 2.f - 1.f, x1 = (mx + w - sx) / sw * 2.f - 1.f;
    float y0 = (my - sy) / sh * 2.f - 1.f, y1 = (my + h - sy) / sh * 2.f - 1.f;
    float pitch = h * s * G.my / mh;  // window pixels per line
    int rows = std::clamp(int(std::lround(pitch)), 3, 8);
    if (movie_.crtShown != movie_.shown || movie_.crtRows != rows) {
        bakeCrt(rows, pitch);
        movie_.crtTex = movieTexture(movie_.crt.w, movie_.crt.h);
        app_.r.updateTexture(movie_.crtTex, movie_.crt);
        movie_.crtShown = movie_.shown, movie_.crtRows = rows;
    }
    const int NX = 40, NY = 30;
    std::vector<float> px(size_t(NX + 1) * (NY + 1) * 2);
    for (int j = 0; j <= NY; j++)
        for (int i = 0; i <= NX; i++) {
            float x = x0 + (x1 - x0) * float(i) / NX, y = y0 + (y1 - y0) * float(j) / NY, X, Y;
            G.map(x, y, X, Y);
            px[(size_t(j) * (NX + 1) + i) * 2] = cx + X, px[(size_t(j) * (NX + 1) + i) * 2 + 1] = cy + Y;
        }
    for (int j = 0; j < NY; j++)
        for (int i = 0; i < NX; i++) {
            auto P = [&](int a, int b, int c) { return px[(size_t(j + b) * (NX + 1) + size_t(i + a)) * 2 + size_t(c)]; };
            float xy[8] = {P(0, 0, 0), P(0, 0, 1), P(1, 0, 0), P(1, 0, 1), P(1, 1, 0), P(1, 1, 1), P(0, 1, 0), P(0, 1, 1)};
            float u0 = float(i) / NX, u1 = float(i + 1) / NX, v0 = float(j) / NY, v1 = float(j + 1) / NY;
            float uv[8] = {u0, v0, u1, v0, u1, v1, u0, v1};
            ui_.quadPx(movie_.crtTex, xy, uv, 0xffffffffu);
        }
    if (grilleTex_ < 0) {
        Image g;  // aperture grille: red, green and blue phosphor stripes a window pixel wide
        g.w = 3, g.h = 1;
        g.rgba = {255, 212, 212, 255, 212, 255, 212, 255, 212, 212, 255, 255};
        grilleTex_ = app_.r.createTexture(g, false);
    }
    ui_.setBlend(Ui::Blend::Multiply);
    ui_.quadPx(grilleTex_, TX, TY, TX + TW, TY + TH, 0, 0, TW / 3.f, 1, 0xffffffffu);
    ui_.setBlend(Ui::Blend::Alpha);
    crtMask(int(TW), int(TH));
    ui_.quadPx(maskTex_, TX, TY, TX + TW, TY + TH, 0, 0, 1, 1, 0xffffffffu);
    return true;
}

// ---------------------------------------------------------------- briefing
void Shell::briefing() {
    background(kTrideoArt);
    const bool showThreat = mode_ != Mode::Training;
    int totalThreat = 0, largestThreat = 0;
    auto briefingThreat = [&](const std::string& widget, const Slot& slot) {
        const std::string field = widget + ".sw.threat";
        Threat threat;
        bool known = slotThreat(slot, threat);
        ui_.hidden[field] = !showThreat || !known;
        if (known) {
            ui_.text[field] = "Threat = " + std::to_string(threat.total);
            totalThreat += threat.total;
            largestThreat = std::max(largestThreat, threat.total);
        }
    };
    // the user's gear
    ui_.text["pilot_0.sw.name"] = user_.pilot;
    ui_.text["pilot_0.sw.chassis"] = slotChassisName(user_);
    ui_.text["pilot_0.sw.variant"] = slotVariantName(user_);
    briefingThreat("pilot_0", user_);
    ui_.disabled["pilot_0.sw.chassis"] = true;
    std::vector<std::string> vn;
    std::vector<int> vi;
    if (user_.chassis >= 0 && size_t(user_.chassis) < data_.chassis.size() && msn_.forcedChassis.empty()) {
        const auto& v = data_.chassis[size_t(user_.chassis)].variants;
        for (size_t i = 0; i < v.size(); i++)
            if (!v[i].hidden) vn.push_back(v[i].name), vi.push_back(int(i));
    }
    ui_.disabled["pilot_0.sw.variant"] = vn.size() < 2;
    ui_.window("pilot_0");
    int vp = dropdown("pilot_0.sw.variant", vn, int(std::find(vi.begin(), vi.end(), user_.variant) - vi.begin()), "uservariant");
    if (vp >= 0) {
        user_.selectVariant(vi[size_t(vp)]);
        if (CampaignPilot* p = pilot(); p && mode_ == Mode::Campaign) {
            p->variant = slotVariantName(user_);
            p->refit.clear();
            p->restat.clear();
        }
    }
    bool squadScreen = mode_ != Mode::Training && msn_.squadMax > 1 && (!msn_.pilots.empty() || mode_ == Mode::Historical);
    if (mode_ == Mode::Campaign || msn_.squadMax > 1) ui_.window("away_squad_title");
    for (int i = 0; i < 4; i++) {
        std::string w = "pilot_" + std::to_string(i + 1);
        if (size_t(i) >= squad_.size()) {
            if (mode_ != Mode::Campaign) continue;
            ui_.text[w + ".sw.name"] = "Inactive";
            ui_.text[w + ".sw.chassis"] = "None";
            ui_.text[w + ".sw.variant"] = "None";
            ui_.text[w + ".sw.threat"] = "Threat = 0";
            ui_.hidden[w + ".sw.threat"] = false;
            ui_.disabled[w + ".sw.variant"] = true;
            UiRect r = ui_.window(w);
            ui_.image("SPPXTLNU.TGA", r.x + 3, r.y + 3, 65, 58);
            continue;
        }
        const Slot& s = squad_[size_t(i)];
        ui_.text[w + ".sw.name"] = s.pilot;
        ui_.text[w + ".sw.chassis"] = slotChassisName(s);
        ui_.text[w + ".sw.variant"] = slotVariantName(s);
        briefingThreat(w, s);
        ui_.disabled[w + ".sw.variant"] = true;
        UiRect r = ui_.window(w);
        if (const Pilot* pp = data_.findPilot(s.pilot)) ui_.image(pp->portrait, r.x + 3, r.y + 3, 65, 58);
    }
    // SATCOM movie area: the still, with the narration on PLAY
    ui_.text["ln_brf_video_title.static"] = msn_.title.empty() || msn_.title == "TEMP TITLE" ? missionName(msn_) : msn_.title;
    ui_.window("ln_brf_video_title");
    ui_.hidden["ln_brf_video.display"] = true;
    UiRect vr = ui_.rectOf("ln_brf_video");
    ui_.image("SFRA016X.TGA", vr.x, vr.y);
    bool still = false;
    std::string num = msn_.id.size() >= 3 ? msn_.id.substr(1) : msn_.id;
    for (const std::string& img : {msn_.image, std::string("SSAVES") + num + ".TGA"}) {
        int iw, ih;
        if (!still && lower(img) != "sfra016x.tga" && ui_.imageSize(img, iw, ih)) ui_.image(img, vr.x, vr.y, 300, 130), still = true;
    }
    bool playing = movie_.m && !movie_.fullscreen && updateMovie();
    if (playing && movie_.shown >= 0) ui_.textureQuad(movie_.tex, vr.x, vr.y, 300, 130);
    bool speaking = playing || (app_.audioOk && app_.audio.dialogPlaying());
    bool hasMovie = data_.hasMovie(msn_.movie);
    if (!speaking && hasMovie) {
        TextStyle st = ui_.style(ui_.ldl().find("ln_brf_video.display"));
        st.vcenter = true, st.just = "center";
        ui_.rect(vr.x, vr.y + vr.h * 0.5f - 12, vr.w, 24, 0x00000090u);
        ui_.textBox("PRESS PLAY FOR SATCOM INTEL", {vr.x, vr.y, vr.w, vr.h}, st, st.color);
    }
    if (hasMovie) {
        ui_.selected["ln_brf_video_controller.play"] = speaking;
        ui_.window("ln_brf_video_controller");
        if (ui_.clicked("ln_brf_video_controller.play")) playBriefingAudio();
        if (ui_.clicked("ln_brf_video_controller.stop")) {
            stopMovie();
            if (app_.audioOk) app_.audio.flushDialog();
        }
    }
    ui_.window("ln_brf_summary_title");
    UiRect r = ui_.rectOf("ln_brf_summary");
    ui_.image("SDBX001X.TGA", r.x, r.y);
    TextStyle st;
    st.size = 7, st.wrap = true, st.insetX = 10, st.insetY = 7;
    ui_.scrollText(msn_.briefing, {r.x, r.y, 300, r.h}, st, briefScroll_);
    if (showThreat) {
        ui_.text["squad_launch_threat_total.body"] = "Current Squad Threat = " + std::to_string(totalThreat);
        ui_.window("squad_launch_threat_total");
        if (msn_.threatMin > 0) {
            ui_.text["sqdl_thrtpgr_max.body"] = "Max Threat Per Gear = " + std::to_string(msn_.threatMin);
            ui_.window("sqdl_thrtpgr_max");
        }
        if (msn_.threatMax > 0) {
            ui_.text["squad_launch_threat_max.body"] = "Max Squad Threat = " + std::to_string(msn_.threatMax);
            ui_.window("squad_launch_threat_max");
        }
    }
    if (!threatDlg_.empty()) {
        std::string msg = ui_.text[threatDlg_ + ".pane.msg"];
        ui_.window(threatDlg_);
        if (!ui_.ldl().find(threatDlg_)) {  // no layout: a plain box
            ui_.rect(170, 190, 300, 90, 0x000000e0u);
            ui_.frame(170, 190, 300, 90, 0x4c8ef8ffu);
            TextStyle st;
            st.size = 8, st.wrap = true, st.insetX = 10, st.insetY = 10;
            ui_.textBox(msg + "\n\nPress Enter.", {170, 190, 300, 90}, st, 0xc0e0ffffu);
        }
        if (ui_.clicked(threatDlg_ + ".pane.ok") || ui_.keyPressed(SDLK_RETURN) || ui_.keyPressed(SDLK_ESCAPE) ||
            (!ui_.ldl().find(threatDlg_) && ui_.mouseReleased()))
            threatDlg_.clear();
        return;
    }
    // buttons
    ui_.window("back");
    bool gearOk = msn_.forcedChassis.empty();
    if (gearOk) ui_.window("low_gear");
    if (showThreat) {
        ui_.disabled["low_squad.btn"] = !squadScreen;
        ui_.window("low_squad");
    }
    ui_.window("low_launch");
    if (ui_.clicked("back.back") || ui_.keyPressed(SDLK_ESCAPE)) {
        if (app_.audioOk) app_.audio.flushDialog();
        if (mode_ == Mode::Campaign) go(briefingFromSave_ ? Scr::Load : Scr::Pilots);
        else go(Scr::Missions);
    } else if (ui_.clicked("low_gear.btn")) {
        gearSlot_ = 0, gearNotesScroll_ = 0;
        back_ = Scr::Briefing;
        go(Scr::Gear);
    } else if (ui_.clicked("low_squad.btn")) {
        go(Scr::Squad);
    } else if (ui_.clicked("low_launch.btn")) {
        if (msn_.threatMin > 0 && largestThreat > msn_.threatMin) {
            threatDlg_ = "dlg_exceed_gear_max_threat";
            ui_.text[threatDlg_ + ".pane.msg"] = "A gear in your squad has a threat value of " + std::to_string(largestThreat) +
                                                 ". This mission allows at most " + std::to_string(msn_.threatMin) + " per gear.";
        } else if (msn_.threatMax > 0 && totalThreat > msn_.threatMax) {
            threatDlg_ = "dlg_exceed_max_threat";
            ui_.text[threatDlg_ + ".pane.msg"] = "Your squad's threat value is " + std::to_string(totalThreat) + ". This mission allows " +
                                                 std::to_string(msn_.threatMax) + ".";
        } else {
            launch();
        }
    }
}

// ---------------------------------------------------------------- squad detail
void Shell::squad() {
    background(kTrideoArt);
    std::vector<std::string> pool;
    CampaignPilot* p = pilot();
    if (mode_ == Mode::Campaign) pool = msn_.pilots;
    else
        for (auto& pp : data_.pilots) pool.push_back(pp.name);
    if (pool.size() > 10) pool.resize(10);
    int room = std::max(0, msn_.squadMax - 1);
    auto& draft = squadDraft_;
    Threat commanderThreat;
    int totalThreat = slotThreat(user_, commanderThreat) ? commanderThreat.total : 0;
    for (size_t i = 0; i < pool.size(); i++) {
        std::string w = "r_pilot_" + std::to_string(i + 1);
        const Pilot* pp = data_.findPilot(pool[i]);
        bool dead = p && mode_ == Mode::Campaign && std::find(p->lost.begin(), p->lost.end(), pool[i]) != p->lost.end();
        auto it = std::find_if(draft.begin(), draft.end(), [&](const Slot& s) { return s.pilot == pool[i]; });
        Slot shown = it == draft.end() ? defaultSquadSlot(pool[i]) : *it;
        ui_.text[w + ".sw.name"] = pool[i] + (dead ? " (KIA)" : "");
        ui_.text[w + ".sw.chassis"] = slotChassisName(shown);
        ui_.text[w + ".sw.variant"] = slotVariantName(shown);
        Threat threat;
        const bool knownThreat = slotThreat(shown, threat);
        ui_.hidden[w + ".sw.threat"] = !knownThreat;
        if (knownThreat) {
            ui_.text[w + ".sw.threat"] = "Threat = " + std::to_string(threat.total);
            if (it != draft.end()) totalThreat += threat.total;
        }
        ui_.selected[w + ".sw"] = it != draft.end();
        ui_.disabled[w + ".sw"] = dead;
        UiRect r = ui_.window(w);
        if (pp) ui_.image(pp->portrait, r.x + 3, r.y + 3, 65, 58, dead ? 0x606060ffu : 0xffffffffu);
        if (it != draft.end()) {
            std::string n = "r_pilot_s_" + std::to_string(i + 1);
            ui_.text[n + ".sw"] = std::to_string(int(it - draft.begin()) + 1);
            ui_.window(n);
        }
        if (ui_.clicked(w + ".sw") && !dead) {
            bioPilot_ = pool[i], bioScroll_ = 0;
            const UiRect portrait = ui_.rectOf(w + ".sw.image");
            if (!portrait.contains(ui_.mouseX(), ui_.mouseY())) continue;
            bool required = false;
            for (size_t k = 0; k < msn_.pilots.size(); k++)
                if (msn_.pilots[k] == pool[i] && k < msn_.pilotRequired.size() && msn_.pilotRequired[k]) required = true;
            if (it != draft.end() && !required) draft.erase(it);
            else if (it == draft.end() && int(draft.size()) < room) draft.push_back(std::move(shown));
        }
    }
    // biography of the last pilot clicked
    if (bioPilot_.empty() && !draft.empty()) bioPilot_ = draft.front().pilot;
    ui_.window("pilot_bio");
    if (const Pilot* bp = data_.findPilot(bioPilot_)) {
        UiRect br = ui_.rectOf("pilot_bio.display");
        TextStyle st;
        st.size = 7, st.wrap = true, st.insetX = 6, st.insetY = 6;
        ui_.scrollText(bp->bio, {br.x, br.y, 123, br.h}, st, bioScroll_);
    }
    ui_.text["squad_select_threat_total.body"] = "Current Squad Threat = " + std::to_string(totalThreat);
    ui_.window("squad_select_threat_total");
    if (msn_.threatMax > 0) {
        ui_.text["squad_select_threat_max.body"] = "Max Squad Threat = " + std::to_string(msn_.threatMax);
        ui_.window("squad_select_threat_max");
    }
    if (msn_.threatMin > 0) {
        ui_.text["sqds_thrtpgr_max.body"] = "Max Threat Per Gear = " + std::to_string(msn_.threatMin);
        ui_.window("sqds_thrtpgr_max");
    }
    ui_.window("back");
    ui_.window("low_accept_squad");
    if (ui_.clicked("low_accept_squad.btn")) {
        squad_ = std::move(squadDraft_);
        if (p && mode_ == Mode::Campaign) {
            p->squad.clear();
            for (auto& s : squad_) p->squad.push_back(s.pilot);
        }
        go(Scr::Briefing);
    } else if (ui_.clicked("back.back") || ui_.keyPressed(SDLK_ESCAPE)) {
        squadDraft_.clear();
        go(Scr::Briefing);
    }
}

// ---------------------------------------------------------------- gear (chassis / variant)
Shell::Slot& Shell::selectedGearSlot() {
    if (mode_ == Mode::Multi) return mpPlayer_;
    if (mode_ == Mode::Instant) {
        if (gearSlot_ >= 100) return iaEnemies_[size_t(std::clamp(gearSlot_ - 100, 0, 4))];
        return iaSquad_[size_t(std::clamp(gearSlot_, 0, 4))];
    }
    if (gearSlot_ > 0 && size_t(gearSlot_ - 1) < squad_.size()) return squad_[size_t(gearSlot_ - 1)];
    return user_;
}

void Shell::gear() {
    if (mode_ == Mode::Multi && net_.phase() == NetGame::Phase::Lobby && (!net_.poll() || net_.startReceived)) {
        go(Scr::Multi);
        return;
    }
    background(kTrideoArt);
    Slot* s = &gearDraft_;
    // the campaign keeps the registered chassis (variants only); historical and instant action pick freely
    bool chassisFree = mode_ != Mode::Campaign;
    std::vector<std::string> names;
    std::vector<int> idx;
    if (mode_ == Mode::Historical || mode_ == Mode::Training) names.push_back("Mission Gear"), idx.push_back(-1);
    for (auto& c : data_.chassis) names.push_back(c.name), idx.push_back(c.index);
    int cur = int(std::find(idx.begin(), idx.end(), s->chassis) - idx.begin());
    ui_.window("gear_subtitle_chassis");
    ui_.text["gear_subtitle_chassis_btn.sw.btn"] = slotChassisName(*s);
    ui_.disabled["gear_subtitle_chassis_btn.sw.btn"] = !chassisFree;
    ui_.window("gear_subtitle_chassis_btn");
    int pick = dropdown("gear_subtitle_chassis_btn.sw.btn", names, cur, "chassis");
    if (pick >= 0 && chassisFree) {
        s->chassis = idx[size_t(pick)];
        s->selectVariant(defaultVariant(s->chassis));
        gearNotesScroll_ = 0;
    }
    // variant list (hidden training variants excluded)
    std::vector<std::string> vnames;
    std::vector<int> vidx;
    if (s->chassis >= 0 && size_t(s->chassis) < data_.chassis.size()) {
        const auto& v = data_.chassis[size_t(s->chassis)].variants;
        for (size_t i = 0; i < v.size(); i++)
            if (!v[i].hidden || int(i) == s->variant) vnames.push_back(v[i].name), vidx.push_back(int(i));
    }
    ui_.text["gear_title_variant.input"] = slotVariantName(*s);
    ui_.window("gear_title_variant");
    UiRect vin = ui_.rectOf("gear_title_variant.input");
    ui_.image("SBTN026U.TGA", vin.x, vin.y, vin.w, vin.h, 0xffffffffu, "stretch");
    TextStyle vst = ui_.style(ui_.ldl().find("gear_title_variant.input"));
    vst.insetX = 10, vst.vcenter = true;
    ui_.textBox(slotVariantName(*s), vin, vst, vst.color);
    if (ui_.mouseReleased() && vin.contains(ui_.mouseX(), ui_.mouseY()) && !vnames.empty() && !popup_.open) {
        popup_ = Popup{};
        popup_.id = "variant", popup_.anchor = vin, popup_.items = vnames, popup_.open = true;
        popup_.sel = int(std::find(vidx.begin(), vidx.end(), s->variant) - vidx.begin());
        ui_.playSound("general.wav");
    }
    if (popup_.picked >= 0 && popup_.id == "variant") {
        s->selectVariant(vidx[size_t(popup_.picked)]);
        popup_ = Popup{};
    }
    // picture, weapons, description
    const Chassis* ch = s->chassis >= 0 && size_t(s->chassis) < data_.chassis.size() ? &data_.chassis[size_t(s->chassis)] : nullptr;
    ui_.window("gear_image");
    if (ch) ui_.image(ch->picture, 79, 97, 188, 220);
    // weapons: click a mount to refit it with any weapon stock gears carry on that hardpoint
    auto loadout = editableLoadout(*s);
    VarRecord mountConfig;
    if (mode_ != Mode::Training && ch) {
        Slot preview = *s;
        preview.weapons = loadout;
        preview.refit = true;
        slotRecord(preview, mountConfig);
    }
    size_t mountedRow = 0;
    auto wname = [&](int wi) {
        std::string w = wi >= 0 && size_t(wi) < data_.weaponFiles.size() ? data_.weaponFiles[size_t(wi)] : "None";
        return w.substr(0, w.find('.'));
    };
    {
        UiRect hr = ui_.rectOf("gear_hardpoints");
        TextStyle hs;
        hs.font = "eub_____.ttf", hs.size = 8, hs.color = 0x4c8ef8ffu;
        ui_.textBox(s->refit ? "WEAPONS (REFIT)" : "WEAPONS", {hr.x + 10, hr.y, 150, 20}, hs, hs.color);
        TextStyle ws;
        ws.size = 7, ws.color = 0x8cc8ffffu;
        float y = hr.y + 22;
        if (loadout.empty()) {
            const char* loadoutNote = !ch ? "The mission's own gear" : s->refit ? "No weapons mounted" : "Standard loadout";
            ui_.textBox(loadoutNote, {hr.x + 6, y, 160, 14}, ws, ws.color);
            y += 20;
        }
        bool canRefit = ch != nullptr;
        for (size_t k = 0; k < loadout.size(); k++) {
            UiRect er{hr.x + 3, y, 150, 16};
            y += 20;
            GameData::AmmoRange range;
            if (loadout[k].weapon >= 0 && mountedRow < mountConfig.weapons.size())
                range = data_.ammoRange(mountConfig.weapons[mountedRow++], mountConfig.size);
            if (range.maximum > 1) {
                const UiRect ammo{er.x + 100, er.y, 50, er.h};
                er.w = 100;
                const bool ammoHot = ammo.contains(ui_.mouseX(), ui_.mouseY()) && !popup_.open;
                const bool editing = ammoEditor_ && ammoEditor_->row == k;
                ui_.image("SBTN025U.TGA", ammo.x, ammo.y, ammo.w, ammo.h, ammoHot || editing ? 0xc0e0ffffu : 0xffffffffu, "stretch");
                TextStyle amount = ws;
                amount.just = "center", amount.vcenter = true;
                const int rounds = editing ? ammoEditor_->rounds : range.current;
                ui_.textBox("AMMO " + std::to_string(rounds), ammo, amount, ammoHot || editing ? 0xffffffffu : ws.color);
                if (ammoHot && ui_.mouseReleased()) {
                    ammoEditor_ = AmmoEditor{k, range.current, range.current, range.maximum, {}};
                    ui_.playSound("general.wav");
                }
            }
            bool hot = canRefit && er.contains(ui_.mouseX(), ui_.mouseY()) && !popup_.open;
            ui_.image("SBTN025U.TGA", er.x, er.y, er.w, er.h, hot ? 0xc0e0ffffu : 0xffffffffu, "stretch");
            TextStyle w2 = ws;
            w2.vcenter = true, w2.insetX = 4;
            ui_.textBox("HP" + std::to_string(loadout[k].slot) + "  " + wname(loadout[k].weapon), er, w2, hot ? 0xffffffffu : ws.color);
            if (hot && ui_.mouseReleased()) {
                std::vector<int> cand = weaponsForHardpoint(loadout[k].slot);
                VarRecord erec;
                if (slotRecord(*s, erec) && (erec.perks >> 8 & 1)) {  // Easy To Modify: anything stock gears mount anywhere
                    std::set<int> all;
                    for (int hp = 1; hp <= 9; hp++)
                        for (int w : weaponsForHardpoint(hp)) all.insert(w);
                    cand.assign(all.begin(), all.end());
                }
                const int mounted = loadout[k].weapon;
                if (mounted >= 0 && std::find(cand.begin(), cand.end(), mounted) == cand.end()) cand.insert(cand.begin(), mounted);
                if (cand.empty()) continue;
                popup_ = Popup{};
                popup_.id = "wpn" + std::to_string(k), popup_.anchor = er, popup_.open = true;
                for (int wi : cand) popup_.items.push_back(wname(wi));
                if (mounted >= 0) popup_.items.push_back("(remove)");
                const auto selected = std::find(cand.begin(), cand.end(), mounted);
                popup_.sel = selected == cand.end() ? -1 : int(selected - cand.begin());
                refitChoices_ = cand;
                ui_.playSound("general.wav");
            }
        }
        if (popup_.picked >= 0 && popup_.id.rfind("wpn", 0) == 0) {
            size_t k = size_t(atoi(popup_.id.c_str() + 3));
            if (k < loadout.size()) {
                const size_t choice = size_t(popup_.picked);
                const int weapon = choice < refitChoices_.size() ? refitChoices_[choice] : -1;
                if (weapon != loadout[k].weapon) loadout[k].rounds = data_.replacementRounds(weapon, mountConfig.size);
                loadout[k].weapon = weapon;
                s->weapons = std::move(loadout);
                s->refit = s->custom = true;
            }
            popup_ = Popup{};
        }
        if (s->refit) {  // back to the variant's own weapons
            UiRect rr{hr.x + 3, y + 4, 150, 16};
            bool hot = rr.contains(ui_.mouseX(), ui_.mouseY()) && !popup_.open;
            TextStyle w2 = ws;
            w2.vcenter = true, w2.insetX = 4;
            ui_.image("SBTN025U.TGA", rr.x, rr.y, rr.w, rr.h, hot ? 0xc0e0ffffu : 0xa0a0a0ffu, "stretch");
            ui_.textBox("RESTORE STANDARD WEAPONS", rr, w2, hot ? 0xffffffffu : ws.color);
            if (hot && ui_.mouseReleased()) s->refit = false, s->weapons.clear(), ui_.playSound("general.wav");
        }
    }
    if (ch) {
        // statistics from the master gear definition
        Bytes g;
        GearDef d;
        if (masterGear(app_.fs, ch->index, g) && parseGearDef(g.data(), g.size(), d)) {
            static const char* cls[] = {"", "Light", "Medium", "Heavy", "Assault"};
            VarRecord vr, base;
            bool rec = slotRecord(*s, vr);
            if (rec) d.armor = vr.armor, d.sensors = vr.sensors, d.fireControl = vr.fireControl, d.maneuverability = vr.maneuver;
            bool haveBase = s->variant >= 0 && size_t(s->variant) < ch->variants.size() && data_.variantRecord(ch->variants[size_t(s->variant)].file, base);
            ui_.image("SDBX003X.TGA", 470, 97);
            TextStyle hs;
            hs.font = "eub_____.ttf", hs.size = 8, hs.color = 0x4c8ef8ffu, hs.just = "center";
            ui_.textBox(s->restat ? "STRUCTURE*" : "STRUCTURE", {470, 103, 88, 16}, hs, hs.color);
            TextStyle ss;
            ss.size = 7, ss.color = 0x8cc8ffffu;
            char buf[64];
            float y = 124;
            auto line = [&](const std::string& t) {
                ui_.textBox(t, {476, y, 82, 12}, ss, ss.color);
                y += 13;
            };
            line(std::string("Class: ") + cls[std::clamp(ch->weightClass, 0, 4)]);
            // structure ratings with - / + (gear lab structure page): ranges from SNSRRTBL / FCRATTBL / MNVRTABL;
            // armour within 5 of the variant's own
            struct Stat { const char* name; int* v; int lo, hi; bool sign; };
            Stat stats[] = {{"Armor", &vr.armor, std::max(1, base.armor - 5), base.armor + 5, false},
                            {"Sensors", &vr.sensors, -5, 5, true},
                            {"Fire ctl", &vr.fireControl, -5, 3, true},
                            {"Maneuver", &vr.maneuver, -3, 3, true}};
            for (auto& st : stats) {
                snprintf(buf, sizeof buf, st.sign ? "%s: %+d" : "%s: %d", st.name, *st.v);
                ui_.textBox(buf, {476, y, 60, 12}, ss, ss.color);
                if (rec && haveBase && mode_ != Mode::Training) {
                    for (int k = 0; k < 2; k++) {
                        UiRect br{536.f + float(k) * 11.f, y, 10, 11};
                        bool hot = br.contains(ui_.mouseX(), ui_.mouseY()) && !popup_.open;
                        ui_.rect(br.x, br.y, br.w, br.h, hot ? 0x2a64c0ffu : 0x10306080u);
                        TextStyle bs = ss;
                        bs.just = "center", bs.vcenter = true;
                        ui_.textBox(k ? "+" : "-", br, bs, 0xffffffffu);
                        if (hot && ui_.mouseReleased()) {
                            int nv = std::clamp(*st.v + (k ? 1 : -1), st.lo, st.hi);
                            if (nv != *st.v) {
                                if (!s->restat) s->rec = base, s->restat = true;
                                *st.v = nv;
                                s->rec.armor = vr.armor, s->rec.sensors = vr.sensors, s->rec.fireControl = vr.fireControl,
                                s->rec.maneuver = vr.maneuver, s->rec.perks = vr.perks, s->rec.flaws = vr.flaws;
                                s->custom = true;
                                ui_.playSound("general.wav");
                            }
                        }
                    }
                }
                y += 13;
            }
            snprintf(buf, sizeof buf, "Walk: %.0f km/h", d.maxWalkSpeed * 3.6f);
            line(buf);
            snprintf(buf, sizeof buf, "Run: %.0f km/h", d.maxRunSpeed * 3.6f);
            line(buf);
            auto openPerkEditor = [&](const VarRecord& record, UiRect anchor, int selection, int scroll) {
                popup_ = Popup{};
                popup_.id = "perk", popup_.anchor = anchor, popup_.open = true, popup_.sel = selection, popup_.scroll = scroll;
                perkChoices_.clear();
                const auto& fields = GameData::perkFields();
                for (size_t i = 0; i < fields.size(); i++) {
                    const auto& field = fields[i];
                    // The original Gear Lab treats manipulator arms as part of the chassis.
                    if (field.id == GameData::kManipulatorArmPerk) continue;
                    const uint32_t word = field.word ? record.flaws : record.perks;
                    const int maxLevel = (1 << field.width) - 1;
                    const int level = int(word >> field.shift) & maxLevel;
                    std::string label = (field.id >= 35 ? "[F] " : "[P] ") + data_.perkLabel(field.id);
                    if (field.width > 1) label += "  " + std::to_string(level) + "/" + std::to_string(maxLevel);
                    else label += level ? "  ON" : "  -";
                    popup_.items.push_back(label);
                    perkChoices_.push_back(int(i));
                }
            };
            if (rec && haveBase && mode_ != Mode::Training) {
                y += 6;
                UiRect pr{474, y, 80, 14};
                bool hot = pr.contains(ui_.mouseX(), ui_.mouseY()) && !popup_.open;
                ui_.image("SBTN025U.TGA", pr.x, pr.y, pr.w, pr.h, hot ? 0xc0e0ffffu : 0xffffffffu, "stretch");
                TextStyle bs = ss;
                bs.just = "center", bs.vcenter = true;
                ui_.textBox("PERKS & FLAWS", pr, bs, hot ? 0xffffffffu : ss.color);
                if (hot && ui_.mouseReleased()) {
                    openPerkEditor(vr, pr, -1, 0);
                    ui_.playSound("general.wav");
                }
                y += 18;
                if (s->restat) {
                    UiRect rr{474, y, 80, 14};
                    bool h2 = rr.contains(ui_.mouseX(), ui_.mouseY()) && !popup_.open;
                    ui_.image("SBTN025U.TGA", rr.x, rr.y, rr.w, rr.h, h2 ? 0xc0e0ffffu : 0xa0a0a0ffu, "stretch");
                    ui_.textBox("RESTORE", rr, bs, h2 ? 0xffffffffu : ss.color);
                    if (h2 && ui_.mouseReleased()) s->restat = false, ui_.playSound("general.wav");
                }
            }
            if (popup_.picked >= 0 && popup_.id == "perk" && rec) {
                const auto& field = GameData::perkFields()[size_t(perkChoices_[size_t(popup_.picked)])];
                if (!s->restat) s->rec = vr, s->restat = true;
                uint32_t& word = field.word ? s->rec.flaws : s->rec.perks;
                const uint32_t maxLevel = (1u << field.width) - 1;
                const uint32_t mask = maxLevel << field.shift;
                const uint32_t level = ((word >> field.shift) + 1u) & maxLevel;
                word = (word & ~mask) | (level << field.shift);
                s->custom = true;
                VarRecord updated;
                slotRecord(*s, updated);
                openPerkEditor(updated, popup_.anchor, popup_.picked, popup_.scroll);
            }
        }
        ui_.window("gear_notes_general_title");
        UiRect nr = ui_.rectOf("gear_notes_general");
        ui_.image("SDBX011X.TGA", nr.x, nr.y);
        TextStyle st;
        st.size = 7, st.wrap = true, st.insetX = 6, st.insetY = 4;
        std::string notes = ch->description;
        VarRecord pr;
        if (slotRecord(*s, pr)) {
            std::vector<std::string> pk, fl;
            data_.perksAndFlaws(pr, pk, fl);
            if (!pk.empty()) notes += "\n\nPERKS: " + join(pk, ',');
            if (!fl.empty()) notes += "\n\nFLAWS: " + join(fl, ',');
        }
        ui_.scrollText(notes, {nr.x, nr.y, 174, nr.h}, st, gearNotesScroll_);
    }
    {
        Threat t;
        bool knownThreat;
        if (ammoEditor_ && ammoEditor_->row < loadout.size() && ammoEditor_->rounds != ammoEditor_->initial) {
            Slot preview = *s;
            preview.refit = true;
            preview.weapons = loadout;
            preview.weapons[ammoEditor_->row].rounds = ammoEditor_->rounds;
            knownThreat = slotThreat(preview, t);
        } else knownThreat = slotThreat(*s, t);
        if (knownThreat) {
            ui_.text["gear_threat.total_val"] = std::to_string(t.total);
            ui_.text["gear_threat.offensive_val"] = std::to_string(t.offensive);
            ui_.text["gear_threat.defensive_val"] = std::to_string(t.defensive);
            ui_.text["gear_threat.misc_val"] = std::to_string(t.misc);
            ui_.window("gear_threat");
            if (msn_.threatMin > 0 && mode_ != Mode::Instant && mode_ != Mode::Multi && t.total > msn_.threatMin) {  // over the mission's per-gear limit
                UiRect tr = ui_.rectOf("gear_threat");
                TextStyle ws;
                ws.size = 7, ws.color = 0xff6060ffu;
                ui_.textBox("Over the mission limit of " + std::to_string(msn_.threatMin), {tr.x, tr.y + tr.h + 2, 200, 14}, ws, ws.color);
            }
        }
    }
    ui_.window("back");
    ui_.window("low_accept_gear");
    const bool accept = ui_.clicked("low_accept_gear.btn");
    if (accept || ui_.clicked("back.back") || (!popup_.open && ui_.keyPressed(SDLK_ESCAPE))) {
        if (accept) {
            selectedGearSlot() = std::move(gearDraft_);
            if (mode_ == Mode::Campaign && gearSlot_ == 0)
                if (CampaignPilot* p = pilot()) p->variant = slotVariantName(user_), p->refit = refitString(user_), p->restat = restatString(user_);
            if (back_ == Scr::Multi) net_.setMyGear(mpGear());
        }
        go(back_ == Scr::Instant ? Scr::Instant : back_ == Scr::Multi ? Scr::Multi : Scr::Briefing);
    }
}

// ---------------------------------------------------------------- launch / debrief
void Shell::launch() {
    MissionSetup setup;
    if (mode_ == Mode::Instant) {
        saveInstantSetup();
        setup.mission = data_.iaMaps.empty() ? "D01" : data_.iaMaps[size_t(std::clamp(iaMap_, 0, int(data_.iaMaps.size()) - 1))];
        setup.player = gearChoice(iaSquad_[0]);
        for (size_t i = 1; i < iaSquad_.size(); i++)
            if (iaSquad_[i].used) setup.squad.push_back({iaSquad_[i].pilot, gearChoice(iaSquad_[i])});
        for (auto& e : iaEnemies_)
            if (e.used) setup.enemies.push_back({e.pilot, gearChoice(e)});
        if (setup.enemies.empty()) setup.enemies.push_back({iaEnemies_[0].pilot, gearChoice(iaEnemies_[0])});
        setup.waves = std::max(1, iaWaves_);
    } else {
        setup.mission = msn_.id;
        setup.title = msn_.title.empty() || msn_.title == "TEMP TITLE" ? missionName(msn_) : msn_.title;
        if (mode_ == Mode::Campaign || mode_ == Mode::Historical || user_.custom || !msn_.forcedChassis.empty()) {
            setup.player = gearChoice(user_);
        }
        for (auto& s : squad_) setup.squad.push_back({s.pilot, gearChoice(s)});
        if (mode_ == Mode::Campaign) autosave('L');
    }
    if (CampaignPilot* p = pilot(); p && mode_ == Mode::Campaign) setup.difficulty = p->difficulty;
    if (mode_ != Mode::Instant) setup.space = msn_.space;
    if (app_.audioOk) app_.audio.stopAll();
    SDL_Log("launch %s: chassis %d, %zu squad mates, %zu enemies x %d waves", setup.mission.c_str(), setup.player.chassis, setup.squad.size(),
            setup.enemies.size(), setup.waves);
    ui_.end();  // drop this frame's overlay
    int firstTex = app_.r.textureCount();
    result_ = runMission(app_, setup);
    shellHum_.reset();  // the mission stopped the shell's loops
    ui_.forgetTextures(firstTex);
    haveResult_ = true;
    if (result_.outcome == MissionResult::Quit || app_.quit) {
        quit_ = true;
        return;
    }
    if (result_.outcome == MissionResult::Error) SDL_Log("mission %s failed to load: %s", setup.mission.c_str(), result_.error.c_str());
    if (CampaignPilot* p = pilot(); p && mode_ == Mode::Campaign && result_.outcome != MissionResult::Error) {
        p->sorties++;
        p->kills += result_.kills, p->shots += result_.shots, p->hits += result_.hits;
        if (result_.playerDestroyed) p->deaths++;
        if (result_.outcome == MissionResult::Success || result_.outcome == MissionResult::Alternate) {
            for (auto& l : result_.squadLost)
                if (std::find(p->lost.begin(), p->lost.end(), l) == p->lost.end()) p->lost.push_back(l);
            const std::string next = campaignDestination();
            p->mission = next.empty() || lower(next) == "end" ? kCampaignStart : next;
            autosave('R', p->mission);
        } else {
            saveRoster();
        }
    }
    const bool returnToSetup = mode_ == Mode::Instant &&
        (result_.outcome == MissionResult::Failure || result_.outcome == MissionResult::Aborted);
    go(returnToSetup ? Scr::Instant : Scr::Debrief);
    ui_.begin(app_.r.width(), app_.r.height());
}

void Shell::debrief() {
    background(kTrideoArt);
    const MissionResult& r = result_;
    bool missionList = mode_ == Mode::Historical || mode_ == Mode::Training;
    std::string text;
    bool won = r.outcome == MissionResult::Success, alt = r.outcome == MissionResult::Alternate;
    if (r.outcome == MissionResult::Error) {
        text = "The mission could not be loaded:\n" + r.error;
    } else if (mode_ == Mode::Multi) {
        text = (won ? "You won the match.\n\n" : alt ? "The match was a draw.\n\n" :
                r.outcome == MissionResult::Aborted ? "You left the match.\n\n" : "Match over.\n\n") + mpScores_;
    } else if (mode_ == Mode::Instant) {
        text = won ? "All enemy waves destroyed." : r.outcome == MissionResult::Aborted ? "Mission aborted." : "Your squad was defeated.";
    } else {
        text = won ? msn_.success : alt ? msn_.alternate : msn_.failure;
        if (r.outcome == MissionResult::Aborted && (!missionList || text.empty())) text = "Mission aborted.";
    }
    if (!missionList && !r.squadLost.empty()) text += "\n\nLost in action: " + join(r.squadLost, ',');
    {
        TextStyle ts = ui_.style(ui_.ldl().find("dbrf_title.title"));
        ts.vcenter = false;
        UiRect tr = ui_.rectOf("dbrf_title");
        const char* head = missionList || mode_ == Mode::Campaign || alt ? "DEBRIEFING" : won ? "MISSION SUCCESSFUL"
                           : r.outcome == MissionResult::Aborted ? "MISSION ABORTED" : "MISSION FAILED";
        ui_.textBox(head, {tr.x, tr.y - 4, 300, 18}, ts, ts.color);
    }
    UiRect br = ui_.rectOf("dbrf_body");
    ui_.image("SDBX020X.TGA", br.x, br.y);
    TextStyle st;
    st.size = 7, st.wrap = true, st.insetX = 10, st.insetY = 8;
    ui_.scrollText(text, {br.x, br.y, 300, br.h}, st, briefScroll_);
    if (missionList) {
        ui_.window("low_dbrf_continue");
        if (ui_.clicked("low_dbrf_continue.btn")) {
            listSel_ = listScroll_ = 0;
            go(Scr::Missions);
        }
        return;
    }
    char buf[32];
    ui_.text["dbrf_stats.bg.kills_val"] = std::to_string(r.kills);
    if (mode_ == Mode::Campaign) {
        const double accuracy = r.shots > 0 ? 100.0 * std::clamp(r.hits, 0, r.shots) / r.shots : 0.0;
        snprintf(buf, sizeof buf, "%.2f%%", accuracy);
    } else {
        snprintf(buf, sizeof buf, "%d%%", r.shots ? int(100.f * float(std::min(r.hits, r.shots)) / float(r.shots)) : 0);
    }
    ui_.text["dbrf_stats.bg.acc_val"] = buf;
    const bool playerCasualty = mode_ == Mode::Campaign && r.playerDestroyed;
    ui_.text["dbrf_stats.bg.cas_val"] = std::to_string(r.squadLost.size() + (playerCasualty ? 1 : 0));
    ui_.text["dbrf_stats.bg.inj_val"] = hhmmss(r.time);
    ui_.text["dbrf_stats.bg.injuries"] = "TIME";
    ui_.window("dbrf_stats");
    ui_.window("low_dbrf_main");
    bool progress = mode_ == Mode::Campaign && (won || alt);
    if (progress) ui_.window("low_dbrf_continue");
    else ui_.window("low_dbrf_replay");
    if (ui_.clicked("low_dbrf_main.btn")) {
        go(mode_ == Mode::Campaign ? Scr::Pilots : mode_ == Mode::Instant ? Scr::Instant : mode_ == Mode::Multi ? Scr::Multi : Scr::Missions);
    } else if (ui_.clicked("low_dbrf_replay.btn")) {
        if (mode_ == Mode::Instant) launch();
        else if (mode_ == Mode::Multi) go(Scr::Multi);
        else go(Scr::Briefing);
    } else if (ui_.clicked("low_dbrf_continue.btn") && progress) {
        const std::string next = campaignDestination();
        if (lower(next) == "end" || next.empty()) {
            if (won) queueMovie(msn_.outroMovie);
            creditScroll_ = 0, creditT_ = 0;
            go(Scr::Credits);
        } else {
            if (won) queueMovie(msn_.outroMovie);
            if (openMission(next)) {
                go(Scr::Briefing);
                queueMovie(msn_.introMovie);
            }
        }
    }
}


// ---------------------------------------------------------------- multiplayer (the port's own LAN / internet play)
NetGear Shell::mpGear() const {
    GearChoice g = gearChoice(mpPlayer_);
    NetGear n;
    n.chassis = g.chassis, n.weapons = g.weapons, n.armor = g.armor, n.fireControl = g.fireControl;
    n.hasSystems = g.hasSystems, n.sensors = g.sensors, n.maneuver = g.maneuver, n.perks = g.perks, n.flaws = g.flaws;
    n.hasLoadout = g.hasLoadout;
    n.startingAmmo = std::move(g.startingAmmo);
    return n;
}

void Shell::multiplayer() {
    background(kTacticalArt);
    title("MULTIPLAYER");
    if (mpName_.empty()) mpName_ = pilot() ? pilot()->name : "Commander";
    auto arenaMode = [](NetGame::Mode mode) -> uint32_t {
        if (NetGame::isDuel(mode)) return Mission::Duelist;
        if (mode == NetGame::Mode::Beacon) return Mission::Beacon;
        if (mode == NetGame::Mode::CaptureFlag) return Mission::CaptureFlag;
        if (mode == NetGame::Mode::Strategic) return Mission::Strategic;
        return Mission::Deathmatch;
    };
    auto selectArena = [&] {
        const uint32_t mask = arenaMode(mpMode_);
        if (mpArena_ >= 0 && size_t(mpArena_) < mpArenas_.size() && (mpArenas_[size_t(mpArena_)].modes & mask)) return;
        const auto first = std::find_if(mpArenas_.begin(), mpArenas_.end(), [&](const auto& a) { return a.modes & mask; });
        mpArena_ = first == mpArenas_.end() ? -1 : int(first - mpArenas_.begin());
    };
    if (!mpArenasLoaded_) {
        mpArenasLoaded_ = true;
        for (const auto& path : app_.fs.looseFiles("mission", "ann")) {
            Bytes bytes;
            Mission mission;
            if (!app_.fs.read(path, bytes) || !loadMission(bytes, mission) || mission.multiplayerModes == 0) continue;
            std::string id = upper(basename(path));
            id.resize(id.size() - 4);
            mpArenas_.push_back({id, mission.title.empty() ? id : mission.title, mission.multiplayerModes});
        }
        selectArena();
    }
    TextStyle st, hs, ss;
    st.size = 8, st.insetX = 6, st.vcenter = true;
    hs.font = "eub_____.ttf", hs.size = 8, hs.color = 0x4c8ef8ffu;
    ss.size = 7, ss.color = 0x8cc8ffffu, ss.wrap = true;
    auto button = [&](const std::string& label, UiRect r, bool enabled = true) {
        bool hot = enabled && r.contains(ui_.mouseX(), ui_.mouseY()) && !popup_.open;
        ui_.image("SBTN025U.TGA", r.x, r.y, r.w, r.h, !enabled ? 0x606060ffu : hot ? 0xc0e0ffffu : 0xffffffffu, "stretch");
        TextStyle b = st;
        b.font = "eub_____.ttf", b.just = "center", b.insetX = 0;
        ui_.textBox(label, r, b, !enabled ? 0x6080a0ffu : hot ? 0xffffffffu : 0x8cc8ffffu);
        if (hot && ui_.mouseReleased()) {
            ui_.playSound("general.wav");
            return true;
        }
        return false;
    };
    auto field = [&](const std::string& label, std::string& value, UiRect r, int id, bool enabled, size_t maxLength = 40) {
        ui_.textBox(label, {r.x, r.y - 14, r.w, 12}, hs, hs.color);
        ui_.rect(r.x, r.y, r.w, r.h, 0x00081890u);
        ui_.frame(r.x, r.y, r.w, r.h, mpField_ == id && enabled ? 0x8cc8ffffu : 0x3a6eb0ffu);
        if (enabled && ui_.mouseReleased() && r.contains(ui_.mouseX(), ui_.mouseY())) mpField_ = id;
        if (enabled) return ui_.textField(value, r, st, maxLength, mpField_ == id);
        ui_.textBox(value, r, st, 0x8cc8ffffu);
        return false;
    };
    bool idle = net_.phase() == NetGame::Phase::Idle;
    if (!idle && !net_.poll()) {
        std::string why = net_.status;
        net_.stop();
        net_.status = why;
    }
    idle = net_.phase() == NetGame::Phase::Idle;
    auto configureHost = [&] {
        if (!net_.isHost()) return;
        net_.mode = mpMode_;
        net_.setCapacity(mpPlayerLimit_);
        net_.setGameName(mpGameName_);
        if (mpArena_ >= 0) net_.arena = mpArenas_[size_t(mpArena_)].id;
        net_.fragLimit = mpFrags_;
        net_.timeLimit = 60 * (mpMode_ == NetGame::Mode::DuelTimed ? mpDuelMinutes_ :
                              NetGame::isDuel(mpMode_) ? mpSuddenDuelMinutes_ : mpMinutes_);
        net_.beaconLimit = mpMode_ == NetGame::Mode::CaptureFlag ? mpFlagLimit_ : mpBeaconLimit_;
        net_.captureLimit = mpCaptureLimit_;
        net_.livesLimit = mpLivesLimit_;
        net_.friendlyFire = mpFriendlyFire_;
    };
    // left: who you are and where to connect
    field("PILOT NAME", mpName_, {40, 90, 220, 18}, 0, idle);
    field("HOST ADDRESS (JOIN)", mpAddr_, {40, 135, 220, 18}, 1, idle);
    if (idle || net_.isHost()) field("GAME NAME", mpGameName_, {300, 58, 220, 18}, 3, true);
    else {
        std::string title = net_.gameName();
        if (title.empty() && !net_.players().empty()) title = net_.players().front().name;
        field("GAME NAME", title, {300, 58, 220, 18}, 3, false);
    }
    {
        Slot& me = mpPlayer_;
        ui_.textBox("YOUR GEAR", {40, 168, 220, 12}, hs, hs.color);
        Threat t;
        std::string g = slotChassisName(me) + " / " + slotVariantName(me);
        if (slotThreat(me, t)) g += "  (threat " + std::to_string(t.total) + ")";
        ui_.textBox(g, {40, 182, 220, 14}, st, 0x8cc8ffffu);
        if (button("MODIFY GEAR", {40, 200, 140, 18}, idle || net_.phase() == NetGame::Phase::Lobby))
            gearSlot_ = 0, gearNotesScroll_ = 0, back_ = Scr::Multi, go(Scr::Gear);
    }
    if (idle) {
        if (button("HOST GAME", {40, 240, 140, 20}, mpArena_ >= 0)) {
            mpDiscovery_.stop();
            if (net_.host(mpName_, mpGear())) configureHost();
        }
        if (button("JOIN GAME", {40, 266, 140, 20})) {
            mpDiscovery_.stop();
            net_.join(mpAddr_, mpName_, mpGear());
        }
        mpDiscovery_.poll();
        const UiRect lanButton{40, 300, 220, 20};
        const auto& games = mpDiscovery_.games();
        const bool scanning = mpDiscovery_.active();
        const std::string label = !scanning ? "FIND LAN GAMES" : games.empty() ? "SEARCHING FOR LAN GAMES" :
                                  "LAN GAMES (" + std::to_string(games.size()) + ")";
        if (button(label, lanButton, !scanning || !games.empty())) {
            if (!scanning) {
                if (!mpDiscovery_.start()) net_.status = "Could not search for LAN games.";
            } else {
                popup_ = Popup{};
                popup_.id = "mplan", popup_.anchor = lanButton, popup_.open = true;
                mpLanAddresses_.clear();
                for (const auto& game : games) {
                    popup_.items.push_back(game.name + " / " + game.arena + "  " + std::to_string(game.players) + "/" +
                                           std::to_string(game.capacity));
                    mpLanAddresses_.push_back(game.address);
                }
            }
        }
        if (popup_.id == "mplan" && popup_.picked >= 0 && size_t(popup_.picked) < mpLanAddresses_.size()) {
            mpAddr_ = mpLanAddresses_[size_t(popup_.picked)];
            net_.status = "Host selected. Choose Join Game.";
            popup_ = Popup{};
        }
    } else if (button("LEAVE", {40, 240, 140, 20})) {
        net_.stop();
        net_.status = "Left the game.";
        mpChatDraft_.clear();
    }
    // match settings (the host's; joined players see them)
    {
        float x = 300, y = 90;
        ui_.textBox("ARENA", {x, y - 14, 200, 12}, hs, hs.color);
        const bool canSet = idle || net_.isHost();
        int arena = mpArena_;
        if (!canSet) {
            const auto selected = std::find_if(mpArenas_.begin(), mpArenas_.end(), [&](const auto& a) { return a.id == upper(net_.arena); });
            arena = selected == mpArenas_.end() ? -1 : int(selected - mpArenas_.begin());
        }
        const std::string arenaName = arena >= 0 ? mpArenas_[size_t(arena)].name : canSet ? "NO ARENAS" : net_.arena;
        const auto matchMode = canSet ? mpMode_ : net_.mode;
        const bool objectiveMode = NetGame::hasFlags(matchMode);
        const bool ctfMode = matchMode == NetGame::Mode::CaptureFlag;
        const bool strategicMode = matchMode == NetGame::Mode::Strategic;
        const bool teamMode = ctfMode || strategicMode;
        const UiRect ar{x, y, 220, 18};
        if (button(arenaName, ar, canSet && arena >= 0)) {
            popup_ = Popup{};
            popup_.id = "mparena", popup_.anchor = ar, popup_.open = true;
            mpArenaChoices_.clear();
            const uint32_t mask = arenaMode(matchMode);
            for (size_t i = 0; i < mpArenas_.size(); ++i) {
                if (!(mpArenas_[i].modes & mask)) continue;
                if (int(i) == arena) popup_.sel = int(mpArenaChoices_.size());
                mpArenaChoices_.push_back(int(i));
                popup_.items.push_back(mpArenas_[i].name);
            }
        }
        if (popup_.picked >= 0 && popup_.id == "mparena") {
            mpArena_ = mpArenaChoices_[size_t(popup_.picked)];
            configureHost();
            popup_ = Popup{};
        }
        if (button(NetGame::modeName(matchMode), {x, y + 72, 220, 18}, canSet)) {
            mpMode_ = NetGame::Mode((int(mpMode_) + 1) % (int(NetGame::Mode::Strategic) + 1));
            selectArena();
            configureHost();
        }
        char b[64];
        int& setupMinutes = matchMode == NetGame::Mode::DuelTimed ? mpDuelMinutes_ :
                            NetGame::isDuel(matchMode) ? mpSuddenDuelMinutes_ : mpMinutes_;
        const int frags = canSet ? mpFrags_ : net_.fragLimit, mins = canSet ? setupMinutes : net_.timeLimit / 60;
        if (!NetGame::isDuel(matchMode)) {
            const int seats = canSet ? mpPlayerLimit_ : net_.capacity();
            ui_.textBox("MAX PLAYERS " + std::to_string(seats), {x + 206, y + 26, 100, 18}, st, 0x8cc8ffffu);
            const int minimum = std::max(2, int(net_.players().size()));
            if (button("-", {x + 213, y + 48, 20, 18}, canSet && seats > minimum)) --mpPlayerLimit_;
            if (button("+", {x + 237, y + 48, 20, 18}, canSet && seats < NetGame::kMaxPlayers)) ++mpPlayerLimit_;
        }
        if (!NetGame::isDuel(matchMode) && !ctfMode) {
            snprintf(b, sizeof b, "KILL LIMIT: %s", frags == 0 ? "UNLIMITED" : std::to_string(frags).c_str());
            ui_.textBox(b, {x, y + 26, 140, 18}, st, 0x8cc8ffffu);
        }
        if (ctfMode) {
            const int captures = canSet ? mpCaptureLimit_ : net_.captureLimit;
            ui_.textBox("CAPTURE LIMIT: " + (captures > 0 ? std::to_string(captures) : "UNLIMITED"), {x, y + 26, 140, 18}, st, 0x8cc8ffffu);
        }
        snprintf(b, sizeof b, "TIME LIMIT: %s", mins == 0 ? "UNLIMITED" : (std::to_string(mins) + " MIN").c_str());
        ui_.textBox(b, {x, y + 48, 140, 18}, st, 0x8cc8ffffu);
        int& setupScore = ctfMode ? mpFlagLimit_ : mpBeaconLimit_;
        if (objectiveMode) {
            const int limit = canSet ? setupScore : net_.beaconLimit;
            ui_.textBox("WINNING SCORE: " + std::to_string(limit), {x, y + 94, 140, 18}, st, 0x8cc8ffffu);
        }
        if (strategicMode) {
            const int lives = canSet ? mpLivesLimit_ : net_.livesLimit;
            ui_.textBox("LIVES: " + (lives > 0 ? std::to_string(lives) : "UNLIMITED"), {x, y + 94, 140, 18}, st, 0x8cc8ffffu);
        }
        if (teamMode) {
            const bool friendly = canSet ? mpFriendlyFire_ : net_.friendlyFire;
            if (button(friendly ? "FRIENDLY FIRE ON" : "FRIENDLY FIRE OFF", {x + 220, y + 94, 85, 18}, canSet)) mpFriendlyFire_ = !mpFriendlyFire_;
            if (!idle) {
                const int preferred = net_.preferredTeam();
                const std::string choice = preferred < 0 ? "TEAM AUTO" : "TEAM " + std::to_string(preferred + 1);
                if (button(choice, {40, 266, 140, 20}, net_.myId() >= 0)) net_.setPreferredTeam(preferred == 1 ? -1 : preferred + 1);
            }
        }
        if (canSet) {
            if (!NetGame::isDuel(matchMode)) {
                int& limit = ctfMode ? mpCaptureLimit_ : mpFrags_;
                if (button("-", {x + 150, y + 26, 20, 18})) limit = std::max(0, limit - 1);
                if (button("+", {x + 174, y + 26, 20, 18})) limit = std::min(20, limit + 1);
            }
            const int minMinutes = matchMode == NetGame::Mode::DuelTimed ? 5 : 0;
            if (button("-", {x + 150, y + 48, 20, 18})) setupMinutes = std::max(minMinutes, setupMinutes - 5);
            if (button("+", {x + 174, y + 48, 20, 18})) setupMinutes = std::min(30, setupMinutes + 5);
            if (objectiveMode) {
                const int step = ctfMode ? 25 : 5;
                if (button("-", {x + 150, y + 94, 20, 18})) setupScore = std::max(step, setupScore - step);
                if (button("+", {x + 174, y + 94, 20, 18})) setupScore = std::min(ctfMode ? 1000 : 100, setupScore + step);
            }
            if (strategicMode) {
                if (button("-", {x + 150, y + 94, 20, 18})) mpLivesLimit_ = std::max(0, mpLivesLimit_ - 1);
                if (button("+", {x + 174, y + 94, 20, 18})) mpLivesLimit_ = std::min(10, mpLivesLimit_ + 1);
            }
            configureHost();
        }
        // players
        y += objectiveMode || strategicMode ? 116 : 104;
        ui_.textBox("PLAYERS", {x, y, 200, 12}, hs, hs.color);
        y += 16;
        ui_.rect(x, y, 300, 140, 0x00081870u);
        ui_.frame(x, y, 300, 140, 0x3a6eb0ffu);
        float py = y + 4;
        for (auto& p : net_.players()) {
            std::string chn = p.gear.chassis >= 0 && size_t(p.gear.chassis) < data_.chassis.size() ? data_.chassis[size_t(p.gear.chassis)].name : "?";
            std::string team;
            if (teamMode && p.team >= 0) team = "T" + std::to_string(p.team + 1) + "  ";
            ui_.textBox(team + (p.id == 0 ? "[HOST] " : "") + p.name + "  -  " + chn, {x + 4, py, 292, 13}, st,
                        p.id == net_.myId() ? 0xffffffffu : 0x8cc8ffffu);
            py += 13;
        }
        if (net_.players().empty()) ui_.textBox(idle ? "Host a game, or join one by address." : "Waiting...", {x + 4, py, 292, 15}, st, 0x6080a0ffu);
        ui_.textBox(net_.status, {x, y + 146, 300, 40}, ss, ss.color);
        if (!idle && net_.phase() == NetGame::Phase::Lobby) {
            if (teamMode && button(mpTeamChat_ ? "CHAT TO TEAM" : "CHAT TO ALL", {40, 288, 140, 16})) mpTeamChat_ = !mpTeamChat_;
            const auto& chat = net_.chat();
            const size_t first = chat.size() > 4 ? chat.size() - 4 : 0;
            float lineY = 309;
            for (size_t i = first; i < chat.size(); ++i, lineY += 14) {
                const auto& message = chat[i];
                ui_.textBox((message.team ? "[Team] " : "") + message.name + "  " + message.text,
                            {40, lineY, 230, 14}, st, message.team ? 0x8aefa1ffu : 0x8cc8ffffu);
            }
            const bool canChat = net_.myId() >= 0;
            const bool enter = field("LOBBY CHAT", mpChatDraft_, {40, 386, 170, 18}, 2, canChat, 120);
            if ((button("SEND", {216, 386, 52, 18}, canChat) || enter) && net_.sendChat(mpChatDraft_, teamMode && mpTeamChat_))
                mpChatDraft_.clear();
        }
    }
    if (net_.isHost() && button("START MATCH", {460, 420, 150, 24}, mpArena_ >= 0 && net_.players().size() >= 2 && net_.canStart())) net_.start();
    if (button("BACK", {30, 420, 120, 24}) || (ui_.keyPressed(SDLK_ESCAPE) && !popup_.open)) {
        net_.stop();
        mode_ = Mode::Campaign;
        go(Scr::Main);
        return;
    }
    if (ui_.keyPressed(SDLK_TAB)) mpField_ = idle ? (mpField_ == 0 ? 1 : mpField_ == 1 ? 3 : 0) :
                                                       net_.isHost() && mpField_ == 2 ? 3 : 2;
    if (net_.startReceived && net_.phase() == NetGame::Phase::Playing) {
        MissionSetup setup;
        setup.mission = net_.arena;
        if (const NetPlayer* self = net_.player(net_.myId())) {
            const NetGear& gear = self->gear;
            setup.player = {gear.chassis, gear.weapons, gear.armor, gear.fireControl, gear.hasSystems,
                            gear.sensors, gear.maneuver, gear.perks, gear.flaws};
            setup.player.hasLoadout = gear.hasLoadout;
            setup.player.startingAmmo = gear.startingAmmo;
        }
        setup.net = &net_;
        if (app_.win) SDL_StopTextInput(app_.win);
        ui_.end();
        int firstTex = app_.r.textureCount();
        SDL_Log("network match on %s with %zu players", setup.mission.c_str(), net_.players().size());
        result_ = runMission(app_, setup);
        shellHum_.reset();
        ui_.forgetTextures(firstTex);
        haveResult_ = true;
        std::string scores;
        std::vector<NetPlayer> ps = net_.players();
        const bool ctfMode = net_.mode == NetGame::Mode::CaptureFlag;
        const bool objectiveMode = NetGame::hasFlags(net_.mode);
        if (ctfMode) {
            for (int team = 0; team < 2; ++team)
                scores += "Team " + std::to_string(team + 1) + ": " + std::to_string(net_.teamScore(team)) + " points, " +
                          std::to_string(net_.teamCaptures(team)) + " captures\n";
        }
        std::stable_sort(ps.begin(), ps.end(), [&](const NetPlayer& a, const NetPlayer& b) {
            return objectiveMode ? a.beaconScore > b.beaconScore : a.kills > b.kills;
        });
        for (auto& p : ps) {
            if (NetGame::hasTeams(net_.mode)) scores += "T" + std::to_string(p.team + 1) + "  ";
            scores += p.name + ": " + std::to_string(p.kills) + " kills, " + std::to_string(p.deaths) + " deaths";
            scores += ", " + std::to_string(p.hits) + "/" + std::to_string(p.shots) + " hits/shots";
            if (objectiveMode) scores += ", " + std::to_string(p.beaconScore) + (ctfMode ? " flag points" : " beacon points");
            scores += "\n";
        }
        mpScores_ = scores;
        net_.stop();
        net_.status = "Match over.";
        if (result_.outcome == MissionResult::Quit || app_.quit) {
            quit_ = true;
            return;
        }
        go(Scr::Debrief);
        ui_.begin(app_.r.width(), app_.r.height());
    }
}

// ---------------------------------------------------------------- instant action
void Shell::instantAction() {
    background(kTacticalArt);
    auto chassisList = [&]() {
        std::vector<std::string> v;
        for (auto& c : data_.chassis) v.push_back(c.name);
        return v;
    };
    auto drawSlot = [&](const std::string& w, const std::string& sw, Slot& s, int gearId, bool toggleable) {
        ui_.text[w + ".sw.name"] = s.pilot.empty() ? "Commander" : s.pilot;
        ui_.text[w + ".sw.chassis"] = slotChassisName(s);
        ui_.text[w + ".sw.variant"] = slotVariantName(s);
        Threat threat;
        bool knownThreat = slotThreat(s, threat);
        ui_.hidden[w + ".sw.threat"] = !knownThreat;
        if (knownThreat) ui_.text[w + ".sw.threat"] = "Threat = " + std::to_string(threat.total);
        ui_.selected[w + ".sw"] = gearSlot_ == gearId;
        ui_.window(w);
        ui_.selected[sw + ".sw"] = s.used;
        ui_.text[sw + ".sw"] = s.used ? "ON" : "";
        ui_.window(sw);
        if (toggleable && ui_.clicked(sw + ".sw")) s.used = !s.used;
        int pick = dropdown(w + ".sw.chassis", chassisList(), s.chassis, "c" + w);
        if (pick >= 0) {
            s.chassis = pick;
            s.selectVariant(defaultVariant(pick));
        }
        std::vector<std::string> vn;
        std::vector<int> vi;
        if (s.chassis >= 0 && size_t(s.chassis) < data_.chassis.size()) {
            const auto& v = data_.chassis[size_t(s.chassis)].variants;
            for (size_t i = 0; i < v.size(); i++)
                if (!v[i].hidden) vn.push_back(v[i].name), vi.push_back(int(i));
        }
        int vs = int(std::find(vi.begin(), vi.end(), s.variant) - vi.begin());
        int vp = dropdown(w + ".sw.variant", vn, vs, "v" + w);
        if (vp >= 0) s.selectVariant(vi[size_t(vp)]);
        if (ui_.clicked(w + ".sw") && !ui_.clicked(w + ".sw.chassis") && !ui_.clicked(w + ".sw.variant")) {
            gearSlot_ = gearId, gearNotesScroll_ = 0, back_ = Scr::Instant;
        }
        return s.used && knownThreat ? threat.total : 0;
    };
    iaEnemies_[0].used = true, iaSquad_[0].used = true;
    ui_.window("ia_player_squad_header");
    ui_.window("ia_enemy_fireteams_header");
    int squadThreat = 0, enemyThreat = 0;
    for (int i = 0; i < 5; i++)
        squadThreat += drawSlot("ia_pilot_" + std::to_string(i), "ia_pilot_s" + std::to_string(i), iaSquad_[size_t(i)], i, i > 0);
    for (int i = 0; i < 5; i++)
        enemyThreat += drawSlot("ia_enemy_" + std::to_string(i + 1), "ia_enemy_s" + std::to_string(i + 1), iaEnemies_[size_t(i)], 100 + i, i > 0);
    ui_.text["ia_player_squad_threat.line"] = "Current Squad Threat = " + std::to_string(squadThreat);
    ui_.text["ia_enemy_fireteams_threat.line"] = "Current Squad Threat = " + std::to_string(enemyThreat);
    ui_.window("ia_player_squad_threat");
    ui_.window("ia_enemy_fireteams_threat");
    // arena and waves
    ui_.window("ia_terrain");
    std::vector<std::string> maps = data_.iaNames;
    if (maps.size() > data_.iaMaps.size()) maps.resize(data_.iaMaps.size());
    int m = ui_.listbox("ia_terrain.lb", maps, iaMap_, iaScroll_, "ia_strctr_lb_item");
    if (m >= 0) iaMap_ = m;
    ui_.hidden["ia_fire_teams.ranger"] = true;
    ui_.text["ia_fire_teams.current"] = std::to_string(iaWaves_);
    UiRect fr = ui_.window("ia_fire_teams");
    float wv = float(iaWaves_ - 1) / 9.f;
    if (slider({fr.x + 15, fr.y + 20, 97, 12}, wv)) iaWaves_ = 1 + int(std::lround(wv * 9.f));
    ui_.window("back");
    ui_.window("low_ia_gear");
    ui_.window("low_launch_ia");
    if (ui_.clicked("back.back") || (ui_.keyPressed(SDLK_ESCAPE) && !popup_.open)) {
        saveInstantSetup();
        go(Scr::Single);
    } else if (ui_.clicked("low_ia_gear.btn")) back_ = Scr::Instant, go(Scr::Gear);
    else if (ui_.clicked("low_launch_ia.btn")) launch();
}

// ---------------------------------------------------------------- saves
void Shell::loadInstantSetup() {
    std::ifstream file(std::filesystem::u8path(app_.prefDir + "instant-action.txt"));
    int version, waves;
    std::string arena;
    if (!(file >> version >> waves >> std::quoted(arena)) || version != 1) return;
    auto squad = iaSquad_, enemies = iaEnemies_;
    for (auto* slots : {&squad, &enemies}) {
        for (auto& slot : *slots) {
            int used;
            std::string chassis, variant, refit, restat;
            if (!(file >> used >> std::quoted(chassis) >> std::quoted(variant) >> std::quoted(refit) >> std::quoted(restat))) return;
            slot.used = used != 0;
            const Chassis* definition = data_.findChassis(chassis);
            if (!definition) continue;
            slot.chassis = definition->index;
            slot.variant = defaultVariant(slot.chassis);
            const auto& variants = definition->variants;
            const auto match = std::find_if(variants.begin(), variants.end(), [&](const Variant& v) {
                return !v.hidden && lower(v.name) == lower(variant);
            });
            if (match != variants.end()) {
                slot.variant = int(match - variants.begin());
                applyRefit(slot, refit);
                applyRestat(slot, restat);
            }
        }
        slots->front().used = true;
    }
    iaSquad_ = std::move(squad);
    iaEnemies_ = std::move(enemies);
    const auto map = std::find(data_.iaMaps.begin(), data_.iaMaps.end(), arena);
    if (map != data_.iaMaps.end()) iaMap_ = iaScroll_ = int(map - data_.iaMaps.begin());
    iaWaves_ = std::clamp(waves, 1, 10);
}

void Shell::saveInstantSetup() const {
    const std::string path = app_.prefDir + "instant-action.txt";
    std::ostringstream file;
    const std::string arena = size_t(iaMap_) < data_.iaMaps.size() ? data_.iaMaps[size_t(iaMap_)] : std::string{};
    file << 1 << ' ' << iaWaves_ << ' ' << std::quoted(arena) << '\n';
    for (const auto* slots : {&iaSquad_, &iaEnemies_})
        for (const auto& slot : *slots)
            file << int(slot.used) << ' ' << std::quoted(slotChassisName(slot)) << ' ' << std::quoted(slotVariantName(slot)) << ' '
                 << std::quoted(refitString(slot)) << ' ' << std::quoted(restatString(slot)) << '\n';
    if (!replaceProfileText(path, file.str())) SDL_Log("Unable to save Instant Action setup");
}

std::string Shell::campaignDestination() const {
    return result_.outcome == MissionResult::Alternate && !msn_.altId.empty() ? msn_.altId : msn_.nextId;
}

void Shell::autosave(char kind, const std::string& resume) {
    CampaignPilot* p = pilot();
    if (!p) return;
    Save s;
    s.mission = msn_.id, s.kind = kind, s.date = nowString(), s.lost = p->lost, s.resume = resume;
    s.loadout = SavedLoadout{slotVariantName(user_), refitString(user_), restatString(user_), {}};
    for (const Slot& mate : squad_) s.loadout->squad.push_back(mate.pilot);
    // one save per mission and kind: the newest replaces the old
    p->saves.erase(std::remove_if(p->saves.begin(), p->saves.end(), [&](const Save& o) { return o.mission == s.mission && o.kind == kind; }),
                   p->saves.end());
    p->saves.push_back(s);
    saveRoster();
}

void Shell::loadRoster() {
    roster_.clear();
    std::ifstream f(std::filesystem::u8path(app_.prefDir + "pilots.txt"));
    std::string line;
    CampaignPilot* p = nullptr;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == "[pilot]") {
            roster_.push_back({});
            p = &roster_.back();
            continue;
        }
        size_t eq = line.find('=');
        if (!p || eq == std::string::npos) continue;
        std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "name") p->name = v;
        else if (k == "chassis") p->chassis = v;
        else if (k == "variant") p->variant = v;
        else if (k == "refit") p->refit = v;
        else if (k == "restat") p->restat = v;
        else if (k == "mission") p->mission = v;
        else if (k == "lost") p->lost = split(v, ',');
        else if (k == "squad") p->squad = split(v, ',');
        else if (k == "kills") p->kills = atoi(v.c_str());
        else if (k == "sorties") p->sorties = atoi(v.c_str());
        else if (k == "deaths") p->deaths = atoi(v.c_str());
        else if (k == "shots") p->shots = atoi(v.c_str());
        else if (k == "hits") p->hits = atoi(v.c_str());
        else if (k == "difficulty") p->difficulty = float(atof(v.c_str()));
        else if (k == "save") {  // mission|kind|date|lost,lost|resume[|variant|refit|restat|squad,squad]
            auto parts = split(v, '|', true);
            if (parts.size() >= 3) {
                Save s;
                s.mission = parts[0], s.kind = parts[1].empty() ? 'L' : parts[1][0], s.date = parts[2];
                if (parts.size() > 3) s.lost = split(parts[3], ',');
                if (parts.size() > 4) s.resume = parts[4];
                if (parts.size() == 9 && !parts[5].empty())
                    s.loadout = SavedLoadout{parts[5], parts[6], parts[7], split(parts[8], ',')};
                p->saves.push_back(s);
            }
        }
    }
    roster_.erase(std::remove_if(roster_.begin(), roster_.end(), [](const CampaignPilot& c) { return c.name.empty(); }), roster_.end());
    cur_ = roster_.empty() ? -1 : 0;
}

void Shell::saveRoster() {
    const std::string path = app_.prefDir + "pilots.txt";
    std::ostringstream f;
    for (auto& p : roster_) {
        f << "[pilot]\nname=" << p.name << "\nchassis=" << p.chassis << "\nvariant=" << p.variant << "\nmission=" << p.mission
          << "\nlost=" << join(p.lost, ',') << "\nsquad=" << join(p.squad, ',') << "\nkills=" << p.kills << "\nsorties=" << p.sorties
          << "\ndeaths=" << p.deaths << "\nshots=" << p.shots << "\nhits=" << p.hits << "\ndifficulty=" << p.difficulty << "\n";
        if (!p.refit.empty()) f << "refit=" << p.refit << "\n";
        if (!p.restat.empty()) f << "restat=" << p.restat << "\n";
        for (auto& s : p.saves) {
            f << "save=" << s.mission << "|" << s.kind << "|" << s.date << "|" << join(s.lost, ',');
            if (!s.resume.empty() || s.loadout) f << "|" << s.resume;
            if (s.loadout) {
                const auto& saved = *s.loadout;
                f << "|" << saved.variant << "|" << saved.refit << "|" << saved.restat << "|" << join(saved.squad, ',');
            }
            f << "\n";
        }
    }
    if (!replaceProfileText(path, f.str())) SDL_Log("Unable to save campaign pilots");
}

}  // namespace hg2
