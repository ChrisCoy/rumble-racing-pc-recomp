#pragma once

#include <cstdint>

namespace rr::platform {

// Normalized game button bitmask (backend independent).
enum PadButton : uint32_t {
    kPadCross    = 1u << 0, // accelerate / confirm
    kPadSquare   = 1u << 1, // brake / reverse
    kPadCircle   = 1u << 2, // handbrake
    kPadTriangle = 1u << 3, // back / cycle camera
    kPadL1       = 1u << 4, // powerup slot 1
    kPadR1       = 1u << 5, // look back
    kPadStart    = 1u << 6, // pause
    kPadSelect   = 1u << 7, // reset car
    kPadUp       = 1u << 8, // d-pad up / horn
    kPadDown     = 1u << 9, // d-pad down
    kPadLeft     = 1u << 10,
    kPadRight    = 1u << 11,
    kPadL2       = 1u << 12, // powerup slot 2
    kPadR2       = 1u << 13, // stunt / spin car
};

enum class InputContext : uint32_t {
    Menu = 0,
    Race = 1,
};

struct ControllerState {
    uint32_t buttons  = 0;
    float    steer    = 0.0f; // [-1.0, 1.0]
    float    throttle = 0.0f; // [0.0, 1.0]
    float    brake    = 0.0f; // [0.0, 1.0]
};

// Debug free-fly camera input (viewer tools only).
struct DebugFly {
    float move_forward = 0, move_right = 0, move_up = 0; // [-1, 1]
    float look_dx = 0, look_dy = 0;                       // mouse delta while looking (pixels)
    bool  boost = false;
};

// Portable input backend (keyboard/gamepad; replaceable by network input for multiplayer).
// Without a window backend (null / headless) poll() returns a neutral state.
struct Input {
    bool init();
    void shutdown();
    ControllerState poll(uint32_t player_index = 0, InputContext ctx = InputContext::Menu) const;
    DebugFly        poll_debug_fly() const; // WASD move, Q/E down/up, Shift boost, hold RMB to look
};

} // namespace rr::platform
