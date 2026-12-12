#include "bindings.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace hg2 {
namespace {

const CmdInfo kCmds[] = {
    {"Forward", 0, true}, {"Backward", 0, true}, {"Steer Left", 0, true}, {"Steer Right", 0, true},
    {"Increase Throttle", 0, false}, {"Decrease Throttle", 0, false}, {"Reverse Direction", 0, false},
    {"1/3 Throttle", 0, false}, {"2/3 Throttle", 0, false}, {"Full Throttle", 0, false}, {"Full Stop", 0, false},
    {"Jump Jets", 0, false}, {"Jump", 0, false}, {"Crouch", 0, false}, {"Stand Up", 0, false}, {"Wheels", 0, false},
    {"Side Step Left", 0, true}, {"Side Step Right", 0, true}, {"Roll Left", 0, true}, {"Roll Right", 0, true},
    {"Center Torso", 0, false},
    {"Weapon Fire", 1, false}, {"Weapon Cycle", 1, false}, {"Target ReticleX", 1, true}, {"Target ReticleY", 1, true},
    {"Change Weapon", 1, false}, {"Pick Up Weapon", 1, false}, {"Change Grenade", 1, false}, {"Throw Grenade", 1, false},
    {"Fire Artillery Strike", 1, false}, {"Target Cycle", 1, false}, {"Previous Target", 1, false},
    {"Nearest Enemy", 1, false}, {"Target Friendly", 1, false}, {"Target At Reticle", 1, false},
    {"Laser Targeting", 1, false}, {"Targeting OFF", 1, false}, {"Radar Zoom", 1, false}, {"Active Radar Config", 1, false},
    {"Imaging System", 1, false}, {"HUD Display ON-OFF", 1, false}, {"HUD Color", 1, false}, {"ECM Enable", 1, false},
    {"Tactical Map", 2, false}, {"Stats Display Toggle", 2, false}, {"General Chat", 2, false}, {"Team Chat", 2, false},
    {"User Taunt 1", 2, false}, {"User Taunt 2", 2, false}, {"User Taunt 3", 2, false}, {"User Taunt 4", 2, false},
    {"User Taunt 5", 2, false}, {"User Taunt 6", 2, false}, {"User Taunt 7", 2, false}, {"User Taunt 8", 2, false},
    {"Command Group", 2, false}, {"Squad Fire At Will", 2, false}, {"Squad Regroup", 2, false},
    {"Squad Hold Ground", 2, false}, {"Squad Defend My Target", 2, false}, {"Squad Attack My Target", 2, false},
    {"Squad Goto Checkpoint", 2, false},
    {"Goals", 3, false}, {"Select Nav Point", 3, false}, {"Console Display Toggle", 3, false}, {"Zoom In", 3, false},
    {"Zoom Out", 3, false}, {"External Tracking", 3, false}, {"Camera Left", 3, false}, {"Camera Right", 3, false},
    {"Camera Up", 3, false}, {"Camera Down", 3, false}, {"Abort", 3, false},
};
static_assert(sizeof(kCmds) / sizeof(kCmds[0]) == size_t(Cmd::Count), "command table");

// key names as the bindings files spell them
struct KeyName { const char* name; SDL_Scancode sc; };
const KeyName kKeys[] = {
    {"Numpad 0", SDL_SCANCODE_KP_0}, {"Numpad 1", SDL_SCANCODE_KP_1}, {"Numpad 2", SDL_SCANCODE_KP_2},
    {"Numpad 3", SDL_SCANCODE_KP_3}, {"Numpad 4", SDL_SCANCODE_KP_4}, {"Numpad 5", SDL_SCANCODE_KP_5},
    {"Numpad 6", SDL_SCANCODE_KP_6}, {"Numpad 7", SDL_SCANCODE_KP_7}, {"Numpad 8", SDL_SCANCODE_KP_8},
    {"Numpad 9", SDL_SCANCODE_KP_9}, {"Numpad +", SDL_SCANCODE_KP_PLUS}, {"Numpad -", SDL_SCANCODE_KP_MINUS},
    {"Numpad .", SDL_SCANCODE_KP_PERIOD}, {"Numpad Enter", SDL_SCANCODE_KP_ENTER}, {"Numpad /", SDL_SCANCODE_KP_DIVIDE},
    {"Numpad *", SDL_SCANCODE_KP_MULTIPLY}, {"Backspace", SDL_SCANCODE_BACKSPACE}, {"[", SDL_SCANCODE_LEFTBRACKET},
    {"]", SDL_SCANCODE_RIGHTBRACKET}, {"\\", SDL_SCANCODE_BACKSLASH}, {"=", SDL_SCANCODE_EQUALS},
    {"-", SDL_SCANCODE_MINUS}, {"/", SDL_SCANCODE_SLASH}, {"`", SDL_SCANCODE_GRAVE}, {";", SDL_SCANCODE_SEMICOLON},
    {"'", SDL_SCANCODE_APOSTROPHE}, {",", SDL_SCANCODE_COMMA}, {".", SDL_SCANCODE_PERIOD},
    {"Tab", SDL_SCANCODE_TAB}, {"Escape", SDL_SCANCODE_ESCAPE}, {"Enter", SDL_SCANCODE_RETURN},
    {"Space", SDL_SCANCODE_SPACE}, {"Home", SDL_SCANCODE_HOME}, {"End", SDL_SCANCODE_END},
    {"Insert", SDL_SCANCODE_INSERT}, {"Delete", SDL_SCANCODE_DELETE}, {"Page Up", SDL_SCANCODE_PAGEUP},
    {"Page Down", SDL_SCANCODE_PAGEDOWN}, {"Left Arrow", SDL_SCANCODE_LEFT}, {"Right Arrow", SDL_SCANCODE_RIGHT},
    {"Up Arrow", SDL_SCANCODE_UP}, {"Down Arrow", SDL_SCANCODE_DOWN}, {"Right Shift", SDL_SCANCODE_RSHIFT},
    {"Left Shift", SDL_SCANCODE_LSHIFT}, {"Right Ctrl", SDL_SCANCODE_RCTRL}, {"Left Ctrl", SDL_SCANCODE_LCTRL},
    {"Right Alt", SDL_SCANCODE_RALT}, {"Left Alt", SDL_SCANCODE_LALT}, {"Caps Lock", SDL_SCANCODE_CAPSLOCK},
    {"F1", SDL_SCANCODE_F1}, {"F2", SDL_SCANCODE_F2}, {"F3", SDL_SCANCODE_F3}, {"F4", SDL_SCANCODE_F4},
    {"F5", SDL_SCANCODE_F5}, {"F6", SDL_SCANCODE_F6}, {"F7", SDL_SCANCODE_F7}, {"F8", SDL_SCANCODE_F8},
    {"F9", SDL_SCANCODE_F9}, {"F10", SDL_SCANCODE_F10}, {"F11", SDL_SCANCODE_F11}, {"F12", SDL_SCANCODE_F12},
    {"CapsLock", SDL_SCANCODE_CAPSLOCK}, {"NumLock", SDL_SCANCODE_NUMLOCKCLEAR}, {"ScrollLock", SDL_SCANCODE_SCROLLLOCK},
    {"PgUp", SDL_SCANCODE_PAGEUP}, {"PgDn", SDL_SCANCODE_PAGEDOWN},
};

bool iequals(const std::string& a, const char* b) {
    size_t n = strlen(b);
    if (a.size() != n) return false;
    for (size_t i = 0; i < n; i++)
        if (tolower(static_cast<unsigned char>(a[i])) != tolower(static_cast<unsigned char>(b[i]))) return false;
    return true;
}

// The shell's Reset Default set (Shell\Bindings\Defaults.dft): command, control, link
struct Def { Cmd cmd; const char* control; int link; };
const Def kDefaults[] = {
    {Cmd::Forward, "Numpad 8", 0}, {Cmd::Backward, "Numpad 2", 0}, {Cmd::SteerLeft, "Numpad 4", 0},
    {Cmd::SteerRight, "Numpad 6", 0}, {Cmd::IncreaseThrottle, "Numpad +", 0}, {Cmd::DecreaseThrottle, "Numpad -", 0},
    {Cmd::ReverseDirection, "Backspace", 0}, {Cmd::Throttle13, "[", 0}, {Cmd::Throttle23, "]", 0},
    {Cmd::FullThrottle, "\\", 0}, {Cmd::FullStop, "=", 0}, {Cmd::JumpJets, "Numpad .", 0},
    {Cmd::Jump, "Numpad Enter", 0}, {Cmd::Crouch, "Numpad /", 0}, {Cmd::StandUp, "Numpad *", 0},
    {Cmd::Wheels, "Numpad 0", 0}, {Cmd::SideStepLeft, "Numpad 7", 0}, {Cmd::SideStepRight, "Numpad 9", 0},
    {Cmd::RollLeft, "Numpad 1", 0}, {Cmd::RollRight, "Numpad 3", 0}, {Cmd::CenterTorso, "Numpad 5", 0},
    {Cmd::WeaponFire, "Mouse Button 0", 0}, {Cmd::WeaponCycle, "Mouse Button 1", 0},
    {Cmd::ReticleX, "Mouse X-Axis", 0}, {Cmd::ReticleY, "Mouse Y-Axis", 0}, {Cmd::ChangeWeapon, "Right Shift", 0},
    {Cmd::PickUpWeapon, "/", 0}, {Cmd::ChangeGrenade, "B", 0}, {Cmd::ThrowGrenade, "G", 0},
    {Cmd::FireArtilleryStrike, "S", 0}, {Cmd::TargetCycle, "T", 0}, {Cmd::PreviousTarget, "Y", 0},
    {Cmd::NearestEnemy, "E", 0}, {Cmd::TargetFriendly, "F", 0}, {Cmd::TargetAtReticle, "R", 0},
    {Cmd::LaserTargeting, "L", 0}, {Cmd::RadarZoom, "Z", 0}, {Cmd::ActiveRadarConfig, "A", 0},
    {Cmd::ImagingSystem, "I", 0}, {Cmd::HudDisplay, "H", 1}, {Cmd::HudColor, "H", 2}, {Cmd::EcmEnable, "E", 1},
    {Cmd::TacticalMap, "Tab", 0}, {Cmd::StatsDisplay, "F1", 0}, {Cmd::GeneralChat, "F2", 0}, {Cmd::TeamChat, "F3", 0},
    {Cmd::Taunt1, "F5", 0}, {Cmd::Taunt2, "F6", 0}, {Cmd::Taunt3, "F7", 0}, {Cmd::Taunt4, "F8", 0},
    {Cmd::Taunt5, "F9", 0}, {Cmd::Taunt6, "F10", 0}, {Cmd::Taunt7, "F11", 0}, {Cmd::Taunt8, "F12", 0},
    {Cmd::CommandGroup, "C", 0}, {Cmd::SquadFireAtWill, "A", 1}, {Cmd::SquadRegroup, "R", 1},
    {Cmd::SquadHoldGround, "S", 1}, {Cmd::SquadDefendMyTarget, "D", 1}, {Cmd::SquadAttackMyTarget, "T", 1},
    {Cmd::SquadGotoCheckpoint, "G", 1},
    {Cmd::Goals, "O", 0}, {Cmd::SelectNavPoint, "N", 0}, {Cmd::ConsoleDisplay, "`", 0}, {Cmd::ZoomIn, "Home", 0},
    {Cmd::ZoomOut, "End", 0}, {Cmd::ExternalTracking, "C", 1}, {Cmd::CameraLeft, "Left Arrow", 0},
    {Cmd::CameraRight, "Right Arrow", 0}, {Cmd::CameraUp, "Up Arrow", 0}, {Cmd::CameraDown, "Down Arrow", 0},
    {Cmd::Abort, "Escape", 0},
};

int sdlButton(int di) { return di == 0 ? SDL_BUTTON_LEFT : di == 1 ? SDL_BUTTON_RIGHT : di == 2 ? SDL_BUTTON_MIDDLE : di == 3 ? SDL_BUTTON_X1 : SDL_BUTTON_X2; }

bool modHeld(int link, SDL_Keymod mod) {
    return link == 1 ? (mod & SDL_KMOD_CTRL) != 0 : link == 2 ? (mod & SDL_KMOD_ALT) != 0 : link == 3 ? (mod & SDL_KMOD_SHIFT) != 0 : true;
}

struct HatDirection { const char* name; int mask; };
constexpr HatDirection kHatDirections[] = {{"Up", SDL_HAT_UP}, {"Right", SDL_HAT_RIGHT}, {"Down", SDL_HAT_DOWN},
    {"Left", SDL_HAT_LEFT}, {"Up Right", SDL_HAT_RIGHTUP}, {"Down Right", SDL_HAT_RIGHTDOWN},
    {"Down Left", SDL_HAT_LEFTDOWN}, {"Up Left", SDL_HAT_LEFTUP}};

float stickValue(int value) {
    constexpr float deadZone = 0.12f;
    const float axis = float(value) / (value < 0 ? 32768.f : 32767.f);
    return std::copysign(std::max(0.f, (std::fabs(axis) - deadZone) / (1.f - deadZone)), axis);
}

float axisStrength(const Binding& binding, int value) {
    const float axis = stickValue(value) * (binding.reverse ? -1.f : 1.f);
    return binding.direction ? std::max(0.f, axis * binding.direction) : std::fabs(axis);
}

bool hatHeld(int value, int direction) { return direction && (value & direction) == direction; }

}  // namespace

