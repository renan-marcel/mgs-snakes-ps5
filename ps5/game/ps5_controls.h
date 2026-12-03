// PS5: the DualSense's bindings to the GameCube buttons (docs/ps5/port-notes.md, "DualSense controls").
//
// Bindings go by position, as the PS5 port's DualSense reference asks: each GameCube button holds a position number
// (Pos below, SDL3's gamepad order, then the two triggers), saved in settings.ini as pad_<button>=<number>. The numbers
// never change: a saved file keeps its meaning. The face buttons come in presets (Nintendo; PS5, the default, as Metal
// Gear Solid on the PlayStation; Xbox / PC; Swap face); a button set by hand makes the layout Custom. (Presets are not
// saved, only the bindings: their numbers may change.)
//
// The bindings are written into Aurora's profile of the controller (input.cpp setUpControllers), over whatever it had
// saved, on every new controller and every change on the Controls page.
#pragma once

#include <SDL3/SDL_gamepad.h>
#include <aurora/input.hpp>

namespace ps5::controls {

// A DualSense position. Stable numbers (settings.ini).
enum Pos : int {
    PosNone = -1,
    PosSouth = 0,   // Cross
    PosEast,        // Circle
    PosWest,        // Square
    PosNorth,       // Triangle
    PosBack,        // the touch pad's click
    PosGuide,       // (the PS button: the system's, never the title's)
    PosStart,       // Options
    PosLStick,      // L3
    PosRStick,      // R3
    PosLShoulder,   // L1
    PosRShoulder,   // R1
    PosUp,
    PosDown,
    PosLeft,
    PosRight,
    PosLTrigger,    // L2 (pressed past kTriggerPress)
    PosRTrigger,    // R2
    PosCount
};

// The GameCube buttons a player binds (the d-pad and the sticks stay on the DualSense's own).
enum Gc : int { GcA = 0, GcB, GcX, GcY, GcZ, GcL, GcR, GcStart, GcCount };

enum Preset : int { PresetNintendo = 0, PresetPs5, PresetXbox, PresetSwapFace, PresetCustom, PresetCount };

// A trigger counts as pressed past this much of its travel (the reference's 8000 of 32767)
inline constexpr float kTriggerPress = 8000.f / 32767.f;

const char* gcName(int gc);    // "A", "B", ..., "START"
const char* posName(int pos);  // "CIRCLE", "L1", "TOUCH PAD", ...; "-" for none
// Positions the Controls page offers for a button, in its order
const int* choices(int& count);

void defaults(int binds[GcCount]);           // the PS5 (MGS1) preset, L1 / R1 / R2 / Options
void applyPreset(int preset, int binds[GcCount]);  // the face buttons only
int presetOf(const int binds[GcCount]);      // which preset the face buttons match; PresetCustom if none
const char* presetName(int preset);

// Writes the settings' bindings into the controller's Aurora profile (JoystickAccess held).
void apply(aurora::input::SourceId source);
// Bumped when the settings' bindings change: input.cpp applies them again.
unsigned generation();
void changed();

// Whether a GameCube button's DualSense position is down on a pad (the port's menu: confirm on A, back on B).
bool held(SDL_Gamepad* pad, int gc);

}  // namespace ps5::controls
