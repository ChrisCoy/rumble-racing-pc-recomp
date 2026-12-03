#pragma once

#include <cstdint>

namespace rr::hal {

struct PadState {
    uint16_t buttons = 0xFFFFu; // DualShock 2 active-low bitmask
    uint8_t  lx = 0x80u, ly = 0x80u;
    uint8_t  rx = 0x80u, ry = 0x80u;
};

// DualShock 2 / PADMAN HAL interface.
struct InputBackend {
    bool init();
    void shutdown();
    PadState poll(uint32_t port = 0) const;
};

} // namespace rr::hal