Joysticks::~Joysticks() { shutdown(); }

void Joysticks::init() {
    if (!SDL_InitSubSystem(SDL_INIT_JOYSTICK)) {
        SDL_Log("joystick: %s", SDL_GetError());
        return;
    }
    int count = 0;
    SDL_JoystickID* ids = SDL_GetJoysticks(&count);
    for (int i = 0; ids && i < count; ++i) open(ids[i]);
    SDL_free(ids);
}

void Joysticks::shutdown() {
    for (auto& entry : devices_) SDL_CloseJoystick(entry.second.handle);
    devices_.clear();
    motion_ = {};
}

void Joysticks::open(SDL_JoystickID id) {
    if (devices_.count(id)) return;
    SDL_Joystick* handle = SDL_OpenJoystick(id);
    if (!handle) return;
    int slot = 0;
    while (std::any_of(devices_.begin(), devices_.end(), [&](const auto& entry) { return entry.second.slot == slot; })) ++slot;
    Device& device = devices_[id];
    device.handle = handle;
    device.slot = slot;
    char guid[33];
    SDL_GUIDToString(SDL_GetJoystickGUID(handle), guid, sizeof guid);
    device.identity = guid;
    if (const char* serial = SDL_GetJoystickSerial(handle); serial && *serial) {
        constexpr char hex[] = "0123456789abcdef";
        device.identity += ':';
        for (const unsigned char* p = reinterpret_cast<const unsigned char*>(serial); *p; ++p) {
            device.identity += hex[*p >> 4];
            device.identity += hex[*p & 15];
        }
        device.bindingIdentity = device.identity;
    } else {
        // A GUID identifies the model. Give identical serial-less devices separate binding slots.
        std::string candidate;
        int instance = 0;
        do {
            candidate = device.identity + '#' + std::to_string(instance++);
        } while (std::any_of(devices_.begin(), devices_.end(), [&](const auto& entry) {
            return entry.second.bindingIdentity == candidate;
        }));
        device.bindingIdentity = std::move(candidate);
    }
    for (int i = 0, n = SDL_GetNumJoystickAxes(handle); i < n; ++i)
        device.axes.push_back(SDL_GetJoystickAxis(handle, i));
    for (int i = 0, n = SDL_GetNumJoystickHats(handle); i < n; ++i)
        device.hats.push_back(SDL_GetJoystickHat(handle, i));
    device.buttons = SDL_GetNumJoystickButtons(handle);
    const char* name = SDL_GetJoystickName(handle);
    SDL_Log("joystick: %s (%zu axes, %d buttons, %zu hats)", name ? name : "unnamed",
            device.axes.size(), device.buttons, device.hats.size());
}

