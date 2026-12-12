#include "system.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace hg2 {

namespace {
// Builtins read their arguments below the stack top: the last argument is at top-4.
int32_t argI(const uint8_t* top, int byteOff) {
    int32_t v;
    memcpy(&v, top - byteOff, 4);
    return v;
}
float argF(const uint8_t* top, int byteOff) {
    float v;
    memcpy(&v, top - byteOff, 4);
    return v;
}
ScriptSystem* g_sys = nullptr;

// FUN_100d3480: 0 and 6 are the user's gear, 4 runs this script, 1 and 2 are the nearest contacts,
// 3 is its focus, and 5 is its attacker. References 7..0x11 name squad pilots; 0x12..0x17 index the squad.
int unitRef(ScriptVM& vm, int ref) {
    if (ref == 0 || ref == 6) return g_sys->world().playerUnit();
    if (ref == 4) return vm.owner();
    if (ref == 3) {
        auto it = g_sys->focusOf(&vm);
        if (it >= 0) return it;
    }
    if (ref >= 1 && ref <= 0x17) return g_sys->world().unitRelation(vm.owner(), ref);
    return -1;
}
int unitName(ScriptVM& vm, const uint8_t* t, int off) { return g_sys->world().findUnit(vm.strings().get(argI(t, off))); }
}  // namespace

int ScriptWorld::findUnit(const std::string& name) {
    // Units are looked up by their first 8 characters, case-insensitively (FUN_100bc740 callers).
    std::string k = lower(name.substr(0, 8));
    for (size_t i = 0; i < unitNames.size(); i++)
        if (lower(unitNames[i].substr(0, 8)) == k) return int(i);
    return -1;
}
// Mission objects carry teams 99 (neutral), 100 (the user's side), 101…; scripts number them from 0 (team - 99).
int ScriptWorld::teamOf(int unit) {
    if (unit < 0 || size_t(unit) >= unitTeams.size()) return -1;
    int t = unitTeams[size_t(unit)];
    return t >= 99 ? t - 99 : t;
}

const char* ScriptWorld::campaignPilotName(int ref) {
    // FUN_100b47c0 resolves the named references through table 0x1015eff8.
    static constexpr const char* names[] = {"Bray", "Kage", "Mailliaux", "Nulf", "ONeil", "Pinter",
                                            "Pulciano", "Sobec", "Temple", "Vesping", "Wallis"};
    return ref >= 7 && ref <= 0x11 ? names[ref - 7] : nullptr;
}

ScriptSystem::ScriptSystem(const FileSystem& fs, ScriptWorld& world) : fs_(fs), world_(world) {
    g_sys = this;
    bindBuiltins();
}

void ScriptSystem::log(const std::string& s) {
    if (verbose) SDL_Log("[script] %s", s.c_str());
}

void ScriptSystem::unimplemented(ScriptVM& vm, const std::string& name, int overload) {
    std::string k = name + "/" + std::to_string(overload);
    if (missing.insert(k).second && verbose) SDL_Log("[script] %s: builtin %s not implemented yet", vm.where().c_str(), k.c_str());
}

uint64_t ScriptSystem::instructions() const {
    uint64_t n = 0;
    for (auto& i : vms_) n += i.vm->executed;
    return n;
}

std::set<std::string> ScriptSystem::calledNatives(bool unboundOnly) const {
    // Every program declares the whole builtin table; only symbols named by a call instruction
    // (op 2 via symbol, op 3 linked native) are actually used.
    std::set<std::string> out;
    for (auto& p : programs_)
        for (auto& in : p->code) {
            if ((in.op != 2 && in.op != 3) || !in.operand) continue;
            int32_t sym;
            memcpy(&sym, in.operand, 4);
            if (sym < 0 || size_t(sym) >= p->symbols.size()) continue;
            const auto& s = p->symbols[size_t(sym)];
            if (s.kind != 1 || (s.resolved && !s.native)) continue;
            const std::string& nm = strings_.get(s.name);
            if (!unboundOnly || !ScriptVM::isBound(nm, s.overload)) out.insert(nm + "/" + std::to_string(s.overload));
        }
    return out;
}

std::shared_ptr<ScriptProgram> ScriptSystem::program(const std::string& name, std::string* err) {
    std::string base = name;
    size_t dot = base.rfind('.');
    if (dot != std::string::npos) base = base.substr(0, dot);
    for (auto& p : programs_)
        if (lower(p->name) == lower(base)) return p;
    Bytes b;
    if (!fs_.read("scripting/" + base + ".o", b) && !fs_.read(base + ".o", b)) {
        if (err) *err = "script not found: " + base + ".o";
        return nullptr;
    }
    auto p = std::make_shared<ScriptProgram>();
    if (!p->load(b, base, strings_, err)) return nullptr;
    programs_.push_back(p);
    ScriptVM::exportFunctions(p);
    return p;
}

bool ScriptSystem::load(const Mission& m, std::string* err) {
    ScriptVM::resetGlobals();
    vms_.clear();
    timers_.clear();
    // Library scripts from the mission's script projects are loaded first so their exported
    // globals exist when unit and mission scripts resolve externs (FUN_100c7450).
    for (auto& prj : m.scriptProjects) {
        Bytes pb;
        if (!fs_.read("scripting/" + prj, pb)) continue;
        std::string s(pb.begin(), pb.end());
        size_t a = s.find("Source_Files"), b = a == std::string::npos ? a : s.find('}', a);
        if (a == std::string::npos || b == std::string::npos) continue;
        for (size_t q = s.find('"', a); q != std::string::npos && q < b; q = s.find('"', q + 1)) {
            size_t e = s.find('"', q + 1);
            if (e == std::string::npos) break;
            std::string src = s.substr(q + 1, e - q - 1);
            q = e;
            std::string perr;
            if (!program(src, &perr)) log(perr);
        }
    }
    auto attach = [&](const std::string& file, int unit) {
        std::string perr;
        auto p = program(file, &perr);
        if (!p) {
            log(perr);
            return;
        }
        vms_.push_back({std::make_unique<ScriptVM>(p, *this, strings_, unit), unit});
    };
    for (auto& f : m.scriptFiles) attach(f, -1);
    for (size_t i = 0; i < m.objects.size(); i++)
        if (!m.objects[i].script.empty()) attach(m.objects[i].script, int(i));
    mission_ = &m;
    cinematic = Cinematic{};
    // UserMessageFile: numbered lines "N :TEXT"
    messages_.clear();
    if (!m.msgFile.empty()) {
        Bytes mb;
        if (fs_.read("mission/" + m.msgFile, mb) || fs_.read(m.msgFile, mb)) {
            std::string txt(mb.begin(), mb.end()), line;
            size_t a = 0;
            while (a < txt.size()) {
                size_t e = txt.find('\n', a);
                if (e == std::string::npos) e = txt.size();
                line = txt.substr(a, e - a);
                a = e + 1;
                while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
                size_t c = line.find(':');
                if (c == std::string::npos) continue;
                int n = atoi(line.c_str());
                if (n > 0) messages_[n] = line.substr(c + 1);
            }
        }
    }
    for (auto& o : objectives) o = Objective{};
    for (auto& c : checkpoints) c = Checkpoint{};
    nextCheckpointCheck_ = time_;
    tacticalAccess = true;
    selectedCheckpoint = -1;
    cinematicMode = false;
    allowCinematicCombat = false;
    fade = Fade{};
    fadeHold_ = false;
    focus_.clear();
    // event 0 is the start-up handler
    for (auto& i : vms_) i.vm->signal(0);
    (void)err;
    return true;
}

void ScriptSystem::attachScript(const std::string& file, int unit) {
    std::string perr;
    auto p = program(file, &perr);
    if (!p) {
        log(perr);
        return;
    }
    vms_.push_back({std::make_unique<ScriptVM>(p, *this, strings_, unit), unit});
    vms_.back().vm->signal(0);
}

