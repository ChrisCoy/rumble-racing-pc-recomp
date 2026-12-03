#pragma once

#include <cstdint>

namespace rr::platform {

struct VideoConfig {
    uint32_t width  = 1280;
    uint32_t height = 720;
    bool     vsync  = true;
};

// Portable rendering / window backend (Desktop today, WebGL/WebGPU via Emscripten later).
struct Video {
    bool init(const VideoConfig& cfg);
    void shutdown();
    void begin_frame();
    void end_frame();
};

} // namespace rr::platform