bool Joysticks::matches(const Device& device, const std::string& identity) {
    if (identity.empty() || identity == device.bindingIdentity || identity == device.identity) return true;
    if (identity.rfind("slot:", 0) != 0) return false;
    int slot = -1;
    const auto read = std::from_chars(identity.data() + 5, identity.data() + identity.size(), slot);
    return read.ec == std::errc{} && read.ptr == identity.data() + identity.size() && slot == device.slot;
}

void Joysticks::event(const SDL_Event& ev) {
    motion_ = {};
    if (ev.type == SDL_EVENT_JOYSTICK_ADDED) {
        open(ev.jdevice.which);
    } else if (ev.type == SDL_EVENT_JOYSTICK_REMOVED) {
        auto it = devices_.find(ev.jdevice.which);
        if (it == devices_.end()) return;
        SDL_CloseJoystick(it->second.handle);
        devices_.erase(it);
    } else if (ev.type == SDL_EVENT_JOYSTICK_AXIS_MOTION) {
        auto it = devices_.find(ev.jaxis.which);
        if (it == devices_.end() || ev.jaxis.axis >= it->second.axes.size()) return;
        Sint16& axis = it->second.axes[ev.jaxis.axis];
        motion_ = {ev.jaxis.which, Binding::JoystickAxis, ev.jaxis.axis, axis, ev.jaxis.value};
        axis = ev.jaxis.value;
    } else if (ev.type == SDL_EVENT_JOYSTICK_HAT_MOTION) {
        auto it = devices_.find(ev.jhat.which);
        if (it == devices_.end() || ev.jhat.hat >= it->second.hats.size()) return;
        Uint8& hat = it->second.hats[ev.jhat.hat];
        motion_ = {ev.jhat.which, Binding::JoystickHat, ev.jhat.hat, hat, ev.jhat.value};
        hat = ev.jhat.value;
    }
}

