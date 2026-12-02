// PS5: the DualSense as an SDL virtual gamepad, so the runtime's input (input.cpp, SDL3's gamepad API) sees it
// as it sees a controller on the desktop. SDL calls Update on each SDL_UpdateJoysticks (the runtime's input
// thread); it reads player 0's pad through the platform layer (scePad, platform.c).
//
// Layout (SDL's, the GameCube buttons the runtime maps from it): Cross south, Circle east, Square west, Triangle
// north; L1/R1 shoulders, L2/R2 triggers, L3/R3 stick clicks; Options = Start, the touch pad's click = Back (as PS5
// Longshot Plus): the port's menu opens with Back + Start. Sony's vendor and DualSense product ids, so the game's
// button prompts show PlayStation buttons. Rumble and the light bar go back to the pad.
// The DualSense's own parts the runtime uses: the gyro and the accelerometer (gyro.cpp: gyro aiming in first
// person) and the touch pad's fingers (gyro.cpp's default gyro button on a controller with a touch pad: a finger
// on it), from scePad's motion and touch data (platform.c pad_motion). Its click stays Back (above).
#include <SDL3/SDL.h>

#include <cmath>

#include "platform.h"
#include "runtime.h"

namespace ps5 {

static SDL_Joystick* s_joystick = nullptr;

static Sint16 axis(float v) {
    const float c = v < -1.f ? -1.f : v > 1.f ? 1.f : v;
    return Sint16(c * 32767.f);
}

// A trigger, 0..1: a virtual joystick's axis spans -32768..32767 and SDL's gamepad reads a trigger's 0..1 from all
// of it (as input.cpp's triggerTest drives one); 0..32767 would rest at half a trigger.
static Sint16 trigger(float v) {
    const float c = v < 0.f ? 0.f : v > 1.f ? 1.f : v;
    return Sint16(std::lround(-32768.0 + double(c) * 65535.0));
}

static uint64_t s_lastMotionUs = 0;

static void update(void*) {
    if (!s_joystick) return;
    pad p{};
    pad_poll(&p);
    // A DualSense that went (switched off, its battery, its cable) leaves the virtual pad attached: everything at
    // rest then, so nothing stays held, the triggers' clicks included (input.cpp releases them at 90%)
    const bool connected = (pad_players() & 1) != 0;
    if (!connected) p = pad{};
    struct pad_motion m{};
    if (!connected) {
        for (int f = 0; f < 2; f++) SDL_SetJoystickVirtualTouchpad(s_joystick, 0, f, false, 0.f, 0.f, 0.f);
    } else if (pad_motion(&m) && m.timestamp_us != s_lastMotionUs) {
        s_lastMotionUs = m.timestamp_us;
        const Uint64 ns = Uint64(m.timestamp_us) * 1000;
        float accel[3];
        for (int i = 0; i < 3; i++) accel[i] = m.accel[i] * SDL_STANDARD_GRAVITY;  // (g to SDL's m/s^2)
        SDL_SendJoystickVirtualSensorData(s_joystick, SDL_SENSOR_GYRO, ns, m.gyro, 3);
        SDL_SendJoystickVirtualSensorData(s_joystick, SDL_SENSOR_ACCEL, ns, accel, 3);
        for (int f = 0; f < 2; f++) {
            const bool down = f < m.touches;
            SDL_SetJoystickVirtualTouchpad(s_joystick, 0, f, down, down ? m.touch[f].x / 1920.f : 0.f,
                                           down ? m.touch[f].y / 1080.f : 0.f, down ? 1.f : 0.f);
        }
    }
    const uint32_t h = p.held;
    struct {
        SDL_GamepadButton button;
        uint32_t bit;
    } static const map[] = {
        {SDL_GAMEPAD_BUTTON_SOUTH, PAD_CROSS},         {SDL_GAMEPAD_BUTTON_EAST, PAD_CIRCLE},
        {SDL_GAMEPAD_BUTTON_WEST, PAD_SQUARE},         {SDL_GAMEPAD_BUTTON_NORTH, PAD_TRIANGLE},
        {SDL_GAMEPAD_BUTTON_BACK, PAD_TOUCH_PAD},      {SDL_GAMEPAD_BUTTON_START, PAD_OPTIONS},
        {SDL_GAMEPAD_BUTTON_LEFT_STICK, PAD_L3},       {SDL_GAMEPAD_BUTTON_RIGHT_STICK, PAD_R3},
        {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, PAD_L1},    {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, PAD_R1},
        {SDL_GAMEPAD_BUTTON_DPAD_UP, PAD_UP},          {SDL_GAMEPAD_BUTTON_DPAD_DOWN, PAD_DOWN},
        {SDL_GAMEPAD_BUTTON_DPAD_LEFT, PAD_LEFT},      {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, PAD_RIGHT},
    };
    for (const auto& m : map) SDL_SetJoystickVirtualButton(s_joystick, m.button, (h & m.bit) != 0);
    SDL_SetJoystickVirtualAxis(s_joystick, SDL_GAMEPAD_AXIS_LEFTX, axis(p.left_x));
    SDL_SetJoystickVirtualAxis(s_joystick, SDL_GAMEPAD_AXIS_LEFTY, axis(p.left_y));
    SDL_SetJoystickVirtualAxis(s_joystick, SDL_GAMEPAD_AXIS_RIGHTX, axis(p.right_x));
    SDL_SetJoystickVirtualAxis(s_joystick, SDL_GAMEPAD_AXIS_RIGHTY, axis(p.right_y));
    SDL_SetJoystickVirtualAxis(s_joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, trigger(p.l2));
    SDL_SetJoystickVirtualAxis(s_joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, trigger(p.r2));
    static bool s_wasConnected = true;
    if (connected != s_wasConnected) {
        s_wasConnected = connected;
        rt::logf("ps5", "pad: DualSense %s", connected ? "connected again" : "gone: the virtual pad at rest");
    }
}

static bool rumble(void*, Uint16 low, Uint16 high) {
    pad_vibrate(low / 65535.f, high / 65535.f);
    return true;
}

static bool setLed(void*, Uint8 r, Uint8 g, Uint8 b) {
    pad_light_bar(r, g, b);
    return true;
}

// After SDL's joystick subsystem is up (Aurora's aurora_initialize), before the runtime's input looks for
// controllers (input::init): gfx/gx_bridge.cpp calls it.
void padAttach() {
    if (!pad_open()) rt::logf("ps5", "pad: no controller for the user who started the title (it is read when one connects)");
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.vendor_id = 0x054C;   // Sony
    desc.product_id = 0x0CE6;  // DualSense
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
    // Every button from SOUTH to DPAD_RIGHT, GUIDE included though it never fires (the PS button is the system's): a
    // virtual joystick numbers its buttons in the mask's order, so a gap would shift every later button by one - with
    // GUIDE left out, Options reached SDL as L3, L1 as R1, R1 as d-pad up (as logged on the console, 2026-12-02).
    desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_SOUTH) | (1u << SDL_GAMEPAD_BUTTON_EAST) |
                       (1u << SDL_GAMEPAD_BUTTON_WEST) | (1u << SDL_GAMEPAD_BUTTON_NORTH) |
                       (1u << SDL_GAMEPAD_BUTTON_BACK) | (1u << SDL_GAMEPAD_BUTTON_GUIDE) | (1u << SDL_GAMEPAD_BUTTON_START) |
                       (1u << SDL_GAMEPAD_BUTTON_LEFT_STICK) | (1u << SDL_GAMEPAD_BUTTON_RIGHT_STICK) |
                       (1u << SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) | (1u << SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) |
                       (1u << SDL_GAMEPAD_BUTTON_DPAD_UP) | (1u << SDL_GAMEPAD_BUTTON_DPAD_DOWN) |
                       (1u << SDL_GAMEPAD_BUTTON_DPAD_LEFT) | (1u << SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    static const SDL_VirtualJoystickSensorDesc sensors[2] = {{SDL_SENSOR_GYRO, 250.f}, {SDL_SENSOR_ACCEL, 250.f}};
    static const SDL_VirtualJoystickTouchpadDesc touchpad = {2, {}};
    desc.nsensors = 2;
    desc.sensors = sensors;
    desc.ntouchpads = 1;
    desc.touchpads = &touchpad;
    desc.name = "DualSense Wireless Controller";
    desc.Update = update;
    desc.Rumble = rumble;
    desc.SetLED = setLed;
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    if (!id) {
        rt::logf("ps5", "pad: SDL_AttachVirtualJoystick: %s", SDL_GetError());
        return;
    }
    // (opened here so Update runs from the first SDL_UpdateJoysticks; the runtime opens it as a gamepad too)
    s_joystick = SDL_OpenJoystick(id);
    rt::logf("ps5", "pad: DualSense as SDL virtual gamepad %u (gyro, accelerometer, touch pad)%s", unsigned(id),
             s_joystick ? "" : " (could not open it)");
}

}  // namespace ps5
