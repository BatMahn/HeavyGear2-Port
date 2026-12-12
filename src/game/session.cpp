#include "session.h"

#include <zlib.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <sstream>

#include "../net/net.h"
#include "../script/system.h"
#include "ai.h"
#include "combat.h"
#include "fountains.h"
#include "hud.h"
#include "particles.h"
#include "player.h"
#include "scene.h"

namespace hg2 {

namespace {
constexpr float kPi = 3.14159265358979f;
constexpr float kDeg = kPi / 180.f;

bool writePNG_(const std::string& path, const std::vector<uint8_t>& rgba, int w, int h) {
    std::vector<uint8_t> raw;
    raw.reserve(size_t(w * 4 + 1) * h);
    for (int y = 0; y < h; y++) {
        raw.push_back(0);
        raw.insert(raw.end(), rgba.begin() + size_t(y) * w * 4, rgba.begin() + size_t(y + 1) * w * 4);
    }
    uLongf zl = compressBound(uLong(raw.size()));
    std::vector<uint8_t> z(zl);
    compress2(z.data(), &zl, raw.data(), uLong(raw.size()), 6);
    z.resize(zl);
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    auto be32 = [](uint32_t v, uint8_t* o) { o[0] = uint8_t(v >> 24), o[1] = uint8_t(v >> 16), o[2] = uint8_t(v >> 8), o[3] = uint8_t(v); };
    auto chunk = [&](const char* type, const uint8_t* d, size_t n) {
        uint8_t hdr[8];
        be32(uint32_t(n), hdr);
        memcpy(hdr + 4, type, 4);
        fwrite(hdr, 1, 8, f);
        if (n) fwrite(d, 1, n, f);
        uLong c = crc32(0, hdr + 4, 4);
        if (n) c = crc32(c, d, uInt(n));
        uint8_t cb[4];
        be32(uint32_t(c), cb);
        fwrite(cb, 1, 4, f);
    };
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    fwrite(sig, 1, 8, f);
    uint8_t ihdr[13];
    be32(uint32_t(w), ihdr);
    be32(uint32_t(h), ihdr + 4);
    ihdr[8] = 8, ihdr[9] = 6, ihdr[10] = ihdr[11] = ihdr[12] = 0;
    chunk("IHDR", ihdr, 13);
    chunk("IDAT", z.data(), z.size());
    chunk("IEND", nullptr, 0);
    fclose(f);
    return true;
}

struct Camera {
    Vec3 pos;
    float yaw = 0, pitch = -0.2f;  // radians; yaw 0 looks along +Z
    Vec3 forward() const { return {std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)}; }
};

class MissionLoadingScreen {
public:
    explicit MissionLoadingScreen(AppContext& app) : app_(app) {
        if (app_.offscreen || !app_.win) return;
        Image empty, full;
        if (!readImage("SBKLOADG.TGA", empty) || !readImage("SLOADNG2.TGA", full)) return;
        empty_ = app_.r.createTexture(empty, false);
        full_ = app_.r.createTexture(full, false);
        if (empty_ < 0 || full_ < 0) return;
        draw(0.f);
        started_ = SDL_GetTicks();
    }

    bool finish(bool holdForAnimation) {
        if (empty_ < 0 || full_ < 0) return true;
        constexpr Uint64 durationMs = 2500;
        constexpr float fillMs = 2400.f;
        for (;;) {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                app_.joysticks.event(event);
                if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                    app_.quit = true;
                    return false;
                }
            }
            const Uint64 elapsed = holdForAnimation ? SDL_GetTicks() - started_ : durationMs;
            draw(std::min(1.f, float(elapsed) / fillMs));
            if (elapsed >= durationMs) break;
            SDL_Delay(16);
        }
        app_.r.setOverlay({});
        return true;
    }

private:
    bool readImage(const char* name, Image& image) const {
        Bytes bytes;
        return app_.fs.read(name, bytes) && decodeImage(bytes, name, image);
    }

    void draw(float fill) {
        int width = 0, height = 0;
        if (!SDL_GetWindowSizeInPixels(app_.win, &width, &height) || width <= 0 || height <= 0) return;
        const float size = 256.f * std::min(width / 640.f, height / 480.f);
        const float x = (width - size) * 0.5f, y = (height - size) * 0.5f;
        std::vector<Vertex> verts;
        std::vector<DrawBatch> batches;
        auto addQuad = [&](int texture, float left, float right) {
            batches.push_back({texture, uint32_t(verts.size()), 6, true});
            for (int corner : {0, 1, 2, 0, 2, 3}) {
                const float u = corner == 0 || corner == 3 ? left : right;
                const float v = corner >= 2 ? 1.f : 0.f;
                Vertex vertex{};
                vertex.pos[0] = x + size * u;
                vertex.pos[1] = y + size * v;
                vertex.uv[0] = u;
                vertex.uv[1] = v;
                std::fill_n(vertex.color, 4, uint8_t(255));
                verts.push_back(vertex);
            }
        };
        addQuad(empty_, 0.f, 1.f);
        if (fill > 0.f) {
            // The lightning bolt spans these columns in the disc's 256-pixel textures.
            addQuad(full_, 64.f / 256.f, (64.f + 126.f * fill) / 256.f);
        }
        app_.r.setOverlay(verts, batches);
        FrameParams frame;
        frame.clearColor = Vec3(0, 0, 0);
        if (app_.r.beginFrame(frame)) app_.r.endFrame();
    }

    AppContext& app_;
    int empty_ = -1, full_ = -1;
    Uint64 started_ = 0;
};

}  // namespace

bool writePngFile(const std::string& path, const std::vector<uint8_t>& rgba, int w, int h) { return writePNG_(path, rgba, w, h); }

bool masterGear(const FileSystem& fs, int index, Bytes& out) {
    static Bytes cache;
    static std::vector<std::pair<size_t, size_t>> entries;
    if (entries.empty()) {
        if (!fs.read("MstrGear.bin", cache) || cache.size() < 16) return false;
        Reader r(cache);
        r.u32(), r.u32(), r.u32();
        uint32_t n = r.u32();
        for (uint32_t i = 0; i < n && r.ok(4); i++) {
            uint32_t sz = r.u32();
            if (!r.ok(sz)) break;
            entries.push_back({size_t(r.p - cache.data()), sz});
            r.skip(sz);
        }
    }
    if (index < 0 || size_t(index) >= entries.size()) return false;
    out.assign(cache.begin() + long(entries[size_t(index)].first), cache.begin() + long(entries[size_t(index)].first + entries[size_t(index)].second));
    return true;
}

static MissionResult play(AppContext& app, const MissionSetup& setup, const TestOptions& T);

MissionResult runMission(AppContext& app, const MissionSetup& setup, const TestOptions* test) {
    TestOptions none;
    Renderer::ResourceMark mark = app.r.mark();
    app.audio.effectsVolume = app.settings.effects;
    MissionResult res = play(app, setup, test ? *test : none);
    if (app.audioOk) {
        app.audio.stopAll();
        app.audio.pauseEffects(false);
    }
    app.r.setOverlay({});
    app.r.setDynamic({}, {});
    app.r.releaseTo(mark);
    return res;
}