bool Joysticks::capture(const SDL_Event& ev, bool wholeAxis, Binding& out) const {
    const SDL_JoystickID id = ev.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN ? ev.jbutton.which : motion_.id;
    const auto it = devices_.find(id);
    if (it == devices_.end()) return false;
    if (ev.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN) {
        out.kind = Binding::JoystickButton;
        out.code = ev.jbutton.button;
    } else if (ev.type == SDL_EVENT_JOYSTICK_AXIS_MOTION) {
        const float value = stickValue(motion_.value), oldValue = stickValue(motion_.oldValue);
        if (std::fabs(value) < 0.55f || (std::fabs(oldValue) >= 0.55f && value * oldValue > 0)) return false;
        out.kind = Binding::JoystickAxis;
        out.code = motion_.index;
        out.direction = wholeAxis ? 0 : value < 0 ? -1 : 1;
    } else if (ev.type == SDL_EVENT_JOYSTICK_HAT_MOTION && motion_.value != SDL_HAT_CENTERED) {
        out.kind = Binding::JoystickHat;
        out.code = motion_.index;
        out.direction = motion_.value;
    } else {
        return false;
    }
    out.device = it->second.bindingIdentity;
    return true;
}

float Joysticks::strength(const Binding& binding) const {
    if (binding.code < 0) return 0;
    const size_t index = size_t(binding.code);
    float value = 0;
    for (const auto& entry : devices_) {
        const Device& device = entry.second;
        if (!matches(device, binding.device)) continue;
        if (binding.kind == Binding::JoystickButton && binding.code < device.buttons && SDL_GetJoystickButton(device.handle, binding.code)) return 1;
        if (binding.kind == Binding::JoystickHat && index < device.hats.size() && hatHeld(device.hats[index], binding.direction)) return 1;
        if (binding.kind == Binding::JoystickAxis && index < device.axes.size())
            value = std::max(value, axisStrength(binding, device.axes[index]));
    }
    return value;
}