void ScriptSystem::detachScripts(int unit) {
    if (unit < 0) return;
    for (auto& c : checkpoints)
        if (c.recipient == unit) c.reachSignal = -1;
    for (auto& i : vms_)
        if (i.unit == unit) {
            ScriptVM* v = i.vm.get();
            focus_.erase(v);
            timers_.erase(std::remove_if(timers_.begin(), timers_.end(), [&](const Timer& t) { return t.vm == v; }), timers_.end());
            focus_.erase(v);
            if (fade.vm == v) fade.vm = nullptr;
        }
    vms_.erase(std::remove_if(vms_.begin(), vms_.end(), [&](const Instance& i) { return i.unit == unit; }), vms_.end());
}

void ScriptSystem::setTimer(ScriptVM& vm, float seconds, int sig) {
    if (seconds > 0) timers_.push_back({&vm, seconds, sig & 0x3f});
}

void ScriptSystem::setTimer(ScriptVM& vm, int ticks, int sig) {
    if (ticks > 0) timers_.push_back({&vm, 0.f, sig & 0x3f, ticks});
}

void ScriptSystem::unitSignal(int unit, int sig) {
    for (auto& i : vms_)
        if (i.unit == unit && unit >= 0) {
            if (verbose && sig != 11 && sig != 12) SDL_Log("[script] event %d -> %s", sig, i.vm->where().c_str());
            i.vm->signal(sig);
        }
}
void ScriptSystem::teamSignal(int team, int sig) {
    for (auto& i : vms_)
        if (i.unit >= 0 && world_.teamOf(i.unit) == team) i.vm->signal(sig);
}
void ScriptSystem::missionSignal(int sig) {
    for (auto& i : vms_)
        if (i.unit < 0) i.vm->signal(sig);
}
void ScriptSystem::worldSignal(int sig) {
    for (auto& i : vms_) i.vm->signal(sig);
}

