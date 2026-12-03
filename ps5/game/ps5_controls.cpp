// PS5: the DualSense's bindings to the GameCube buttons (ps5_controls.h).
#include "ps5_controls.h"

#include <aurora/binding.hpp>
#include <aurora/pad.hpp>

#include <atomic>
#include <vector>

#include "runtime.h"
#include "settings.h"

namespace ps5::controls {

namespace {
using aurora::binding::Binding;
using aurora::binding::ControlId;
using aurora::binding::PhysicalInput;
using Dir = PhysicalInput::GamepadAxis::Direction;

std::atomic<unsigned> s_generation{1};

// Position -> SDL's button (SDL_GAMEPAD_BUTTON_INVALID for the triggers)
SDL_GamepadButton sdlButton(int pos) {
    switch (pos) {
    case PosSouth: return SDL_GAMEPAD_BUTTON_SOUTH;
    case PosEast: return SDL_GAMEPAD_BUTTON_EAST;
    case PosWest: return SDL_GAMEPAD_BUTTON_WEST;
    case PosNorth: return SDL_GAMEPAD_BUTTON_NORTH;
    case PosBack: return SDL_GAMEPAD_BUTTON_BACK;
    case PosGuide: return SDL_GAMEPAD_BUTTON_GUIDE;
    case PosStart: return SDL_GAMEPAD_BUTTON_START;
    case PosLStick: return SDL_GAMEPAD_BUTTON_LEFT_STICK;
    case PosRStick: return SDL_GAMEPAD_BUTTON_RIGHT_STICK;
    case PosLShoulder: return SDL_GAMEPAD_BUTTON_LEFT_SHOULDER;
    case PosRShoulder: return SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
    case PosUp: return SDL_GAMEPAD_BUTTON_DPAD_UP;
    case PosDown: return SDL_GAMEPAD_BUTTON_DPAD_DOWN;
    case PosLeft: return SDL_GAMEPAD_BUTTON_DPAD_LEFT;
    case PosRight: return SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
    default: return SDL_GAMEPAD_BUTTON_INVALID;
    }
}
SDL_GamepadAxis sdlTrigger(int pos) {
    return pos == PosLTrigger ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER
           : pos == PosRTrigger ? SDL_GAMEPAD_AXIS_RIGHT_TRIGGER
                                : SDL_GAMEPAD_AXIS_INVALID;
}

Binding button(SDL_GamepadButton b, ControlId target) {
    return Binding{.input = PhysicalInput{.control = PhysicalInput::GamepadButton{b}}, .target = target};
}
Binding axis(SDL_GamepadAxis a, Dir d, ControlId target, float scale = 1.f, float threshold = 0.5f) {
    return Binding{.input = PhysicalInput{.control = PhysicalInput::GamepadAxis{a, d}},
                   .target = target,
                   .scale = scale,
                   .threshold = threshold};
}

// A GameCube button on a position: a button's press, or a trigger pulled past kTriggerPress
std::vector<Binding> digital(int pos, ControlId target) {
    if (const auto b = sdlButton(pos); b != SDL_GAMEPAD_BUTTON_INVALID) return {button(b, target)};
    if (const auto a = sdlTrigger(pos); a != SDL_GAMEPAD_AXIS_INVALID) return {axis(a, Dir::Positive, target, 1.f, kTriggerPress)};
    return {};  // (explicitly unbound)
}
// The analog L / R from the same position: a trigger's travel, or a button's full press
std::vector<Binding> analog(int pos, ControlId target) {
    if (const auto a = sdlTrigger(pos); a != SDL_GAMEPAD_AXIS_INVALID) return {axis(a, Dir::Positive, target)};
    if (const auto b = sdlButton(pos); b != SDL_GAMEPAD_BUTTON_INVALID) return {button(b, target)};
    return {};
}

const int kFaces[PresetSwapFace + 1][4] = {
    // A, B, X, Y
    {PosEast, PosSouth, PosNorth, PosWest},   // Nintendo: the GameCube's A on the right (circle), B below (cross)
    // PS5: as Metal Gear Solid on the PlayStation: A (action, punch) circle, B (weapon) square, X (crouch, crawl)
    // cross, Y (first person) triangle
    {PosEast, PosWest, PosSouth, PosNorth},
    {PosSouth, PosEast, PosWest, PosNorth},   // Xbox / PC: by label (A cross, B circle, X square, Y triangle)
    {PosSouth, PosEast, PosNorth, PosWest},   // Swap face: A / B as Xbox, X / Y as Nintendo
};
}  // namespace

const char* gcName(int gc) {
    static const char* const k[GcCount] = {"A", "B", "X", "Y", "Z", "L", "R", "START"};
    return gc >= 0 && gc < GcCount ? k[gc] : "?";
}

const char* posName(int pos) {
    static const char* const k[PosCount] = {"CROSS",  "CIRCLE",  "SQUARE",  "TRIANGLE", "TOUCH PAD",  "PS",
                                            "OPTIONS", "L3",      "R3",      "L1",       "R1",         "D-PAD UP",
                                            "D-PAD DOWN", "D-PAD LEFT", "D-PAD RIGHT", "L2", "R2"};
    return pos >= 0 && pos < PosCount ? k[pos] : "-";
}

const int* choices(int& count) {
    // (the PS button is the system's; the d-pad is the +Control Pad's)
    static const int list[] = {PosSouth, PosEast,      PosWest,      PosNorth,    PosLShoulder, PosRShoulder, PosLTrigger,
                               PosRTrigger, PosLStick, PosRStick,    PosStart,    PosBack,      PosNone};
    count = int(sizeof list / sizeof list[0]);
    return list;
}

void defaults(int binds[GcCount]) {
    applyPreset(PresetNintendo, binds);
    binds[GcZ] = PosRTrigger;
    binds[GcL] = PosLShoulder;
    binds[GcR] = PosRShoulder;
    binds[GcStart] = PosStart;
}

void applyPreset(int preset, int binds[GcCount]) {
    if (preset < 0 || preset > PresetSwapFace) return;
    for (int i = 0; i < 4; i++) binds[i] = kFaces[preset][i];
}

int presetOf(const int binds[GcCount]) {
    for (int p = 0; p <= PresetSwapFace; p++) {
        bool same = true;
        for (int i = 0; i < 4; i++) same = same && binds[i] == kFaces[p][i];
        if (same) return p;
    }
    return PresetCustom;
}

const char* presetName(int preset) {
    static const char* const k[PresetCount] = {"NINTENDO", "PS5 (MGS1)", "XBOX / PC", "SWAP FACE", "CUSTOM"};
    return preset >= 0 && preset < PresetCount ? k[preset] : "?";
}

void apply(aurora::input::SourceId source) {
    if (!source) return;
    const auto target = aurora::pad::ProfileTarget::controller(source);
    const auto& c = aurora::pad::controls();
    const int* b = rt::settings::get().padBind;
    const ControlId gc[GcCount] = {c.a, c.b, c.x, c.y, c.z, c.l, c.r, c.start};
    bool ok = true;
    for (int i = 0; i < GcCount; i++) ok &= aurora::pad::set_binding(target, gc[i], digital(b[i], gc[i]));
    ok &= aurora::pad::set_binding(target, c.triggerL, analog(b[GcL], c.triggerL));
    ok &= aurora::pad::set_binding(target, c.triggerR, analog(b[GcR], c.triggerR));
    // the +Control Pad and the sticks: the DualSense's own (a profile saved before may have moved them)
    ok &= aurora::pad::set_binding(target, c.up, {button(SDL_GAMEPAD_BUTTON_DPAD_UP, c.up)});
    ok &= aurora::pad::set_binding(target, c.down, {button(SDL_GAMEPAD_BUTTON_DPAD_DOWN, c.down)});
    ok &= aurora::pad::set_binding(target, c.left, {button(SDL_GAMEPAD_BUTTON_DPAD_LEFT, c.left)});
    ok &= aurora::pad::set_binding(target, c.right, {button(SDL_GAMEPAD_BUTTON_DPAD_RIGHT, c.right)});
    // (SDL's y is down-positive, the GameCube's up-positive)
    ok &= aurora::pad::set_binding(target, c.leftX, {axis(SDL_GAMEPAD_AXIS_LEFTX, Dir::Positive, c.leftX, 1.f),
                                                     axis(SDL_GAMEPAD_AXIS_LEFTX, Dir::Negative, c.leftX, -1.f)});
    ok &= aurora::pad::set_binding(target, c.leftY, {axis(SDL_GAMEPAD_AXIS_LEFTY, Dir::Negative, c.leftY, 1.f),
                                                     axis(SDL_GAMEPAD_AXIS_LEFTY, Dir::Positive, c.leftY, -1.f)});
    ok &= aurora::pad::set_binding(target, c.rightX, {axis(SDL_GAMEPAD_AXIS_RIGHTX, Dir::Positive, c.rightX, 1.f),
                                                      axis(SDL_GAMEPAD_AXIS_RIGHTX, Dir::Negative, c.rightX, -1.f)});
    ok &= aurora::pad::set_binding(target, c.rightY, {axis(SDL_GAMEPAD_AXIS_RIGHTY, Dir::Negative, c.rightY, 1.f),
                                                      axis(SDL_GAMEPAD_AXIS_RIGHTY, Dir::Positive, c.rightY, -1.f)});
    rt::logf("ps5", "controls: A %s, B %s, X %s, Y %s, Z %s, L %s, R %s, START %s (%s)%s", posName(b[GcA]),
             posName(b[GcB]), posName(b[GcX]), posName(b[GcY]), posName(b[GcZ]), posName(b[GcL]), posName(b[GcR]),
             posName(b[GcStart]), presetName(presetOf(b)), ok ? "" : " - Aurora refused a binding");
}

unsigned generation() { return s_generation.load(); }
void changed() { s_generation.fetch_add(1); }

bool held(SDL_Gamepad* pad, int gc) {
    if (!pad || gc < 0 || gc >= GcCount) return false;
    const int pos = rt::settings::get().padBind[gc];
    if (const auto b = sdlButton(pos); b != SDL_GAMEPAD_BUTTON_INVALID) return SDL_GetGamepadButton(pad, b);
    if (const auto a = sdlTrigger(pos); a != SDL_GAMEPAD_AXIS_INVALID)
        return float(SDL_GetGamepadAxis(pad, a)) / 32767.f >= kTriggerPress;
    return false;
}

}  // namespace ps5::controls