bool Joysticks::pressed(const Binding& binding, const SDL_Event& ev) const {
    if (binding.kind < Binding::JoystickButton) return false;
    const bool button = ev.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN;
    const auto it = devices_.find(button ? ev.jbutton.which : motion_.id);
    if (it == devices_.end() || !matches(it->second, binding.device)) return false;
    if (button) return binding.kind == Binding::JoystickButton && binding.code == ev.jbutton.button;
    if (binding.kind != motion_.kind || binding.code != motion_.index) return false;
    if (binding.kind == Binding::JoystickHat)
        return hatHeld(motion_.value, binding.direction) && !hatHeld(motion_.oldValue, binding.direction);
    return axisStrength(binding, motion_.value) >= 0.65f && axisStrength(binding, motion_.oldValue) < 0.65f;
}

std::optional<float> Joysticks::position(const Binding& binding) const {
    if (binding.kind != Binding::JoystickAxis || binding.code < 0) return {};
    for (const auto& entry : devices_) {
        const auto& device = entry.second;
        if (!matches(device, binding.device)) continue;
        if (size_t(binding.code) >= device.axes.size()) continue;
        return stickValue(device.axes[size_t(binding.code)]) * (binding.reverse ? -1.f : 1.f);
    }
    return {};
}

const CmdInfo& Bindings::info(Cmd c) { return kCmds[size_t(c)]; }

const char* Bindings::categoryName(int category) {
    static const char* n[] = {"MOVEMENT", "TARGETING_HUD", "SQUAD_NETWORK", "MISCELLANEOUS"};
    return n[category & 3];
}

void Bindings::setDefaults() {
    list.clear(), loaded_ = false;
    for (const Def& d : kDefaults) {
        Binding b;
        b.cmd = d.cmd, b.link = d.link;
        if (parseControl(d.control, b.kind, b.code)) list.push_back(b);
    }
}

void Bindings::clear(Cmd c) {
    for (size_t i = list.size(); i-- > 0;)
        if (list[i].cmd == c) list.erase(list.begin() + long(i));
}

std::string Bindings::controlName(Binding::Kind kind, int code, int direction) {
    if (kind == Binding::MouseButton) return "Mouse Button " + std::to_string(code);
    if (kind == Binding::MouseAxis) return code == 0 ? "Mouse X-Axis" : "Mouse Y-Axis";
    if (kind == Binding::JoystickButton) return "Joystick Button " + std::to_string(code);
    if (kind == Binding::JoystickAxis)
        return "Joystick Axis " + std::to_string(code) + (direction < 0 ? " -" : direction > 0 ? " +" : "");
    if (kind == Binding::JoystickHat)
        for (const auto& d : kHatDirections)
            if (direction == d.mask) return "Joystick Hat " + std::to_string(code) + " " + d.name;
    for (const KeyName& k : kKeys)
        if (k.sc == code) return k.name;
    SDL_Scancode sc = SDL_Scancode(code);
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) return std::string(1, char('A' + (sc - SDL_SCANCODE_A)));
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) return std::string(1, char('1' + (sc - SDL_SCANCODE_1)));
    if (sc == SDL_SCANCODE_0) return "0";
    const char* n = SDL_GetScancodeName(sc);
    return n && *n ? n : "?";
}