namespace {
float cameraTravelTime(const MissionPath& path, float speed) {
    if (!(speed > 0)) return std::numeric_limits<float>::infinity();
    // FUN_1007b840 creates keys at 10 ticks per meter of path. FUN_1007d2d0 divides
    // the supplied speed by the horizontal magnitude of the first key's tangent.
    double length = 0;
    double horizontalSpeed = 0.1;
    for (size_t i = 1; i < path.points.size(); ++i) {
        const auto& from = path.points[i - 1];
        const auto& to = path.points[i];
        const double dx = to[0] - from[0], dy = to[1] - from[1], dz = to[2] - from[2];
        const double step = std::hypot(dx, dy, dz);
        length += step;
        if (i == 1) {
            const double keys = std::max(1.0, std::floor(step * 10.0));
            horizontalSpeed = std::max(0.1, std::hypot(dx, dz) / keys);
        }
    }
    const double keys = std::max(1.0, std::floor(length * 10.0));
    return float(keys * horizontalSpeed / speed);
}

void samplePath(const MissionPath& p, float f, float out[3]) {
    const auto& pts = p.points;
    if (pts.empty()) {
        for (int k = 0; k < 3; k++) out[k] = p.anchor[k];
        return;
    }
    std::vector<float> acc(pts.size(), 0.f);
    for (size_t i = 1; i < pts.size(); i++) {
        float dx = pts[i][0] - pts[i - 1][0], dy = pts[i][1] - pts[i - 1][1], dz = pts[i][2] - pts[i - 1][2];
        acc[i] = acc[i - 1] + std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    float L = acc.back() * std::max(0.f, std::min(1.f, f));
    size_t i = 1;
    while (i < pts.size() && acc[i] < L) i++;
    if (i >= pts.size()) {
        for (int k = 0; k < 3; k++) out[k] = pts.back()[size_t(k)];
        return;
    }
    float seg = acc[i] - acc[i - 1], u = seg > 0 ? (L - acc[i - 1]) / seg : 0.f;
    for (int k = 0; k < 3; k++) out[k] = pts[i - 1][size_t(k)] + (pts[i][size_t(k)] - pts[i - 1][size_t(k)]) * u;
}
}  // namespace

bool ScriptSystem::startCinematic(int kind, const std::string& path, int endSig, int skipSig, float duration, float eyeSpeed,
                                  const MissionPath* lookPath, float lookSpeed) {
    if (endSig > 0x3f) endSig = -1;
    if (skipSig > 0x3f) skipSig = -1;
    const MissionPath* p = mission_ ? mission_->path(path) : nullptr;
    if (!p) {  // FUN_100d5f10 etc.: "Path %s does not exist", the skip signal goes out, the view stays as it was
        log("camera path " + path + " does not exist");
        if (skipSig >= 0) worldSignal(skipSig);
        return false;
    }
    // FUN_10092ff0: switching from another camera object raises that one's pending signal
    if (cinematic.active && cinematic.kind != kind) {
        int sig = cinematic.finished ? -1 : cinematic.skipSig;
        if (sig >= 0) worldSignal(sig);
    }
    cinematic = Cinematic{};
    cinematic.active = true, cinematic.kind = kind, cinematic.path = p;
    cinematic.endSig = endSig, cinematic.skipSig = skipSig;
    cinematic.eyeTravelTime = cameraTravelTime(*p, eyeSpeed);
    cinematic.lookPath = lookPath;
    cinematic.lookTravelTime = lookPath ? cameraTravelTime(*lookPath, lookSpeed) : 0.f;
    cinematic.duration = duration > 1e-5f ? duration : std::max(cinematic.eyeTravelTime, cinematic.lookTravelTime);
    if (verbose) {
        const float* first = p->points.empty() ? p->anchor : p->points.front().data();
        const float* last = p->points.empty() ? p->anchor : p->points.back().data();
        SDL_Log("[script] camera on path %s (%zu points, %.0f,%.0f,%.0f .. %.0f,%.0f,%.0f) for %.1fs (end signal %d, skip %d)", path.c_str(),
                p->points.size(), first[0], first[1], first[2], last[0], last[1], last[2], cinematic.duration, endSig, skipSig);
    }
    return true;
}

bool ScriptSystem::cinematicCamera(float eye[3], float at[3]) {
    if (!cinematic.active || !cinematic.path) return false;
    float f = cinematic.t / cinematic.eyeTravelTime;
    samplePath(*cinematic.path, f, eye);
    float u[3];
    if (cinematic.lookUnit >= 0 && world_.unitPosition(cinematic.lookUnit, u)) {
        at[0] = u[0], at[1] = u[1] + 4.f, at[2] = u[2];
    } else if (cinematic.hasLookPoint) {
        for (int k = 0; k < 3; k++) at[k] = cinematic.lookPoint[k];
    } else if (cinematic.lookPath) {
        samplePath(*cinematic.lookPath, cinematic.t / cinematic.lookTravelTime, at);
    } else {
        samplePath(*cinematic.path, std::min(1.f, f + 0.05f), at);
        if (std::fabs(at[0] - eye[0]) + std::fabs(at[2] - eye[2]) < 0.1f) at[0] += 1.f;
    }
    return true;
}

void ScriptSystem::releaseCamera() {
    if (cinematic.active) {
        int sig = cinematic.finished ? -1 : cinematic.skipSig;  // a finished camera already raised its end signal
        cinematic.active = false;
        if (sig >= 0) worldSignal(sig);
    }
    if (verbose && cinematicMode) SDL_Log("[script] cinematic mode 0 (view back to the user)");
    cinematicMode = false;
}

int ScriptSystem::focusOf(ScriptVM* vm) const {
    auto it = focus_.find(vm);
    return it == focus_.end() ? -1 : it->second.target;
}

float ScriptSystem::fadeAlpha() const {
    if (!fade.active && !fadeHold_) return 0.f;
    float u = fade.active ? std::min(1.f, fade.t / std::max(0.05f, fade.time)) : 1.f;
    return fade.active ? (fade.in ? 1.f - u : u) : 1.f;
}

const std::string& ScriptSystem::message(int index) const {
    static const std::string empty;
    auto it = messages_.find(index);
    return it == messages_.end() ? empty : it->second;
}

bool ScriptSystem::checkpointPosition(int id, float out[3]) {
    if (id < 0 || id >= 26 || !checkpoints[id].active) return false;
    const Checkpoint& c = checkpoints[id];
    for (int k = 0; k < 3; k++) out[k] = c.pos[k];
    return true;
}

bool ScriptWorld::unitAtCheckpoint(int unit, const float position[3], float radius, bool includeAltitude) {
    float at[3];
    if (!isAlive(unit) || !unitPosition(unit, at)) return false;
    const float altitude = includeAltitude ? std::fabs(at[1] - position[1]) : 0.f;
    return std::max({std::fabs(at[0] - position[0]), altitude, std::fabs(at[2] - position[2])}) < radius;
}

bool ScriptWorld::squadAtCheckpoint(const float position[3], float radius) {
    // FUN_10107600 checks the player in the horizontal plane before searching the squad.
    return unitAtCheckpoint(playerUnit(), position, radius, false);
}

void ScriptSystem::updateCheckpoints() {
    if (time_ < nextCheckpointCheck_ || !world_.userAlive()) return;
    // FUN_101076c0 checks every active slot on a three-second clock, including those not selected.
    nextCheckpointCheck_ = time_ + 3.f;
    for (int id = 0; id < 26; ++id) {
        Checkpoint& c = checkpoints[id];
        if (!c.active || c.reached || c.radius <= 0.f) continue;
        if (!world_.squadAtCheckpoint(c.pos, c.radius)) continue;
        c.reached = true;
        const int signal = c.reachSignal;
        if (signal <= 0) continue;
        if (c.recipient >= 0) unitSignal(c.recipient, signal);
        else missionSignal(signal);
    }
}

bool ScriptSystem::addNavPoint(float x, float y, float z) {
    // Use free slots at the end of the table so scripted checkpoints keep their IDs.
    for (int i = 25; i >= 0; --i) {
        if (checkpoints[i].active) continue;
        checkpoints[i] = {true, {x, y, z}, -1, std::string("NAV ") + char('A' + i), true, false, 16.f};
        selectedCheckpoint = i;
        return true;
    }
    return false;
}

void ScriptSystem::removeNavPoint(int id) {
    if (id < 0 || id >= 26 || !checkpoints[id].userPlaced) return;
    checkpoints[id] = Checkpoint{};
    if (selectedCheckpoint == id) {
        selectedCheckpoint = -1;
        stepCheckpoint(1);
    }
}

void ScriptSystem::selectCheckpoint(int id) {
    if (id >= 0 && id < 26 && checkpoints[id].active) selectedCheckpoint = id;
}

void ScriptSystem::stepCheckpoint(int dir) {
    const int start = selectedCheckpoint >= 0 ? selectedCheckpoint : dir > 0 ? -1 : 0;
    for (int k = 1; k <= 26; k++) {
        int id = (start + dir * k + 26 * 2) % 26;
        if (checkpoints[id].active) {
            selectedCheckpoint = id;
            return;
        }
    }
}

void ScriptSystem::update(float dt) {
    dt_ = dt;
    time_ += dt;
    updateCheckpoints();
    if (fade.active && (fade.t += dt) >= fade.time) {
        fade.active = false;
        fadeHold_ = !fade.in;  // stays black after a fade out
        if (fade.signal >= 0 && fade.vm) fade.vm->signal(fade.signal);
    }
    // FUN_10093490 broadcasts the current camera's end signal once through WorldSignal (FUN_100bc7e0).
    if (cinematic.active) cinematic.t += dt;
    if (cinematic.active && !cinematic.finished && cinematic.t >= cinematic.duration) {
        cinematic.finished = true;
        if (verbose) SDL_Log("[script] camera finished (end signal %d)", cinematic.endSig);
        if (cinematic.endSig >= 0) worldSignal(cinematic.endSig);
    }
    // FUN_100b9980 / FUN_100b9fe0 track proximity and visibility separately.
    for (auto& [vm, f] : focus_) {
        const int viewer = vm->owner();
        if (f.target < 0 || viewer < 0 || vm->terminated()) continue;
        float a[3], b[3];
        int target = -1;
        if (world_.isAlive(f.target) && world_.unitPosition(viewer, a))
            target = f.squad ? world_.closestUserSquadMember(a) : f.target;
        const bool haveTarget = target >= 0 && world_.unitPosition(target, b);
        // FUN_100b9980 uses the largest axis separation (FUN_100b5ce0), including altitude.
        const float distance = haveTarget ? std::max({std::fabs(a[0] - b[0]), std::fabs(a[1] - b[1]), std::fabs(a[2] - b[2])}) : 0.f;
        const bool in = haveTarget && f.range > 0 && distance <= f.range;
        if (in != f.inside) vm->signal(in ? 23 : 25);  // focus entered / left the range
        f.inside = in;
        if (vm->handlesEvent(24) || vm->handlesEvent(26)) {
            const bool seen = haveTarget && world_.focusInView(viewer, target, distance);
            if (seen != f.seen) vm->signal(seen ? 24 : 26);  // focus gained / lost line of sight
            f.seen = seen;
        }
    }
    for (size_t k = 0; k < timers_.size();) {
        Timer& timer = timers_[k];
        const bool elapsed = timer.ticks > 0 ? --timer.ticks == 0 : (timer.secondsLeft -= dt) <= 0.f;
        if (elapsed) {
            timer.vm->signal(timer.sig);
            timers_.erase(timers_.begin() + long(k));
        } else {
            k++;
        }
    }
    for (auto& i : vms_) {
        current_ = i.vm.get();
        i.vm->tick();
    }
    current_ = nullptr;
    // A unit's script is dropped once the unit is dead and its handlers (the death event among them) have run,
    // unless the script made itself Persistent (FUN_100ba4e0 loop: brain +0x194 bit 0). The user's gear keeps its
    // script (the mission ends with it anyway, and network play revives it). One update of grace lets the death
    // event raised after this frame's tick still reach the script.
    int user = world_.playerUnit();
    for (auto& i : vms_) {
        if (i.unit < 0 || i.unit == user || i.vm->persistent || i.vm->terminated()) continue;
        if (world_.isAlive(i.unit) || i.vm->pending()) {
            i.deadTicks = 0;
            continue;
        }
        if (++i.deadTicks >= 2) {
            if (verbose) SDL_Log("[script] %s: unit %d dead, script dropped", i.vm->where().c_str(), i.unit);
            i.vm->terminate();
        }
    }
}

// ------------------------------------------------------------------ builtins
void ScriptSystem::bindBuiltins() {
    using V = ScriptVM;
    auto fret = [](ScriptValue& r, float v) { r.setFloat(v); };
    V::bind("hg_sin", 0, [=](V&, const uint8_t* t, ScriptValue& r) { fret(r, std::sin(argF(t, 4))); });
    V::bind("hg_cos", 0, [=](V&, const uint8_t* t, ScriptValue& r) { fret(r, std::cos(argF(t, 4))); });
    V::bind("hg_tan", 0, [=](V&, const uint8_t* t, ScriptValue& r) { fret(r, std::tan(argF(t, 4))); });
    V::bind("hg_atan", 0, [=](V&, const uint8_t* t, ScriptValue& r) { fret(r, std::atan2(argF(t, 4), 1.f)); });
    V::bind("hg_atan", 1, [=](V&, const uint8_t* t, ScriptValue& r) { fret(r, std::atan2(argF(t, 4), argF(t, 8))); });
    V::bind("hg_rand", 0, [=](V&, const uint8_t*, ScriptValue& r) { fret(r, float(rand()) / float(RAND_MAX)); });
    V::bind("VectorScale", 0, [](V&, const uint8_t* t, ScriptValue& r) {
        float s = argF(t, 4);
        r.setVec(argF(t, 16) * s, argF(t, 12) * s, argF(t, 8) * s);
    });
    V::bind("VectorSum", 0, [=](V&, const uint8_t* t, ScriptValue& r) { fret(r, argF(t, 12) + argF(t, 8) + argF(t, 4)); });
    V::bind("VectorMag", 0, [=](V&, const uint8_t* t, ScriptValue& r) {
        float x = argF(t, 12), y = argF(t, 8), z = argF(t, 4);
        fret(r, std::sqrt(x * x + y * y + z * z));
    });
    V::bind("VectorAng", 0, [=](V&, const uint8_t* t, ScriptValue& r) {
        fret(r, std::atan2(argF(t, 24), argF(t, 16)) - std::atan2(argF(t, 12), argF(t, 4)));
    });
    V::bind("GetVectorX", 0, [=](V&, const uint8_t* t, ScriptValue& r) { fret(r, argF(t, 12)); });
    V::bind("GetVectorY", 0, [=](V&, const uint8_t* t, ScriptValue& r) { fret(r, argF(t, 8)); });
    V::bind("GetVectorZ", 0, [=](V&, const uint8_t* t, ScriptValue& r) { fret(r, argF(t, 4)); });
    V::bind("SetVectorX", 0, [](V&, const uint8_t* t, ScriptValue& r) { r.setVec(argF(t, 4), argF(t, 12), argF(t, 8)); });
    V::bind("SetVectorY", 0, [](V&, const uint8_t* t, ScriptValue& r) { r.setVec(argF(t, 16), argF(t, 4), argF(t, 8)); });
    V::bind("SetVectorZ", 0, [](V&, const uint8_t* t, ScriptValue& r) { r.setVec(argF(t, 16), argF(t, 12), argF(t, 4)); });
    V::bind("EnableState", 0, [](V& vm, const uint8_t* t, ScriptValue&) { vm.enableState(argI(t, 4), true); });
    V::bind("DisableState", 0, [](V& vm, const uint8_t* t, ScriptValue&) { vm.enableState(argI(t, 4), false); });
    V::bind("WorldSignal", 0, [](V&, const uint8_t* t, ScriptValue&) { g_sys->worldSignal(argI(t, 4)); });
    V::bind("MissionSignal", 0, [](V&, const uint8_t* t, ScriptValue&) { g_sys->missionSignal(argI(t, 4)); });
    V::bind("TeamSignal", 0, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->teamSignal(g_sys->world().teamOf(vm.owner()), argI(t, 4));
    });
    V::bind("TeamSignal", 1, [](V&, const uint8_t* t, ScriptValue&) { g_sys->teamSignal(argI(t, 8), argI(t, 4)); });
    V::bind("UnitSignal", 0, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->unitSignal(unitRef(vm, argI(t, 8)), argI(t, 4));
    });
    V::bind("UnitSignal", 1, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->unitSignal(g_sys->world().findUnit(vm.strings().get(argI(t, 8))), argI(t, 4));
    });
    V::bind("GetTimeStep", 0, [=](V&, const uint8_t*, ScriptValue& r) { fret(r, g_sys->timeStep()); });
    V::bind("Terminate", 0, [](V& vm, const uint8_t*, ScriptValue&) { vm.terminate(); });
    V::bind("Persistent", 0, [](V&, const uint8_t*, ScriptValue&) {});
    V::bind("SetTimer", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->setTimer(vm, argF(t, 8), argI(t, 4)); });
    V::bind("SetTimer", 1, [](V& vm, const uint8_t* t, ScriptValue&) {
        // FUN_100bc360 decrements this counter once per simulation update.
        g_sys->setTimer(vm, argI(t, 8), argI(t, 4));
    });
    V::bind("UserAlive", 0, [](V&, const uint8_t*, ScriptValue& r) { r.setInt(g_sys->world().userAlive()); });
    V::bind("IsAlive", 0, [](V& vm, const uint8_t* t, ScriptValue& r) {
        r.setInt(g_sys->world().isAlive(unitRef(vm, argI(t, 4))));
    });
    V::bind("IsAlive", 1, [](V& vm, const uint8_t* t, ScriptValue& r) {
        r.setInt(g_sys->world().isAlive(g_sys->world().findUnit(vm.strings().get(argI(t, 4)))));
    });
    // IsPilotAlive (FUN_100d42c0 / FUN_100d4320): a squad slot 7 .. 0x11 names a campaign wingman (FUN_100b47c0,
    // the table at 0x1015eff8: Bray, Kage, Mailliaux, Nulf, ONeil, Pinter, Pulciano, Sobec, Temple, Vesping,
    // Wallis), or the name is given; the result is 0 when that pilot's roster status (FUN_10084170 after
    // FUN_100842e0) is > 0 - ejected - and 1 otherwise, also with no campaign roster (single missions, network)
    V::bind("IsPilotAlive", 0, [](V&, const uint8_t* t, ScriptValue& r) {
        const char* name = ScriptWorld::campaignPilotName(argI(t, 4));
        const int status = name ? g_sys->world().pilotStatus(name) : 0;
        r.setInt(status > 0 ? 0 : 1);
    });
    V::bind("IsPilotAlive", 1, [](V& vm, const uint8_t* t, ScriptValue& r) {
        r.setInt(g_sys->world().pilotStatus(vm.strings().get(argI(t, 4))) > 0 ? 0 : 1);
    });
    V::bind("MissionOver", 0, [](V&, const uint8_t* t, ScriptValue&) { g_sys->world().missionOver(argI(t, 4), 0.f); });
    V::bind("MissionOver", 1, [](V&, const uint8_t* t, ScriptValue&) { g_sys->world().missionOver(argI(t, 8), argF(t, 4)); });
    V::bind("TriggerGlobalSound", 0, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->world().playSound(vm.strings().get(argI(t, 4)), vm.owner(), true);
    });
    // ---- unit orders
    // AutoSleep(unit, allowed): whether the unit dozes off when far from the user and out of view (FUN_10049a10)
    V::bind("AutoSleep", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().unitCommand(unitRef(vm, argI(t, 8)), "autoSleep", float(argI(t, 4))); });
    V::bind("AutoSleep", 1, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().unitCommand(unitName(vm, t, 8), "autoSleep", float(argI(t, 4))); });
    V::bind("ActivateUnit", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().unitActivate(unitRef(vm, argI(t, 8)), argI(t, 4) != 0); });
    V::bind("ActivateUnit", 1, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().unitActivate(unitName(vm, t, 8), argI(t, 4) != 0); });
    V::bind("FollowPath", 0, [](V& vm, const uint8_t* t, ScriptValue&) {
        float p[3] = {argF(t, 16), argF(t, 12), argF(t, 8)};
        g_sys->world().unitGoto(vm.owner(), p);
    });
    // FollowPath overloads (FUN_100d5340..FUN_100d5730): ov1 / ov2 a unit (reference / name at -0x14) to a point
    // (-0x10..-8), ov3 the owner along a path (-8), ov4 / ov5 a unit (reference / name at -0xc) along a path (-8)
    V::bind("FollowPath", 1, [](V& vm, const uint8_t* t, ScriptValue&) {
        float p[3] = {argF(t, 16), argF(t, 12), argF(t, 8)};
        g_sys->world().unitGoto(unitRef(vm, argI(t, 20)), p);
    });
    V::bind("FollowPath", 2, [](V& vm, const uint8_t* t, ScriptValue&) {
        float p[3] = {argF(t, 16), argF(t, 12), argF(t, 8)};
        g_sys->world().unitGoto(unitName(vm, t, 20), p);
    });
    V::bind("FollowPath", 3, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->world().unitFollowPath(vm.owner(), vm.strings().get(argI(t, 8)));
    });
    V::bind("FollowPath", 4, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->world().unitFollowPath(unitRef(vm, argI(t, 12)), vm.strings().get(argI(t, 8)));
    });
    V::bind("FollowPath", 5, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->world().unitFollowPath(unitName(vm, t, 12), vm.strings().get(argI(t, 8)));
    });
    V::bind("AssignPath", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().unitAssignPath(vm.owner(), vm.strings().get(argI(t, 4))); });
    V::bind("FullBrake", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().unitStop(unitRef(vm, argI(t, 4))); });
    V::bind("FullBrake", 1, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().unitStop(unitName(vm, t, 4)); });
    V::bind("SetSpeed", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().unitSpeed(vm.owner(), argF(t, 4)); });
    V::bind("Attack", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().unitAttack(vm.owner(), unitRef(vm, argI(t, 4))); });
    V::bind("Attack", 1, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().unitAttack(vm.owner(), unitName(vm, t, 4)); });
    V::bind("SetEnemyNotifyRange", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().unitNotifyRange(vm.owner(), argF(t, 4)); });
    V::bind("AutoPilot", 0, [](V& vm, const uint8_t*, ScriptValue&) { g_sys->world().unitAutoPilot(vm.owner()); });
    V::bind("SetUserControl", 0, [](V&, const uint8_t* t, ScriptValue&) { g_sys->world().userControl(argI(t, 4) != 0); });
    // FUN_10133e80 state 6 waits for the line's gap after playback before advancing the queue.
    V::bind("QueueDialog", 0, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->world().queueDialog(vm.strings().get(argI(t, 8)), argF(t, 4));
    });
    V::bind("QueueDialog", 1, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->world().queueDialog(vm.strings().get(argI(t, 12)), argF(t, 4));
    });
    V::bind("QueueDialog", 2, [](V& vm, const uint8_t* t, ScriptValue&) {
        const int pilot = argI(t, 4);
        // FUN_10133d70 only queues the line when FUN_100b47e0 finds the deployed pilot's radio object.
        if (ScriptWorld::campaignPilotName(pilot) && unitRef(vm, pilot) >= 0)
            g_sys->world().queueDialog(vm.strings().get(argI(t, 12)), argF(t, 8));
    });
    // ControlCamera: ov0 ends the cinematic; the others share (-4 duration, -8 skip signal, -0xc end signal): the
    // camera's setup (vtable +0x18, FUN_1007d2d0) stores -0xc at +0x14 (raised when it finishes, FUN_10093490) and -8
    // at +0x18 (raised when the view is switched away first, FUN_10092ff0; also when the path doesn't exist).
    // ControlCamera() (FUN_100d5ef0 -> FUN_10092ff0(0)): back to the cockpit view, which also ends cinematic mode (+0x521)
    V::bind("ControlCamera", 0, [](V&, const uint8_t*, ScriptValue&) {
        g_sys->releaseCamera();
        if (g_sys->verbose) SDL_Log("[script] camera back to the user");
    });
    V::bind("ControlCamera", 1, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->startCinematic(3, vm.strings().get(argI(t, 0x10)), argI(t, 0xc), argI(t, 8), argF(t, 4), argF(t, 0x14));
    });
    V::bind("ControlCamera", 2, [](V& vm, const uint8_t* t, ScriptValue&) {
        if (g_sys->startCinematic(2, vm.strings().get(argI(t, 0x1c)), argI(t, 0xc), argI(t, 8), argF(t, 4), argF(t, 0x20))) {
            auto& c = g_sys->cinematic;
            c.hasLookPoint = true, c.lookPoint[0] = argF(t, 0x18), c.lookPoint[1] = argF(t, 0x14), c.lookPoint[2] = argF(t, 0x10);
        }
    });
    V::bind("ControlCamera", 3, [](V& vm, const uint8_t* t, ScriptValue&) {
        if (g_sys->startCinematic(4, vm.strings().get(argI(t, 0x14)), argI(t, 0xc), argI(t, 8), argF(t, 4), argF(t, 0x18)))
            g_sys->cinematic.lookUnit = unitName(vm, t, 0x10);
    });
    V::bind("ControlCamera", 4, [](V& vm, const uint8_t* t, ScriptValue&) {
        if (g_sys->startCinematic(4, vm.strings().get(argI(t, 0x14)), argI(t, 0xc), argI(t, 8), argF(t, 4), argF(t, 0x18)))
            g_sys->cinematic.lookUnit = unitRef(vm, argI(t, 0x10));
    });
    V::bind("ControlCamera", 5, [](V& vm, const uint8_t* t, ScriptValue&) {
        const Mission* mission = g_sys->mission();
        const MissionPath* lookPath = mission ? mission->path(vm.strings().get(argI(t, 0x10))) : nullptr;
        g_sys->startCinematic(5, vm.strings().get(argI(t, 0x18)), argI(t, 0xc), argI(t, 8), argF(t, 4), argF(t, 0x1c),
                             lookPath, argF(t, 0x14));
    });
    // SetCinematicControl(unit, on) (FUN_100d66d0 / FUN_100d6710): brain +0x198, the unit only does what its script
    // orders (AutoPilot clears it); SetCinematicControl(on) (FUN_100d67b0 -> FUN_10092f70) is the global cinematic mode.
    V::bind("SetCinematicControl", 0, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->world().unitCommand(unitRef(vm, argI(t, 8)), "cinematicControl", float(argI(t, 4) != 0));
    });
    V::bind("SetCinematicControl", 1, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->world().unitCommand(unitName(vm, t, 8), "cinematicControl", float(argI(t, 4) != 0));
    });
    V::bind("SetCinematicControl", 2, [](V&, const uint8_t* t, ScriptValue&) {
        g_sys->cinematicMode = argI(t, 4) != 0;
        if (g_sys->verbose) SDL_Log("[script] cinematic mode %d", int(g_sys->cinematicMode));
    });
    // SetWeaponConstraints(unit, a, b, c, d) in degrees (FUN_100d6b90 / FUN_100d6c10, x pi/180 -> vtable +0x1a4, which
    // only the turret class implements, FUN_100ec400): pitch joint JXA (+0xd98) limits [-a, b], yaw joint JYA (+0xd9c)
    // limits [-c, d]. Positive joint angles turn the gun down / to the unit's left (see docs/FORMATS.md).
    V::bind("SetWeaponConstraints", 0, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->world().unitCommand(unitRef(vm, argI(t, 0x14)), "weaponArc", argF(t, 0x10), argF(t, 0xc), argF(t, 8), argF(t, 4));
    });
    V::bind("SetWeaponConstraints", 1, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->world().unitCommand(unitName(vm, t, 0x14), "weaponArc", argF(t, 0x10), argF(t, 0xc), argF(t, 8), argF(t, 4));
    });
    // ---- brain settings and unit orders (0.7)
    auto cmd = [](int unit, const char* c, float a = 0, float b = 0, float cc = 0, float d = 0, const std::string& str = std::string()) {
        if (unit >= 0) g_sys->world().unitCommand(unit, c, a, b, cc, d, str);
    };
    V::bind("SetVisibilityRange", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(vm.owner(), "visibility", argF(t, 4)); });
    V::bind("SetVisibilityRange", 1, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitName(vm, t, 8), "visibility", argF(t, 4)); });
    V::bind("SetFriendlyNotifyRange", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(vm.owner(), "friendRange", argF(t, 4)); });
    V::bind("CanTarget", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitRef(vm, argI(t, 8)), "canTarget", float(argI(t, 4))); });
    V::bind("CanTarget", 1, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitName(vm, t, 8), "canTarget", float(argI(t, 4))); });
    V::bind("Cantarget", 1, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitName(vm, t, 8), "canTarget", float(argI(t, 4))); });
    V::bind("AutoScan", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitRef(vm, argI(t, 8)), "autoScan", float(argI(t, 4))); });
    V::bind("AutoScan", 1, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitName(vm, t, 8), "autoScan", float(argI(t, 4))); });
    V::bind("AutoAim", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitRef(vm, argI(t, 8)), "autoAim", float(argI(t, 4))); });
    V::bind("AutoAim", 1, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitName(vm, t, 8), "autoAim", float(argI(t, 4))); });
    V::bind("SetMovementMode", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitRef(vm, argI(t, 8)), "movementMode", float(argI(t, 4))); });
    V::bind("SetMovementMode", 1, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitName(vm, t, 8), "movementMode", float(argI(t, 4))); });
    V::bind("SetStandingMode", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitRef(vm, argI(t, 8)), "standingMode", float(argI(t, 4))); });
    V::bind("SetStandingMode", 1, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitName(vm, t, 8), "standingMode", float(argI(t, 4))); });
    V::bind("Forward", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(vm.owner(), "forward", float(argI(t, 4))); });
    V::bind("Backward", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(vm.owner(), "backward", float(argI(t, 4))); });
    // FUN_100d57e0 / FUN_100d5820 pass a duration to the active path order (FUN_100bfa20).
    V::bind("PausePath", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitRef(vm, argI(t, 8)), "pausePath", argF(t, 4)); });
    V::bind("PausePath", 1, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitName(vm, t, 8), "pausePath", argF(t, 4)); });
    V::bind("SetCombatTactic", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(vm.owner(), "combatTactic", 0, 0, 0, 0, vm.strings().get(argI(t, 4))); });
    V::bind("SetNonCombatTactic", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(vm.owner(), "nonCombatTactic", 0, 0, 0, 0, vm.strings().get(argI(t, 4))); });
    V::bind("SetGeneralTactic", 0, [=](V& vm, const uint8_t* t, ScriptValue&) {
        std::string tac = vm.strings().get(argI(t, 4));
        cmd(vm.owner(), "combatTactic", 0, 0, 0, 0, tac), cmd(vm.owner(), "nonCombatTactic", 0, 0, 0, 0, tac);
    });
    V::bind("LookAt", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(vm.owner(), "lookAt", float(unitName(vm, t, 4))); });
    V::bind("LookAt", 1, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(vm.owner(), "lookAt", float(unitRef(vm, argI(t, 4)))); });
    V::bind("InstantDeath", 0, [=](V& vm, const uint8_t*, ScriptValue&) { cmd(vm.owner(), "instantDeath"); });
    V::bind("InstantDeath", 1, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitName(vm, t, 4), "instantDeath"); });
    // FUN_100d3ed0 / FUN_100d3f00 set the flags copied into subsequent script orders.
    V::bind("SetFlags", 0, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->world().setUnitOrderFlags(unitRef(vm, argI(t, 8)), uint32_t(argI(t, 4)));
    });
    V::bind("SetFlags", 1, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->world().setUnitOrderFlags(unitName(vm, t, 8), uint32_t(argI(t, 4)));
    });
    V::bind("ActivateFreeRange", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitRef(vm, argI(t, 0xc)), "freeRange", argF(t, 8), float(argI(t, 4))); });
    // The oriented overloads take absolute yaw, pitch and roll in degrees (FUN_100d4af0 / FUN_100d4c10).
    V::bind("Teleport", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitName(vm, t, 0x10), "teleport", argF(t, 0xc), argF(t, 8), argF(t, 4)); });
    V::bind("Teleport", 1, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitRef(vm, argI(t, 0x10)), "teleport", argF(t, 0xc), argF(t, 8), argF(t, 4)); });
    V::bind("Teleport", 2, [=](V& vm, const uint8_t* t, ScriptValue&) {
        int u = unitName(vm, t, 0x1c);
        cmd(u, "teleport", argF(t, 0x18), argF(t, 0x14), argF(t, 0x10));
        cmd(u, "orientation", argF(t, 0xc), argF(t, 8), argF(t, 4));
    });
    V::bind("Teleport", 3, [=](V& vm, const uint8_t* t, ScriptValue&) {
        int u = unitRef(vm, argI(t, 0x1c));
        cmd(u, "teleport", argF(t, 0x18), argF(t, 0x14), argF(t, 0x10));
        cmd(u, "orientation", argF(t, 0xc), argF(t, 8), argF(t, 4));
    });
    V::bind("SetWaterLevel", 0, [](V&, const uint8_t* t, ScriptValue&) { g_sys->world().unitCommand(-1, "water", argF(t, 4)); });
    V::bind("SetTeamDefcon", 0, [](V&, const uint8_t* t, ScriptValue&) { g_sys->world().teamDefcon(argI(t, 8), argI(t, 4), 0); });
    V::bind("SetMinDefcon", 0, [](V&, const uint8_t* t, ScriptValue&) { g_sys->world().teamDefcon(argI(t, 8), argI(t, 4), 1); });
    V::bind("SetMaxDefcon", 0, [](V&, const uint8_t* t, ScriptValue&) { g_sys->world().teamDefcon(argI(t, 8), argI(t, 4), 2); });
    V::bind("GetTeamDefcon", 0, [](V&, const uint8_t* t, ScriptValue& r) { r.setInt(g_sys->world().getTeamDefcon(argI(t, 4))); });
    // BeginFade (FUN_10093a70): a non-zero first argument fades in from black, zero fades out to black.
    V::bind("BeginFade", 0, [](V& vm, const uint8_t* t, ScriptValue&) {
        g_sys->fade = ScriptSystem::Fade{true, argI(t, 8) != 0, std::max(0.5f, argF(t, 4)), 0, -1, &vm};
    });
    V::bind("BeginFade", 1, [](V& vm, const uint8_t* t, ScriptValue&) {
        int sig = argI(t, 4);
        g_sys->fade = ScriptSystem::Fade{true, argI(t, 0xc) != 0, std::max(0.5f, argF(t, 8)), 0, sig >= 0 && sig < 64 ? sig : -1, &vm};
    });
    // effects the port doesn't model yet: accept silently
    V::bind("ActivateFountain", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().activateFountain(vm.strings().get(argI(t, 8)), argI(t, 4) != 0); });
    V::bind("ActivateLight", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().activateLight(vm.strings().get(argI(t, 8)), argI(t, 4) != 0); });
    V::bind("SetWeatherType", 0, [](V&, const uint8_t* t, ScriptValue&) { g_sys->world().weather(argI(t, 4), -1); });
    V::bind("SetWeather", 0, [](V&, const uint8_t* t, ScriptValue&) { g_sys->world().weather(-1, argI(t, 4)); });
    // SetGlobalWindVariables(vector, gust) (FUN_100d3980 -> FUN_10124c00): wind velocity and gust strength for particles.
    V::bind("SetGlobalWindVariables", 0, [](V&, const uint8_t* t, ScriptValue&) {
        g_sys->world().wind(argF(t, 0x10), argF(t, 0xc), argF(t, 8), argF(t, 4));
    });
    // SetSmoking(unit, level) (FUN_100d3a40 / FUN_100d3a80): unit +0xbe0; 0 = none, 1 light, 2 heavy smoke.
    V::bind("SetSmoking", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().setSmoking(unitRef(vm, argI(t, 8)), argI(t, 4)); });
    V::bind("SetSmoking", 1, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().setSmoking(unitName(vm, t, 8), argI(t, 4)); });
    // ActivateTacticalAccess (FUN_100d4070 -> FUN_10092f60) sets the tactical map access flag (+0x611).
    V::bind("ActivateTacticalAccess", 0, [](V&, const uint8_t* t, ScriptValue&) { g_sys->tacticalAccess = argI(t, 4) != 0; });
    // Accepted without effect in the port:
    //  SetMoveAvoid (FUN_100d3f90) unit flag 0x10000 that nothing in the sim reads; SaveMission (FUN_100d4380) calls
    //  FUN_1008db90, which only returns 1; Defend (FUN_100d8b10) is an empty function in the original.
    for (const char* n : {"SetTacticalClass", "SetTactic",
                          "BestTactic", "SquadCombatTactic", "SquadNonCombatTactic", "ChangeWeapon", "SetMoveAvoid",
                          "SaveMission", "Defend"})
        for (int ov = 0; ov < 3; ov++) V::bind(n, ov, [](V&, const uint8_t*, ScriptValue&) {});
    // AutoIgnore (FUN_100d7310) / AutoAbort (FUN_100d7370): event-slot flags of the running script.
    V::bind("AutoIgnore", 0, [](V& vm, const uint8_t* t, ScriptValue&) { vm.eventFlags(argI(t, 4), 0, 0x18); });
    V::bind("AutoAbort", 0, [](V& vm, const uint8_t* t, ScriptValue&) { vm.eventFlags(argI(t, 4), 0x10, 0); });
    V::bind("AllowCinematicCombat", 0, [](V&, const uint8_t* t, ScriptValue&) { g_sys->allowCinematicCombat = argI(t, 4) != 0; });
    // Persistent (FUN_100d3d40): the script keeps running after its unit is destroyed.
    V::bind("Persistent", 0, [](V& vm, const uint8_t* t, ScriptValue&) { vm.persistent = argI(t, 4) != 0; });
    // Kill (FUN_100d3e20 / FUN_100d3e50): vtable +200, the unit's ordinary destruction.
    V::bind("Kill", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().destroyUnit(unitRef(vm, argI(t, 4))); });
    V::bind("Kill", 1, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().destroyUnit(unitName(vm, t, 4)); });
    // FullStop (FUN_100d44f0 / FUN_100d4530): motion zeroed (+0x158(0,0)); unlike FullBrake the orders stay.
    V::bind("FullStop", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitRef(vm, argI(t, 4)), "fullStop"); });
    V::bind("FullStop", 1, [=](V& vm, const uint8_t* t, ScriptValue&) { cmd(unitName(vm, t, 4), "fullStop"); });
    // GetUnitDistance (FUN_100d4840 / FUN_100d4920): from the script's unit to the given one; 0 if either is missing.
    auto distance = [](V& vm, int unit, ScriptValue& r) {
        float a[3], b[3];
        bool ok = vm.owner() >= 0 && unit >= 0 && g_sys->world().unitPosition(vm.owner(), a) && g_sys->world().unitPosition(unit, b);
        r.setFloat(ok ? std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])) : 0.f);
    };
    V::bind("GetUnitDistance", 0, [=](V& vm, const uint8_t* t, ScriptValue& r) { distance(vm, unitName(vm, t, 4), r); });
    V::bind("GetUnitDistance", 1, [=](V& vm, const uint8_t* t, ScriptValue& r) { distance(vm, unitRef(vm, argI(t, 4)), r); });
    // Position (FUN_100d6cf0 / FUN_100d6da0): SetMovementMode and SetStandingMode in one (both nibbles of +0x1d0).
    V::bind("Position", 0, [=](V& vm, const uint8_t* t, ScriptValue&) {
        int u = unitRef(vm, argI(t, 8));
        cmd(u, "movementMode", float(argI(t, 4))), cmd(u, "standingMode", float(argI(t, 4)));
    });
    V::bind("Position", 1, [=](V& vm, const uint8_t* t, ScriptValue&) {
        int u = unitName(vm, t, 8);
        cmd(u, "movementMode", float(argI(t, 4))), cmd(u, "standingMode", float(argI(t, 4)));
    });
    // Teleport onto another unit (FUN_100d4cd0 ref/ref, FUN_100d4d30 ref/name, FUN_100d4df0 name/ref,
    // FUN_100d4eb0 name/name): the mover (-8) takes the other unit's (-4) position and orientation.
    auto teleportTo = [=](int mover, int onto) {
        float p[3], angles[3];
        if (mover < 0 || onto < 0 || !g_sys->world().unitPosition(onto, p)) return;
        const bool oriented = g_sys->world().unitOrientation(onto, angles);
        cmd(mover, "teleport", p[0], p[1], p[2]);
        if (oriented) cmd(mover, "orient", angles[0], angles[1], angles[2]);
    };
    V::bind("Teleport", 4, [=](V& vm, const uint8_t* t, ScriptValue&) { teleportTo(unitRef(vm, argI(t, 8)), unitRef(vm, argI(t, 4))); });
    V::bind("Teleport", 5, [=](V& vm, const uint8_t* t, ScriptValue&) { teleportTo(unitRef(vm, argI(t, 8)), unitName(vm, t, 4)); });
    V::bind("Teleport", 6, [=](V& vm, const uint8_t* t, ScriptValue&) { teleportTo(unitName(vm, t, 8), unitRef(vm, argI(t, 4))); });
    V::bind("Teleport", 7, [=](V& vm, const uint8_t* t, ScriptValue&) { teleportTo(unitName(vm, t, 8), unitName(vm, t, 4)); });
    // ArtilleryStrike(position, delay, shells) (FUN_100d8b20 -> the "Artillery" object, FUN_100348b0 / FUN_100349d0).
    V::bind("ArtilleryStrike", 0, [](V&, const uint8_t* t, ScriptValue&) {
        float p[3] = {argF(t, 0x14), argF(t, 0x10), argF(t, 0xc)};
        float delay = argF(t, 8);
        int count = argI(t, 4);
        // tolerate an int delay / a float count
        if (int32_t di = argI(t, 8); di > 0 && di < 100000) delay = float(di);
        if (count > 100000 || count < 0) count = int(argF(t, 4));
        if (g_sys->verbose) SDL_Log("[script] artillery at %.0f,%.0f,%.0f in %.1fs, %d shells", p[0], p[1], p[2], delay, count);
        g_sys->world().artilleryStrike(p, std::max(0.f, delay), std::max(0, std::min(count, 200)));
    });
    V::bind("FlushDialog", 0, [](V&, const uint8_t*, ScriptValue&) { g_sys->world().flushDialog(); });
    // Objectives (FUN_10133a40 / FUN_10133ad0): 8 slots of text + status.
    auto setObjective = [](int slot, const std::string* text, int status) {
        if (slot < 0 || slot >= 8) return;
        if (text) g_sys->objectives[slot].text = *text;
        g_sys->objectives[slot].status = status;
        if (g_sys->verbose) SDL_Log("[script] objective %d = %d %s", slot, status, g_sys->objectives[slot].text.c_str());
    };
    V::bind("SetUserObjective", 0, [=](V&, const uint8_t* t, ScriptValue&) { setObjective(argI(t, 8), nullptr, argI(t, 4)); });
    V::bind("SetUserObjective", 1, [=](V& vm, const uint8_t* t, ScriptValue&) {
        std::string s = vm.strings().get(argI(t, 8));
        setObjective(argI(t, 12), &s, argI(t, 4));
    });
    V::bind("SetUserObjective", 2, [=](V&, const uint8_t* t, ScriptValue&) {
        std::string s = g_sys->message(argI(t, 8));
        if (!s.empty()) setObjective(argI(t, 12), &s, argI(t, 4));
    });
    // Nav checkpoints (FUN_10108320): 26 slots with a position and a label ("Check %d" if none).
    auto setCheckpoint = [](int id, const uint8_t* t, int unit, int recipient, const std::string& label) {
        if (id < 0 || id >= 26) return;
        auto& c = g_sys->checkpoints[id];
        c = Checkpoint{};
        c.active = true;
        c.pos[0] = argF(t, 0x18), c.pos[1] = argF(t, 0x14), c.pos[2] = argF(t, 0x10);
        c.radius = argF(t, 0xc);
        c.reachSignal = argI(t, 8);
        c.recipient = recipient;
        c.label = label.empty() ? "CHECK " + std::to_string(id) : label;
        g_sys->selectedCheckpoint = id;
        if (g_sys->verbose) SDL_Log("[script] checkpoint %d %s at %.0f,%.0f", id, c.label.c_str(), c.pos[0], c.pos[2]);
    };
    V::bind("SetUserCheckpoint", 0, [=](V& vm, const uint8_t* t, ScriptValue&) {
        setCheckpoint(argI(t, 0x1c), t, -1, vm.owner(), vm.strings().get(argI(t, 4)));
    });
    V::bind("SetUserCheckpoint", 1, [=](V& vm, const uint8_t* t, ScriptValue&) {
        int unit = unitName(vm, t, 0x1c);
        setCheckpoint(argI(t, 0x20), t, unit, unit, vm.strings().get(argI(t, 4)));
    });
    V::bind("SetUserCheckpoint", 2, [=](V& vm, const uint8_t* t, ScriptValue&) {
        int unit = unitRef(vm, argI(t, 0x1c));
        setCheckpoint(argI(t, 0x20), t, unit, unit, vm.strings().get(argI(t, 4)));
    });
    V::bind("SetUserCheckpoint", 3, [=](V& vm, const uint8_t* t, ScriptValue&) {
        setCheckpoint(argI(t, 0x1c), t, -1, vm.owner(), g_sys->message(argI(t, 4)));
    });
    V::bind("SetUserCheckpoint", 4, [=](V& vm, const uint8_t* t, ScriptValue&) {
        int unit = unitName(vm, t, 0x1c);
        setCheckpoint(argI(t, 0x20), t, unit, unit, g_sys->message(argI(t, 4)));
    });
    V::bind("SetUserCheckpoint", 5, [=](V& vm, const uint8_t* t, ScriptValue&) {
        int unit = unitRef(vm, argI(t, 0x1c));
        setCheckpoint(argI(t, 0x20), t, unit, unit, g_sys->message(argI(t, 4)));
    });
    V::bind("SelectCheckpoint", 0, [](V&, const uint8_t* t, ScriptValue&) { g_sys->selectCheckpoint(argI(t, 4)); });
    V::bind("NextCheckpoint", 0, [](V&, const uint8_t*, ScriptValue&) { g_sys->stepCheckpoint(1); });
    V::bind("PrevCheckpoint", 0, [](V&, const uint8_t*, ScriptValue&) { g_sys->stepCheckpoint(-1); });
    V::bind("KillCheckpoint", 0, [](V&, const uint8_t* t, ScriptValue&) {
        int id = argI(t, 4);
        if (id < 0 || id >= 26) return;
        g_sys->checkpoints[id].active = false;
        if (g_sys->selectedCheckpoint == id) g_sys->selectedCheckpoint = -1, g_sys->stepCheckpoint(1);
    });
    // Centre-screen text (FUN_101338c0), shown for 5 seconds.
    auto showText = [](const std::string& s) {
        if (s.empty()) return;
        g_sys->screenText = s, g_sys->screenTextUntil = g_sys->time() + 5.f;
        if (g_sys->verbose) SDL_Log("[script] text: %s", s.c_str());
    };
    V::bind("RegisterString", 0, [=](V& vm, const uint8_t* t, ScriptValue&) { showText(vm.strings().get(argI(t, 4))); });
    V::bind("RegisterString", 1, [=](V&, const uint8_t* t, ScriptValue&) { showText(g_sys->message(argI(t, 4))); });
    // FUN_100b8200 keeps the existing proximity and sight state. Reference 6 enables squad focus.
    V::bind("SetFocusNotifyRange", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->focus_[&vm].range = argF(t, 4); });
    V::bind("SetUnitFocus", 0, [](V& vm, const uint8_t* t, ScriptValue& r) {
        int u = unitName(vm, t, 4);
        bool ok = u >= 0 && g_sys->world().isAlive(u);
        if (ok) {
            auto& focus = g_sys->focus_[&vm];
            focus.target = u;
            focus.squad = false;
        }
        r.setInt(ok);
    });
    V::bind("SetUnitFocus", 1, [](V& vm, const uint8_t* t, ScriptValue& r) {
        const int ref = argI(t, 4);
        int u = unitRef(vm, ref);
        bool ok = u >= 0 && g_sys->world().isAlive(u);
        if (ok) {
            auto& focus = g_sys->focus_[&vm];
            focus.target = u;
            focus.squad = ref == 6;
        }
        r.setInt(ok);
    });
    // GetUnitStatus returns a UNIT_INFO struct (6 ints, FUN_100d6850).
    auto unitInfo = [](V& vm, int unit, ScriptValue& r) {
        int32_t info[6] = {0, 0, 0, 0, 0, 0};
        if (unit >= 0) g_sys->world().unitStatus(unit, info);
        r.type = vm.typeId("UNIT_INFO");
        if (!r.type) r.type = 1;
        r.big.assign(reinterpret_cast<uint8_t*>(info), reinterpret_cast<uint8_t*>(info) + sizeof info);
    };
    V::bind("GetUnitStatus", 0, [=](V& vm, const uint8_t* t, ScriptValue& r) { unitInfo(vm, unitRef(vm, argI(t, 4)), r); });
    V::bind("GetUnitStatus", 1, [=](V& vm, const uint8_t* t, ScriptValue& r) { unitInfo(vm, unitName(vm, t, 4), r); });
    V::bind("LockForwardStick", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().lockForwardStick(unitRef(vm, argI(t, 8)), argI(t, 4) != 0); });
    V::bind("LockForwardStick", 1, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().lockForwardStick(unitName(vm, t, 8), argI(t, 4) != 0); });
    V::bind("SetHitpoints", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().setHitpoints(unitRef(vm, argI(t, 8)), argI(t, 4)); });
    V::bind("SetHitpoints", 1, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().setHitpoints(unitName(vm, t, 8), argI(t, 4)); });
    V::bind("SetInvincible", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().setInvincible(unitRef(vm, argI(t, 8)), argI(t, 4) != 0); });
    V::bind("Invincible", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().setInvincible(unitRef(vm, argI(t, 8)), argI(t, 4) != 0); });
    V::bind("Invincible", 1, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().setInvincible(unitName(vm, t, 8), argI(t, 4) != 0); });
    V::bind("SetInvincible", 1, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().setInvincible(unitName(vm, t, 8), argI(t, 4) != 0); });
    V::bind("TriggerSound", 0, [](V& vm, const uint8_t* t, ScriptValue&) { g_sys->world().playSound(vm.strings().get(argI(t, 4)), vm.owner(), false); });
    V::bind("AutoBreak", 0, [](V& vm, const uint8_t* t, ScriptValue&) { vm.markBreak(argI(t, 4)); });
    V::bind("GetUnitPosition", 0, [](V& vm, const uint8_t* t, ScriptValue& r) {
        float p[3] = {0, 0, 0};
        g_sys->world().unitPosition(g_sys->world().findUnit(vm.strings().get(argI(t, 4))), p);
        r.setVec(p[0], p[1], p[2]);
    });
    V::bind("GetUnitPosition", 1, [](V& vm, const uint8_t* t, ScriptValue& r) {
        float p[3] = {0, 0, 0};
        g_sys->world().unitPosition(unitRef(vm, argI(t, 4)), p);
        r.setVec(p[0], p[1], p[2]);
    });
}

}  // namespace hg2
