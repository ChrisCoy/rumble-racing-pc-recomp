#pragma once

#include <cstdint>

namespace rr::hal {

struct VideoConfig {
    uint32_t width  = 640;
    uint32_t height = 448;
    bool     vsync  = true;
};

// Graphics Synthesizer (GS) / display HAL interface.
struct VideoBackend {
    bool init(const VideoConfig& cfg);
    void shutdown();
    void present_frame();
};

} // namespace rr::hal