bool Bindings::parseControl(const std::string& name, Binding::Kind& kind, int& code, int* direction) {
    if (direction) *direction = 0;
    if (iequals(name.substr(0, 13), "Mouse Button ")) {
        if (name.size() != 14 || name.back() < '0' || name.back() > '4') return false;
        kind = Binding::MouseButton;
        code = name.back() - '0';
        return true;
    }
    if (iequals(name, "Mouse X-Axis")) return kind = Binding::MouseAxis, code = 0, true;
    if (iequals(name, "Mouse Y-Axis")) return kind = Binding::MouseAxis, code = 1, true;
    struct Prefix { const char* text; Binding::Kind kind; };
    static constexpr Prefix joystick[] = {{"Joystick Button ", Binding::JoystickButton},
        {"Joystick Axis ", Binding::JoystickAxis}, {"Joystick Hat ", Binding::JoystickHat}};
    for (const auto& prefix : joystick) {
        if (name.rfind(prefix.text, 0) != 0) continue;
        const size_t start = strlen(prefix.text);
        const size_t end = std::min(name.find(' ', start), name.size());
        const auto parsed = std::from_chars(name.data() + start, name.data() + end, code);
        if (parsed.ec != std::errc{} || parsed.ptr != name.data() + end || code < 0 || code > 255) return false;
        const std::string suffix = end < name.size() ? name.substr(end + 1) : std::string{};
        int sign = 0;
        if (prefix.kind == Binding::JoystickAxis) {
            if (suffix == "+") sign = 1;
            else if (suffix == "-") sign = -1;
            else if (!suffix.empty()) return false;
        } else if (prefix.kind == Binding::JoystickHat) {
            for (const auto& dir : kHatDirections)
                if (iequals(suffix, dir.name)) sign = dir.mask;
            if (!sign) return false;
        } else if (!suffix.empty()) {
            return false;
        }
        kind = prefix.kind;
        if (direction) *direction = sign;
        return true;
    }
    kind = Binding::Key;
    for (const KeyName& k : kKeys)
        if (iequals(name, k.name)) return code = k.sc, true;
    if (name.size() == 1) {
        char c = char(toupper(static_cast<unsigned char>(name[0])));
        if (c >= 'A' && c <= 'Z') return code = SDL_SCANCODE_A + (c - 'A'), true;
        if (c >= '1' && c <= '9') return code = SDL_SCANCODE_1 + (c - '1'), true;
        if (c == '0') return code = SDL_SCANCODE_0, true;
    }
    SDL_Scancode sc = SDL_GetScancodeFromName(name.c_str());
    if (sc == SDL_SCANCODE_UNKNOWN) return false;
    code = sc;
    return true;
}

const char* Bindings::linkName(int link) { return link == 1 ? "Ctrl" : link == 2 ? "Alt" : link == 3 ? "Shift" : ""; }

std::string Bindings::describe(const Binding& b) const {
    std::string s = controlName(b.kind, b.code, b.direction);
    if (b.link) s = std::string(linkName(b.link)) + "+" + s;
    return s;
}

std::string Bindings::describe(Cmd c) const {
    std::string s;
    for (const Binding& b : list)
        if (b.cmd == c) s += (s.empty() ? "" : ", ") + describe(b);
    return s;
}

std::vector<std::string> Bindings::serialize() const {
    std::vector<std::string> out;
    for (const Binding& b : list) {
        char sens[32];
        snprintf(sens, sizeof sens, "%.3f", b.sens);
        std::string row = std::string(info(b.cmd).name) + "|" + controlName(b.kind, b.code, b.direction) + "|" + linkName(b.link) + "|" + sens;
        if (b.reverse || !b.device.empty()) row += b.reverse ? "|reverse" : "|";
        if (!b.device.empty()) row += "|" + b.device;
        out.push_back(std::move(row));
    }
    return out;
}

