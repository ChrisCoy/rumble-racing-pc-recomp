#pragma once

#include <cstdint>

namespace rr::platform {

// Portable audio output backend (Desktop + WebAudio via Emscripten).
struct Audio {
    bool init(uint32_t sample_rate = 48000);
    void shutdown();
};

} // namespace rr::platform