static MissionResult play(AppContext& app, const MissionSetup& setup, const TestOptions& T) {
    MissionResult res;
    MissionLoadingScreen loading(app);
    FileSystem& fs = app.fs;
    Renderer& r = app.r;
    const bool offscreen = app.offscreen;
    const int width = app.width, height = app.height;
    Camera cam;
    bool camSet = T.camSet;
    if (camSet) cam.pos = {T.cam[0], T.cam[1], T.cam[2]}, cam.yaw = T.cam[3] * kDeg, cam.pitch = T.cam[4] * kDeg;
    bool external = T.external || app.settings.externalView;
    std::string err;
    Scene scene(fs, r);
    // shell choices go into the mission before anything is built
    std::vector<int> mates;            // squad mate objects
    // instant action (the sim's launch type 4 -> config +0x2a, FUN_100455b0): the enemies, which come back at the
    // arena's spawn points until each has been destroyed `setup.waves` times (config +0x80, the shell's fire teams)
    const bool instant = !setup.enemies.empty() && setup.waves > 0;
    const bool captureFlag = setup.net && setup.net->mode == NetGame::Mode::CaptureFlag;
    const bool strategic = setup.net && setup.net->mode == NetGame::Mode::Strategic;
    const bool teamMatch = captureFlag || strategic;
    const NetPlayer* localPilot = setup.net ? setup.net->player(setup.net->myId()) : nullptr;
    const int localTeam = teamMatch && localPilot ? localPilot->team : -1;
    std::vector<int> iaUnits;
    int userTeam = 100;
    auto prepare = [&](Mission& m) {
        int user = -1;
        for (size_t i = 0; i < m.objects.size(); i++)
            if (m.objects[i].userHeader) {
                user = int(i);
                break;
            }
        if (user < 0) return;
        // The arena's user marker can be neutral. Instant Action creates the user on team 1.
        if (instant) m.objects[size_t(user)].team = 100;
        if (localTeam >= 0) m.objects[size_t(user)].team = 100 + localTeam;
        Bytes g;
        if (setup.player.chassis >= 0 && masterGear(fs, setup.player.chassis, g)) m.objects[size_t(user)].defIndex = m.addDef(g.data(), g.size());
        const MissionObject base = m.objects[size_t(user)];
        userTeam = base.team;
        Vec3 ax0, ax2, at(float(base.pos[0]), float(base.pos[1]), float(base.pos[2]));
        AiSystem::yawAxes(float(base.rot[0]) * kDeg, ax0, ax2);
        for (size_t i = 0; i < setup.squad.size(); i++) {
            MissionObject o;
            o.type = 0x48;
            o.team = base.team;
            o.name = "mate" + std::to_string(i + 1);
            for (int k = 0; k < 3; k++) o.rot[k] = base.rot[k];
            o.defIndex = base.defIndex;
            Bytes mg;
            if (setup.squad[i].gear.chassis >= 0 && masterGear(fs, setup.squad[i].gear.chassis, mg)) o.defIndex = m.addDef(mg.data(), mg.size());
            // FUN_100cc8f0 (ForceUserSquadFormation, also run as the mission starts): member c of each group straight
            // onto its formation slot; mates join groups A and B in turn
            Vec3 p = AiSystem::formationPoint(int(i % 2), int(i / 2), at, ax0, ax2);
            o.pos[0] = p.x, o.pos[1] = base.pos[1], o.pos[2] = p.z;
            m.objects.push_back(o);
            mates.push_back(int(m.objects.size()) - 1);
        }
        // instant-action enemies: on the team after the user's; placed at the spawn points once the world is built
        for (size_t i = 0; instant && i < setup.enemies.size(); i++) {
            Bytes g;
            if (!masterGear(fs, setup.enemies[i].gear.chassis, g)) continue;
            MissionObject o;
            o.type = 0x48;
            o.team = base.team + 1;
            o.name = "enemy" + std::to_string(i + 1);
            o.defIndex = m.addDef(g.data(), g.size());
            for (int k = 0; k < 3; k++) o.pos[k] = base.pos[k], o.rot[k] = base.rot[k];
            m.objects.push_back(o);
            iaUnits.push_back(int(m.objects.size()) - 1);
        }
    };
    if (!scene.load(setup.mission, &err, prepare)) {
        res.error = err;
        return res;
    }
    struct World : ScriptWorld {
        const Mission* m = nullptr;
        bool unitPosition(int unit, float out[3]) override {
            Vec3 p;
            if (pl && unit == player && pl->active()) {
                p = pl->position();
                out[0] = p.x, out[1] = p.y, out[2] = p.z;
                return true;
            }
            if (ai && ai->position(unit, p)) {
                out[0] = p.x, out[1] = p.y, out[2] = p.z;
                return true;
            }
            if (scene && scene->objectPosition(unit, p)) {
                out[0] = p.x, out[1] = p.y, out[2] = p.z;
                return true;
            }
            if (unit < 0 || size_t(unit) >= m->objects.size()) return false;
            for (int k = 0; k < 3; k++) out[k] = float(m->objects[size_t(unit)].pos[k]);
            return true;
        }
        bool unitOrientation(int unit, float degrees[3]) override {
            Vec3 angles;
            if (pl && unit == player && pl->active()) {
                angles = {pl->yaw(), pl->pitch(), pl->roll()};
            } else if (!ai || !ai->orientation(unit, angles)) {
                Vec3 right, up, back;
                if (scene && scene->objectAxis(unit, 0, right) && scene->objectAxis(unit, 1, up) &&
                    scene->objectAxis(unit, 2, back)) {
                    // Invert the Rz(roll) * Rx(pitch) * Ry(yaw) placement. At vertical pitch either yaw/roll pair
                    // giving this same right axis works. Use zero roll.
                    const float flat = std::hypot(back.x, back.z);
                    angles.y = std::atan2(-back.y, flat);
                    if (flat > 1e-6f) {
                        angles.x = std::atan2(back.x, back.z);
                        angles.z = std::atan2(right.y, up.y);
                    } else {
                        angles.x = std::atan2(-right.z, right.x);
                    }
                } else {
                    if (unit < 0 || size_t(unit) >= m->objects.size()) return false;
                    for (int k = 0; k < 3; ++k) degrees[k] = float(m->objects[size_t(unit)].rot[k]);
                    return true;
                }
            }
            degrees[0] = angles.x / kDeg;
            degrees[1] = angles.y / kDeg;
            degrees[2] = angles.z / kDeg;
            return true;
        }
        const Scene* scene = nullptr;
        AiSystem* ai = nullptr;
        Combat* combat = nullptr;
        int player = -1;
        int userTarget = -1;
        bool control = true, space = false;
        std::vector<std::pair<std::string, int>> squadPilots;  // name, gear object (the campaign roster's squad list)
        bool squadAtCheckpoint(const float position[3], float radius) override {
            if (ScriptWorld::squadAtCheckpoint(position, radius)) return true;
            return std::any_of(squadPilots.begin(), squadPilots.end(), [&](const auto& pilot) {
                return unitAtCheckpoint(pilot.second, position, radius, true);  // FUN_100d1320 includes altitude.
            });
        }
        int closestUserSquadMember(const float position[3]) override {
            int nearest = -1;
            float best = 1e30f;
            auto consider = [&](int object) {
                float at[3];
                if (!isAlive(object) || !unitPosition(object, at)) return;
                const float distance = std::max({std::fabs(at[0] - position[0]), std::fabs(at[1] - position[1]),
                                                 std::fabs(at[2] - position[2])});
                if (distance < best) {
                    best = distance;
                    nearest = object;
                }
            };
            consider(player);
            for (const auto& pilot : squadPilots) consider(pilot.second);
            return nearest;
        }
        bool rosterOff = false;  // network play or instant action (+0x1b / +0x2a): FUN_100842e0 keeps no status
        int squadPilot(const std::string& name) const {
            const std::string key = lower(name);
            for (const auto& [pilot, object] : squadPilots)
                if (lower(pilot) == key) return object;
            return -1;
        }
        int pilotStatus(const std::string& name) override {
            // FUN_100842e0: per squad pilot, the gear's alive flag (+8) false or going down (+0xc10) -> -1, ejected
            // (+0xc11) -> 1, else 0; FUN_10084170 then finds the pilot by (lower-case) name
            if (rosterOff || !combat) return 0;
            const int object = squadPilot(name);
            if (object < 0) return 0;
            return combat->ejected(object) ? 1 : !combat->alive(object) ? -1 : 0;
        }
        bool isAlive(int unit) override {
            if (unit < 0 || (scene && scene->objectHidden(unit))) return false;
            return !combat || combat->alive(unit);
        }
        bool focusInView(int observer, int target, float distance) override {
            if (distance > (ai ? ai->visibilityRange(observer) : 250.f)) return false;
            if (space) return true;
            if (!scene) return false;
            // FUN_10053a20 checks from the observer's sensor to the target. It accepts very close targets and caps
            // the ground visibility test at 300 m independently of SetVisibilityRange.
            Vec3 from, to;
            Mat4 pov;
            if (scene->frameWorldMatrix(observer, "pov", pov)) from = pov.transformPoint(Vec3{});
            else if (!scene->objectCenter(observer, from)) return false;
            if (!scene->objectCenter(target, to)) return false;
            const Vec3 delta = to - from;
            const float reach = std::max({std::abs(delta.x), std::abs(delta.y), std::abs(delta.z)});
            if (reach > 300.f) return false;
            if (reach <= 4.f) return true;
            float hitFraction;
            const int hit = scene->raycast(from, to, observer, hitFraction);
            return (hit < 0 || hit == target) && scene->terrainRay(from, to) >= std::min(1.f, hitFraction);
        }
        bool userAlive() override {
            bool a = player < 0 || !combat || combat->alive(player);
            if (getenv("HG2_SIGDBG")) SDL_Log("UserAlive -> %d (player %d)", int(a), player);
            return a;
        }
        int playerUnit() override { return player; }
        // FollowPath on the user's own gear (FUN_100d5590 / FUN_100d5380 give the order to the unit's brain, +0xd8c,
        // which the user's gear has too): the brain walks the gear along the path while the user isn't driving it
        // (cinematic mode or SetUserControl(0)), e.g. S1J's intro walk along "user1" under the camera fly-by
        std::vector<Vec3> userPath;
        size_t userPathIdx = 0;
        float userPathThrottle = 1.f, userPathPause = 0.f;
        struct Flyer {
            std::vector<Vec3> pts;
            std::vector<Vec3> assigned;
            size_t idx = 0;
            int patrolNode = -1;
            Vec3 pos;
            float yaw = 0, pitch = 0, roll = 0;
            float speed = 40.f, topSpeed = 0, pause = 0;
            bool asleep = false, pathFollow = false, autopilot = false;
        };
        std::map<int, Flyer> flyers;
        Flyer* scriptedFlyer(int u) {
            if (u < 0 || size_t(u) >= m->objects.size()) return nullptr;
            const MissionObject& o = m->objects[size_t(u)];
            if (o.type != 0x55 && o.type != 0x5d) return nullptr;
            auto [it, added] = flyers.try_emplace(u);
            Flyer& f = it->second;
            if (added) {
                f.pos = Vec3(o.pos[0], o.pos[1], o.pos[2]);
                if (scene) scene->objectPosition(u, f.pos);
                f.yaw = o.rot[0] * kDeg;
                GearDef g;
                if (o.defIndex >= 0 && size_t(o.defIndex) < m->defs.size() &&
                    parseGearDef(m->defs[size_t(o.defIndex)].data, m->defs[size_t(o.defIndex)].size, g)) {
                    if (g.maxRunSpeed > 1.f) f.speed = g.maxRunSpeed;
                    if (g.movement1 > 0) f.topSpeed = g.movement1 * 6.f * 0.278f;
                }
            }
            return &f;
        }
        void setUnitOrderFlags(int u, uint32_t flags) override {
            if (ai && u >= 0) ai->setScriptOrderFlags(u, flags);
        }
        void unitSleep(int u, bool on) override {
            if (Flyer* f = scriptedFlyer(u)) f->asleep = on;
            else if (ai) ai->sleep(u, on);
        }
        void unitActivate(int u, bool on) override { unitSleep(u, !on); }
        // maglev trains (class 0x13e, FUN_10073a00) and elevators (0x60, FUN_10073ef0, same path slots): AssignPath stores the path's points offset by the train's own
        // position (FUN_10073bd0); Forward(n) / Backward(n) (vtable +0x224 / +0x228) run it n points along it;
        // the update (FUN_10073d10) moves at speed x dt toward the next point
        struct Rail { std::vector<Vec3> pts; int cur = 0, target = 0, dir = 0, count = 0; float throttle = 0.8f; Vec3 pos; };
        std::map<int, Rail> rails;
        bool isRail(int u) const {
            if (u < 0 || size_t(u) >= m->objects.size()) return false;
            const int type = m->objects[size_t(u)].type;
            return type == 0x13e || type == 0x60;
        }
        float railTopSpeed(int unit) const {
            // FUN_10073ef0 gives elevators a 2 m/s cap. PathObj uses the base unit's Movement 8.
            return m->objects[size_t(unit)].type == 0x60 ? 2.f : 8.f * 6.f * 0.278f;
        }
        void unitGoto(int u, const float p[3]) override {
            if (u == player && player >= 0) userPath = {Vec3(p[0], p[1], p[2])}, userPathIdx = 0, userPathPause = 0.f;
            else if (Flyer* f = scriptedFlyer(u)) f->pts = {Vec3(p[0], p[1], p[2])}, f->idx = 0, f->pause = 0;
            else if (ai) ai->gotoPoint(u, Vec3(p[0], p[1], p[2]));
        }
        bool unitFollowPath(int u, const std::string& n) override {
            if (u == player && player >= 0) {
                const MissionPath* pa = m->path(n);
                if (pa) {
                    userPath.clear(), userPathIdx = 0, userPathPause = 0.f;
                    for (auto& q : pa->points) userPath.push_back(Vec3(q[0], q[1], q[2]));
                } else if (verbose) {
                    SDL_Log("[script] FollowPath %s for the user: no such path", n.c_str());
                }
                return pa != nullptr;
            }
            if (Flyer* f = scriptedFlyer(u)) {
                const MissionPath* path = m->path(n);
                if (!path || path->points.empty()) return false;
                f->pts.clear();
                for (const auto& p : path->points) f->pts.emplace_back(p[0], p[1], p[2]);
                f->idx = 0, f->pause = 0;
                if (getenv("HG2_AUTODBG")) SDL_Log("aircraft %d follows %s at %.2f m/s", u, n.c_str(), f->speed);
                return true;
            }
            bool ok = ai && ai->followPath(u, n);
            // a unit on team 99 (neutral to the AI's targeting) that a script sends along a path, e.g. H07's escort
            // gear: it becomes a simulated unit now so it can walk
            if (!ok && ai && m->path(n) && u >= 0 && size_t(u) < m->objects.size() && m->objects[size_t(u)].team < 100 && u != player &&
                ai->addUnit(u, true))
                ok = ai->followPath(u, n);
            if (!ok && verbose && !n.empty() && n.size() < 40)
                SDL_Log("[script] FollowPath %s for unit %d (%s) failed%s", n.c_str(), u,
                        u >= 0 && size_t(u) < m->objects.size() ? m->objects[size_t(u)].name.c_str() : "-", m->path(n) ? "" : ": no such path");
            return ok;
        }
        bool unitAssignPath(int u, const std::string& n) override {
            bool ok = false;
            if (Flyer* f = scriptedFlyer(u)) {
                if (const MissionPath* path = m->path(n)) {
                    f->assigned.clear();
                    for (const auto& p : path->waypoints) f->assigned.emplace_back(p[0], p[1], p[2]);
                    f->patrolNode = -1;
                    ok = true;
                }
            } else {
                ok = ai && ai->assignPath(u, n);
            }
            if (!ok && isRail(u))
                if (const MissionPath* pa = m->path(n)) {
                    Rail& r = rails[u];
                    const MissionObject& o = m->objects[size_t(u)];
                    Vec3 at(float(o.pos[0]), float(o.pos[1]), float(o.pos[2]));
                    if (scene) scene->objectPosition(u, at);
                    r.pts.clear();
                    const Vec3 anchor(pa->anchor[0], pa->anchor[1], pa->anchor[2]);
                    for (const auto& q : pa->waypoints) r.pts.push_back(at + (Vec3(q[0], q[1], q[2]) - anchor));
                    r.pos = at, r.cur = r.target = 0, r.dir = r.count = 0;
                    if (getenv("HG2_AUTODBG")) SDL_Log("rail %d on path %s (%zu points)", u, n.c_str(), r.pts.size());
                    ok = true;
                }
            if (!ok && verbose)
                SDL_Log("[script] AssignPath %s for unit %d (%s) failed%s", n.c_str(), u,
                        u >= 0 && size_t(u) < m->objects.size() ? m->objects[size_t(u)].name.c_str() : "-", m->path(n) ? "" : ": no such path");
            return ok;
        }
        bool verbose = false;
        void unitStop(int u) override {
            if (pl && u == player) {
                userPath.clear();
                pl->halt();
            } else if (Flyer* f = scriptedFlyer(u)) f->pts.clear(), f->idx = 0, f->pause = 0, f->autopilot = false;
            else if (ai) ai->stop(u);
        }
        void unitSpeed(int u, float k) override {
            if (pl && u == player) userPathThrottle = std::clamp(k / std::max(1.f, 6.f * pl->def().movement1), 0.f, 1.f);
            else if (isRail(u)) rails[u].throttle = std::clamp(k * 0.278f / railTopSpeed(u), 0.f, 1.f);
            else if (Flyer* f = scriptedFlyer(u)) {
                f->speed = std::max(0.f, k * 0.278f);
                if (f->topSpeed > 0.f) f->speed = std::min(f->speed, f->topSpeed);
                if (getenv("HG2_AUTODBG")) SDL_Log("aircraft %d speed %.2f m/s", u, f->speed);
            } else if (ai) ai->speed(u, k);
        }
        void unitAttack(int u, int t) override { if (ai) ai->attack(u, t); }
        void unitNotifyRange(int u, float rr) override { if (ai) ai->notifyRange(u, rr); }
        void unitAutoPilot(int u) override {
            if (Flyer* f = scriptedFlyer(u)) f->autopilot = true, f->asleep = false;
            else if (ai) ai->command(u, "autopilot", 0, 0, 0, std::string());
        }
        void userControl(bool on) override { control = on; }
        Audio* audio = nullptr;
        void playSound(const std::string& w, int unit, bool global) override {
            if (!audio) return;
            if (global) {
                audio->play(w, 0.9f);
            } else {
                float pos[3];
                if (unitPosition(unit, pos)) {
                    const Vec3 at(pos[0], pos[1], pos[2]);
                    audio->play(w, 0.9f, &at);
                }
            }
        }
        void queueDialog(const std::string& w, float delay) override { if (audio) audio->queueDialog(w, delay); }
        void flushDialog() override { if (audio) audio->flushDialog(); }
        Player* pl = nullptr;
        bool* externalView = nullptr;
        void unitStatus(int u, int32_t out[6]) override {
            out[0] = externalView && *externalView;
            out[1] = (pl && u == player) ? pl->postureCode() : 1;
            out[2] = combat && combat->activeSensors(u);
            if (u == player && u >= 0 && userTarget >= 0 && size_t(userTarget) < m->objects.size() && isAlive(userTarget)) {
                // GetUnitStatus (FUN_100d6850): distinguish friendly and opposing targets, including structures.
                const int targetTeam = m->objects[size_t(userTarget)].team;
                out[3] = targetTeam == m->objects[size_t(u)].team;
                out[4] = targetTeam >= 100 && !out[3];
            }
        }
        void lockForwardStick(int u, bool on) override { if (pl && u == player) pl->lockForward(on); }
        void setHitpoints(int u, int hp) override { if (combat) combat->setHitpoints(u, float(hp)); }
        void setInvincible(int u, bool on) override { if (combat) combat->setInvincible(u, on); }
        Scene* sceneRW = nullptr;
        int unitRelation(int unit, int ref) override {
            if (combat && !combat->multiplayer) {
                if (const char* name = campaignPilotName(ref)) return squadPilot(name);
                if (ref >= 0x12 && ref <= 0x17) {
                    // FUN_100d1230 enumerates the actual slots A0, B0, A1, B1, ... in launch order.
                    const size_t slot = size_t(ref - 0x12);
                    return slot < squadPilots.size() ? squadPilots[slot].second : -1;
                }
            }
            return ai ? ai->relation(unit, ref) : -1;
        }
        void unitCommand(int u, const std::string& c, float a, float b, float cc, float d, const std::string& str) override {
            if (c == "water") {
                if (sceneRW) sceneRW->setWaterLevel(a);
            } else if (c == "instantDeath") {
                if (combat) combat->kill(u);
                if (verbose && scene && u >= 0 && scene->objectHidden(u)) SDL_Log("[script] InstantDeath removed unit %d", u);
            } else if (c == "teleport") {
                const Vec3 position(a, b, cc);
                if (pl && u == player) {
                    // The gear's Teleport handler writes the authored XYZ and clears its old orders.
                    userPath.clear();
                    pl->scriptTeleport(position);
                } else if (Flyer* f = scriptedFlyer(u)) {
                    f->pos = position;
                    f->pts.clear();
                    f->idx = 0;
                    f->pause = 0.f;
                    f->patrolNode = -1;
                    if (sceneRW) sceneRW->setObjectPose(u, f->pos, f->yaw, -1, 0.f, f->pitch, f->roll);
                } else if (sceneRW && (!ai || !ai->scriptTeleport(u, position))) {
                    // Gates and rail vehicles are scene objects without an AI body.
                    sceneRW->setObjectPosition(u, position);
                    if (auto rail = rails.find(u); rail != rails.end()) rail->second.pos = position;
                }
            } else if (c == "orientation") {
                // The oriented Teleport overloads build the placement matrix with FUN_1001d7c0.
                const float yaw = a * kDeg, pitch = b * kDeg, roll = cc * kDeg;
                if (pl && u == player) {
                    pl->scriptOrientation(yaw, pitch, roll);
                } else if (Flyer* f = scriptedFlyer(u)) {
                    f->yaw = yaw;
                    f->pitch = pitch;
                    f->roll = roll;
                    if (sceneRW) sceneRW->setObjectPose(u, f->pos, f->yaw, -1, 0.f, pitch, roll);
                } else if (sceneRW && (!ai || !ai->orient(u, yaw, pitch, roll))) {
                    Vec3 position;
                    if (sceneRW->objectPosition(u, position)) sceneRW->setObjectPose(u, position, yaw, -1, 0.f, pitch, roll);
                }
            } else if (c == "fullStop" && pl && u == player) {
                pl->halt();
            } else if (c == "standingMode" && pl && u == player) {
                const int mode = int(a);
                pl->setPosture(mode == 0 || mode == 4 ? 0 : mode == 2 ? 2 : 1);
                pl->setSkates(mode == 3);
            } else if (c == "movementMode" && pl && u == player) {
                pl->setSkates(int(a) == 3);
            } else if (c == "pausePath" && pl && u == player) {
                if (!userPath.empty()) userPathPause = std::max(0.f, a);
            } else if (Flyer* f = c == "nonCombatTactic" ? scriptedFlyer(u) : nullptr) {
                f->pathFollow = lower(str) == "pathfollow1";
            } else if ((c == "forward" || c == "backward") && rails.count(u)) {
                Rail& r = rails[u];
                const int size = int(r.pts.size());
                r.dir = c == "forward" ? 1 : -1;
                r.count = int(std::clamp(a, 0.f, float(size)));
                // FUN_10073b10 / FUN_10073b70 use the endpoint again when the requested step is outside the path.
                r.target = size > 0 ? std::clamp(r.cur + r.dir, 0, size - 1) : 0;
                if (r.count == 0) r.dir = 0;
                if (r.dir && getenv("HG2_AUTODBG")) SDL_Log("rail %d starts at %.2f m/s", u, r.throttle * railTopSpeed(u));
            } else if (Flyer* f = c == "pausePath" ? scriptedFlyer(u) : nullptr) {
                if (f->idx < f->pts.size()) {
                    f->pause = std::max(0.f, a);
                    if (getenv("HG2_AUTODBG")) SDL_Log("aircraft %d pauses path for %.2f s", u, f->pause);
                }
            } else if (ai) {
                ai->command(u, c, a, b, cc, str, d);
            }
        }
        void destroyUnit(int u) override {  // Kill: the ordinary destruction (explosion, wreck, event 5)
            if (combat && u >= 0) combat->destroy(u);
        }
        void setSmoking(int u, int level) override {
            if (getenv("HG2_DEBUG")) SDL_Log("SetSmoking %d -> %d", u, level);
            if (combat && u >= 0) combat->setSmoking(u, level);
        }
        Vec3 windV = Vec3(6.f, 0.f, 0.f);  // the particle system's start-up wind (FUN_101246e0): (6, 0, 0), gust 1.5
        float gust = 1.5f;
        void wind(float x, float y, float z, float g) override { windV = Vec3(x, y, z), gust = g; }
        struct Strike { Vec3 p; float wait; int left; float timer = 0.5f; };
        std::vector<Strike> strikes;
        void artilleryStrike(const float p[3], float delay, int count) override {
            if (count > 0) strikes.push_back({Vec3(p[0], p[1], p[2]), delay, count});
        }
        void teamDefcon(int team, int level, int mode) override { if (ai) ai->setDefcon(team, level, mode); }
        int getTeamDefcon(int team) override { return ai ? ai->defcon(team) : 6; }
        FountainSystem* fountains = nullptr;
        void activateFountain(const std::string& n, bool on) override { if (fountains) fountains->activate(n, on); }
        std::vector<int> lightsOff;
        void activateLight(const std::string& n, bool on) override {
            for (size_t i = 0; i < m->objects.size(); i++)
                if (m->objects[i].isLight && SDL_strcasecmp(m->objects[i].name.c_str(), n.c_str()) == 0) {
                    lightsOff.erase(std::remove(lightsOff.begin(), lightsOff.end(), int(i)), lightsOff.end());
                    if (!on) lightsOff.push_back(int(i));
                }
        }
        Particles* particles = nullptr;
        void weather(int type, int level) override {  // SetWeatherType / SetWeather
            if (getenv("HG2_DEBUG")) SDL_Log("weather type %d level %d", type, level);
            if (!particles || getenv("HG2_WEATHER")) return;  // the test weather holds
            if (type >= 0) particles->setWeatherType(type);
            if (level >= 0) particles->setWeatherLevel(level);
        }
        int endCode = -1;
        float endDelay = 0;
        void missionOver(int code, float delay) override {
            if (endCode >= 0) return;
            endCode = code == 1 ? 1 : code == 2 ? 2 : 0;
            endDelay = std::max(0.f, std::min(delay, 30.f));
            SDL_Log("MissionOver(%d, %.1f)", code, delay);
        }
    } world;
    world.scene = &scene;
    world.m = &scene.mission();
    for (auto& o : scene.mission().objects) world.unitNames.push_back(o.name), world.unitTeams.push_back(o.team);
    ScriptSystem scripts(fs, world);
    scripts.verbose = T.verboseScripts;
    world.verbose = T.verboseScripts;
    scripts.load(scene.mission(), &err);
    Player player;
    bool chase = player.init(fs, scene) && !camSet;
    scene.setPlayerObject(player.object());
    player.pilot = true;
    // external camera (FUN_1007c580, the view object's +0x38): orbit +0x20, pitch +0x28 (0 level .. -30 / +80 deg),
    // zoom +0x30 in bounding radii (2 .. 8); all start at 0 / 0 / 2. The death camera (FUN_10092ff0 case 8) saves the
    // pitch and zoom and takes 45 deg at 20 radii.
    float camPitch = 0.f, camOrbit = 0;
    float camZoom = 2.f, savedPitch = 0, savedZoom = 2.f;
    bool deathCam = false;
    const float kPitchMin = -0.5235987f, kPitchMax = 1.3962632f, kCamStep = 0.043633225f;  // -30, 80, 2.5 deg
    // The targeting aim (FUN_10117fb0, fire-control +0x23c / +0x240) spans 30 deg either side and 20 deg up or down.
    // Center Torso restores the forward view.
    float reticleX = 0.f, reticleY = 0.f;
    if (player.active() && T.startX >= 0) {
        const float altitude = scene.hasTerrain() ? scene.groundHeight(T.startX, T.startZ) : player.position().y;
        player.teleport(Vec3(T.startX, altitude, T.startZ));
        player.setYaw(T.startYaw * kDeg);
    }
    Combat combat;
    if (player.active()) combat.init(fs, scene, player.def(), player.object());
    auto setSquadRadar = [&](bool active) {
        combat.setActiveSensors(player.object(), active);
        if (!setup.net)
            for (int mate : mates) combat.setActiveSensors(mate, active);
    };
    auto applyGearChoice = [&](int object, const GearChoice& gear) {
        if (gear.armor > 0) combat.setStats(object, gear.armor, gear.fireControl);
        if (gear.hasSystems) combat.setSystems(object, gear.sensors, gear.maneuver, gear.perks, gear.flaws);
        if (gear.hasLoadout || !gear.weapons.empty()) combat.setLoadout(object, gear.weapons, &gear.startingAmmo);
    };
    combat.multiplayer = setup.net != nullptr;
    combat.friendlyFire = !teamMatch || setup.net->friendlyFire;
    if (player.active() && getenv("HG2_FOOTDBG")) SDL_Log("player object %d", player.object());
    if (player.active()) applyGearChoice(player.object(), setup.player);
    AiSystem ai;
    if (player.active()) ai.init(fs, scene, combat, player);
    // the space world (DAT_1026667c + 0x14d): FUN_1008dba0 creates the world with FUN_100a3ff0(1) when the first
    // object header (0x3a / 0x3b) comes before any terrain, i.e. a mission without terrain; instant action and
    // missions started without the shell get it the same way (the briefing's space flag says the same)
    const bool space = setup.space || scene.mission().terrain.empty();
    world.space = space;
    combat.setSpace(space);
    if (space) player.space = true, ai.setSpace(true);
    if (getenv("HG2_NOZEROG") && player.active()) combat.testClearFlaws(player.object(), 1u << 14);  // test: vacuum damage
    if (space && player.active() && getenv("HG2_DEBUG"))
        SDL_Log("space: the user's gear %s Zero-G Movement (flaw word bit 14)", combat.zeroG(player.object()) ? "has" : "lacks");
    world.ai = &ai;
    // FUN_100d1e20 (the user squad's add-member, vtable 0x10148650 +0x14 over the base FUN_100cce30): gears added
    // to the user's squad get the 0.8 ejection chance (+0xd88); everything else keeps -1. The user's own gear is the
    // squad's leader (+0x470, stored by the base constructor FUN_100cbcd0 without an add), so it is never in a slot
    // and its pilot never ejects in single player.
    // the user's squad (FUN_100d2cd0 -> FUN_100d1930 for the user): its team's automatic sensor switching (+0x235)
    // goes off (FUN_100b88f0(0), the only caller of that setter; no script command reaches it)
    if (player.active()) ai.setAutoSensors(userTeam - 99, false);
    // AddToUserSquad (FUN_100d1e20 -> FUN_100cce30) puts each new member in the first empty slot scanning A0, B0, A1,
    // B1, ... (group A +0x4a4, group B +0xad4, 0x140 apart; the slot goes to brain +0x1c0, B as 4 + index), and in
    // single player nothing takes a member out (FUN_100cd040 is only called by the network code): member i is in
    // group i mod 2 at index i / 2, in the order they join - the launch record's squad order
    for (size_t i = 0; i < mates.size(); i++) {
        combat.setEjectChance(mates[i], 0.8f);
        ai.follow(mates[i], player.object(), int(i % 2), int(i / 2));
        applyGearChoice(mates[i], setup.squad[i].gear);
    }
    if (player.active() && !setup.net) setSquadRadar(false);
    Audio* audio = app.audioOk && !offscreen ? &app.audio : nullptr;
    if (audio && getenv("HG2_DEBUG")) SDL_Log("mission RedBook_Track %d", scene.mission().musicTrack);
    if (audio && scene.mission().musicTrack > 0) audio->playTrack(scene.mission().musicTrack);  // RedBook_Track
    if (audio) {
        world.audio = audio;
        combat.audio = audio;
    }
    world.combat = &combat;
    world.player = player.object();
    world.rosterOff = instant || setup.net;
    for (size_t i = 0; i < mates.size() && i < setup.squad.size(); i++) world.squadPilots.push_back({setup.squad[i].name, mates[i]});
    world.pl = &player;
    FountainSystem fountains;
    fountains.init(scene.mission());
    world.fountains = &fountains;
    // reinforcements from the mission's unit generators: a pool unit comes in at the generator, offset by its bounding
    // radius in a random direction (FUN_1005c4e0), with its template's script restarted or the generator's
    auto placeAt = [&](int idx, const Vec3& p, float yaw, bool snapToTerrain = true) {
        MissionObject& mo = scene.missionRW().objects[size_t(idx)];
        mo.pos[0] = p.x, mo.pos[1] = snapToTerrain && scene.hasTerrain() ? scene.groundHeight(p.x, p.z) : p.y;
        mo.pos[2] = p.z, mo.rot[0] = yaw / kDeg;
        mo.hasQuat = false;
    };
    FountainSystem::Host fhost;
    fhost.spawn = [&](int tpl, const Fountain& f, int reuse) -> int {
        const FountainTemplate& t = scene.mission().fountainTemplates[size_t(tpl)];
        Vec3 at(f.pos[0], f.pos[1], f.pos[2]);
        float yaw = f.rot[0];  // radians in the block
        std::string script = t.script.empty() ? f.script : t.script;
        int idx = reuse;
        if (idx < 0) {
            MissionObject o;
            o.type = t.type, o.defIndex = t.defIndex, o.team = f.team;
            o.pos[0] = at.x, o.pos[1] = at.y, o.pos[2] = at.z;
            o.rot[0] = yaw / kDeg;
            o.hasQuat = false;
            o.name = "fount" + std::to_string(scene.mission().objects.size());
            idx = scene.addObject(o);
            combat.grow(scene.mission().objects.size());
            world.unitNames.push_back(o.name), world.unitTeams.push_back(o.team);
        } else {
            scripts.detachScripts(idx);
            scene.showObject(idx), scene.clearDamage(idx);
        }
        const Vec3 p = at + FountainSystem::spawnOffset(scene.objectRadius(idx));
        // FUN_1005c4e0 places the pool unit at the generator matrix plus its offset, retaining its height.
        placeAt(idx, p, yaw, false);
        if (t.type == 0x55) {
            world.flyers.erase(idx);
            scene.setObjectPose(idx, p, yaw, -1, 0);
            if (t.defIndex >= 0 && size_t(t.defIndex) < scene.mission().defs.size()) {
                const MissionDef& def = scene.mission().defs[size_t(t.defIndex)];
                GearDef gear;
                if (parseGearDef(def.data, def.size, gear)) combat.addUnit(idx, gear);
            }
        } else {
            if (reuse < 0) ai.addUnit(idx);
            else ai.respawn(idx);
            ai.teleport(idx, p, false);
        }
        if (!script.empty()) scripts.attachScript(script, idx);
        if (getenv("HG2_FOUNTDBG")) SDL_Log("fountain: unit %d (template %d) at %.1f,%.1f,%.1f", idx, tpl, p.x, p.y, p.z);
        return idx;
    };
    fhost.recycle = [&](int o) {
        // FUN_1005d610 signals event 10 before removing a living unit from the field.
        scripts.unitSignal(o, EV_RECYCLED);
        if (getenv("HG2_FOUNTDBG")) SDL_Log("fountain: unit %d recycled", o);
        scene.hideObject(o), ai.sleep(o, true);
    };
    fhost.alive = [&](int o) { return combat.alive(o) && !scene.objectHidden(o); };
    fhost.position = [&](int o, Vec3& p) { return ai.position(o, p) || scene.objectPosition(o, p); };
    fhost.inCombat = [&](int o) { return ai.mode(o) == 1; };
    fhost.findNode = [&](const Vec3& p, int& graph, int& node) { return scene.graphNodeAt(p, graph, node); };
    fhost.takeNode = [&](int graph, int node) {
        if (auto* g = const_cast<Scene::GenGraph*>(scene.walkGraph(graph)))
            if (node >= 0 && size_t(node) < g->taken.size()) g->taken[size_t(node)] = true;
    };
    fhost.onGraph = [&](int o, int graph, int node) {
        // FUN_1005c110: with links, ORDER_MOVETONODE (3, flags 0x200, 4.0) to the node's first link, brain +0x1b2 set
        const Scene::GenGraph* g = scene.walkGraph(graph);
        ai.setGraph(o, graph, node);
        if (!g || node < 0 || size_t(node) >= g->links.size() || g->links[size_t(node)].empty()) return;
        int to = g->links[size_t(node)][0];
        if (to < 0 || size_t(to) >= g->nodes.size()) return;
        ai.moveToNode(o, g->nodes[size_t(to)], to);
        if (getenv("HG2_FOUNTDBG")) SDL_Log("fountain: unit %d to graph %d node %d at %.0f,%.0f,%.0f", o, graph, to, g->nodes[size_t(to)].x,
                                            g->nodes[size_t(to)].y, g->nodes[size_t(to)].z);
    };
    Mat4 viewProj;
    bool haveView = false;
    fhost.inView = [&](const Vec3& p, float r) {
        if (!haveView) return false;
        const Mat4& vp = viewProj;
        float x = p.x * vp.m[0][0] + p.y * vp.m[1][0] + p.z * vp.m[2][0] + vp.m[3][0];
        float y = p.x * vp.m[0][1] + p.y * vp.m[1][1] + p.z * vp.m[2][1] + vp.m[3][1];
        float w = p.x * vp.m[0][3] + p.y * vp.m[1][3] + p.z * vp.m[2][3] + vp.m[3][3];
        float k = 2.f * r;
        return w > -r && std::fabs(x) <= w + k && std::fabs(y) <= w + k;
    };
    auto fountainStep = [&](float dt) {
        Vec3 back(0, 0, 1);
        if (!scene.objectAxis(player.object(), 2, back)) {
            Vec3 a0;
            AiSystem::yawAxes(player.yaw(), a0, back);
        }
        std::vector<Vec3> squad;
        for (int mo : mates) {
            Vec3 q;
            if (combat.alive(mo) && ai.position(mo, q)) squad.push_back(q);
        }
        fountains.update(dt, player.position(), back, squad, fhost);
    };
    std::string banner;
    bool strategicMapAccess = true;
    float bannerUntil = 0;
    // instant action (FUN_10092230 for the start, FUN_10094fd0 every frame): the user goes to a random clear team-1
    // spawn point, the enemies to team-2 points (the spawn point's team is the unit's team - 99), each avoiding the
    // point the one before took (FUN_10093d10); they get a fresh brain hunting the user (FUN_100bbf40: HuntUser, no
    // dozing). A destroyed enemy comes back 2 to 3 s later (time() + 2, whole seconds) at another point of its team
    // until it has been destroyed `waves` times; all of them out: success; the user destroyed: failure (both after
    // 4 s). The list (world +0x2884) holds only the enemy fire team (FUN_10084970: launch record +0xb20 pilots, the
    // first at +0xb38, then +0xd70 + k x 0x238, team 2); the user's squad (record +0, +0x250 + k x 0x238) joins the
    // user's squad and is not on it, so mates that go down stay down.
    struct SpawnPt { int object; int team; };
    std::vector<SpawnPt> spawnPts;  // the world's spawn list (+0x2860), mission order
    for (size_t i = 0; i < scene.mission().objects.size(); i++) {
        int t = scene.mission().objects[i].type;
        if (t >= 0x56 && t <= 0x59) spawnPts.push_back({int(i), t - 0x55});
    }
    // FUN_100938b0: the n-th (1-based) point of a team, clear when no unit is inside 3 x its bounding radius
    auto spawnClear = [&](int team, int nth, int& obj, bool includePlayer = true) -> bool {
        obj = -1;
        for (auto& sp : spawnPts)
            if ((team == 0 || sp.team == team) && --nth == 0) {
                obj = sp.object;
                break;
            }
        if (obj < 0) return false;
        Vec3 c;
        scene.objectPosition(obj, c);
        float r = scene.objectRadius(obj), h = 3.f * (r > 0 ? r : 2.f);
        auto inside = [&](const Vec3& q) { return std::fabs(q.x - c.x) < h && std::fabs(q.z - c.z) < h && std::fabs(q.y - c.y) < h; };
        if (includePlayer && player.active() && inside(player.position())) return false;
        bool hit = false;
        ai.forEach([&](int o, int, const Vec3& q, bool alive) { (void)o; if (alive && inside(q)) hit = true; });
        return !hit;
    };
    std::mt19937 iaSpawnRandom{uint32_t(SDL_GetPerformanceCounter())};
    // FUN_10093d10: a random point of the team (not `avoid` when there are others), else the next clear one round
    auto pickSpawn = [&](int team, int avoid, int& obj) -> int {
        int n = 0;
        for (auto& sp : spawnPts) n += team == 0 || sp.team == team;
        obj = -1;
        if (n == 0) return 0;
        int k = std::uniform_int_distribution<int>(1, n)(iaSpawnRandom);
        if (k == avoid && n > 1 && ++k > n) k = 1;
        if (spawnClear(team, k, obj)) return k;
        for (int j = k;;) {
            if (++j == avoid) ++j;
            if (j > n) j = 1;
            if (j == k) break;
            if (spawnClear(team, j, obj)) return j;
        }
        obj = -1;
        return 0;
    };
    auto placedYaw = [&](int object) {
        Vec3 back;
        if (scene.objectAxis(object, 2, back) && std::hypot(back.x, back.z) > 1e-6f)
            return std::atan2(back.x, back.z);
        return float(scene.mission().objects[size_t(object)].rot[0]) * kDeg;
    };
    if (!instant && !setup.net && !space && player.active() && T.startX < 0) {
        // Ground missions use the first clear team-1 marker. The space tutorial uses its authored user position.
        int spawn = -1;
        if (spawnClear(1, 1, spawn, false)) {
            Vec3 position;
            if (scene.objectPosition(spawn, position)) {
                player.teleport(position);
                player.setYaw(placedYaw(spawn));
            }
        }
    }
    struct IaState { int deaths = 0, lastSpawn = 0xffff; bool wasAlive = true; double respawnAt = -1; };
    // FUN_10094fd0 times the comeback on the C library's time() - whole seconds: the first frame it sees the unit
    // destroyed sets +0x1a0 = time() + 2 (fild / fsubs -2.0, exact), and the unit returns on the first frame
    // time() > +0x1a0, i.e. 2 to 3 s later depending on where in the second it fell. The port keeps that clock
    // as whole seconds of the session time, offset by the wall clock's fraction of a second at the start.
    double iaPhase = 0;
    {
        SDL_Time now = 0;
        if (SDL_GetCurrentTime(&now)) iaPhase = double(now % 1000000000) * 1e-9;
    }
    auto iaClock = [&]() { return std::floor(double(scripts.time()) + iaPhase); };
    std::vector<IaState> ia(iaUnits.size());
    auto iaReset = [&](size_t i) {  // FUN_100bbf40 plus the shell's gear choices
        int idx = iaUnits[i];
        applyGearChoice(idx, setup.enemies[i].gear);
        ai.command(idx, "nonCombatTactic", 0, 0, 0, "HuntUser");
        ai.setAutoSleep(idx, false);
    };
    auto iaPlace = [&](size_t i) -> bool {
        int idx = iaUnits[i], obj = -1;
        int k = pickSpawn(scene.mission().objects[size_t(idx)].team - 99, ia[i].lastSpawn, obj);
        ia[i].lastSpawn = k;
        if (!k || obj < 0) return false;
        Vec3 p;
        scene.objectPosition(obj, p);
        placeAt(idx, p, placedYaw(obj));
        return true;
    };
    if (instant) {
        int obj = -1;
        if (player.active() && pickSpawn(userTeam - 99, 0xffff, obj) && obj >= 0) {
            Vec3 p;
            scene.objectPosition(obj, p);
            float yaw = placedYaw(obj);
            player.teleport(p), player.setYaw(yaw);
            Vec3 a0, a2;
            AiSystem::yawAxes(yaw, a0, a2);
            for (size_t i = 0; i < mates.size(); i++) {  // the squad formed round the user (FUN_100cc8f0)
                Vec3 q = AiSystem::formationPoint(int(i % 2), int(i / 2), player.position(), a0, a2);
                ai.teleport(mates[i], q), ai.face(mates[i], q - a2 * 10.f);
            }
        }
        int prev = 0xffff;
        for (size_t i = 0; i < iaUnits.size(); i++) {
            ia[i].lastSpawn = prev;
            if (iaPlace(i)) {
                const MissionObject& mo = scene.mission().objects[size_t(iaUnits[i])];
                Vec3 q(float(mo.pos[0]), 0, float(mo.pos[2])), a0, a2;
                AiSystem::yawAxes(float(mo.rot[0]) * kDeg, a0, a2);
                ai.teleport(iaUnits[i], q), ai.face(iaUnits[i], q - a2 * 10.f);
            }
            prev = ia[i].lastSpawn;
            iaReset(i);
        }
        SDL_Log("instant action: %zu enemies, %d lives each, %zu spawn points", iaUnits.size(), setup.waves, spawnPts.size());
    }
    auto iaStep = [&]() {
        if (!instant || world.endCode >= 0) return;
        if (player.active() && !combat.alive(player.object())) {
            world.missionOver(0, 4.f);
            return;
        }
        bool done = true;
        for (size_t i = 0; i < iaUnits.size(); i++) {
            int idx = iaUnits[i];
            bool alive = combat.alive(idx);
            if (!alive && ia[i].wasAlive) ia[i].deaths++;  // FUN_100f95d0: +0x199
            ia[i].wasAlive = alive;
            if (alive) {
                done = false;
                continue;
            }
            if (ia[i].deaths >= setup.waves) continue;
            done = false;
            if (ia[i].respawnAt < 0) {
                ia[i].respawnAt = iaClock() + 2.0;
            } else if (iaClock() > ia[i].respawnAt) {
                ia[i].respawnAt = -1;
                const bool relocated = iaPlace(i);
                // FUN_10094fd0 keeps the destroyed unit's pose if it cannot find a clear spawn.
                Vec3 wreck;
                const bool keepWreck = !relocated && scene.objectPosition(idx, wreck);
                if (keepWreck) placeAt(idx, wreck, placedYaw(idx), false);
                scene.clearDamage(idx);
                ai.respawn(idx);
                if (relocated) {
                    const MissionObject& mo = scene.mission().objects[size_t(idx)];
                    Vec3 q(float(mo.pos[0]), 0, float(mo.pos[2])), a0, a2;
                    AiSystem::yawAxes(float(mo.rot[0]) * kDeg, a0, a2);
                    ai.teleport(idx, q), ai.face(idx, q - a2 * 10.f);
                } else if (keepWreck) {
                    ai.scriptTeleport(idx, wreck);
                }
                iaReset(i);
                ia[i].wasAlive = true;
                if (getenv("HG2_DEBUG")) SDL_Log("instant action: enemy %d back (%d/%d) at spawn %d", idx, ia[i].deaths, setup.waves, ia[i].lastSpawn);
            }
        }
        if (done) world.missionOver(1, 4.f);
    };
    // ambient sound objects: buildings / props whose definition names a looping sound (Sounds.lst EAR_PERF_LOOP).
    // Every object plays its own instance (FUN_1012f608 makes one EAR event per object), at EAR's level for its
    // distance; looping sounds share EAR channel 2, registered with 16 voices at the high sound setting
    // (FUN_1012e708 -> RegisterChannel(2, 0x10, .., 16 << 16)). Which voices EAR keeps when more are due is not
    // decoded: the port keeps the 16 loudest.
    struct Ambient { int object; std::string wav; int handle = -1; };
    std::vector<Ambient> ambients;
    if (audio) {
        const Mission& mm = scene.mission();
        for (size_t i = 0; i < mm.objects.size(); i++) {
            const auto& o = mm.objects[i];
            if (int(i) == player.object() || o.defIndex < 0 || size_t(o.defIndex) >= mm.defs.size()) continue;
            if (o.type == 0x48 || o.type == 0x4e || o.type == 0x4f || o.type == 0x4b) continue;  // units have engines
            GearDef g;
            if (!parseGearDef(mm.defs[size_t(o.defIndex)].data, mm.defs[size_t(o.defIndex)].size, g) || g.soundMotor.empty()) continue;
            const Audio::SoundInfo* si = audio->info(g.soundMotor);
            if (si && si->loop) ambients.push_back({int(i), g.soundMotor});
        }
        if (getenv("HG2_DEBUG")) {
            std::map<std::string, int> n;
            for (auto& a : ambients) n[a.wav]++;
            for (auto& [w, k] : n) SDL_Log("ambient %s x%d", w.c_str(), k);
        }
    }
    auto updateAmbient = [&]() {
        std::vector<std::pair<float, Ambient*>> due;
        for (auto& a : ambients) {
            Vec3 p;
            if (scene.objectHidden(a.object) || !scene.objectPosition(a.object, p)) continue;
            float lv = audio->loopLevel(a.wav, p);
            if (lv > 0) due.push_back({lv, &a});
        }
        std::sort(due.begin(), due.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
        if (due.size() > 16) due.resize(16);
        for (auto& a : ambients) {
            bool on = std::any_of(due.begin(), due.end(), [&](const auto& d) { return d.second == &a; });
            Vec3 p;
            if (on && a.handle < 0) a.handle = audio->startLoop(a.wav, 0.f);
            if (!on && a.handle >= 0) audio->stopLoop(a.handle), a.handle = -1;
            if (a.handle >= 0 && scene.objectPosition(a.object, p)) audio->setLoop(a.handle, 1.f, &p);
        }
    };
    Particles particles;
    // the particle setting picks the original's detail (DAT_101fcf44 +0xb0: 0 low, 1 high, 2 medium)
    particles.init(fs, r, app.settings.particles <= 0 ? 0 : app.settings.particles == 1 ? 2 : 1);
    if (scene.hasTerrain()) {
        particles.groundHeight = [&](float x, float z) { return scene.groundHeight(x, z); };
        particles.groundNormal = [&](float x, float z) { return scene.groundNormal(x, z); };
    }
    world.particles = &particles;
    if (const char* w = getenv("HG2_WEATHER")) {  // test: "type:level", e.g. 1:3
        particles.setWeatherType(atoi(w));
        particles.setWeatherLevel(atoi(strchr(w, ':') ? strchr(w, ':') + 1 : "3"));
    }
    // weather sounds: the rain loop (FUN_100f7560: Envrain2.wav for the light levels, Envrain1.wav for the heavy)
    // and the thunder at each lightning strike (FUN_100f7c40, envthnd1.wav)
    int rainLoop = -1, rainLoopKind = -1;
    particles.onLightning = [&](const Vec3& at) {
        if (getenv("HG2_DEBUG")) SDL_Log("lightning at %.0f,%.0f", at.x, at.z);
        if (audio) audio->play("envthnd1.wav", 1.f, &at);
    };
    auto weatherSound = [&]() {
        int k = particles.rainSound();
        if (!audio || k == rainLoopKind) return;
        if (rainLoop >= 0) audio->stopLoop(rainLoop), rainLoop = -1;
        rainLoopKind = k;
        if (k < 0) return;
        const char* wav = k == 0 ? "Envrain2.wav" : "Envrain1.wav";
        rainLoop = audio->startLoop(wav, 1.f);
        if (getenv("HG2_DEBUG")) SDL_Log("rain loop %s", wav);
    };
    combat.particles = &particles;
    player.particles = &particles;
    ai.setParticles(&particles);
    world.sceneRW = &scene;
    // ArtilleryStrike (the "Artillery" object, FUN_100348b0 / FUN_100349d0 / FUN_10034a50): once the delay has run
    // a 0.5 s timer starts; each time it runs out a shell is released at rest 150 m above the script's point,
    // offset by 0..30 m (-15) in x and z, until `count` have gone
    auto updateStrikes = [&](float dt) {
        for (auto& st : world.strikes) {
            if (st.left <= 0 || (st.wait -= dt) > 0) continue;
            if ((st.timer -= dt) >= 0) continue;
            float x = st.p.x + float(rand() % 30000) * 0.001f - 15.f, z = st.p.z + float(rand() % 30000) * 0.001f - 15.f;
            combat.artilleryShell(Vec3(x, st.p.y + 150.f, z));
            st.left--, st.timer = 0.5f;
        }
        world.strikes.erase(std::remove_if(world.strikes.begin(), world.strikes.end(), [](const World::Strike& st) { return st.left <= 0; }),
                            world.strikes.end());
    };
    ai.onEvent = [&](int obj, int ev) { scripts.unitSignal(obj, ev); };
    // engine events from combat: hits (11, 12 while the user shoots), damaged (2), destroyed (5)
    std::map<int, float> lastHitEvent;
    auto drainCombatEvents = [&]() {
        for (auto& n : combat.nearShots) ai.nearMiss(n.victim, n.shooter);
        combat.nearShots.clear();
        std::map<int, int> damageEvents;
        for (auto& h : combat.hits) {
            ai.hitBy(h.victim, h.shooter);
            if (h.level >= 2) {  // flinch (light hits only now and then)
                if (h.victim == player.object()) player.hitReaction(h.level);
                else if (h.level >= 3 || rand() % 3 == 0) ai.hitReaction(h.victim, h.level);
            }
            if (setup.net) {
                float& last = lastHitEvent[h.victim];
                if (last > 0.f && scripts.time() - last < 0.5f) continue;
                last = scripts.time();
                scripts.unitSignal(h.victim, h.level);
            } else if (h.damageEvent) {
                // The brain keeps the most recent damage event until FUN_100b9df5 consumes it.
                damageEvents[h.victim] = h.damageEvent;
            }
            scripts.unitSignal(h.victim, EV_HIT);
            if (h.shooter == player.object()) scripts.unitSignal(h.victim, EV_HIT_BY_USER);
        }
        for (const auto& [victim, severity] : damageEvents) {
            scripts.unitSignal(victim, severity);
            scripts.unitSignal(victim, EV_DAMAGE);
        }
        combat.hits.clear();
        combat.damaged.clear();
        for (int obj : combat.destroyed) {
            scripts.unitSignal(obj, EV_DESTROYED);
            for (size_t i = 0; i < mates.size(); i++)
                if (mates[i] == obj) {
                    if (combat.ejected(obj)) {  // FUN_10062980: the pilot got out (squad slots: 0.8 chance)
                        banner = setup.squad[i].name + " EJECTED", bannerUntil = scripts.time() + 3.f;
                    } else {
                        res.squadLost.push_back(setup.squad[i].name);
                        banner = setup.squad[i].name + " IS DOWN", bannerUntil = scripts.time() + 3.f;
                    }
                }
        }
        combat.destroyed.clear();
        combat.ejectedList.clear();
    };
    world.externalView = &external;
    if (audio) {
        player.audio = audio, player.engineLoop = true;
        ai.setAudio(audio);
    }
    // FUN_1007d0e0 sets the internal view from the full animated POV transform.
    auto pilotFrame = [&] {
        Mat4 frame;
        const bool posed = player.active() && scene.frameWorldMatrix(player.object(), "pov", frame);
        if (posed) return frame;
        Vec3 eye, unused;
        const float orbit = player.twist - player.legAngle();
        player.cockpitCamera(eye, unused, 0.f, orbit);
        return Mat4::rotY(player.yaw() + orbit) * Mat4::translate(eye);
    };
    auto aimedFrame = [&] {
        const float yawDirection = setup.net ? -1.f : 1.f;
        const float yaw = yawDirection * std::clamp(reticleX, -1.f, 1.f) * 30.f * kDeg;
        const float pitch = std::clamp(reticleY, -1.f, 1.f) * 20.f * kDeg;
        return Mat4::rotX(pitch) * Mat4::rotY(yaw) * pilotFrame();
    };
    // player-attached camera: cockpit (internal) or external
    auto viewCamera = [&](Vec3& eye, Vec3& at, Vec3& up) {
        up = Vec3(0, 1, 0);
        if (external) {
            up = player.chaseCamera(eye, at, camPitch, camOrbit, camZoom);
            if (!scene.hasTerrain()) return;
            // FUN_1007c070: 16 samples from the sphere centre to the eye, each wanting the ground below it by a
            // clearance growing 0.1375 x the view's near half-height (taken as 0.75) a sample; the eye is raised by the
            // worst shortfall, looks back at the centre, and the pitch becomes the new tilt (it stays raised)
            Vec3 step = (eye - at) * 0.0625f;
            float worst = 0, clear = 0;
            Vec3 p = at;
            for (int i = 0; i < 16; i++, p = p + step, clear += 0.75f * 0.1375f) {
                float m = p.y - scene.groundHeight(p.x, p.z) - clear;
                if (m < worst) worst = m;
            }
            if (worst < 0) {
                eye.y -= worst;
                Vec3 d = eye - at;
                float len = length(d);
                if (len > 1e-3f) camPitch = std::acos(std::min(1.f, std::sqrt(d.x * d.x + d.z * d.z) / len));
            }
        } else {
            const bool aimView = !setup.net && !scripts.cinematic.active && !scripts.cinematicMode;
            const Mat4 frame = aimView ? aimedFrame() : pilotFrame();
            eye = frame.transformPoint({});
            at = eye + frame.transformDir(Vec3(0, 0, -1));
            up = frame.transformDir(Vec3(0, 1, 0));
        }
    };
    auto reticleRay = [&](Vec3& eye, Vec3& direction) {
        // the reticle's direction (FUN_10117fb0: yaw = 30 x reticle X, pitch = 20 x reticle Y degrees, stored on the
        // weapon at +0x1e8 / +0x1ec) from the pilot's eye (the model's pov frame), whatever the view
        const Mat4 frame = aimedFrame();
        eye = frame.transformPoint({});
        direction = normalize(frame.transformDir(Vec3(0, 0, -1)));
    };
    auto aimPoint = [&](Vec3& muzzle, Vec3& aim, bool firing = false) {
        Vec3 eye, dir;
        reticleRay(eye, dir);
        if (!combat.muzzle(player.object(), muzzle))
            muzzle = player.position() + Vec3(0, 5.f, 0) + Vec3(-std::sin(player.yaw()), 0, -std::cos(player.yaw())) * 2.f;
        // Converge from the weapon hardpoint onto the visible surface along the reticle's line.
        constexpr float reach = 300.f;
        const Vec3 end = eye + dir * reach;
        float f = scene.terrainRay(eye, end);
        if (firing) {
            float objectFraction;
            scene.raycast(eye, end, player.object(), objectFraction);
            f = std::min(f, objectFraction);
        }
        aim = eye + dir * (reach * std::clamp(f, 0.05f, 1.f));
    };
    if (!camSet) {
        cam.pos = scene.startPosition() + Vec3(0, 12, 0);
        if (scene.hasTerrain()) cam.pos.y = std::max(cam.pos.y, scene.groundHeight(cam.pos.x, cam.pos.z) + 10);
    }
    float sniperZoom = 1.f, sniperSensitivity = 1.f;
    bool imaging = false;
    auto cockpit = [&] {
        return chase && !external && !scripts.cinematic.active && !scripts.cinematicMode;
    };
    auto frameParams = [&]() {
        FrameParams fp = scene.frameDefaults();
        float aspect = float(r.width() > 0 ? r.width() : width) / float(r.height() > 0 ? r.height() : height);
        fp.eye = cam.pos;
        if (T.noFog) fp.fogIntensity = 0;
        float ce[3], ca[3];
        if (scripts.cinematicCamera(ce, ca)) {  // scripted camera path
            Vec3 eye(ce[0], ce[1], ce[2]), at(ca[0], ca[1], ca[2]);
            if (scene.hasTerrain()) eye.y = std::max(eye.y, scene.groundHeight(eye.x, eye.z) + 1.5f);
            fp.eye = eye;
            fp.view = Mat4::lookAt(eye, at, Vec3(0, 1, 0));
        } else if (chase) {
            Vec3 eye, at, up;
            viewCamera(eye, at, up);
            fp.eye = eye;
            fp.view = Mat4::lookAt(eye, at, up);
        } else {
            fp.view = Mat4::lookAt(cam.pos, cam.pos + cam.forward(), Vec3(0, 1, 0));
        }
        const float zoom = cockpit() ? sniperZoom : 1.f;
        const float fov = 2.f * std::atan(std::tan(30.f * kDeg) / zoom);
        fp.proj = Mat4::perspective(fov, aspect, 6000.f, 0.5f);  // near/far swapped: reversed Z
        if (imaging && cockpit()) {
            // FUN_10093757 selects the alternate light (DAT_10185888) for the cockpit. Its red and blue
            // terms are zero and its green ambient/diffuse gains are 0.5/0.2.
            fp.imaging = true;
            fp.ambient = {0.f, 0.5f, 0.f};
            fp.lightColor = {0.f, 0.2f, 0.f};
            fp.fogColor = {0.f, fp.fogColor.y * 0.5f, 0.f};
            fp.clearColor = fp.fogColor;
        }
        return fp;
    };
    Hud hud;
    enum class MatchChat { Closed, Public, Team };
    MatchChat matchChat = MatchChat::Closed;
    std::string chatLine;
    bool showMatchStats = true;
    auto setMatchChat = [&](MatchChat channel) {
        if (channel == MatchChat::Closed) {
            if (matchChat != MatchChat::Closed) SDL_StopTextInput(app.win);
            chatLine.clear();
        } else if (matchChat == MatchChat::Closed) {
            SDL_StartTextInput(app.win);
        }
        matchChat = channel;
    };
    bool consoleOpen = false;
    std::string consoleLine;
    std::vector<std::string> consoleHistory;
    auto consoleLog = [&](std::string line) {
        if (consoleHistory.size() == 8) consoleHistory.erase(consoleHistory.begin());
        consoleHistory.push_back(std::move(line));
    };
    auto setConsole = [&](bool open) {
        if (consoleOpen == open) return;
        consoleOpen = open;
        if (open) SDL_StartTextInput(app.win);
        else SDL_StopTextInput(app.win), consoleLine.clear();
    };
    auto executeConsole = [&](const std::string& line) {
        std::istringstream args(line);
        std::string first, second, value, tail;
        if (!(args >> first)) return;
        first = lower(first);
        consoleLog("> " + line);
        if (first == "help") {
            consoleLog("set all|sfx|voice|audioTrack 0-100");
            consoleLog("set mission 0|1|2    self destruct engage");
            return;
        }
        if (first == "self" && args >> second >> value && lower(second) == "destruct" && lower(value) == "engage" && !(args >> tail)) {
            combat.destroy(player.object());
            return;
        }
        if (first != "set" || !(args >> second >> value) || args >> tail) {
            consoleLog("Unknown command. Type help.");
            return;
        }
        int amount = 0;
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), amount);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || amount < 0 || amount > 100) {
            consoleLog("Enter a number between 0 and 100.");
            return;
        }
        second = lower(second);
        if (second == "mission") {
            if (amount > 2) {
                consoleLog("Mission outcome must be 0, 1 or 2.");
                return;
            }
            // FUN_100b59b0 takes 0 = success, 1 = partial success, 2 = failure.
            static const int missionCodes[] = {1, 2, 0};
            world.missionOver(missionCodes[amount], 4.f);
            setConsole(false);
            return;
        }
        if (!audio) {
            consoleLog("Audio is unavailable.");
            return;
        }
        const float volume = amount / 100.f;
        if (second == "all") audio->masterVolume = volume;
        else if (second == "sfx") audio->effectsVolume = volume;
        else if (second == "voice") audio->dialogVolume = volume;
        else if (second == "audiotrack") audio->musicVolume = volume;
        else {
            consoleLog("Unknown audio command. Type help.");
            return;
        }
        consoleLog("Volume set to " + std::to_string(amount) + "%.");
    };
    std::optional<Vec3> laserPoint;
    std::deque<Vec3> laserHits;
    bool laserAiming = false, setLaserNav = false, grenadeRequested = false;
    float missionClock = 0;
    std::string damageMsg;
    float damageMsgUntil = 0;
    bool paused = false;
    int pauseHover = -1;
    float pauseMouseX = -1, pauseMouseY = -1;
    static const char* kPauseItems[] = {"RESUME MISSION", "ABORT MISSION", "QUIT GAME"};
    auto pauseItemRect = [&](int i, float& x, float& y, float& w, float& h) {
        int W = r.width() > 0 ? r.width() : width, H = r.height() > 0 ? r.height() : height;
        float s = std::max(1.f, float(H) / 720.f);
        w = 320 * s, h = 40 * s, x = W * 0.5f - w * 0.5f, y = H * 0.42f + float(i) * 52 * s;
    };
    auto pauseItemAt = [&](float px, float py) {
        for (int i = 0; i < int(std::size(kPauseItems)); ++i) {
            float x, y, w, h;
            pauseItemRect(i, x, y, w, h);
            if (px >= x && px < x + w && py >= y && py < y + h) return i;
        }
        return -1;
    };
    // FUN_10114210 accepts the object the reticle ray hit separately from the radar contact lists.
    int& userTarget = world.userTarget;
    int radarRange = 300;
    bool opticalTarget = false;
    auto selectTarget = [&](int object, bool optical = false) {
        userTarget = object, opticalTarget = optical;
        if (getenv("HG2_TARGETDBG")) SDL_Log("target: %d (%s)", object, optical ? "reticle" : "radar");
    };
    auto visibleTarget = [&](int i) {
        const auto& objects = scene.mission().objects;
        if (i < 0 || size_t(i) >= objects.size() || i == player.object() || !combat.alive(i) || scene.objectHidden(i))
            return false;
        // Reticle selection can inspect scripted structures with no destructible hit points, such as S12's prison.
        return combat.damageable(i) || (!setup.net && !objects[size_t(i)].script.empty());
    };
    auto targetable = [&](int i, bool friendly) {
        const auto& objs = scene.mission().objects;
        if (!player.active() || !visibleTarget(i)) return false;
        const auto& o = objs[size_t(i)];
        int ptm = objs[size_t(player.object())].team;
        if (!isUnitObjectType(o.type) || o.team < 100) return false;
        if (friendly) return o.team == ptm;
        // only contacts on the user's radar (the targeting FUN_10114210 cycles the radar's contact lists)
        return o.team != ptm && combat.detectedBy(i, ptm);
    };
    auto contacts = [&](bool friendly) {
        std::vector<std::pair<float, int>> l;
        const auto& objs = scene.mission().objects;
        for (size_t i = 0; i < objs.size(); i++) {
            Vec3 p;
            if (!targetable(int(i), friendly) || !scene.objectPosition(int(i), p)) continue;
            const float distance = length(p - player.position());
            // The original rebuilds each selectable radar list from contacts inside +0x730.
            if (!setup.net && distance > radarRange) continue;
            l.push_back({distance, int(i)});
        }
        std::sort(l.begin(), l.end());
        return l;
    };
    auto canUseTargeting = [&]() {
        const int user = player.object();
        return player.active() && combat.alive(user) && combat.sensorsOk(user) && !combat.radarJammed(user);
    };
    auto pickTarget = [&]() {  // Target At Reticle
        if (!canUseTargeting()) return;
        const WeaponDef* weapon = combat.selectedPlayerWeapon();
        if (!setup.net && weapon && (weapon->guidedMissile() || weapon->guidedMortar())) return;
        Vec3 eye, dir;
        reticleRay(eye, dir);
        const Vec3 end = eye + dir * 800.f;
        float fraction;
        const int object = scene.raycast(eye, end, player.object(), fraction);
        if (visibleTarget(object) && fraction <= scene.terrainRay(eye, end)) selectTarget(object, true);
    };
    bool cycleFriendly = false;
    auto cycleTarget = [&](int step, bool friendly = false) {
        if (!canUseTargeting()) return;
        // FUN_10114210 keeps the radar list chosen by Target Enemy or Target Friendly for both cycle keys.
        auto l = contacts(step != 0 && !setup.net ? cycleFriendly : friendly);
        if (l.empty()) {
            if (step == 0 && !setup.net) selectTarget(-1);
            return;
        }
        if (step == 0) cycleFriendly = friendly;
        const int count = int(l.size());
        const auto current = std::find_if(l.begin(), l.end(), [&](const auto& contact) { return contact.second == userTarget; });
        int next = step < 0 ? count - 1 : 0;
        if (step && current != l.end()) next = (int(current - l.begin()) + step + count) % count;
        selectTarget(l[size_t(next)].second);
    };
    auto validateTarget = [&]() {
        if (userTarget < 0) return;
        if (!canUseTargeting() || !visibleTarget(userTarget)) {
            selectTarget(-1);
            return;
        }
        const bool friendly = scene.mission().objects[size_t(userTarget)].team == userTeam;
        if (!opticalTarget && !targetable(userTarget, friendly)) selectTarget(-1);
    };
    int previousScriptTarget = -1;
    auto updateScripts = [&](float dt) {
        validateTarget();
        // FUN_100b9fe0 raises event 27 when the player's selected-target flag becomes set.
        if (!setup.net && userTarget >= 0 && userTarget != previousScriptTarget)
            scripts.unitSignal(userTarget, EV_TARGETED_BY_USER);
        previousScriptTarget = userTarget;
        scripts.update(dt);
    };
    auto canOrderAttack = [&](int object) {
        return targetable(object, false) || (opticalTarget && object == userTarget && visibleTarget(object) &&
               scene.mission().objects[size_t(object)].team != userTeam);
    };
    // squad commands (Defaults.dft: Ctrl+T attack my target, Ctrl+D defend my target, Ctrl+S hold ground, Ctrl+R
    // regroup, Ctrl+A fire at will, Ctrl+G go to the selected nav point)
    static const char* const orderNames[] = {"ATTACK", "DEFEND", "HOLD GROUND", "REGROUP", "FIRE AT WILL", "GO TO NAV POINT", "SCOUT"};
    auto squadAvailable = [&](int group, int member) {
        if (ai.squadSize(player.object(), group, member) <= 0) {
            banner = "NO SQUAD MEMBERS AVAILABLE", bannerUntil = scripts.time() + 1.5f;
            return false;
        }
        if (!combat.commsOk(player.object())) {
            banner = "COMMS DOWN", bannerUntil = scripts.time() + 1.5f;
            return false;
        }
        return true;
    };
    enum { currentTarget = -2 };
    auto issueOrder = [&](int k, int group = -1, int member = -1, const Vec3* destination = nullptr, int target = currentTarget) {
        if (k < 0 || k >= int(std::size(orderNames)) || !squadAvailable(group, member)) return;
        if (target == currentTarget) target = userTarget;
        int order = k == 0 ? AiSystem::OrderAttack : k == 1 ? AiSystem::OrderDefend : k == 2 ? AiSystem::OrderHold
                  : k == 3 ? AiSystem::OrderRegroup : k == 4 ? AiSystem::OrderFireAtWill : k == 5 ? AiSystem::OrderGoto : AiSystem::OrderScout;
        int obj = -1;
        Vec3 pos = player.position();
        bool ok = true;
        if (order == AiSystem::OrderAttack) obj = target, ok = canOrderAttack(obj);
        if (order == AiSystem::OrderDefend && !destination) obj = target >= 0 ? target : player.object(), ok = combat.alive(obj);
        if (destination) pos = *destination;
        if (order == AiSystem::OrderGoto) {
            float cp[3];
            ok = destination || scripts.checkpointPosition(scripts.selectedCheckpoint, cp);
            if (ok) pos = destination ? *destination : Vec3(cp[0], cp[1], cp[2]);
        }
        if (ok) {
            ai.squadOrder(player.object(), order, obj, pos, group, member);
            banner = destination && order == AiSystem::OrderGoto ? "SQUAD: MOVE" : std::string("SQUAD: ") + orderNames[k];
            bannerUntil = scripts.time() + 2.f;
            if (audio) audio->play("general.wav", 0.6f);
        } else {
            banner = order == AiSystem::OrderGoto ? "NO NAV POINT SELECTED" : "NO TARGET", bannerUntil = scripts.time() + 1.5f;
        }
        if (getenv("HG2_TACDBG")) SDL_Log("squad order %d: %s (%.0f,%.0f)", order, banner.c_str(), pos.x, pos.z);
    };
    TacticalMap tacticalMap;
    const bool renderMapTerrain = !setup.net && scene.hasTerrain();
    TacticalMap::Placement mapPlacement = TacticalMap::Placement::None;
    bool mapOpen = false, mapSettings = false, goalsOpen = false;
    enum class Orders { Closed, Recipient, Action, Attack, Defend, Checkpoint, Settings, Engagement, Tactics, Spacing };
    Orders orders = Orders::Closed;
    int orderGroup = -1, orderMember = -1;
    enum class HudDisplay { Full, Instruments, Hidden };
    HudDisplay hudDisplay = HudDisplay::Full;
    static constexpr uint32_t hudPalette[] = {0xffffffffu, 0xfff003ffu, 0x0337ffffu, 0xd20004ffu, 0x32ff03ffu, 0x000000ffu, 0xd77400ffu};
    int hudColor = 4;
    auto cycleRadar = [&]() {
        if (!combat.sensorsOk(player.object())) return;
        radarRange = radarRange < 400 ? radarRange + 50 : 50;
        combat.setSensorReach(player.object(), float(radarRange));
    };
    int goalsScroll = 0, mapRecipient = 0;
    float mapMouseX = -1, mapMouseY = -1;
    auto mapMarkers = [&]() {
        std::vector<TacticalMap::Marker> marks;
        if (!player.active()) return marks;
        marks.push_back({player.position(), 0x91eeffffu, "YOU"});
        for (int i = 0; i < 26; ++i) {
            float p[3];
            if (!scripts.checkpointPosition(i, p)) continue;
            const auto& checkpoint = scripts.checkpoints[i];
            marks.push_back({Vec3(p[0], p[1], p[2]), checkpoint.reached ? 0x2fa6ffffu : 0xffd36affu,
                             checkpoint.label, scripts.selectedCheckpoint == i, i});
        }
        const auto& objects = scene.mission().objects;
        const bool canTrackHostiles = combat.sensorsOk(player.object()) && !combat.radarJammed(player.object());
        for (size_t i = 0; i < objects.size(); ++i) {
            bool friendly = objects[i].team == userTeam;
            if (!friendly && !canTrackHostiles) continue;
            Vec3 p;
            const bool markedOptically = opticalTarget && int(i) == userTarget && visibleTarget(int(i));
            if ((!targetable(int(i), friendly) && !markedOptically) || !scene.objectPosition(int(i), p)) continue;
            std::string label;
            auto it = std::find(mates.begin(), mates.end(), int(i));
            if (it != mates.end()) label = setup.squad[size_t(it - mates.begin())].name;
            marks.push_back({p, friendly ? 0x8aefa1ffu : 0xff8474ffu, label, userTarget == int(i), -1, int(i)});
        }
        return marks;
    };
    auto mapRecipientName = [&]() -> std::string {
        if (mapRecipient == 0) return "ENTIRE SQUAD";
        if (mapRecipient <= 2) return mapRecipient == 1 ? "ALPHA TEAM" : "BRAVO TEAM";
        return setup.squad[size_t(mapRecipient - 3)].name;
    };
    auto mapGroup = [&]() { return mapRecipient == 1 || mapRecipient == 2 ? mapRecipient - 1 : -1; };
    auto mapMember = [&]() { return mapRecipient >= 3 ? mates[size_t(mapRecipient - 3)] : -1; };
    auto mapOrder = [&](int k, const Vec3* destination = nullptr) { issueOrder(k, mapGroup(), mapMember(), destination); };
    static const char* const formationNames[] = {"Line abreast", "Semi circle", "Column", "Staggered column", "Vee",
                                                  "Wedge", "Echelon left 1", "Echelon right 1", "Echelon left 2", "Echelon right 2"};
    auto orderItems = [&](Orders page) -> std::vector<std::string> {
        switch (page) {
            case Orders::Recipient: return {"Squad", "Red fire team", "Squadmate 1", "Squadmate 2",
                                             "Blue fire team", "Squadmate 3", "Squadmate 4"};
            case Orders::Action: return {"Regroup", "Attack", "Defend", "Hold ground", "Go to checkpoint", "Combat settings"};
            case Orders::Attack: return {"My target", "Closest target", "Weakest target", "Strongest target"};
            case Orders::Defend: return {"My target", "Weakest friendly", "Closest friendly"};
            case Orders::Checkpoint: return {"Alpha", "Bravo", "Charlie", "Delta", "Echo", "Foxtrot", "Golf", "Hotel"};
            case Orders::Settings: return {"Engagement", "Tactics", "Formation spacing"};
            case Orders::Engagement: return {"Fire at will", "Return fire", "Hold fire"};
            case Orders::Tactics: return {"Auto", "Assault front", "Flank left", "Flank right"};
            case Orders::Spacing: return {"Tight", "Normal", "Wide"};
            default: return {};
        }
    };
    auto squadTarget = [&](int choice, bool friendly) {
        if (choice == 0) return userTarget;
        const auto known = contacts(friendly);
        if (known.empty()) return -1;
        if (choice == 1) return known.front().second;
        int target = known.front().second;
        float best = combat.hitpoints(target) + combat.firepower(target);
        for (const auto& entry : known) {
            const float strength = combat.hitpoints(entry.second) + combat.firepower(entry.second);
            if (choice == 2 ? strength < best : strength > best) best = strength, target = entry.second;
        }
        return target;
    };
    auto settingsLabels = [&]() -> std::vector<std::string> {
        if (!mapSettings) return {};
        const auto settings = ai.squadSettings(player.object(), mapGroup(), mapMember());
        auto label = [&](const char* name, Orders page, int value) {
            return std::string(name) + (value >= 0 ? orderItems(page)[size_t(value)] : "Mixed");
        };
        return {mapRecipientName(), label("Engage  ", Orders::Engagement, settings.engagement),
                label("Tactics  ", Orders::Tactics, settings.tactic),
                settings.formation >= 0 ? formationNames[settings.formation] : "Formation  Mixed",
                label("Spacing  ", Orders::Spacing, settings.spacing), "BACK TO ORDERS"};
    };
    auto chooseOrder = [&](int choice) {
        if (choice < 0 || size_t(choice) >= orderItems(orders).size()) return;
        const Orders page = orders;
        orders = Orders::Closed;
        switch (page) {
            case Orders::Recipient: {
                orderGroup = choice == 1 ? 0 : choice == 4 ? 1 : -1;
                const int slot = choice == 2 ? 0 : choice == 3 ? 1 : choice == 5 ? 2 : choice == 6 ? 3 : -1;
                if (slot >= int(mates.size())) {
                    banner = "SQUADMATE UNAVAILABLE", bannerUntil = scripts.time() + 1.5f;
                    return;
                }
                orderMember = slot >= 0 ? mates[size_t(slot)] : -1;
                if (squadAvailable(orderGroup, orderMember)) orders = Orders::Action;
                return;
            }
            case Orders::Action:
                if (choice == 0 || choice == 3) issueOrder(choice == 0 ? 3 : 2, orderGroup, orderMember);
                else orders = choice == 1 ? Orders::Attack : choice == 2 ? Orders::Defend : choice == 4 ? Orders::Checkpoint : Orders::Settings;
                return;
            case Orders::Attack: issueOrder(0, orderGroup, orderMember, nullptr, squadTarget(choice, false)); return;
            case Orders::Defend: issueOrder(1, orderGroup, orderMember, nullptr, squadTarget(choice ? 3 - choice : 0, true)); return;
            case Orders::Checkpoint: {
                float p[3];
                if (scripts.checkpointPosition(choice, p)) {
                    const Vec3 destination(p[0], p[1], p[2]);
                    issueOrder(5, orderGroup, orderMember, &destination);
                } else {
                    banner = "CHECKPOINT UNAVAILABLE", bannerUntil = scripts.time() + 1.5f;
                }
                return;
            }
            case Orders::Settings: orders = choice == 0 ? Orders::Engagement : choice == 1 ? Orders::Tactics : Orders::Spacing; return;
            default: break;
        }
        if (!squadAvailable(orderGroup, orderMember)) return;
        if (page == Orders::Engagement) ai.squadEngagement(player.object(), AiSystem::Engagement(choice), orderGroup, orderMember);
        if (page == Orders::Tactics) ai.squadTactic(player.object(), AiSystem::SquadTactic(choice), orderGroup, orderMember);
        if (page == Orders::Spacing) {
            const auto mate = std::find(mates.begin(), mates.end(), orderMember);
            const int group = mate == mates.end() ? orderGroup : int(mate - mates.begin()) % 2;
            ai.squadSeparation(player.object(), float(32 << choice), group);
        }
        banner = orderItems(page)[size_t(choice)];
        bannerUntil = scripts.time() + 2.f;
        if (getenv("HG2_TACDBG")) SDL_Log("squad setting %s (group %d, member %d)", banner.c_str(), orderGroup, orderMember);
    };
    auto updateFlyers = [&](float dt) {
        for (auto& [obj, f] : world.flyers) {
            if (f.asleep || !world.isAlive(obj)) continue;
            const bool patrolling = f.pts.empty() && f.autopilot && f.pathFollow && !f.assigned.empty();
            if (patrolling) {
                if (f.patrolNode < 0) {
                    float best = 1e30f;
                    for (size_t i = 0; i < f.assigned.size(); ++i) {
                        // PathFollow1's nearest-node search (FUN_100ae3c0) uses horizontal Chebyshev distance.
                        const Vec3 d = f.pos - f.assigned[i];
                        const float distance = std::max(std::fabs(d.x), std::fabs(d.z));
                        if (distance < best) best = distance, f.patrolNode = int(i);
                    }
                } else if (length(f.pos - f.assigned[size_t(f.patrolNode)]) < 0.01f) {
                    f.patrolNode = std::clamp(f.patrolNode + (rand() & 1 ? -1 : 1), 0, int(f.assigned.size()) - 1);
                }
                const Vec3& target = f.assigned[size_t(f.patrolNode)];
                const Vec3 delta = target - f.pos;
                const float distance = length(delta), step = f.speed * dt;
                if (distance <= 0.01f || step <= 0.f) continue;
                if (std::hypot(delta.x, delta.z) > 0.01f) f.yaw = std::atan2(-delta.x, -delta.z);
                f.pos = distance <= step ? target : f.pos + delta * (step / distance);
                scene.setObjectPose(obj, f.pos, f.yaw, -1, 0.f, f.pitch, f.roll);
                if (getenv("HG2_AUTODBG") && distance <= step)
                    SDL_Log("aircraft %d patrol reached node %d at %.1f,%.1f,%.1f", obj, f.patrolNode, f.pos.x, f.pos.y, f.pos.z);
                continue;
            }
            if (f.pts.empty()) continue;
            const float pausedTime = std::min(dt, f.pause);
            f.pause -= pausedTime;
            if (pausedTime > 0.f && f.pause == 0.f && getenv("HG2_AUTODBG"))
                SDL_Log("aircraft %d resumes path at %.2f s", obj, scripts.time());
            float step = f.speed * (dt - pausedTime);
            if (step <= 0.f) continue;
            while (f.idx < f.pts.size()) {
                const Vec3 d = f.pts[f.idx] - f.pos;
                const float len = length(d);
                if (std::hypot(d.x, d.z) > 0.01f) f.yaw = std::atan2(-d.x, -d.z);
                if (len > step) {
                    f.pos += d * (step / len);
                    break;
                }
                f.pos = f.pts[f.idx++];
                step -= len;
            }
            scene.setObjectPose(obj, f.pos, f.yaw, -1, 0.f, f.pitch, f.roll);
            if (f.idx == f.pts.size()) {
                f.pts.clear();
                f.idx = 0;
                if (getenv("HG2_AUTODBG")) SDL_Log("aircraft %d completed path at %.2f s", obj, scripts.time());
                scripts.unitSignal(obj, EV_PATH_END);
            }
        }
    };
    auto updateRails = [&](float dt) {
        for (auto& [obj, r] : world.rails) {
            if (r.dir == 0 || r.throttle <= 0.f || !world.isAlive(obj)) continue;
            // Only elevators clamp the step to 0.06 s (FUN_100740a0).
            const float elapsed = scene.mission().objects[size_t(obj)].type == 0x60 ? std::min(dt, 0.06f) : dt;
            float step = r.throttle * world.railTopSpeed(obj) * elapsed;
            const Vec3 delta = r.pts[size_t(r.target)] - r.pos;
            // FUN_10073d10 advances the node using the largest axis, then moves along the normalized segment.
            const float remaining = std::max({std::abs(delta.x), std::abs(delta.y), std::abs(delta.z)});
            if (remaining <= step) {
                step = remaining;
                r.cur = r.target;
                r.target += r.dir;
                if (--r.count < 1 || r.target < 0 || r.target >= int(r.pts.size())) r.dir = 0;
            }
            r.pos += step > 1e-5f ? normalize(delta) * step : delta;
            scene.setObjectPosition(obj, r.pos);
            if (r.dir == 0) scripts.unitSignal(obj, EV_PATH_END);  // FUN_10073d10 sets brain +0xd0 bit 1.
            if (getenv("HG2_AUTODBG")) SDL_Log("rail %d: point %d -> %d (%d left) at %.0f,%.0f,%.0f", obj, r.cur, r.target, r.count, r.pos.x, r.pos.y, r.pos.z);
        }
    };
    // the user's gear on a scripted path (see World::unitFollowPath): steer at the next point, walk, and drop the
    // order once the user has the controls back
    auto hasPilotControl = [&] {
        return world.control && !scripts.cinematic.active && !scripts.cinematicMode;
    };
    bool userAutoWas = false;
    auto userAutopilot = [&](PlayerInput& pin, bool dead, float dt) {
        if (world.userPath.empty() || dead || !player.active()) return userAutoWas = false, void();
        if (hasPilotControl()) {
            if (userAutoWas) world.userPath.clear();
            userAutoWas = false;
            return;
        }
        userAutoWas = true;
        if (world.userPathPause > 0.f) {
            world.userPathPause = std::max(0.f, world.userPathPause - dt);
            return;
        }
        Vec3 pos = player.position();
        while (world.userPathIdx < world.userPath.size()) {
            Vec3 d = world.userPath[world.userPathIdx] - pos;
            if (d.x * d.x + d.z * d.z > 16.f) break;
            world.userPathIdx++;
        }
        if (world.userPathIdx >= world.userPath.size()) {
            world.userPath.clear();
            scripts.unitSignal(player.object(), EV_PATH_END);
            return;
        }
        Vec3 d = world.userPath[world.userPathIdx] - pos;
        float want = std::atan2(-d.x, -d.z), err = want - player.yaw();
        while (err > 3.14159265f) err -= 6.2831853f;
        while (err < -3.14159265f) err += 6.2831853f;
        pin = PlayerInput{};
        pin.turn = std::max(-1.f, std::min(1.f, err * 2.f));
        pin.throttle = std::fabs(err) < 1.2f ? world.userPathThrottle : 0.f;
        if (getenv("HG2_AUTODBG")) SDL_Log("user autopilot: point %zu/%zu, %.0f m, turn %.2f", world.userPathIdx, world.userPath.size(), std::sqrt(d.x * d.x + d.z * d.z), pin.turn);
    };
    struct Remote {
        int id = -1, obj = -1;
        Player body;
        GearChoice gear;
        NetState st;
        bool have = false;
    };
    std::vector<std::unique_ptr<Remote>> remotes;
    auto drawMatchChat = [&](int width, int height, float scale) {
        if (!setup.net) return;
        constexpr uint64_t displayMs = 8000;
        const uint64_t now = SDL_GetTicks();
        const float x = 16.f * scale, font = 0.8f * scale;
        const float lineHeight = hud.lineHeight(font) + 3.f * scale;
        const float maxWidth = std::min(float(width) - 2.f * x, 580.f * scale);
        float y = height - 120.f * scale;
        if (matchChat != MatchChat::Closed) {
            const std::string prefix = matchChat == MatchChat::Team ? "TEAM > " : "ALL > ";
            const int columns = std::max(1, int((maxWidth - hud.textWidth(prefix + "_", font)) / hud.textWidth("W", font)));
            const std::string tail = chatLine.substr(chatLine.size() - std::min(chatLine.size(), size_t(columns)));
            hud.rect(x - 4.f * scale, y - 2.f * scale, maxWidth + 8.f * scale, lineHeight, 0x09131be0u);
            hud.text(x, y, prefix + tail + "_", 0xffffffffu, font);
            y -= lineHeight + 3.f * scale;
        }
        const auto& messages = setup.net->chat();
        for (size_t shown = 0; shown < std::min<size_t>(4, messages.size()); ++shown) {
            const auto& msg = messages[messages.size() - 1 - shown];
            if (matchChat == MatchChat::Closed && now - msg.receivedAt >= displayMs) break;
            const std::string label = (msg.team ? "[TEAM] " : "") + msg.name + ": " + msg.text;
            const auto lines = hud.wrapText(label, maxWidth, font);
            for (auto line = lines.rbegin(); line != lines.rend() && y >= 0.f; ++line) {
                hud.rect(x - 4.f * scale, y - 1.f * scale, hud.textWidth(*line, font) + 8.f * scale, lineHeight, 0x09131bb0u);
                hud.text(x, y, *line, msg.team ? 0x91eeffffu : 0xffffffffu, font);
                y -= lineHeight;
            }
        }
    };
    auto buildHud = [&](const FrameParams& fp) {
        int W = r.width() > 0 ? r.width() : width, H = r.height() > 0 ? r.height() : height;
        hud.begin(W, H);
        float s = std::max(1.f, float(H) / 720.f);
        const uint32_t green = 0x7cff8cffu, amber = 0xffc040ffu, red = 0xff4030ffu, dim = 0x00000090u;
        bool cine = scripts.cinematic.active || scripts.cinematicMode;
        if (mapOpen && player.active() && !cine) {
            tacticalMap.draw(hud, scene, mapMarkers(), mapRecipientName(), mapPlacement, mapMouseX, mapMouseY,
                             scripts.time() < bannerUntil ? banner : std::string{}, settingsLabels(), renderMapTerrain);
            drawMatchChat(W, H, s);
            r.setOverlay(hud.vertices());
            return;
        }
        if (cine) {  // letterbox during scripted camera work
            hud.rect(0, 0, float(W), H * 0.1f, 0x000000ffu), hud.rect(0, H * 0.9f, float(W), H * 0.1f + 1, 0x000000ffu);
        }
        float goalsRight = float(W);
        const uint32_t instrument = hudPalette[hudColor];
        if (player.active() && chase && !cine && (!external || setup.net) && hudDisplay != HudDisplay::Hidden) {
            if (!setup.net) {
                const float heading = std::atan2(-fp.view.m[0][2], -fp.view.m[2][2]) / kDeg;
                const int firstTick = int(std::ceil((heading - 90.f) / 10.f));
                const int lastTick = int(std::floor((heading + 90.f) / 10.f));
                static const char* const directions[] = {"N", "E", "S", "W"};
                for (int i = firstTick; i <= lastTick; ++i) {
                    const float x = W * 0.5f + (i * 10.f - heading) * (W - 20 * s) / 180.f;
                    const bool cardinal = i % 9 == 0;
                    hud.rect(x, 4 * s, s, (cardinal ? 12.f : 5.f) * s, instrument);
                    if (cardinal) {
                        const char* label = directions[(i / 9 + 4) % 4];
                        hud.text(x - hud.textWidth(label, 0.85f * s) * 0.5f, 18 * s, label, instrument, 0.85f * s);
                    }
                }
            }
            // aim reticle: project the aim point
            Vec3 mz, aim;
            aimPoint(mz, aim);
            Mat4 vp = fp.view * fp.proj;
            auto directionCue = [&](float x, float y, float depth, float extent, uint32_t color) {
                // Behind the cockpit, point to the shorter turn. For a visible direction outside the
                // viewport, use the horizontal or vertical edge closest to the projection.
                const bool horizontal = (depth <= 0.f && !space) || std::abs(x) >= std::abs(y);
                const float side = (horizontal ? x : -y) >= 0.f ? 1.f : -1.f;
                const float cx = W * (0.5f + (horizontal ? side * extent : 0.f));
                const float cy = H * (0.5f + (horizontal ? 0.f : side * extent));
                for (int i = 0; i < 4; ++i) {
                    const float along = i * 2.f * s * side;
                    const float across = (3 - i) * 2.f * s;
                    for (float offset : {-across, across}) {
                        hud.rect(cx + (horizontal ? along : offset) - s,
                                 cy + (horizontal ? offset : along) - s, 2.f * s, 2.f * s, color);
                    }
                }
            };
            float x = aim.x * vp.m[0][0] + aim.y * vp.m[1][0] + aim.z * vp.m[2][0] + vp.m[3][0];
            float y = aim.x * vp.m[0][1] + aim.y * vp.m[1][1] + aim.z * vp.m[2][1] + vp.m[3][1];
            float w = aim.x * vp.m[0][3] + aim.y * vp.m[1][3] + aim.z * vp.m[2][3] + vp.m[3][3];
            if (hudDisplay == HudDisplay::Full && w > 0.1f) {
                float sx = (x / w * 0.5f + 0.5f) * W, sy = (0.5f - y / w * 0.5f) * H, c = 9 * s;
                hud.rect(sx - c, sy - s, c * 0.7f, 2 * s, instrument), hud.rect(sx + c * 0.3f, sy - s, c * 0.7f, 2 * s, instrument);
                hud.rect(sx - s, sy - c, 2 * s, c * 0.7f, instrument), hud.rect(sx - s, sy + c * 0.3f, 2 * s, c * 0.7f, instrument);
            }
            if (laserAiming && hudDisplay == HudDisplay::Full) {
                const char* text = laserPoint ? "LASER POINT ACQUIRED" : "LASER NO SURFACE";
                hud.text(16 * s, H - 125 * s, text, laserPoint ? amber : instrument, s);
                if (laserPoint) {
                    const Vec3& p = *laserPoint;
                    auto component = [&](int c) { return p.x * vp.m[0][c] + p.y * vp.m[1][c] + p.z * vp.m[2][c] + vp.m[3][c]; };
                    const float lx = component(0), ly = component(1), lw = component(3);
                    if (lw > 0.1f)
                        hud.frame((lx / lw * 0.5f + 0.5f) * W - 6 * s, (0.5f - ly / lw * 0.5f) * H - 6 * s,
                                  12 * s, 12 * s, red, s);
                }
            }
            if (cockpit() && sniperZoom > 1.f && hudDisplay == HudDisplay::Full)
                hud.text(16 * s, H - 145 * s, "SNIPER " + std::to_string(int(sniperZoom)) + "X", instrument, 0.85f * s);
            Vec3 tq;
            if (hudDisplay == HudDisplay::Full && userTarget >= 0 && scene.objectCenter(userTarget, tq)) {  // target bracket
                float tx = tq.x * vp.m[0][0] + tq.y * vp.m[1][0] + tq.z * vp.m[2][0] + vp.m[3][0];
                float ty = tq.x * vp.m[0][1] + tq.y * vp.m[1][1] + tq.z * vp.m[2][1] + vp.m[3][1];
                float tw = tq.x * vp.m[0][3] + tq.y * vp.m[1][3] + tq.z * vp.m[2][3] + vp.m[3][3];
                const bool inView = tw > 0.1f && std::abs(tx) < tw && std::abs(ty) < tw;
                if (!setup.net && !inView) directionCue(tx, ty, tw, 0.38f, red);
                if (inView || (setup.net && tw > 0.1f)) {
                    float sx = (tx / tw * 0.5f + 0.5f) * W, sy = (0.5f - ty / tw * 0.5f) * H, b = 18 * s, t = 2 * s, l = 7 * s;
                    for (int cx : {-1, 1})
                        for (int cy : {-1, 1}) {
                            float ex = sx + float(cx) * b, ey = sy + float(cy) * b;
                            hud.rect(cx < 0 ? ex : ex - l, ey - t * 0.5f, l, t, red);
                            hud.rect(ex - t * 0.5f, cy < 0 ? ey : ey - l, t, l, red);
                        }
                    const Vec3 relativePosition = tq - player.position();
                    const float distance = length(relativePosition);
                    const int fireControl = combat.fireControl(player.object());
                    if (setup.net || fireControl >= -1) {
                        char text[48];
                        snprintf(text, sizeof text, "%.0f m", distance);
                        const WeaponDef* weapon = combat.selectedPlayerWeapon();
                        uint32_t rangeColor = red;
                        if (!setup.net && weapon && distance >= weapon->minRange && distance <= weapon->maxRange)
                            rangeColor = green;
                        const float labelX = sx + b + 4 * s;
                        hud.text(labelX, sy - 6 * s, text, rangeColor, 0.8f * s);
                        if (!setup.net && fireControl >= 0 && distance > 1.f) {
                            const Vec3 targetVelocity = combat.velocity(userTarget);
                            const Vec3 relativeVelocity = targetVelocity - combat.velocity(player.object());
                            const float closingSpeed = dot(relativeVelocity, relativePosition) * (-3.6f / distance);
                            snprintf(text, sizeof text, "%+.0f km/h", closingSpeed);
                            hud.text(labelX, sy + 8 * s, text, instrument, 0.75f * s);
                            if (fireControl >= 3 && combat.damageable(userTarget)) {
                                snprintf(text, sizeof text, "%.0f%% ARMOR", 100.f * combat.health(userTarget));
                                hud.text(labelX, sy + 22 * s, text, instrument, 0.75f * s);
                            }
                            const float targetSpeed = length(targetVelocity);
                            if (fireControl >= 2 && !space && weapon && !weapon->beam() && !weapon->guidedMissile() &&
                                !weapon->indirectLauncher() && weapon->type != 2 && weapon->velocity > 0.f &&
                                targetSpeed > 0.1f && targetSpeed <= 60.f && distance <= weapon->maxRange) {
                                const Vec3 lead = tq + targetVelocity * (length(tq - mz) / weapon->velocity * 1.25f);
                                auto component = [&](int c) { return lead.x * vp.m[0][c] + lead.y * vp.m[1][c] + lead.z * vp.m[2][c] + vp.m[3][c]; };
                                const float lw = component(3);
                                if (lw > 0.1f) {
                                    const float lx = (component(0) / lw * 0.5f + 0.5f) * W;
                                    const float ly = (0.5f - component(1) / lw * 0.5f) * H;
                                    hud.rect(lx - 4 * s, ly - 0.5f * s, 8 * s, s, instrument);
                                    hud.rect(lx - 0.5f * s, ly - 4 * s, s, 8 * s, instrument);
                                }
                            }
                        }
                    }
                }
            }
            // status panel
            float px = 16 * s, py = H - 96 * s;
            hud.rect(px - 6 * s, py - 6 * s, 380 * s, 88 * s, dim);
            {  // damage diagram: head, torso, arms, legs coloured by the weakest part in each region
                auto col = [&](char rg) {
                    float h = combat.regionHealth(player.object(), rg);
                    return h <= 0 ? 0x404040ffu : h > 0.6f ? green : h > 0.3f ? amber : red;
                };
                float dx = px + 312 * s, dy = py - 2 * s, u = 6 * s;
                hud.rect(dx + 3 * u, dy, 2 * u, 2 * u, col('H'));
                hud.rect(dx + 2.5f * u, dy + 2.3f * u, 3 * u, 4 * u, col('T'));
                hud.rect(dx + 0.8f * u, dy + 2.3f * u, 1.4f * u, 4 * u, col('A'));
                hud.rect(dx + 5.8f * u, dy + 2.3f * u, 1.4f * u, 4 * u, col('a'));
                hud.rect(dx + 2.5f * u, dy + 6.6f * u, 1.3f * u, 5 * u, col('L'));
                hud.rect(dx + 4.2f * u, dy + 6.6f * u, 1.3f * u, 5 * u, col('l'));
            }
            float hp = combat.health(player.object());
            hud.text(px, py, "ARMOUR", instrument, s);
            hud.frame(px + 80 * s, py + 2 * s, 200 * s, 14 * s, instrument, s);
            hud.rect(px + 82 * s, py + 4 * s, 196 * s * hp, 10 * s, hp > 0.5f ? green : hp > 0.25f ? amber : red);
            std::string wl = combat.status();
            size_t cut = wl.find("  ");
            hud.text(px, py + 24 * s, cut == std::string::npos ? wl : wl.substr(cut + 2), amber, s);
            char buf[96];
            static const char* posture[] = {"PRONE", "STAND", "KNEEL", "SMS"};
            snprintf(buf, sizeof buf, "%3.0f km/h  %-5s  %s", std::fabs(player.speed()) * 3.6f, posture[player.postureCode() & 3],
                     external ? "EXT" : "INT");
            hud.text(px, py + 48 * s, buf, instrument, s);
            if (const std::string grenade = combat.grenadeStatus(); !grenade.empty())
                hud.text(px + 235 * s, py + 48 * s, grenade, amber, s);
            // radar (FUN_101117f0 / FUN_10111c50): the contacts the user's team has detected within the radar's
            // selected radar radius (+0x730); static when jammed, nothing once the radar is knocked out
            float R = 70 * s, rx = W - R - 16 * s, ry = R + 16 * s;
            goalsRight = rx - R;
            const float range = float(radarRange);
            bool sensors = combat.sensorsOk(player.object()), jam = combat.radarJammed(player.object());
            hud.rect(rx - R, ry - R, 2 * R, 2 * R, dim);
            bool blink = combat.sensorsDamaged(player.object()) && std::fmod(missionClock, 1.f) < 0.5f;
            hud.frame(rx - R, ry - R, 2 * R, 2 * R, blink ? red : instrument, s);
            hud.rect(rx - 2 * s, ry - 2 * s, 4 * s, 4 * s, instrument);
            int ptm = scene.mission().objects[size_t(player.object())].team;
            float yw = player.yaw(), cy = std::cos(yw), sy2 = std::sin(yw);
            if (!sensors) hud.text(rx - R + 8 * s, ry - 8 * s, "RADAR DOWN", red, s);
            else if (jam) {
                for (int n = 0; n < 40; n++)
                    hud.rect(rx - R + float(rand() % int(2 * R - 4 * s)), ry - R + float(rand() % int(2 * R - 4 * s)), 3 * s, 2 * s, green);
                hud.text(rx - R + 8 * s, ry - 8 * s, "JAMMED", amber, s);
            }
            // sensor mode, ECM and how visible the user is (+0x76c: the user's signal)
            snprintf(buf, sizeof buf, "%s%s", combat.activeSensors(player.object()) ? "ACTIVE" : "PASSIVE",
                     combat.ecmOn(player.object()) ? "  ECM" : "");
            hud.text(rx - R + 4 * s, ry - R + 4 * s, buf, combat.ecmOn(player.object()) ? amber : instrument, 0.7f * s);
            hud.text(rx - R + 4 * s, ry + R - 16 * s, std::to_string(radarRange) + " m", instrument, 0.7f * s);
            hud.frame(rx + R - 44 * s, ry - R + 5 * s, 40 * s, 8 * s, instrument, s);
            hud.rect(rx + R - 43 * s, ry - R + 6 * s, 38 * s * std::min(1.f, float(combat.signal(player.object()))), 6 * s, amber);
            int hostiles = 0;
            auto plotContact = [&](int o, int team, const Vec3& p, bool alive) {
                if (alive && team != ptm) hostiles++;
                if (!alive || !sensors || jam || !combat.detectedBy(o, ptm)) return;
                Vec3 d = p - player.position();
                float fx = -d.x * sy2 - d.z * cy, rxl = d.z * sy2 - d.x * cy;  // screen right = (-cos, 0, sin)
                float u = rxl / range * R, v = -fx / range * R;
                if (u * u + v * v > (R - 3 * s) * (R - 3 * s) || std::fabs(u) > R - 3 * s || std::fabs(v) > R - 3 * s) return;
                hud.rect(rx + u - 2 * s, ry + v - 2 * s, 4 * s, 4 * s, team == ptm ? green : red);
            };
            ai.forEach(plotContact);
            for (const auto& remote : remotes) {
                Vec3 position;
                if (remote->id < 0 || !remote->have || !scene.objectPosition(remote->obj, position)) continue;
                const int team = scene.mission().objects[size_t(remote->obj)].team;
                plotContact(remote->obj, team, position, combat.alive(remote->obj));
            }
            snprintf(buf, sizeof buf, "HOSTILES %d", hostiles);
            hud.text(rx - R, ry + R + 4 * s, buf, red, s);
            float np[3];
            if (scripts.checkpointPosition(scripts.selectedCheckpoint, np)) {
                Vec3 nav(np[0], np[1], np[2]);
                Vec3 d = nav - player.position();
                float fx = -d.x * sy2 - d.z * cy, rxl = d.z * sy2 - d.x * cy;
                float u = rxl / range * R, v = -fx / range * R, mm = std::max(std::fabs(u), std::fabs(v));
                if (mm > R - 4 * s) u *= (R - 4 * s) / mm, v *= (R - 4 * s) / mm;
                const auto& checkpoint = scripts.checkpoints[size_t(scripts.selectedCheckpoint)];
                const uint32_t navColor = checkpoint.reached && !setup.net ? 0x2fa6ffffu : amber;
                hud.frame(rx + u - 4 * s, ry + v - 4 * s, 8 * s, 8 * s, navColor, s);
                const std::string& label = checkpoint.label;
                float dist = space ? length(d) : std::hypot(d.x, d.z);
                snprintf(buf, sizeof buf, "%s  %.0f m", label.c_str(), std::floor(dist));
                goalsRight = std::min(goalsRight, W - hud.textWidth(buf, s) - 8 * s);
                hud.text(goalsRight, ry + R + 24 * s, buf, navColor, s);
                const Vec3 mark = nav + Vec3(0, 6, 0);
                const float nx = mark.x * vp.m[0][0] + mark.y * vp.m[1][0] + mark.z * vp.m[2][0] + vp.m[3][0];
                const float ny = mark.x * vp.m[0][1] + mark.y * vp.m[1][1] + mark.z * vp.m[2][1] + vp.m[3][1];
                const float nw = mark.x * vp.m[0][3] + mark.y * vp.m[1][3] + mark.z * vp.m[2][3] + vp.m[3][3];
                if (nw > 0.1f && std::abs(nx) < nw && std::abs(ny) < nw) {
                    const float sx = (nx / nw * 0.5f + 0.5f) * W, sy = (0.5f - ny / nw * 0.5f) * H;
                    const float c = 8 * s;
                    hud.frame(sx - c, sy - c, 2 * c, 2 * c, navColor, 2 * s);
                    hud.text(sx - hud.textWidth(label, 0.8f * s) * 0.5f, sy + c + 2 * s, label, navColor, 0.8f * s);
                } else if (!setup.net && hudDisplay == HudDisplay::Full) {
                    directionCue(nx, ny, nw, 0.31f, navColor);
                }
            }
            // squad mates: name and armour
            for (size_t i = 0; i < mates.size(); i++) {
                float h = combat.health(mates[i]);
                float qy = ry + R + 52 * s + float(i) * 18 * s;
                std::string nm = setup.squad[i].name;
                hud.text(rx - R, qy, nm, h > 0 ? green : red, 0.8f * s);
                hud.frame(rx - R + 90 * s, qy + 2 * s, 50 * s, 8 * s, green, s);
                if (h > 0) hud.rect(rx - R + 91 * s, qy + 3 * s, 48 * s * h, 6 * s, h > 0.5f ? green : h > 0.25f ? amber : red);
            }
            if (hp <= 0) {
                const char* m = "GEAR DESTROYED";
                hud.text(W * 0.5f - hud.textWidth(m, 2 * s) * 0.5f, H * 0.4f, m, red, 2 * s);
            }
        }
        // Multiplayer overlays may show script objectives. In single player the goals key shows the list.
        if (setup.net && !cine && !goalsOpen && hudDisplay != HudDisplay::Hidden) {
            float ox = 16 * s, oy = 16 * s;
            int shown = 0;
            for (const auto& o : scripts.objectives)
                if (o.status && !o.text.empty()) shown++;
            if (shown) {
                hud.rect(ox - 6 * s, oy - 6 * s, 440 * s, float(12 + 20 * shown) * s, dim);
                for (const auto& o : scripts.objectives) {
                    if (!o.status || o.text.empty()) continue;
                    uint32_t color = o.status == 2 ? green : o.status == 1 ? amber : red;
                    std::string text = std::string(o.status == 2 ? "[X] " : o.status == 1 ? "[ ] " : "[-] ") + o.text;
                    if (text.size() > 52) text = text.substr(0, 51) + "~";
                    hud.text(ox, oy, text, color, 0.8f * s);
                    oy += 20 * s;
                }
            }
        }
        const bool showScriptText = !scripts.screenText.empty() && scripts.time() < scripts.screenTextUntil;
        if (showScriptText) {
            const std::string& text = scripts.screenText;
            const float size = (hud.textWidth(text, 1.2f * s) > W - 40 ? 0.9f : 1.2f) * s;
            const float y = setup.net ? H * 0.25f : std::max(40 * s, H * 0.08f);
            hud.text(W * 0.5f - hud.textWidth(text, size) * 0.5f, y, text, amber, size);
        }
        if (!combat.log.empty()) {  // part-destroyed warnings
            damageMsg = combat.log.back(), damageMsgUntil = missionClock + 3.f;
            combat.log.clear();
        }
        if (!damageMsg.empty() && missionClock < damageMsgUntil) {
            float sc = 1.2f * s;
            hud.text(W * 0.5f - hud.textWidth(damageMsg, sc) * 0.5f, H * 0.62f, damageMsg, red, sc);
        }
        if (setup.net && showMatchStats) {  // scoreboard below the radar
            const bool objectives = NetGame::hasFlags(setup.net->mode);
            std::vector<NetPlayer> ps = setup.net->players();
            std::stable_sort(ps.begin(), ps.end(), [&](const NetPlayer& a, const NetPlayer& b) {
                return objectives ? a.beaconScore > b.beaconScore : a.kills > b.kills;
            });
            float y = H * 0.36f, sc = 0.9f * s;
            std::string heading = objectives ? "BEACON SCORE" : "FRAGS";
            if (captureFlag) heading = "TEAM SCORE  " + std::to_string(setup.net->teamScore(0)) + " / " + std::to_string(setup.net->teamScore(1));
            if (strategic) heading = "TEAM FRAGS";
            hud.text(W - 220 * s, y, heading, amber, sc);
            for (auto& p : ps) {
                y += 16 * s;
                std::string line = p.name + "  " + (objectives ? std::to_string(p.beaconScore) :
                                   std::to_string(p.kills) + "/" + std::to_string(p.deaths));
                if (teamMatch) line = "T" + std::to_string(p.team + 1) + "  " + line;
                if (objectives && (p.id == setup.net->beacon().carrier || (captureFlag && p.id == setup.net->beacon(1).carrier)))
                    line += captureFlag ? "  [FLAG]" : "  [BEACON]";
                hud.text(W - 220 * s, y, line, p.id == setup.net->myId() ? amber : red, sc);
            }
        }
        drawMatchChat(W, H, s);
        if (!banner.empty() && scripts.time() < bannerUntil) {
            float sc = 1.5f * s;
            hud.text(W * 0.5f - hud.textWidth(banner, sc) * 0.5f, H * 0.18f, banner, amber, sc);
        }
        if (world.endCode >= 0) {
            const char* m = world.endCode == 1 ? "MISSION SUCCESSFUL" : world.endCode == 2 ? "MISSION OVER" : "MISSION FAILED";
            float sc = 2.f * s;
            hud.text(W * 0.5f - hud.textWidth(m, sc) * 0.5f, H * 0.32f, m, world.endCode == 0 ? red : green, sc);
        }
        if (float fa = scripts.fadeAlpha(); fa > 0.f)  // BeginFade
            hud.rect(0, 0, float(W), float(H), uint32_t(std::min(255.f, fa * 255.f)));
        if (missionClock < 8.f && (!showScriptText || setup.net)) {
            std::string t = !setup.title.empty() ? setup.title : scene.mission().title;
            std::string tl = lower(t);
            if (tl == "none" || tl == "temp title") t.clear();  // placeholder titles in some mission files
            if (!t.empty()) hud.text(W * 0.5f - hud.textWidth(t, 1.5f * s) * 0.5f, 40 * s, t, amber, 1.5f * s);
        }
        if (!cine && goalsOpen) {
            const float scale = std::min(W / 640.f, H / 480.f);
            const float margin = 8 * scale, y = H * 0.25f;
            const float w = std::clamp(goalsRight - 2 * margin, 240 * scale, 410 * scale);
            const float centered = (W - w) * 0.5f;
            const float x = std::clamp(goalsRight - w - margin, margin, centered);
            const float font = 0.9f * scale, line = hud.lineHeight(font) + 3 * scale;
            struct GoalLine { std::string text; const char* status; uint32_t color; };
            std::vector<GoalLine> lines;
            for (const auto& objective : scripts.objectives) {
                if (!objective.status || objective.text.empty()) continue;
                const char* status = objective.status == 2 ? "COMPLETED" : objective.status == 1 ? "IN PROGRESS" : "FAILED";
                const uint32_t color = objective.status == 2 ? green : objective.status == 1 ? amber : red;
                for (const auto& segment : hud.wrapText(objective.text, w - 120 * scale, font)) {
                    lines.push_back({segment, status, color});
                    status = "";
                }
            }
            if (lines.empty()) lines.push_back({"No objectives have been assigned.", "", 0xc9dce2ffu});
            const int visible = std::max(1, int(H * 0.4f / line));
            const int last = std::max(0, int(lines.size()) - visible);
            goalsScroll = std::clamp(goalsScroll, 0, last);
            for (int i = goalsScroll; i < std::min(int(lines.size()), goalsScroll + visible); ++i) {
                const auto& entry = lines[size_t(i)];
                const float row = y + float(i - goalsScroll) * line;
                hud.rect(x - 4 * scale, row, w + 8 * scale, line, 0x00000060u);
                hud.text(x, row, entry.text, entry.color, font);
                hud.text(x + w - hud.textWidth(entry.status, font), row, entry.status, entry.color, font);
            }
            if (last > 0) hud.text(x, y + visible * line, "MOUSE WHEEL TO SCROLL", 0xc9dce2ffu, 0.75f * scale);
        }
        if (!cine && orders != Orders::Closed) {
            const float scale = std::min(W / 640.f, H / 480.f), x = 20 * scale, y = H * 0.32f;
            const auto items = orderItems(orders);
            const float height = (45 + 20 * items.size()) * scale;
            hud.rect(x, y, 244 * scale, height, 0x111e27f5u);
            hud.frame(x, y, 244 * scale, height, 0x628d9affu, scale);
            static const char* const headings[] = {"", "SQUAD RADIO", "SQUAD ORDERS", "ATTACK", "DEFEND", "CHECKPOINT",
                                                   "COMBAT SETTINGS", "ENGAGEMENT", "TACTICS", "FORMATION SPACING"};
            hud.text(x + 12 * scale, y + 9 * scale, headings[int(orders)], 0xd7edf2ffu, 1.05f * scale);
            for (size_t i = 0; i < items.size(); ++i)
                hud.text(x + 12 * scale, y + (36 + 20 * i) * scale, std::to_string(i + 1) + "  " + items[i], amber, 0.85f * scale);
        }
        if (consoleOpen) {
            const float scale = std::min(W / 640.f, H / 480.f);
            const float padding = 16.f * scale, lineHeight = 18.f * scale, font = 0.8f * scale;
            const float height = (float(consoleHistory.size()) + 2.f) * lineHeight + padding;
            hud.rect(0.f, 0.f, float(W), height, 0x09131befu);
            hud.text(padding, padding * 0.5f, "CONSOLE", instrument, font);
            for (size_t i = 0; i < consoleHistory.size(); ++i)
                hud.text(padding, padding * 0.5f + float(i + 1) * lineHeight, consoleHistory[i], green, font);
            hud.text(padding, height - padding - lineHeight * 0.5f, "> " + consoleLine + "_", green, font);
        }
        if (paused) {
            hud.rect(0, 0, float(W), float(H), 0x00000098u);
            const char* t = "PAUSED";
            hud.text(W * 0.5f - hud.textWidth(t, 2 * s) * 0.5f, H * 0.3f, t, amber, 2 * s);
            for (int i = 0; i < 3; i++) {
                float x, y, w, h;
                pauseItemRect(i, x, y, w, h);
                bool hov = pauseHover == i;
                hud.rect(x, y, w, h, hov ? 0x1c4a90e0u : 0x0c2448d0u);
                hud.frame(x, y, w, h, hov ? 0x8cc8ffffu : 0x3a6eb0ffu, s);
                hud.text(x + w * 0.5f - hud.textWidth(kPauseItems[i], 1.1f * s) * 0.5f, y + h * 0.5f - 8 * s, kPauseItems[i],
                         hov ? 0xffffffffu : 0x8cc8ffffu, 1.1f * s);
            }
            if (pauseMouseX >= 0) hud.rect(pauseMouseX - 2 * s, pauseMouseY - 2 * s, 4 * s, 4 * s, 0xffffffffu);
        }
        r.setOverlay(hud.vertices());
    };
    // ---------------------------------------------------------------- network play
    NetGame* net = setup.net;
    const NetGame::Mode netMode = net ? net->mode : NetGame::Mode::Deathmatch;
    const bool beaconMode = netMode == NetGame::Mode::Beacon;
    const int flagCount = captureFlag ? 2 : beaconMode ? 1 : 0;
    struct BaseBuilding {
        int object, team, type;
        float serviceTime = 0.f, serviceInterval = 0.f;
        Vec3 servicePoint;
    };
    std::vector<BaseBuilding> baseBuildings;
    std::vector<BaseBuilding> baseTurrets;
    std::array<Vec3, 2> teamBases{player.position(), player.position()};
    std::array<bool, 2> baseIntact{true, true};
    if (teamMatch) {
        const auto& objects = scene.mission().objects;
        for (size_t i = 0; i < objects.size(); ++i) {
            const auto& o = objects[i];
            const int id = int(i), team = o.team - 100;
            if (o.type == 0x62 && strategic) scene.hideObject(id);
            if (team < 0 || team > 1) continue;
            if (o.type == 0x4b) {
                baseTurrets.push_back({id, team, o.type});
                combat.setInvincible(id, strategic);
                if (captureFlag) ai.sleep(id, true);
            }
            if (!strategic || (o.type != 0x49 && o.type != 0x4a && (o.type < 0x146 || o.type > 0x149)) || !combat.damageable(id)) continue;
            BaseBuilding building{id, team, o.type};
            if (o.type == 0x49 || o.type == 0x4a) {
                // FUN_10074610 uses HP1 as the service point and FUN_100744d0 checks horizontal distance.
                Vec3 offset, unusedLo, unusedHi, x, y, z;
                if (scene.frameRest(id, "hp1", offset, unusedLo, unusedHi) && scene.objectPosition(id, building.servicePoint) &&
                    scene.objectAxis(id, 0, x) && scene.objectAxis(id, 1, y) && scene.objectAxis(id, 2, z)) {
                    building.servicePoint += x * offset.x + y * offset.y + z * offset.z;
                    building.serviceInterval = o.type == 0x49 ? 0.2f : 0.5f;
                    building.serviceTime = building.serviceInterval;
                }
            }
            baseBuildings.push_back(building);
            if (o.type == 0x149) scene.objectPosition(id, teamBases[size_t(team)]);
            if (!net->isHost()) combat.setRemoteStructure(id);
        }
    }
    struct ArenaFlag {
        int object = -1;
        Vec3 home, lastCarrierPosition;
        int carrierDeaths = 0;
        float holdTime = 0.f, hazardTime = 0.f;
        float pickupRadius = 1.f;
        bool atHome = true;
    };
    std::array<ArenaFlag, 2> arenaFlags;
    if (flagCount > 0) {
        const auto& objects = scene.mission().objects;
        for (size_t i = 0; i < objects.size(); ++i) {
            if (objects[i].type != 0x62) continue;
            const int slot = captureFlag ? objects[i].team - 100 : 0;
            if (slot < 0 || slot >= flagCount) continue;
            auto& flag = arenaFlags[size_t(slot)];
            if (flag.object < 0 && scene.objectPosition(int(i), flag.home)) flag.object = int(i);
        }
        for (int i = 0; i < flagCount; ++i) {
            auto& flag = arenaFlags[size_t(i)];
            if (flag.object < 0) {
                res.error = "This arena is missing a required flag placement.";
                return res;
            }
            // FUN_10055760 compares the pilot to the flag's bounding radius plus one metre.
            flag.pickupRadius += scene.objectRadius(flag.object);
            net->setBeacon(-1, flag.home, i);
            if (captureFlag) teamBases[size_t(i)] = flag.home;
        }
    }
    const bool suddenDuel = netMode == NetGame::Mode::DuelDeath || netMode == NetGame::Mode::DuelCritical;
    auto localDuelOut = [&] {
        return suddenDuel && (!combat.alive(player.object()) ||
                              (netMode == NetGame::Mode::DuelCritical && combat.receivedCriticalHit(player.object())));
    };
    struct NetSpawn { Vec3 pos; float yaw; int team; };
    std::vector<NetSpawn> spawnPoints;
    size_t lastNetSpawn = 0;
    float netSendT = 0, respawnT = 0, matchT = 0;
    Uint64 matchStartedAt = 0, matchResultsUntil = 0;
    uint32_t netSeq = 0;
    int localDeaths = 0;
    bool deathSent = false, botClose = false;
    bool duelReady = !NetGame::isDuel(netMode);
    float finalDuelWait = 0.f;
    auto resetNetworkGear = [&](Player& body, const GearChoice& gear, bool remote) {
        combat.addUnit(body.object(), body.def());
        applyGearChoice(body.object(), gear);
        combat.setRemote(body.object(), remote);
        if (!remote) combat.setSensorReach(body.object(), float(radarRange));
    };
    auto netSpawnSafe = [&](const Vec3& p) {
        const Surface* surface = scene.surfaceAt(p.x, p.z);
        return (!surface || surface->damage <= 0) && (!scene.mission().hasWater || p.y >= scene.waterLevel());
    };
    auto nextNetSpawn = [&]() -> const NetSpawn* {
        if (spawnPoints.empty()) return nullptr;
        const float clearance = 3.f * std::max(2.f, scene.objectRadius(player.object()));
        for (size_t step = 1; step <= spawnPoints.size(); ++step) {
            const size_t index = (lastNetSpawn + step) % spawnPoints.size();
            const auto& point = spawnPoints[index];
            if (point.team != localTeam) continue;
            const bool occupied = std::any_of(remotes.begin(), remotes.end(), [&](const auto& remote) {
                if (remote->id < 0 || !combat.alive(remote->obj)) return false;
                const Vec3 d = (remote->have ? remote->st.pos : remote->body.position()) - point.pos;
                return std::fabs(d.x) < clearance && std::fabs(d.y) < clearance && std::fabs(d.z) < clearance;
            });
            if (!occupied) {
                lastNetSpawn = index;
                return &point;
            }
        }
        return nullptr;
    };
    auto netObjFor = [&](int netId) -> int {
        if (netId < 0) return -1;
        if (net && netId == net->myId()) return player.object();
        for (auto& r : remotes)
            if (r->id == netId) return r->obj;
        return -1;
    };
    auto netIdFor = [&](int obj) -> int {
        if (obj == player.object()) return net ? net->myId() : -1;
        for (auto& r : remotes)
            if (r->obj == obj) return r->id;
        return -1;
    };
    auto updateBases = [&](float dt) {
        std::array<bool, 2> standing{}, hq{};
        const auto& destroyed = net->destroyedBuildings();
        for (auto& building : baseBuildings) {
            if (!net->isHost() && std::find(destroyed.begin(), destroyed.end(), building.object) != destroyed.end())
                combat.destroy(building.object);
            if (scene.objectHidden(building.object)) {
                if (net->isHost()) net->recordBuildingDestroyed(building.object);
                if (building.type == 0x146 && building.team == localTeam && strategicMapAccess) {
                    strategicMapAccess = false;
                    banner = "COMMUNICATIONS ARRAY DESTROYED";
                    bannerUntil = scripts.time() + 3.f;
                }
                continue;
            }
            standing[size_t(building.team)] = true;
            if (building.type == 0x149) hq[size_t(building.team)] = true;
            if (building.team != localTeam || building.serviceInterval <= 0.f) continue;
            const Vec3 distance = player.position() - building.servicePoint;
            if (std::max(std::fabs(distance.x), std::fabs(distance.z)) >= 3.f || !combat.alive(player.object())) {
                building.serviceTime = building.serviceInterval;
                continue;
            }
            const bool repaired = building.type == 0x4a;
            building.serviceTime -= dt * combat.serviceRate(player.object());
            if (building.serviceTime > 0.f) continue;
            building.serviceTime += building.serviceInterval;
            if (repaired ? combat.repair(player.object()) : combat.resupply(player.object())) {
                banner = repaired ? "REPAIRING GEAR" : "RESUPPLYING AMMUNITION";
                bannerUntil = scripts.time() + 2.f;
            }
        }
        for (const auto& turret : baseTurrets) ai.sleep(turret.object, !hq[size_t(turret.team)]);
        if (baseIntact[size_t(localTeam)] && !standing[size_t(localTeam)]) {
            banner = "YOUR BASE HAS BEEN DESTROYED";
            bannerUntil = scripts.time() + 3.f;
        }
        baseIntact = standing;
    };
    auto droppedFlagPosition = [&](Vec3 position) {
        // FUN_10055d40 places a dropped flag on the terrain below its carrier.
        if (scene.hasTerrain() && !space) position.y = scene.groundHeight(position.x, position.z);
        return position;
    };
    auto updateFlag = [&](int slot, float dt) {
        ArenaFlag& arenaFlag = arenaFlags[size_t(slot)];
        const NetBeacon& flag = net->beacon(slot);
        if (net->isHost()) {
            if (flag.carrier >= 0) {
                const NetPlayer* carrier = net->player(flag.carrier);
                const int object = netObjFor(flag.carrier);
                scene.objectPosition(object, arenaFlag.lastCarrierPosition);
                if (!carrier || carrier->deaths != arenaFlag.carrierDeaths) {
                    net->setBeacon(-1, droppedFlagPosition(arenaFlag.lastCarrierPosition), slot);
                    arenaFlag.hazardTime = 0.f;
                } else if (combat.alive(object)) {
                    if (captureFlag) {
                        const auto& base = arenaFlags[size_t(carrier->team)];
                        const bool capture = carrier->team != slot;
                        const Vec3 delta = arenaFlag.lastCarrierPosition - base.home;
                        if (dot(delta, delta) < 50.f && (!capture || base.atHome)) {
                            net->scoreFlagDelivery(carrier->id, capture);
                            net->setBeacon(-1, arenaFlag.home, slot);
                            arenaFlag.atHome = true;
                        }
                    } else {
                        constexpr float holdInterval = 5.f;
                        arenaFlag.holdTime += dt;
                        if (arenaFlag.holdTime >= holdInterval) {
                            net->scoreBeaconHold();
                            arenaFlag.holdTime -= holdInterval;
                        }
                    }
                }
            } else {
                const Surface* surface = scene.surfaceAt(flag.position.x, flag.position.z);
                arenaFlag.hazardTime = surface && surface->damage > 0 ? arenaFlag.hazardTime + dt : 0.f;
                if (arenaFlag.hazardTime >= 60.f) {
                    net->setBeacon(-1, arenaFlag.home, slot);
                    arenaFlag.hazardTime = 0.f;
                    arenaFlag.atHome = true;
                }
                const NetPlayer* nearest = nullptr;
                Vec3 nearestPosition;
                float nearestDistance = 0.f;
                auto tryPickup = [&](int id, int object, const Vec3& pos) {
                    if (!combat.alive(object)) return;
                    const NetPlayer* pilot = net->player(id);
                    if (!pilot) return;
                    if (captureFlag) {
                        const bool friendly = pilot->team == slot;
                        if ((friendly && arenaFlag.atHome) || (!friendly && net->beacon(1 - slot).carrier == id)) return;
                    }
                    const float distance = length(pos - flag.position);
                    if (distance > arenaFlag.pickupRadius ||
                        (nearest && distance >= nearestDistance)) return;
                    nearest = pilot;
                    nearestPosition = pos;
                    nearestDistance = distance;
                };
                tryPickup(net->myId(), player.object(), player.position());
                for (const auto& r : remotes) if (r->have && r->id >= 0) tryPickup(r->id, r->obj, r->st.pos);
                if (nearest) {
                    // Recovering a dropped friendly flag trades away the enemy flag already being carried.
                    if (captureFlag && net->beacon(1 - slot).carrier == nearest->id) {
                        net->setBeacon(-1, droppedFlagPosition(nearestPosition), 1 - slot);
                        arenaFlags[size_t(1 - slot)].hazardTime = 0.f;
                    }
                    arenaFlag.carrierDeaths = nearest->deaths;
                    arenaFlag.holdTime = 0.f;
                    arenaFlag.atHome = false;
                    net->setBeacon(nearest->id, flag.position, slot);
                }
            }
        }
        if (flag.active) {
            Vec3 display = flag.position;
            if (flag.carrier >= 0 && scene.objectPosition(netObjFor(flag.carrier), display)) display.y += 4.f;
            scene.setObjectPosition(arenaFlag.object, display);
        }
    };
    if (net && player.active()) {
        // Network spawn requests use the authored points (FUN_10093d10); deathmatch requests all teams.
        Vec3 c = player.position();
        auto& ps = net->players();
        for (const SpawnPt& marker : spawnPts) {
            if (teamMatch && marker.team > 2) continue;
            Vec3 p;
            if (!scene.objectPosition(marker.object, p)) continue;
            if (scene.hasTerrain()) p.y = scene.groundHeight(p.x, p.z);
            if (netSpawnSafe(p)) spawnPoints.push_back({p, placedYaw(marker.object), teamMatch ? marker.team - 1 : -1});
        }
        // All peers start from the same permutation, including across C++ standard libraries.
        std::mt19937 permutation(net->seed);
        for (size_t i = spawnPoints.size(); i > 1; --i)
            std::swap(spawnPoints[i - 1], spawnPoints[permutation() % i]);
        auto addFallbackSpawns = [&](int team, const Vec3& center, int players) {
            const auto count = std::count_if(spawnPoints.begin(), spawnPoints.end(), [&](const auto& p) { return p.team == team; });
            if (count >= players) return;
            const int n = std::max(8, players);
            for (int k = 0; k < n; ++k) {
                const float a = 2.f * kPi * float(k) / float(n);
                Vec3 p = center + Vec3(std::sin(a), 0, std::cos(a)) * 120.f;
                p.x = std::clamp(p.x, 80.f, 4016.f), p.z = std::clamp(p.z, 80.f, 4016.f);
                if (scene.hasTerrain()) p.y = scene.groundHeight(p.x, p.z);
                if (netSpawnSafe(p)) spawnPoints.push_back({p, std::atan2(p.x - center.x, p.z - center.z), team});
            }
            if (std::none_of(spawnPoints.begin(), spawnPoints.end(), [&](const auto& p) { return p.team == team; }))
                spawnPoints.push_back({center, 0.f, team});
        };
        if (teamMatch) {
            for (size_t team = 0; team < 2; ++team) {
                const auto players = std::count_if(ps.begin(), ps.end(), [&](const auto& p) { return p.team == int(team); });
                addFallbackSpawns(int(team), teamBases[team], int(players));
            }
        } else {
            addFallbackSpawns(-1, c, int(ps.size()));
        }
        auto slotOf = [&](int id) -> size_t {
            const int team = net->player(id)->team;
            std::vector<size_t> slots;
            for (size_t i = 0; i < spawnPoints.size(); ++i) if (spawnPoints[i].team == team) slots.push_back(i);
            size_t rank = 0;
            for (const auto& p : ps) {
                if (p.id == id) break;
                if (p.team == team) ++rank;
            }
            return slots[rank % slots.size()];
        };
        lastNetSpawn = slotOf(net->myId());
        const NetSpawn& local = spawnPoints[lastNetSpawn];
        player.teleport(local.pos);
        player.setYaw(local.yaw);
        Mission& m = scene.missionRW();
        // Free-for-all pilots use distinct sides above the authored 99–106 team range.
        int nextOpponentTeam = 107;
        for (auto& np : ps) {
            if (np.id == net->myId()) continue;
            auto r = std::make_unique<Remote>();
            r->id = np.id;
            MissionObject o;
            o.type = 0x48;
            o.team = teamMatch ? 100 + np.team : nextOpponentTeam++;
            o.name = np.name.empty() ? "player" + std::to_string(np.id) : np.name;
            Bytes g;
            if (!masterGear(fs, np.gear.chassis >= 0 ? np.gear.chassis : 0, g)) continue;
            o.defIndex = m.addDef(g.data(), g.size());
            const auto& point = spawnPoints[slotOf(np.id)];
            const Vec3& p = point.pos;
            o.pos[0] = p.x, o.pos[1] = p.y, o.pos[2] = p.z;
            o.rot[0] = point.yaw / kDeg;
            o.hasQuat = false;
            r->obj = scene.addObject(o);
            combat.grow(m.objects.size());
            world.unitNames.push_back(o.name), world.unitTeams.push_back(o.team);
            if (!r->body.initObject(fs, scene, r->obj)) continue;
            r->body.space = space;
            r->gear = {np.gear.chassis, np.gear.weapons, np.gear.armor, np.gear.fireControl, np.gear.hasSystems,
                       np.gear.sensors, np.gear.maneuver, np.gear.perks, np.gear.flaws};
            r->gear.hasLoadout = np.gear.hasLoadout;
            r->gear.startingAmmo = np.gear.startingAmmo;
            resetNetworkGear(r->body, r->gear, true);
            if (audio) r->body.audio = audio;
            r->body.particles = &particles;
            remotes.push_back(std::move(r));
        }
        SDL_Log("net: %zu remote players, I am %d", remotes.size(), net->myId());
        if (getenv("HG2_DEBUG")) SDL_Log("net: start at %.2f, %.2f, %.2f yaw %.3f, %zu spawn points",
                                        local.pos.x, local.pos.y, local.pos.z, local.yaw, spawnPoints.size());
    }
    auto sendNetworkShot = [&](const FiredShot& shot, const Vec3& muzzle, const Vec3& aim) {
        if (!net || shot.weapon < 0) return;
        const int target = netIdFor(shot.target);
        net->sendFire(muzzle, aim, shot.weapon, target);
        if (getenv("HG2_DEBUG")) SDL_Log("net: I fired weapon %d (target player %d)", shot.weapon, target);
    };
    auto netStep = [&](float dt) {
        if (!net) return;
        if (!net->poll() && !net->isHost()) world.missionOver(0, 1.f), banner = "CONNECTION LOST", bannerUntil = scripts.time() + 5.f;
        // my state, 20 times a second
        if ((netSendT -= dt) <= 0) {
            constexpr float statePeriod = 1.f / 20.f;
            netSendT += statePeriod;
            if (netSendT <= 0.f) netSendT = statePeriod;
            NetState s;
            s.seq = ++netSeq, s.pos = player.position(), s.yaw = player.yaw(), s.twist = player.twist;
            s.pitch = player.pitch(), s.roll = player.roll();
            s.sensors = combat.sensorState(player.object());
            s.throttle = player.speed(), s.posture = uint8_t(player.postureCode()), s.skates = player.skating();
            s.airborne = player.airborne(), s.alive = combat.alive(player.object());
            s.hp = combat.health(player.object());
            s.duelOut = localDuelOut();
            s.shots = uint32_t(combat.shotsBy[player.object()]);
            s.hits = uint32_t(combat.hitsBy[player.object()]);
            net->sendState(s);
        }
        for (auto& st : net->states)
            for (auto& r : remotes)
                if (r->id == st.id && (!r->have || st.seq > r->st.seq)) {
                    if (r->have && !r->st.alive && st.alive) {  // respawned over there
                        r->body.revive(st.pos);
                        resetNetworkGear(r->body, r->gear, true);
                    }
                    r->st = st, r->have = true;
                    combat.setRemoteHealth(r->obj, st.alive != 0, st.hp);
                    combat.setRemoteSensorState(r->obj, st.sensors);
                }
        net->states.clear();
        if (!duelReady) {
            duelReady = std::any_of(remotes.begin(), remotes.end(), [](const auto& r) { return r->id >= 0 && r->have; });
            if (!duelReady) banner = "WAITING FOR OTHER PILOT", bannerUntil = scripts.time() + 0.25f;
        }
        const float previousMatchT = matchT;
        if (duelReady) {
            const Uint64 now = SDL_GetTicks();
            if (matchStartedAt == 0) matchStartedAt = now;
            // Match limits measure wall time even when a slow frame clamps the physics step.
            matchT = float(now - matchStartedAt) * 0.001f;
        }
        for (auto& f : net->fires) {
            int o = netObjFor(f.id);
            bool ok = o >= 0 && o != player.object() && combat.replayFire(o, f.muzzle, f.aim, {f.weapon, netObjFor(f.target)});
            if (getenv("HG2_DEBUG")) SDL_Log("net: fire from %d (obj %d) %s", f.id, o, ok ? "replayed" : "dropped");
        }
        net->fires.clear();
        // Death reports score and announce the kill. Only sequenced gear state changes the remote body's health.
        for (auto& d : net->deaths) {
            SDL_Log("net: death of %d by %d", d.victim, d.killer);
            const NetPlayer* v = net->player(d.victim);
            const NetPlayer* k = net->player(d.killer);
            std::string vn = v ? v->name : "?", kn = k ? k->name : "?";
            banner = d.killer == d.victim || d.killer < 0 ? vn + " DIED" : kn + " KILLED " + vn;
            bannerUntil = scripts.time() + 3.f;
        }
        net->deaths.clear();
        for (int id : net->left)
            for (auto& r : remotes)
                if (r->id == id && r->obj >= 0) scene.hideObject(r->obj), combat.setRemoteHealth(r->obj, false, 0), r->id = -1;
        net->left.clear();
        if (strategic) updateBases(dt);
        // drive the other players' gears: their controls animate the body, their positions place it
        for (auto& r : remotes) {
            if (!r->have || r->id < 0) continue;
            if (!r->st.alive) {
                if (!r->body.dead()) r->body.die();
                r->body.update(dt, PlayerInput{});
                continue;
            }
            const Vec3 cur = r->body.position();
            const Vec3 d = r->st.pos - cur;
            const Vec3 pos = length(d) > 8.f ? r->st.pos : cur + d * std::min(1.f, dt * 10.f);
            const float dy = std::remainder(r->st.yaw - r->body.yaw(), 2 * kPi);
            const float dr = std::remainder(r->st.roll - r->body.roll(), 2 * kPi);
            const float ease = std::min(1.f, dt * 12.f);
            PlayerInput in;
            float sp = r->st.throttle;
            float walk = r->body.def().maxWalkSpeed;
            in.throttle = std::fabs(sp) > 0.3f ? (sp > 0 ? 1.f : -1.f) : 0.f;
            in.run = std::fabs(sp) > walk * 1.1f;
            r->body.setPosture(r->st.posture == 3 ? 1 : r->st.posture);
            r->body.setSkates(r->st.skates != 0);
            r->body.twist = r->st.twist;
            r->body.setYaw(r->body.yaw() + dy * ease);
            r->body.setTilt(r->body.pitch() + (r->st.pitch - r->body.pitch()) * ease,
                            std::remainder(r->body.roll() + dr * ease, 2 * kPi));
            r->body.teleport(pos);
            r->body.update(dt, in);
            r->body.teleport(pos);
            scene.setObjectPosition(r->obj, pos);
        }
        // my death and respawn
        const bool alive = combat.alive(player.object());
        if (!net->endReceived && !alive && !deathSent) {
            deathSent = true;
            ++localDeaths;
            int k = netIdFor(combat.lastAttacker(player.object()));
            net->sendDeath(k);
            respawnT = 5.f;
        }
        const bool canRespawn = !strategic || (baseIntact[size_t(localTeam)] && (net->livesLimit == 0 || localDeaths < net->livesLimit));
        if (!suddenDuel && canRespawn && !net->endReceived && !alive && deathSent && (respawnT -= dt) <= 0) {
            if (const NetSpawn* point = nextNetSpawn()) {
                deathSent = false;
                player.revive(point->pos);
                player.setYaw(point->yaw);
                if (deathCam) deathCam = false, camPitch = savedPitch, camZoom = savedZoom, external = app.settings.externalView;
                resetNetworkGear(player, setup.player, false);
                banner = "RESPAWNED", bannerUntil = scripts.time() + 2.f;
            } else {
                respawnT = 0.25f;
            }
        }
        if (!net->endReceived) for (int i = 0; i < flagCount; ++i) updateFlag(i, dt);
        // The host decides the outcome when the selected rule is satisfied.
        if (net->isHost() && !net->endReceived) {
            const bool timedOut = net->timeLimit > 0 && matchT >= float(net->timeLimit);
            if (strategic) {
                std::array<bool, 2> teamRemaining{};
                std::array<int, 2> teamFrags{};
                for (const auto& pilot : net->players()) {
                    const size_t team = size_t(pilot.team);
                    teamFrags[team] += pilot.kills;
                    if (net->fragLimit > 0 && pilot.kills >= net->fragLimit) net->endMatch(pilot.team);
                    if (net->livesLimit > 0 && pilot.deaths >= net->livesLimit) continue;
                    if (baseIntact[team] || combat.alive(netObjFor(pilot.id)) || pilot.deaths == 0)
                        teamRemaining[team] = true;
                }
                if (!net->endReceived && (!teamRemaining[0] || !teamRemaining[1]))
                    net->endMatch(teamRemaining[0] == teamRemaining[1] ? NetGame::kDraw : teamRemaining[0] ? 0 : 1);
                if (!net->endReceived && timedOut)
                    net->endMatch(teamFrags[0] == teamFrags[1] ? NetGame::kDraw : teamFrags[0] > teamFrags[1] ? 0 : 1);
            } else if (captureFlag) {
                const int a = net->teamScore(0), b = net->teamScore(1);
                const int capturesA = net->teamCaptures(0), capturesB = net->teamCaptures(1);
                const auto& pilots = net->players();
                const int hostTeam = pilots.front().team;
                if (std::none_of(pilots.begin() + 1, pilots.end(), [&](const auto& p) { return p.team != hostTeam; }))
                    net->endMatch(hostTeam);
                else if (net->captureLimit > 0 && std::max(capturesA, capturesB) >= net->captureLimit)
                    net->endMatch(capturesA == capturesB ? NetGame::kDraw : capturesA > capturesB ? 0 : 1);
                else if (timedOut || (net->beaconLimit > 0 && std::max(a, b) >= net->beaconLimit))
                    net->endMatch(a == b ? NetGame::kDraw : a > b ? 0 : 1);
            } else if (beaconMode) {
                int winner = NetGame::kDraw, best = -1;
                for (const auto& p : net->players()) {
                    if (net->fragLimit > 0 && p.kills >= net->fragLimit) {
                        net->endMatch(p.id);
                        break;
                    }
                    if (p.beaconScore > best) best = p.beaconScore, winner = p.id;
                    else if (p.beaconScore == best) winner = NetGame::kDraw;
                }
                if (!net->endReceived && (timedOut || (net->beaconLimit > 0 && best >= net->beaconLimit))) net->endMatch(winner);
            } else if (netMode == NetGame::Mode::Deathmatch) {
                int best = -1, winner = NetGame::kDraw;
                for (const auto& p : net->players()) {
                    if (p.kills > best) best = p.kills, winner = p.id;
                    else if (p.kills == best) winner = NetGame::kDraw;
                }
                if (timedOut || (net->fragLimit > 0 && best >= net->fragLimit)) {
                    SDL_Log("net: match over (%.0f s)", matchT);
                    net->endMatch(winner);
                }
            } else if (net->players().size() == 1) {
                net->endMatch(net->myId());
            } else if (suddenDuel) {
                const int other = net->players()[1].id;
                const bool duelOut = localDuelOut();
                bool otherOut = false, otherDead = false;
                for (const auto& r : remotes)
                    if (r->id == other && r->have) otherDead = !r->st.alive, otherOut = otherDead || r->st.duelOut;
                // A death STATE can beat its separate score report. Leave room for a report retry before END.
                if (otherDead && net->players()[1].deaths == 0 && finalDuelWait < 1.f) finalDuelWait += dt;
                else if (duelOut || otherOut) net->endMatch(duelOut == otherOut ? NetGame::kDraw : duelOut ? other : net->myId());
                else if (timedOut) net->endMatch(NetGame::kDraw);
            } else if (timedOut) {
                const auto& host = net->players()[0];
                const auto& guest = net->players()[1];
                net->endMatch(host.kills == guest.kills ? NetGame::kDraw : host.kills > guest.kills ? host.id : guest.id);
            }
        }
        if (getenv("HG2_DEBUG") && int(matchT) != int(previousMatchT))
            for (auto& r : remotes) SDL_Log("net: remote %d at %.0f,%.0f alive %d hp %.2f; me %.0f,%.0f hp %.2f", r->id, r->st.pos.x, r->st.pos.z, r->st.alive, r->st.hp,
                                             player.position().x, player.position().z, combat.health(player.object()));
        if (net->endReceived && world.endCode < 0) {
            setMatchChat(MatchChat::Closed);
            int best = -1, mine = 0;
            for (auto& p : net->players()) {
                best = std::max(best, p.kills);
                if (p.id == net->myId()) mine = p.kills;
            }
            const int winner = net->winner();
            const bool draw = winner == NetGame::kDraw;
            const bool won = winner == NetGame::kUseFrags ? mine >= best : (teamMatch ? localTeam : net->myId()) == winner;
            world.missionOver(draw ? 2 : won ? 1 : 0, 4.f);
            matchResultsUntil = SDL_GetTicks() + 4000;
            banner = draw ? "MATCH DRAWN" : won ? "YOU WIN THE MATCH" : "MATCH OVER";
            bannerUntil = scripts.time() + 5.f;
        }
    };
    auto finish = [&](MissionResult::Outcome o) {
        setConsole(false);
        setMatchChat(MatchChat::Closed);
        res.outcome = o;
        res.time = scripts.time();
        res.kills = combat.killsBy[player.object()];
        res.shots = combat.shotsBy[player.object()];
        res.hits = combat.hitsBy[player.object()];
        res.playerDestroyed = player.active() && !combat.alive(player.object());
        return res;
    };
    if (offscreen) {
        if (getenv("HG2_GOD")) combat.setInvincible(player.object(), true);  // test runs
        for (int f = 0; f < T.driveFrames; f++) {
            updateRails(1.f / 30.f);
            PlayerInput pin;
            pin.throttle = T.startX >= 0 ? 0.f : 1.f;
            pin.run = f > T.driveFrames / 2;
            pin.turn = T.startX >= 0 ? 0.f : 0.3f;
            const bool straight = getenv("HG2_STRAIGHT") != nullptr;  // test: straight line, walk / run / coast / run
            if (straight) {
                int q = f * 4 / std::max(1, T.driveFrames);
                pin.turn = 0, pin.run = q == 1 || q == 3;
                pin.throttle = q == 2 ? 0.f : pin.run ? 1.f : 0.2f;  // walk: throttle 0.2 holds ~0.45 vmax
            }
            if (T.startX >= 0 && f % 3 == 0 && !getenv("HG2_DRIVETO") && !straight) {  // test mode: hold position and fire forward
                Vec3 mz, aim;
                aimPoint(mz, aim);
                combat.fire(mz, aim);
            }
            float np[3];
            const char* driveTo = getenv("HG2_DRIVETO");  // test: walk to x,z (collision checks) instead of the nav point
            bool toPoint = driveTo && sscanf(driveTo, "%f,%f", &np[0], &np[2]) == 2;
            if (toPoint || (T.navDrive && scripts.checkpointPosition(scripts.selectedCheckpoint, np))) {
                Vec3 d = Vec3(np[0], 0, np[2]) - Vec3(player.position().x, 0, player.position().z);
                float want = std::atan2(-d.x, -d.z), e = want - player.yaw();
                while (e > kPi) e -= 2 * kPi;
                while (e < -kPi) e += 2 * kPi;
                pin.turn = std::max(-1.f, std::min(1.f, e * 2.f));
                pin.throttle = std::fabs(e) < 0.6f && length(d) > 4.f ? 1.f : 0.f;
                pin.run = length(d) > 40.f && !toPoint;
            } else if (T.navDrive) {
                pin = PlayerInput{};
            }
            for (auto& [fr, act] : T.inputScript) {
                if (fr != f) continue;
                if (act == "down") pin.down = true;
                else if (act == "up") pin.up = true;
                else if (act == "jump") pin.jump = true;
                else if (act == "jets") pin.jumpJets = true;
                else if (act == "skates") pin.toggleSkates = true;
                else if (act == "view") external = !external;
                else if (act == "map") mapOpen = !mapOpen, tacticalMap.centerOn(player.position());
                else if (act == "goals") goalsOpen = !goalsOpen;
                else if (act == "orders") orders = orders == Orders::Closed ? Orders::Recipient : Orders::Closed;
                else if (act == "radar-zoom") cycleRadar();
                else if (act == "flinch") player.hitReaction(3);
                else if (act.rfind("order", 0) == 0) pickTarget(), issueOrder(atoi(act.c_str() + 5));
            }
            if (const char* st = getenv("HG2_STRAFE")) pin.strafe = float(atof(st));  // test: hold a sidestep key
            if (getenv("HG2_IDLE")) pin = PlayerInput{};  // test: the user leaves the controls alone (as a windowed autoend run)
            if (const char* th = getenv("HG2_THRUST")) {  // test: the space thruster command, and the body's track
                pin.thrust = float(atof(th));
                if (f % 15 == 0)
                    printf("frame %d: pos %.1f %.1f %.1f speed %.2f\n", f, player.position().x, player.position().y,
                           player.position().z, player.speed());
            }
            if (const char* kt = getenv("HG2_KILLMATE"))  // test: destroy squad mate 0 outright (0x100000) at frame n
                if (f == atoi(kt) && !mates.empty()) {
                    Vec3 mp;
                    scene.objectPosition(mates[0], mp);
                    combat.testHit(mates[0], 1e7f, mp);
                    printf("killmate: ejected %d, weapons on the ground %zu, at %.1f %.1f %.1f\n", int(combat.ejected(mates[0])), combat.droppedWeapons(), mp.x, mp.y, mp.z);
                }
            if (const char* ct = getenv("HG2_CRIPPLE"))  // test: Movement critical 0x40000 on the user's gear at frame n
                if (f == atoi(ct)) combat.testCritical(player.object(), 0x40000);
            if (!hasPilotControl()) pin = PlayerInput{};
            userAutopilot(pin, !combat.alive(player.object()), 1.f / 30.f);
            if (getenv("HG2_BOLT") && f == std::max(0, T.driveFrames - 3)) {  // test: a lightning bolt 60 m ahead
                Vec3 eye = frameParams().eye, d = normalize(player.position() - eye);
                particles.testStrike(Vec3(eye.x + d.x * 60.f, eye.y, eye.z + d.z * 60.f));
            }
            if (const char* fxn = getenv("HG2_FX"))  // test: an effect 25 m ahead, a few frames before the shot
                if (f == std::max(0, T.driveFrames - atoi(getenv("HG2_FX_AGE") ? getenv("HG2_FX_AGE") : "10"))) {
                    Vec3 eye = frameParams().eye, at = player.position() + (eye - player.position()) * 0.5f;  // between camera and gear
                    at.y = scene.groundHeight(at.x, at.z);
                    printf("effect %s: %s\n", fxn, particles.spawn(fxn, at, 1.5f) ? "ok" : "not found");
                }
            player.speedScale = combat.mobility(player.object()), player.maneuverNow = combat.maneuverNow(player.object());
            player.jumpJets = combat.jumpJets(player.object());
            if (int kd = combat.takeKnock(player.object())) player.knockDown(kd);
            if (combat.takeCripple(player.object())) player.cripple();
            if (player.active() && !combat.alive(player.object())) player.die();
            player.update(1.f / 30.f, pin);
            if (float v = player.takeImpact()) combat.hardLanding(player.object(), v);
            combat.setSpeed(player.object(), player.speed());
            for (int o : player.takeRams()) combat.ram(o, player.object());
            ai.setCombatHold(scripts.combatHold());
            updateStrikes(1.f / 30.f);
            ai.update(1.f / 30.f);
            updateFlyers(1.f / 30.f);
            combat.update(1.f / 30.f);
            if (!setup.net) ai.updatePlayerContacts(float(radarRange));
            particles.setWind(world.windV, world.gust);
            particles.setViewer(frameParams().eye);
            particles.update(1.f / 30.f);
            {
                FrameParams vf = frameParams();
                viewProj = vf.view * vf.proj, haveView = true;
            }
            fountainStep(1.f / 30.f);
            iaStep();
            drainCombatEvents();
            updateScripts(1.f / 30.f);
            if (f % 600 == 0 && getenv("HG2_AIDBG")) ai.dump();
            if (f % (driveTo ? 30 : 300) == 0 && (T.navDrive || driveTo || !T.inputScript.empty()))
                printf("t=%5.1f pos %.0f,%.0f y %.1f v %.1f ctl %d posture %d nav %d %s | %s\n", scripts.time(), player.position().x,
                       player.position().z, player.position().y, player.speed(), int(world.control) + 10 * int(player.forwardLocked()), player.postureCode(),
                       scripts.selectedCheckpoint,
                       scripts.selectedCheckpoint >= 0 ? scripts.checkpoints[size_t(scripts.selectedCheckpoint)].label.c_str() : "-",
                       scripts.screenText.c_str());
        }
        if (T.driveFrames == 0) player.update(0.f, PlayerInput{});
        if (getenv("HG2_PROF") && T.driveFrames > 0)
            printf("prof: collision %.3f ms a frame (%.0f queries a frame)\n", scene.profNs * 1e-6 / T.driveFrames,
                   double(scene.profCalls) / T.driveFrames);
        if (getenv("HG2_OBJY")) {
            double e1 = 0, e2 = 0;
            int n = 0;
            for (auto& o : scene.mission().objects) {
                float x = float(o.pos[0]), y = float(o.pos[1]), z = float(o.pos[2]);
                e1 += std::fabs(y - scene.groundHeight(x, z)), e2 += std::fabs(y - scene.groundHeight(z, x)), n++;
            }
            printf("objects %d: mean |y-ground| %.1f, transposed %.1f\n", n, e1 / n, e2 / n);
        }
        if (const char* pn = getenv("HG2_PATH"))
            if (auto* pa = scene.mission().path(pn))
                for (size_t i = 0; i < pa->points.size(); i += 4)
                    printf("p %zu %.0f,%.1f,%.0f ground %.1f\n", i, pa->points[i][0], pa->points[i][1], pa->points[i][2],
                           scene.groundHeight(pa->points[i][0], pa->points[i][2]));
        if (T.sideView && player.active()) {
            float yw = player.yaw();
            Vec3 side(-std::cos(yw), 0, std::sin(yw));
            cam.pos = player.position() + side * 14.f + Vec3(0, 4, 0);
            Vec3 d = normalize(player.position() + Vec3(0, 3, 0) - cam.pos);
            cam.yaw = std::atan2(d.x, d.z), cam.pitch = std::asin(d.y);
            chase = false;
        }
        if (const char* la = getenv("HG2_LOOKAT")) {  // test: a camera 12 m off a point, looking at it
            Vec3 at;
            if (sscanf(la, "%f,%f,%f", &at.x, &at.y, &at.z) == 3) {
                cam.pos = at + Vec3(9.f, 6.f, -9.f);
                Vec3 d = normalize(at + Vec3(0, 2, 0) - cam.pos);
                cam.yaw = std::atan2(d.x, d.z), cam.pitch = std::asin(d.y);
                chase = false;
            }
        }
        scene.setObjectDrawn(player.object(), external || !chase || scripts.cinematic.active);
        if (T.driveFrames) printf("after %d frames: %s, hostiles alive %d/%d, squad %zu, fountain units %d, end %d\n", T.driveFrames, combat.status().c_str(),
                                  ai.alive(), ai.count(), mates.size(), fountains.spawned(), world.endCode);
        if (const char* wn = getenv("HG2_WEAPON"); wn && T.fireFrames && !combat.testWeapon(wn)) fprintf(stderr, "no weapon %s\n", wn);
        for (int f = 0; f < T.fireFrames; f++) {
            Vec3 mz, aim;
            aimPoint(mz, aim);
            combat.fire(mz, aim);
            combat.update(1.f / 30.f);
            particles.update(1.f / 30.f);
        }
        FrameParams fp = frameParams();
        buildHud(fp);
        particles.setViewer(fp.eye);
        particles.setWater(scene.mission().hasWater, scene.waterLevel());
        if (mapOpen && renderMapTerrain) tacticalMap.terrainView(fp, r.width(), r.height());
        else particles.submit(fp.view, fp.proj);
        if (r.beginFrame(fp)) {
            if (mapOpen && renderMapTerrain) scene.render(fp, true);
            else {
                scene.render(fp);
                combat.draw(cockpit() && !setup.net && !mapOpen);
                r.drawDynamic();
            }
            r.endFrame();
        }
        std::vector<uint8_t> px;
        int w, h;
        if (!T.screenshot.empty()) {
            if (!r.readback(px, w, h) || !writePngFile(T.screenshot, px, w, h)) {
                fprintf(stderr, "screenshot failed\n");
                res.error = "screenshot failed";
                return res;
            }
            printf("wrote %s (%dx%d)\n", T.screenshot.c_str(), w, h);
        }
        return finish(world.endCode == 1 ? MissionResult::Success : world.endCode == 2 ? MissionResult::Alternate
                                                                    : world.endCode == 0 ? MissionResult::Failure : MissionResult::Aborted);
    }
    // Let a live network match enter play as soon as its arena is ready.
    if (!loading.finish(!setup.net)) return finish(MissionResult::Quit);
    SDL_Window* win = app.win;
    SDL_SetWindowRelativeMouseMode(win, true);
    PlayerInput edge;  // one-shot actions gathered from key presses
    // throttle setting (+0x1b18, FUN_10063a10): 1/3, 2/3, full, increase / decrease by 0.05, Full Stop; Reverse
    // Direction flips the mode (+0x1b1c, forward after Full Stop and at the start)
    float throttleSet = 0.f;
    bool throttleForward = true;
    Uint64 last = SDL_GetTicksNS();
    float deadTime = 0;
    const Bindings& keys = app.settings.bindings;
    // the free camera is a port viewing tool with no counterpart in the original (its views are cockpit, external,
    // the scripted cameras and the tactical map): HG2_FREECAM=1 starts the mission in it and lets F1 toggle it
    const bool freecam = getenv("HG2_FREECAM") && atoi(getenv("HG2_FREECAM")) != 0;
    auto enterFreecam = [&]() {  // the free camera starts where the view was
        Vec3 eye, at, up;
        viewCamera(eye, at, up);
        cam.pos = eye;
        Vec3 d = normalize(at - eye);
        cam.yaw = std::atan2(d.x, d.z);
        cam.pitch = std::asin(d.y);
    };
    if (freecam && chase) enterFreecam(), chase = false;
    auto setMapOpen = [&](bool on) {
        mapOpen = on;
        mapSettings = false;
        mapPlacement = TacticalMap::Placement::None;
        edge = PlayerInput{};
        SDL_SetWindowRelativeMouseMode(win, !on);
        if (!on) return;
        goalsOpen = false, orders = Orders::Closed;
        tacticalMap.centerOn(player.position());
        SDL_GetMouseState(&mapMouseX, &mapMouseY);
        const float density = SDL_GetWindowPixelDensity(win);
        mapMouseX *= density;
        mapMouseY *= density;
    };
    auto setPaused = [&](bool on) {
        paused = on;
        if (on) {
            mapOpen = goalsOpen = false, orders = Orders::Closed;
            mapPlacement = TacticalMap::Placement::None;
        }
        edge = PlayerInput{};
        SDL_SetWindowRelativeMouseMode(win, !on);
        pauseHover = -1, pauseMouseX = -1;
        if (audio && !net) audio->pauseEffects(on);
    };
    auto mapClick = [&](float x, float y, bool remove) {
        using Placement = TacticalMap::Placement;
        const int w = r.width() > 0 ? r.width() : width, h = r.height() > 0 ? r.height() : height;
        if (const auto button = tacticalMap.buttonAt(x, y, w, h)) {
            if (remove) return;
            if (*button == TacticalMap::Recipient) {
                mapRecipient = (mapRecipient + 1) % (mates.empty() ? 1 : int(mates.size()) + 3);
            } else if (mapSettings) {
                if (*button == TacticalMap::Regroup) {
                    mapSettings = false;
                } else if (*button <= TacticalMap::Hold && squadAvailable(mapGroup(), mapMember())) {
                    const auto setting = ai.squadSettings(player.object(), mapGroup(), mapMember());
                    const int team = mapRecipient >= 3 ? (mapRecipient - 3) % 2 : mapGroup();
                    const int leader = player.object();
                    if (*button == TacticalMap::Move)
                        ai.squadEngagement(leader, AiSystem::Engagement((setting.engagement + 1) % 3), mapGroup(), mapMember());
                    if (*button == TacticalMap::Attack)
                        ai.squadTactic(leader, AiSystem::SquadTactic((setting.tactic + 1) % 4), mapGroup(), mapMember());
                    if (*button == TacticalMap::Defend)
                        ai.squadFormation(leader, (setting.formation + 1) % int(std::size(formationNames)), team);
                    if (*button == TacticalMap::Hold)
                        ai.squadSeparation(leader, float(32 << ((setting.spacing + 1) % 3)), team);
                }
            } else if (*button == TacticalMap::Close) setMapOpen(false);
            else if (*button == TacticalMap::Center) tacticalMap.centerOn(player.position());
            else if (*button == TacticalMap::Settings) {
                mapSettings = true;
                mapPlacement = Placement::None;
            }
            else if (*button == TacticalMap::Move) mapPlacement = mapPlacement == Placement::Move ? Placement::None : Placement::Move;
            else if (*button == TacticalMap::SetNav) mapPlacement = mapPlacement == Placement::Nav ? Placement::None : Placement::Nav;
            else if (*button == TacticalMap::Scout) mapPlacement = mapPlacement == Placement::Scout ? Placement::None : Placement::Scout;
            else if (*button == TacticalMap::Defend && !targetable(userTarget, true))
                mapPlacement = mapPlacement == Placement::Defend ? Placement::None : Placement::Defend;
            else if (*button >= TacticalMap::Attack && *button <= TacticalMap::GoToNav) {
                if (*button == TacticalMap::Attack && !canOrderAttack(userTarget)) {
                    banner = "SELECT A HOSTILE CONTACT", bannerUntil = scripts.time() + 1.5f;
                } else {
                    mapOrder(int(*button) - TacticalMap::Attack);
                }
                mapPlacement = Placement::None;
            }
            return;
        }
        const auto point = tacticalMap.pointAt(x, y, w, h);
        if (!point) return;
        if (!remove && mapPlacement != Placement::None) {
            if (!scene.hasTerrain() || (point->x >= 0 && point->x < 4096 && point->z >= 0 && point->z < 4096)) {
                const float altitude = scene.hasTerrain() ? scene.groundHeight(point->x, point->z) : point->y;
                const Vec3 dest(point->x, altitude, point->z);
                if (mapPlacement == Placement::Move) mapOrder(5, &dest);
                else if (mapPlacement == Placement::Scout) mapOrder(6, &dest);
                else if (mapPlacement == Placement::Defend) mapOrder(1, &dest);
                else if (!scripts.addNavPoint(dest.x, dest.y, dest.z)) {
                    banner = "NO FREE NAV SLOTS", bannerUntil = scripts.time() + 1.5f;
                }
                mapPlacement = Placement::None;
            }
            return;
        }
        float closest = tacticalMap.pickRadius(w, h);
        int nav = -1, target = -1;
        for (const auto& mark : mapMarkers()) {
            if (mark.checkpoint < 0 && mark.target < 0) continue;
            if (remove && (mark.checkpoint < 0 || !scripts.checkpoints[mark.checkpoint].userPlaced)) continue;
            const float distance = std::hypot(mark.position.x - point->x, mark.position.z - point->z);
            if (distance >= closest) continue;
            closest = distance, nav = mark.checkpoint, target = mark.target;
        }
        if (remove) {
            scripts.removeNavPoint(nav);
            return;
        }
        if (nav >= 0) scripts.selectCheckpoint(nav);
        if (target >= 0) selectTarget(target, target == userTarget && opticalTarget);
    };
    for (;;) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            app.joysticks.event(ev);
            if (ev.type == SDL_EVENT_QUIT) {
                app.quit = true;
                return finish(MissionResult::Quit);
            }
            const bool joystick = ev.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN || ev.type == SDL_EVENT_JOYSTICK_HAT_MOTION ||
                                  ev.type == SDL_EVENT_JOYSTICK_AXIS_MOTION;
            auto cmd = [&](Cmd c) { return keys.pressed(c, ev, &app.joysticks); };
            if (paused) {
                const bool up = (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_UP) || (joystick && cmd(Cmd::CameraUp));
                const bool down = (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_DOWN) || (joystick && cmd(Cmd::CameraDown));
                if (cmd(Cmd::Abort) || (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && ev.key.key == SDLK_ESCAPE)) setPaused(false);
                else if (up || down) {
                    if (pauseHover < 0) pauseHover = up ? 2 : 0;
                    else pauseHover = (pauseHover + (up ? 2 : 1)) % 3;
                } else if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                    pauseMouseX = ev.motion.x * SDL_GetWindowPixelDensity(win), pauseMouseY = ev.motion.y * SDL_GetWindowPixelDensity(win);
                    pauseHover = pauseItemAt(pauseMouseX, pauseMouseY);
                } else {
                    int action = -1;
                    if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP && ev.button.button == SDL_BUTTON_LEFT) {
                        const float scale = SDL_GetWindowPixelDensity(win);
                        pauseMouseX = ev.button.x * scale, pauseMouseY = ev.button.y * scale;
                        action = pauseHover = pauseItemAt(pauseMouseX, pauseMouseY);
                    } else if ((ev.type == SDL_EVENT_KEY_DOWN && (ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER)) ||
                               (joystick && cmd(Cmd::Jump))) action = pauseHover;
                    if (action == 0) setPaused(false);
                    else if (action == 1) {
                        SDL_SetWindowRelativeMouseMode(win, false);
                        return finish(MissionResult::Aborted);
                    } else if (action == 2) {
                        app.quit = true;
                        return finish(MissionResult::Quit);
                    }
                }
                continue;
            }
            // the commands by the user's bindings (the controls screen; the shell's Defaults.dft until changed). The
            // port adds only keys the original left unbound: Space (jump, or skip a camera flight), 1-8 (select a
            // weapon), M (music), V (Sniper Systems zoom) and the mouse wheel (zoom); a binding on them wins.
            auto extra = [&](SDL_Scancode sc) { return ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && ev.key.scancode == sc && !keys.usesKey(sc); };
            if (ev.type == SDL_EVENT_WINDOW_FOCUS_LOST && !net) {
                setConsole(false);
                setPaused(true);
                continue;
            }
            if (net && net->phase() == NetGame::Phase::Playing) {
                if (cmd(Cmd::GeneralChat) || (teamMatch && cmd(Cmd::TeamChat))) {
                    setMatchChat(teamMatch && cmd(Cmd::TeamChat) ? MatchChat::Team : MatchChat::Public);
                    edge = PlayerInput{};
                    continue;
                }
                if (matchChat != MatchChat::Closed) {
                    if (cmd(Cmd::Abort) || ev.type == SDL_EVENT_WINDOW_FOCUS_LOST) setMatchChat(MatchChat::Closed);
                    else if (ev.type == SDL_EVENT_TEXT_INPUT && ev.text.text) {
                        for (const unsigned char* c = reinterpret_cast<const unsigned char*>(ev.text.text);
                             *c && chatLine.size() < 120; ++c)
                            if (*c >= ' ' && *c < 127) chatLine += char(*c);
                    } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                        if (ev.key.scancode == SDL_SCANCODE_BACKSPACE && !chatLine.empty()) chatLine.pop_back();
                        if (!ev.key.repeat && (ev.key.scancode == SDL_SCANCODE_RETURN || ev.key.scancode == SDL_SCANCODE_KP_ENTER)) {
                            net->sendChat(chatLine, matchChat == MatchChat::Team);
                            setMatchChat(MatchChat::Closed);
                        }
                    }
                    continue;
                }
                if (!freecam && cmd(Cmd::StatsDisplay)) {
                    showMatchStats = !showMatchStats;
                    continue;
                }
            }
            if (consoleOpen) {
                if (cmd(Cmd::ConsoleDisplay) || cmd(Cmd::Abort)) setConsole(false);
                else if (ev.type == SDL_EVENT_TEXT_INPUT && ev.text.text) {
                    for (const unsigned char* c = reinterpret_cast<const unsigned char*>(ev.text.text);
                         *c && consoleLine.size() < 50; ++c)
                        if (*c >= ' ' && *c < 127 && *c != '`') consoleLine += char(*c);
                } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                    if (ev.key.scancode == SDL_SCANCODE_BACKSPACE && !consoleLine.empty()) consoleLine.pop_back();
                    if (!ev.key.repeat && (ev.key.scancode == SDL_SCANCODE_RETURN || ev.key.scancode == SDL_SCANCODE_KP_ENTER)) {
                        const std::string line = std::move(consoleLine);
                        consoleLine.clear();
                        executeConsole(line);
                    }
                }
                continue;
            }
            if (mapOpen) {
                if (cmd(Cmd::TacticalMap) || cmd(Cmd::Abort)) setMapOpen(false);
                else if (cmd(Cmd::SelectNavPoint)) scripts.stepCheckpoint(1);
                else if (cmd(Cmd::ZoomIn)) tacticalMap.zoom(1);
                else if (cmd(Cmd::ZoomOut)) tacticalMap.zoom(-1);
                else if (ev.type == SDL_EVENT_MOUSE_WHEEL) tacticalMap.zoom(ev.wheel.y);
                else if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                    const float density = SDL_GetWindowPixelDensity(win);
                    mapMouseX = ev.motion.x * density;
                    mapMouseY = ev.motion.y * density;
                } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP && (ev.button.button == SDL_BUTTON_LEFT || ev.button.button == SDL_BUTTON_RIGHT)) {
                    const float density = SDL_GetWindowPixelDensity(win);
                    mapClick(ev.button.x * density, ev.button.y * density, ev.button.button == SDL_BUTTON_RIGHT);
                }
                continue;
            }
            if (goalsOpen && ev.type == SDL_EVENT_MOUSE_WHEEL) {
                goalsScroll -= int(ev.wheel.y);
                continue;
            }
            if (orders != Orders::Closed) {
                if (cmd(Cmd::CommandGroup) || cmd(Cmd::Abort)) {
                    orders = Orders::Closed;
                    continue;
                }
                if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && ev.key.scancode >= SDL_SCANCODE_1 && ev.key.scancode <= SDL_SCANCODE_8) {
                    chooseOrder(ev.key.scancode - SDL_SCANCODE_1);
                    continue;
                }
            }
            const bool pilotControls = hasPilotControl() && combat.alive(player.object());
            const bool missionTools = !net && player.active() && pilotControls;
            if (cmd(Cmd::Abort)) setPaused(true);
            else if (missionTools && cmd(Cmd::ConsoleDisplay)) {
                setConsole(true);
                orders = Orders::Closed;
                edge = PlayerInput{};
            }
            else if ((missionTools || (strategic && strategicMapAccess && pilotControls)) && scripts.tacticalAccess && cmd(Cmd::TacticalMap)) setMapOpen(true);
            else if (missionTools && cmd(Cmd::Goals)) goalsOpen = !goalsOpen, orders = Orders::Closed, goalsScroll = 0;
            else if (missionTools && cmd(Cmd::CommandGroup)) orders = Orders::Recipient;
            else if (freecam && ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && ev.key.scancode == SDL_SCANCODE_F1 && player.active()) {
                chase = !chase;
                if (!chase) enterFreecam();
            } else if (ev.type == SDL_EVENT_MOUSE_WHEEL) {
                // wheel: Zoom In / Zoom Out steps (0.25 radius, 2 .. 8)
                if (!deathCam) camZoom = std::max(2.f, std::min(8.f, camZoom - ev.wheel.y * 0.25f));
            } else if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                if (chase) {
                    if (!pilotControls) continue;
                    // Target ReticleX / Y on the mouse axes (type 3, FUN_10136b40): -mickeys x 0.005 x the binding's
                    // sensitivity a poll, added to the reticle and held to -1 .. 1 (FUN_10117fb0); Invert Mouse Y flips Y
                    const float factor = cockpit() ? sniperSensitivity : 1.f;
                    if (!keys.joystickPosition(Cmd::ReticleX, app.joysticks))
                        reticleX = std::clamp(reticleX + ev.motion.xrel * 0.005f * keys.axisScale(Cmd::ReticleX, 0) * factor, -1.f, 1.f);
                    if (!keys.joystickPosition(Cmd::ReticleY, app.joysticks)) {
                        const float inv = app.settings.invertMouse ? -1.f : 1.f;
                        reticleY = std::clamp(reticleY - ev.motion.yrel * 0.005f * keys.axisScale(Cmd::ReticleY, 1) * inv * factor, -1.f, 1.f);
                    }
                } else {
                    const float sens = 0.003f;
                    cam.yaw += ev.motion.xrel * sens;
                    cam.pitch = std::max(-1.5f, std::min(1.5f, cam.pitch - ev.motion.yrel * sens));
                }
            } else if ((ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) || ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || joystick) {
                // Camera and music controls remain available during scripted movement and camera flights.
                if (extra(SDL_SCANCODE_M) && audio) audio->musicVolume = audio->musicVolume > 0 ? 0.f : app.settings.music;
                if (cmd(Cmd::ExternalTracking)) {
                    external = !external, app.settings.externalView = external;
                    imaging = false, sniperZoom = sniperSensitivity = 1.f;
                    if (scripts.cinematic.active || scripts.cinematicMode) scripts.releaseCamera();
                }
                if (cmd(Cmd::Jump) || extra(SDL_SCANCODE_SPACE)) {
                    if (scripts.cinematic.active || scripts.cinematicMode) scripts.skipCinematic();
                    else if (pilotControls) edge.jump = chase;
                }
                if (!pilotControls) continue;
                for (int i = 0; i < 8; i++)
                    if (extra(SDL_Scancode(SDL_SCANCODE_1 + i))) combat.selectWeapon(i);
                if (cmd(Cmd::WeaponCycle)) combat.nextWeapon();
                if (chase && !player.airborne() && !player.skating() && !player.knockedDown()) {
                    if (cmd(Cmd::ChangeWeapon) && combat.changeHandWeapon() && getenv("HG2_DEBUG"))
                        SDL_Log("hand weapon: %s", combat.status().c_str());
                    if (missionTools && cmd(Cmd::PickUpWeapon) && combat.pickUpOrDropWeapon(player.position()) && getenv("HG2_DEBUG"))
                        SDL_Log("pickup/drop: %s (%zu weapons on the ground)", combat.status().c_str(), combat.droppedWeapons());
                    if (cmd(Cmd::ChangeGrenade)) combat.cycleGrenade();
                    if (cmd(Cmd::ThrowGrenade)) grenadeRequested = true;
                }
                if (missionTools && chase && cmd(Cmd::FireArtilleryStrike)) setLaserNav = true;
                if (cmd(Cmd::Crouch)) edge.down = true;
                if (cmd(Cmd::StandUp)) edge.up = true;
                if (cmd(Cmd::JumpJets)) edge.jumpJets = chase;
                if (cmd(Cmd::Wheels)) edge.toggleSkates = true;
                // throttle setting (FUN_10063a10): 1/3 (0x3eaaa64c), 2/3 (0x3f2aa64c), full, Full Stop (forward mode),
                // Reverse Direction
                if (cmd(Cmd::Throttle13)) throttleSet = 0.333f;
                if (cmd(Cmd::Throttle23)) throttleSet = 0.6666f;
                if (cmd(Cmd::FullThrottle)) throttleSet = 1.f;
                if (cmd(Cmd::FullStop)) throttleSet = 0.f, throttleForward = true;
                if (cmd(Cmd::ReverseDirection)) throttleForward = !throttleForward;
                if (cmd(Cmd::SelectNavPoint)) scripts.stepCheckpoint(1);
                if (cockpit() && cmd(Cmd::ImagingSystem)) imaging = !imaging;
                if (cockpit() && extra(SDL_SCANCODE_V) && combat.sniper(player.object()) &&
                    combat.sensorsOkRaw(player.object())) {
                    sniperZoom = sniperZoom > 1.f ? 1.f : 4.f;
                    sniperSensitivity = sniperZoom > 1.f ? 0.75f * 0.75f : 1.f;
                }
                // squad commands (FUN_100d1bc0)
                if (cmd(Cmd::SquadAttackMyTarget)) issueOrder(0);
                if (cmd(Cmd::SquadDefendMyTarget)) issueOrder(1);
                if (cmd(Cmd::SquadHoldGround)) issueOrder(2);
                if (cmd(Cmd::SquadRegroup)) issueOrder(3);
                if (cmd(Cmd::SquadFireAtWill)) issueOrder(4);
                if (cmd(Cmd::SquadGotoCheckpoint)) issueOrder(5);
                if (cmd(Cmd::EcmEnable) && chase) combat.toggleEcm(player.object());
                if (chase && cmd(Cmd::RadarZoom)) cycleRadar();
                if (cmd(Cmd::HudDisplay)) hudDisplay = HudDisplay((int(hudDisplay) + 1) % 3);
                if (cmd(Cmd::HudColor)) hudColor = (hudColor + 1) % int(sizeof hudPalette / sizeof hudPalette[0]);
                if (cmd(Cmd::ActiveRadarConfig) && chase) setSquadRadar(!combat.activeSensors(player.object()));
                // targeting (FUN_10114210)
                if (cmd(Cmd::TargetAtReticle)) pickTarget();
                if (cmd(Cmd::TargetingOff)) selectTarget(-1);
                if (cmd(Cmd::TargetCycle)) cycleTarget(1);
                if (cmd(Cmd::PreviousTarget)) cycleTarget(-1);
                if (cmd(Cmd::NearestEnemy)) cycleTarget(0, false);
                if (cmd(Cmd::TargetFriendly)) cycleTarget(0, true);
            }
        }
        Uint64 now = SDL_GetTicksNS();
        // the original's frame clock (FUN_1002a190): no frame shorter than 1/60 s (Combat::kFrameHz)
        const Uint64 minFrame = Uint64(1e9 / double(Combat::kFrameHz));
        if (now - last < minFrame) SDL_DelayPrecise(minFrame - (now - last)), now = SDL_GetTicksNS();
        float dt = std::min(float(now - last) * 1e-9f, 0.1f);
        if (getenv("HG2_PROF")) {  // frame time and the collision queries' share, every 5 s
            static Uint64 since = now, frames = 0;
            frames++;
            if (now - since > 5000000000ull) {
                SDL_Log("prof: %.1f ms a frame, collision %.2f ms a frame (%.0f queries)", (now - since) * 1e-6 / frames,
                        scene.profNs * 1e-6 / frames, double(scene.profCalls) / frames);
                since = now, frames = 0, scene.profNs = 0, scene.profCalls = 0;
            }
        }
        last = now;
        if (paused && !net) {
            FrameParams fp = frameParams();
            buildHud(fp);
            particles.setWater(scene.mission().hasWater, scene.waterLevel());
            particles.submit(fp.view, fp.proj);
            if (r.beginFrame(fp)) {
                scene.render(fp);
                combat.draw(cockpit() && !setup.net);
                r.drawDynamic();
                r.endFrame();
            }
            continue;
        }
        updateScripts(dt);
        if (mapOpen && (!scripts.tacticalAccess || (strategic && !strategicMapAccess))) setMapOpen(false);
        if (scripts.cinematic.active || scripts.cinematicMode || !world.control || !combat.alive(player.object())) {
            if (mapOpen) setMapOpen(false);
            setConsole(false);
            goalsOpen = false, orders = Orders::Closed;
        }
        if (!cockpit()) imaging = false;
        if (!cockpit() || !combat.sensorsOkRaw(player.object())) sniperZoom = sniperSensitivity = 1.f;
        scene.setTime(scripts.time());
        const bool* k = paused ? nullptr : SDL_GetKeyboardState(nullptr);
        if (mapOpen && k) {
            const float step = dt * 0.6f;
            tacticalMap.pan(step * (int(k[SDL_SCANCODE_RIGHT]) - int(k[SDL_SCANCODE_LEFT])),
                            step * (int(k[SDL_SCANCODE_DOWN]) - int(k[SDL_SCANCODE_UP])));
        }
        PlayerInput pin;
        const SDL_MouseButtonFlags mbuttons = SDL_GetMouseState(nullptr, nullptr);
        auto held = [&](Cmd c) { return !paused && !mapOpen && !consoleOpen && matchChat == MatchChat::Closed &&
                                        keys.held(c, k, mbuttons, &app.joysticks); };
        if (chase && hasPilotControl() && !paused && !mapOpen && !consoleOpen && matchChat == MatchChat::Closed) {
            auto strength = [&](Cmd c) { return keys.strength(c, k, mbuttons, &app.joysticks); };
            pin.throttle = strength(Cmd::Forward) - strength(Cmd::Backward);
            pin.turn = strength(Cmd::SteerRight) - strength(Cmd::SteerLeft);
            pin.strafe = strength(Cmd::SideStepRight) - strength(Cmd::SideStepLeft);
            pin.run = true;
            // Increase / Decrease Throttle (held): +-0.05 a poll, up to 1, down to 0.05 (FUN_10063a10). In space they
            // leave the setting alone and command the thrusters instead (+0x1040 = +-1), and the setting is added
            // (forward mode) or taken off (reverse)
            const bool inc = held(Cmd::IncreaseThrottle), dec = held(Cmd::DecreaseThrottle);
            if (space) {
                pin.thrust = inc ? 1.f : dec ? -1.f : 0.f;
                pin.thrust += throttleForward ? throttleSet : -throttleSet;
                pin.roll = held(Cmd::RollLeft) ? -1.f : held(Cmd::RollRight) ? 1.f : 0.f;
            } else if (inc) {
                if (throttleSet < 1.f) throttleSet = std::min(1.f, throttleSet + 0.05f);
            } else if (dec) {
                if (throttleSet > 0.05f) throttleSet -= 0.05f;
            }
            // Forward / Backward is an axis (-1 .. 1); steering with no axis drives at 0.05, reverse is held to
            // -0.5; then the setting: in forward mode the axis is at least the setting, in reverse the setting backs
            // the gear at half of it
            if (std::fabs(pin.turn) > 0.05f && std::fabs(pin.throttle) < 0.05f) pin.throttle = 0.05f;
            if (pin.throttle < -0.5f) pin.throttle = -0.5f;
            if (!throttleForward) pin.throttle -= throttleSet * 0.5f;
            else if (pin.throttle >= 0 && pin.throttle < throttleSet) pin.throttle = throttleSet;
            pin.down = edge.down, pin.up = edge.up, pin.jump = edge.jump, pin.jumpJets = edge.jumpJets;
            pin.toggleSkates = edge.toggleSkates;
            if (held(Cmd::CenterTorso)) {
                reticleX = reticleY = 0.f;
            } else {
                // FUN_10117fb0 moves the reticle toward the joystick's absolute position with a cubic response.
                auto aimAxis = [&](Cmd c, float& reticle, float sign) {
                    if (const auto axis = keys.joystickPosition(c, app.joysticks)) {
                        const float gap = sign * axis->value - reticle;
                        const float change = axis->sensitivity * gap * gap * gap * Combat::kFrameHz * dt;
                        reticle += std::clamp(change, std::min(0.f, gap), std::max(0.f, gap));
                    }
                };
                aimAxis(Cmd::ReticleX, reticleX, 1.f);
                aimAxis(Cmd::ReticleY, reticleY, app.settings.invertMouse ? 1.f : -1.f);
            }
            // Camera Left / Right / Up / Down and Zoom In / Out, FUN_1007c840 once a frame: 2.5 deg and 0.25 radius a
            // poll, one poll a frame at the original's frame rate (Combat::kFrameHz); the pitch holds to -30 .. 80 deg, the zoom to 2 .. 8, the orbit
            // is free (no drift back)
            const float polls = Combat::kFrameHz * dt;
            if (external) {
                camOrbit += ((held(Cmd::CameraRight) ? 1.f : 0.f) - (held(Cmd::CameraLeft) ? 1.f : 0.f)) * kCamStep * polls;
                if (held(Cmd::CameraUp) && !held(Cmd::CameraDown)) camPitch = std::min(kPitchMax, camPitch + kCamStep * polls);
                if (held(Cmd::CameraDown) && !held(Cmd::CameraUp)) camPitch = std::max(kPitchMin, camPitch - kCamStep * polls);
                if (!deathCam && held(Cmd::ZoomIn)) camZoom = std::max(2.f, camZoom - 0.25f * polls);
                if (!deathCam && held(Cmd::ZoomOut)) camZoom = std::min(8.f, camZoom + 0.25f * polls);
            } else if (cockpit() && world.control && combat.alive(player.object()) && combat.sniper(player.object()) &&
                       combat.sensorsOkRaw(player.object())) {
                // FUN_10116950 doubles or halves the optical zoom per poll, with a hard 16x projection cap.
                if (held(Cmd::ZoomIn) && sniperZoom < 16.f) sniperZoom *= 2.f, sniperSensitivity *= 0.75f;
                if (held(Cmd::ZoomOut) && sniperZoom > 1.f) sniperZoom *= 0.5f, sniperSensitivity = std::min(1.f, sniperSensitivity * 1.3333f);
            }
        }
        bool dead = player.active() && !combat.alive(player.object());
        if (dead) player.die();
        if (dead && !deathCam && !scripts.cinematic.active) {
            // FUN_10094700: the user's unit no longer alive switches to the death camera (FUN_10092ff0(8)): external,
            // pitch and zoom saved, 45 deg at 20 radii
            deathCam = true, external = true;
            savedPitch = camPitch, savedZoom = camZoom;
            camPitch = 0.78539805f, camZoom = 20.f;
        }
        updateRails(dt);  // move the decks before the player and AI resolve ground contact
        const bool networkStopped = net && (!duelReady || net->endReceived || localDuelOut());
        if (dead || !hasPilotControl() || networkStopped) pin = PlayerInput{};
        userAutopilot(pin, dead, dt);
        player.twist = 0.f;  // the user's torso has no twist input (the sidestep holds its own angle in player.cpp)
        edge = PlayerInput{};
        player.speedScale = combat.mobility(player.object()), player.maneuverNow = combat.maneuverNow(player.object());
        player.jumpJets = combat.jumpJets(player.object());
        if (int kd = combat.takeKnock(player.object())) player.knockDown(kd);
        if (combat.takeCripple(player.object())) player.cripple();
        combat.setPosture(player.object(), player.postureCode());
        // the user's visual sensor looks along its pov frame (Combat::sensorAxis)
        if (botClose && !dead && !paused && !networkStopped) pin.throttle = 1;
        player.update(dt, pin);
        if (float v = player.takeImpact()) combat.hardLanding(player.object(), v);
            combat.setSpeed(player.object(), player.speed());
            for (int o : player.takeRams()) combat.ram(o, player.object());
        scene.setObjectDrawn(player.object(), external || !chase || scripts.cinematic.active);
        ai.setCombatHold(scripts.combatHold());
        updateStrikes(dt);
        ai.update(dt);
        updateFlyers(dt);
        if (audio) {
            if (chase) {
                Vec3 eye, at, up;
                viewCamera(eye, at, up);
                audio->setListener(eye, std::atan2(-(at - eye).x, -(at - eye).z));
            } else {
                audio->setListener(cam.pos, std::atan2(-cam.forward().x, -cam.forward().z));
            }
            audio->update(dt);
            updateAmbient();  // EAR moves its events every frame (FUN_1012e708)
        }
        validateTarget();
        const bool laserAvailable = !net && chase && !dead && world.control && !scripts.cinematic.active &&
                                    !scripts.cinematicMode && combat.sensorsOkRaw(player.object());
        laserAiming = laserAvailable && held(Cmd::LaserTargeting);
        laserPoint.reset();
        if (!laserAvailable) laserHits.clear();
        if (laserAiming) {
            Vec3 eye, dir;
            reticleRay(eye, dir);
            const Vec3 far = eye + dir * 800.f;
            float objectFraction;
            scene.raycast(eye, far, player.object(), objectFraction);
            const float hit = std::min(scene.terrainRay(eye, far), objectFraction);
            if (hit <= 1.f) {
                laserPoint = eye + (far - eye) * hit;
                // FUN_10118c40 queues up to 32 laser hit positions for Fire Artillery Strike.
                if (laserHits.size() == 32) laserHits.pop_front();
                laserHits.push_back(*laserPoint);
            }
        }
        if (setLaserNav && laserAvailable && !laserHits.empty()) {
            const Vec3 p = laserHits.front();
            laserHits.pop_front();
            // FUN_1010a070 updates ALPHA in slot 16. The player can cycle to it with Next Nav Point.
            constexpr int alpha = 16;
            scripts.checkpoints[alpha] = {true, {p.x, p.y, p.z}, -1, "ALPHA", true, false, 16.f};
            banner = "LASER NAV POINT SET", bannerUntil = scripts.time() + 2.f;
            if (getenv("HG2_DEBUG")) SDL_Log("laser nav point %d (%s) at %.1f %.1f %.1f", alpha, "ALPHA", p.x, p.y, p.z);
        }
        setLaserNav = false;
        FiredShot shot;
        Vec3 fmz, faim;
        if (grenadeRequested && chase && !dead && !paused && !networkStopped && hasPilotControl() && !mapOpen) {
            FiredShot grenade;
            Vec3 position, direction;
            reticleRay(position, direction);
            const Vec3 target = position + direction * 100.f;
            if (combat.throwGrenade(position, target, &grenade)) {
                sendNetworkShot(grenade, position, target);
                if (getenv("HG2_DEBUG")) SDL_Log("grenade thrown: %s", combat.grenadeStatus().c_str());
            }
        }
        grenadeRequested = false;
        if (chase && !dead && !networkStopped && hasPilotControl() && held(Cmd::WeaponFire)) {
            aimPoint(fmz, faim, true);
            combat.setAimTarget(player.object(), userTarget);
            combat.fire(fmz, faim, &shot);
        }
        if (net && getenv("HG2_NETBOT") && !dead && !paused && !networkStopped)  // test: shoot at the first other player in range
            for (auto& r : remotes) {
                Vec3 tp;
                if (!r->have || !r->st.alive || !scene.objectPosition(r->obj, tp)) continue;
                Vec3 d = tp - player.position();
                player.setYaw(std::atan2(-d.x, -d.z));
                botClose = length(d) > 35.f;
                if (length(d) < 150.f && shot.weapon < 0) {
                    if (!combat.muzzle(player.object(), fmz)) fmz = player.position() + Vec3(0, 5.f, 0);
                    faim = tp + Vec3(0, 3.5f, 0);
                    combat.fire(fmz, faim, &shot);
                }
                break;
            }
        sendNetworkShot(shot, fmz, faim);
        netStep(dt);
        combat.update(dt);
        if (!setup.net) ai.updatePlayerContacts(float(radarRange));
        particles.setWind(world.windV, world.gust);
        const FrameParams vf = frameParams();
        particles.setViewer(vf.eye);
        particles.update(dt);
        weatherSound();
        viewProj = vf.view * vf.proj, haveView = true;
        fountainStep(dt);
        iaStep();
        drainCombatEvents();
        if (getenv("HG2_AIDBG") && int(scripts.time() / 10) != int((scripts.time() - dt) / 10)) ai.dump();
        if (const char* ws = getenv("HG2_WSIGNAL")) {  // test automation: "t:sig[:unit]" sends a world (or unit) signal once at t s
            static bool sent = false;
            float at = 0;
            int sig = -1;
            char unit[64] = {};
            int n = sscanf(ws, "%f:%d:%63s", &at, &sig, unit);
            if (!sent && n >= 2 && scripts.time() > at) {
                sent = true;
                if (n == 3) scripts.unitSignal(world.findUnit(unit), sig);
                else scripts.worldSignal(sig);
            }
        }
        if (const char* ae = getenv("HG2_AUTOEND"))  // test automation: succeed after n seconds
            if (scripts.time() > float(atof(ae)) && world.endCode < 0) world.missionOver(1, 1.f);
        // the user's gear destroyed with no script ending the mission: failure after a while
        deadTime = dead ? deadTime + dt : 0.f;
        if (dead && deadTime > 8.f && world.endCode < 0 && !net) world.missionOver(0, 0.f);
        if (world.endCode >= 0) {
            world.endDelay -= dt;
            if (matchResultsUntil != 0 ? SDL_GetTicks() >= matchResultsUntil : world.endDelay <= 0) {
                SDL_SetWindowRelativeMouseMode(win, false);
                return finish(world.endCode == 1 ? MissionResult::Success : world.endCode == 2 ? MissionResult::Alternate : MissionResult::Failure);
            }
        }
        if (!chase && k && !mapOpen) {
            const float speed = (k[SDL_SCANCODE_LSHIFT] ? 200.f : 40.f) * dt;
            Vec3 f = cam.forward(), right = normalize(cross(Vec3(0, 1, 0), f));
            if (k[SDL_SCANCODE_W]) cam.pos += f * speed;
            if (k[SDL_SCANCODE_S]) cam.pos += f * -speed;
            if (k[SDL_SCANCODE_D]) cam.pos += right * speed;
            if (k[SDL_SCANCODE_A]) cam.pos += right * -speed;
            if (k[SDL_SCANCODE_SPACE]) cam.pos.y += speed;
            if (k[SDL_SCANCODE_LCTRL]) cam.pos.y -= speed;
        }
        FrameParams fp = frameParams();
        missionClock += dt;
        buildHud(fp);
        if (mapOpen && renderMapTerrain) {
            tacticalMap.terrainView(fp, r.width(), r.height());
        } else if (!mapOpen) {
            particles.setWater(scene.mission().hasWater, scene.waterLevel());
            particles.submit(fp.view, fp.proj);
        }
        if (r.beginFrame(fp)) {
            if (mapOpen && renderMapTerrain) scene.render(fp, true);
            else if (!mapOpen) {
                scene.render(fp);
                combat.draw(cockpit() && !setup.net && !mapOpen);
                r.drawDynamic();
            }
            r.endFrame();
        }
    }
}

}  // namespace hg2