bool Bindings::loadLine(const std::string& value) {
    std::vector<std::string> f;
    size_t a = 0;
    for (;;) {
        size_t e = value.find('|', a);
        f.push_back(value.substr(a, e == std::string::npos ? std::string::npos : e - a));
        if (e == std::string::npos) break;
        a = e + 1;
    }
    if (f.size() < 2) return false;
    Binding b;
    for (int i = 0; i < int(Cmd::Count); i++)
        if (iequals(f[0], kCmds[i].name)) b.cmd = Cmd(i);
    if (b.cmd == Cmd::Count || !parseControl(f[1], b.kind, b.code, &b.direction)) return false;
    if (f.size() > 2) b.link = iequals(f[2], "Ctrl") ? 1 : iequals(f[2], "Alt") ? 2 : iequals(f[2], "Shift") ? 3 : 0;
    if (f.size() > 3 && !f[3].empty()) {
        const float value = float(atof(f[3].c_str()));
        if (std::isfinite(value)) b.sens = std::clamp(value, 0.f, 1.f);
    }
    if (f.size() > 4) b.reverse = iequals(f[4], "reverse");
    if (f.size() > 5 && b.kind >= Binding::JoystickButton) b.device = f[5];
    list.push_back(b);
    return true;
}

bool Bindings::importProfile(const std::string& text) {
    Bindings imported;
    imported.beginLoad();
    bool valid = false;
    std::map<std::pair<std::string, int>, size_t> hatPositions;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == "bindings=empty") valid = true;
        if (line.rfind("bind=", 0) == 0) {
            valid = imported.loadLine(line.substr(5)) || valid;
            continue;
        }
        const size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos || line.compare(start, 8, "BINDINGS") != 0) continue;
        const size_t a = line.find('"', start + 8);
        if (a == std::string::npos) continue;
        const size_t b = line.find('"', a + 1);
        if (b == std::string::npos) continue;
        const size_t c = line.find('"', b + 1);
        if (c == std::string::npos) continue;
        const size_t d = line.find('"', c + 1);
        if (d == std::string::npos) continue;
        const std::string command = line.substr(a + 1, b - a - 1);
        std::string control = line.substr(c + 1, d - c - 1);
        const std::string options = line.substr(d + 1);
        bool reverse = options.find("INVERTED") != std::string::npos;
        std::string device;
        if (control.size() > 8 && iequals(control.substr(0, 8), "JOYSTICK")) {
            const size_t space = control.find(' ', 8);
            if (space == std::string::npos) continue;
            const std::string slot = control.substr(8, space - 8);
            if (slot.empty() || slot.find_first_not_of("0123456789") != std::string::npos) continue;
            device = "slot:" + slot;
            const std::string input = control.substr(space + 1);
            if (iequals(input.substr(0, 6), "Button")) {
                const size_t number = input.find_first_not_of(' ', 6);
                if (number == std::string::npos) continue;
                control = "Joystick Button " + input.substr(number);
            } else if (iequals(input.substr(0, 4), "POV ") || iequals(input, "Hat Switch")) {
                int hat = 0;
                if (!iequals(input, "Hat Switch")) {
                    const auto parsed = std::from_chars(input.data() + 4, input.data() + input.size(), hat);
                    if (parsed.ec != std::errc{} || parsed.ptr != input.data() + input.size() || hat < 0 || hat > 255)
                        continue;
                }
                // Retail profiles write four rows per hat in clockwise order. POV_UP etc. are
                // placeholders for unused directions, so those rows also advance the position.
                size_t& position = hatPositions[{device, hat}];
                const auto& direction = kHatDirections[position++ % 4];
                control = "Joystick Hat " + std::to_string(hat) + " " + direction.name;
            } else {
                int axis = -1;
                const char* const names[] = {"X", "Y", "Z", "Rx", "Ry", "Rz"};
                for (int i = 0; i < 6; ++i)
                    if (iequals(input, names[i]) || iequals(input, (std::string(names[i]) + "-axis").c_str()) ||
                        iequals(input, (std::string(names[i]) + " axis").c_str())) axis = i;
                if (iequals(input, "Slider")) axis = 6;
                if (axis < 0) continue;
                control = "Joystick Axis " + std::to_string(axis);
                if (iequals(command, "Forward") || iequals(command, "Steer Left") || iequals(command, "Side Step Left") ||
                    iequals(command, "Roll Left") || iequals(command, "Decrease Throttle")) control += " -";
                if (iequals(command, "Backward") || iequals(command, "Steer Right") || iequals(command, "Side Step Right") ||
                    iequals(command, "Roll Right") || iequals(command, "Increase Throttle")) control += " +";
                // The original Y-axis profile inverts raw stick motion for the vertical reticle.
                if (iequals(command, "Target ReticleY")) reverse = !reverse;
            }
        }
        std::string link;
        if (size_t at = options.find("LINK"); at != std::string::npos) {
            const size_t p = options.find('"', at);
            if (p != std::string::npos) {
                const size_t q = options.find('"', p + 1);
                if (q != std::string::npos) link = options.substr(p + 1, q - p - 1);
            }
        }
        std::string sensitivity = "0.5";
        if (size_t at = options.find("SENSITIVITY"); at != std::string::npos) sensitivity = options.substr(at + strlen("SENSITIVITY"));
        std::string record = command + "|" + control + "|" + link + "|" + sensitivity + "|" + (reverse ? "reverse" : "") + "|" + device;
        valid = imported.loadLine(record) || valid;
    }
    if (valid) *this = std::move(imported);
    return valid;
}

