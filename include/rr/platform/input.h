#pragma once

#include <cstdint>

namespace rr::platform {

struct ControllerState {
    uint32_t buttons = 0; // Normalized game button bitmask
    float    steer   = 0.0f; // [-1.0, 1.0]
    float    throttle = 0.0f; // [0.0, 1.0]
    float    brake    = 0.0f; // [0.0, 1.0]
};

// Portable input backend (keyboard/gamepad; also cleanly replaceable by network input for multiplayer).
struct Input {
    bool init();
    void shutdown();
    ControllerState poll(uint32_t player_index = 0) const;
};

} // namespace rr::platform
