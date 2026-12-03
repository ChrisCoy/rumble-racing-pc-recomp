#pragma once

#include <cstdint>

namespace rr::hal {

// SPU2 / IOP audio HAL interface (AUDIO.IRX / LIBSD replacement).
struct AudioBackend {
    bool init(uint32_t sample_rate = 48000);
    void shutdown();
};

} // namespace rr::hal