const Binding* Bindings::first(Cmd c) const {
    for (const Binding& b : list)
        if (b.cmd == c) return &b;
    return nullptr;
}

bool Bindings::conflicts(const Binding& b) const {
    for (const Binding& o : list)
        if (&o != &b && sameControl(o, b) && o.link == b.link) return true;
    return false;
}

bool Bindings::sameControl(const Binding& a, const Binding& b) {
    if (a.kind != b.kind || a.code != b.code) return false;
    if (!a.device.empty() && !b.device.empty() && a.device != b.device) {
        const std::string& model = a.device.size() < b.device.size() ? a.device : b.device;
        const std::string& instance = a.device.size() < b.device.size() ? b.device : a.device;
        if (instance.size() <= model.size() || instance[model.size()] != '#' || instance.compare(0, model.size(), model) != 0)
            return false;
    }
    if (a.kind == Binding::JoystickAxis) {
        const int dirA = a.reverse ? -a.direction : a.direction;
        const int dirB = b.reverse ? -b.direction : b.direction;
        return !dirA || !dirB || dirA == dirB;
    }
    return a.direction == b.direction;
}

bool Bindings::linkOk(const Binding& b, SDL_Keymod mod) const {
    if (b.link) return modHeld(b.link, mod);
    // an unlinked binding gives way while a modifier is held that another binding of the same control is linked to
    // (E is Nearest Enemy, Ctrl+E ECM Enable)
    for (const Binding& o : list)
        if (o.link && sameControl(o, b) && modHeld(o.link, mod)) return false;
    return true;
}

bool Bindings::held(Cmd c, const bool* keys, SDL_MouseButtonFlags buttons, const Joysticks* joysticks) const {
    return strength(c, keys, buttons, joysticks) >= 0.65f;
}

float Bindings::strength(Cmd c, const bool* keys, SDL_MouseButtonFlags buttons, const Joysticks* joysticks) const {
    SDL_Keymod mod = SDL_GetModState();
    float value = 0;
    for (const Binding& b : list) {
        if (b.cmd != c || !linkOk(b, mod)) continue;
        if (b.kind == Binding::Key && keys && b.code > 0 && b.code < SDL_SCANCODE_COUNT && keys[b.code]) return 1;
        if (b.kind == Binding::MouseButton && (buttons & SDL_BUTTON_MASK(sdlButton(b.code)))) return 1;
        if (joysticks && b.kind >= Binding::JoystickButton) {
            float strength = joysticks->strength(b);
            if (b.kind == Binding::JoystickAxis && info(c).axis) strength = std::min(1.f, strength * (2 * b.sens));
            value = std::max(value, strength);
        }
    }
    return value;
}

bool Bindings::pressed(Cmd c, const SDL_Event& ev, const Joysticks* joysticks) const {
    for (const Binding& b : list) {
        if (b.cmd != c) continue;
        if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && b.kind == Binding::Key && int(ev.key.scancode) == b.code &&
            linkOk(b, ev.key.mod))
            return true;
        if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && b.kind == Binding::MouseButton && ev.button.button == sdlButton(b.code) &&
            linkOk(b, SDL_GetModState()))
            return true;
        if (joysticks && joysticks->pressed(b, ev) && linkOk(b, SDL_GetModState())) return true;
    }
    return false;
}

std::optional<Bindings::AxisPosition> Bindings::joystickPosition(Cmd c, const Joysticks& joysticks) const {
    for (const Binding& b : list) {
        if (b.cmd != c || b.kind != Binding::JoystickAxis || !linkOk(b, SDL_GetModState())) continue;
        if (auto value = joysticks.position(b)) return AxisPosition{*value, b.sens};
    }
    return {};
}

float Bindings::axisScale(Cmd c, int axis) const {
    for (const Binding& b : list)
        if (b.cmd == c && b.kind == Binding::MouseAxis && b.code == axis && linkOk(b, SDL_GetModState()))
            return b.reverse ? -b.sens : b.sens;
    return 0.f;
}

bool Bindings::usesKey(SDL_Scancode sc) const {
    for (const Binding& b : list)
        if (b.kind == Binding::Key && b.code == int(sc)) return true;
    return false;
}

}  // namespace hg2
