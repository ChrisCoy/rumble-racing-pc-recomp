#pragma once

#include <cstdint>

namespace rr::platform {

// Normalized game button bitmask (backend independent).
enum PadButton : uint32_t {
    kPadCross    = 1u << 0, // accelerate (digital)
    kPadSquare   = 1u << 1,
    kPadCircle   = 1u << 2,
    kPadTriangle = 1u << 3,
    kPadL1       = 1u << 4,
    kPadR1       = 1u << 5,
    kPadStart    = 1u << 6,
    kPadSelect   = 1u << 7,
    kPadUp       = 1u << 8,
    kPadDown     = 1u << 9,
    kPadLeft     = 1u << 10,
    kPadRight    = 1u << 11,
};

struct ControllerState {
    uint32_t buttons  = 0;
    float    steer    = 0.0f; // [-1.0, 1.0]
    float    throttle = 0.0f; // [0.0, 1.0]
    float    brake    = 0.0f; // [0.0, 1.0]
};

// Portable input backend (keyboard/gamepad; replaceable by network input for multiplayer).
// Without a window backend (null / headless) poll() returns a neutral state.
struct Input {
    bool init();
    void shutdown();
    ControllerState poll(uint32_t player_index = 0) const;
};

} // namespace rr::platform
