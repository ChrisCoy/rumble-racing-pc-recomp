#pragma once

#include <cstdint>

namespace rr::hal {

// DMAC channels (VIF0/VIF1/GIF/fromIPU/toIPU/SIF0/SIF1/SIF2/fromSPR/toSPR).
enum class DmaChannel : uint8_t {
    Vif0 = 0,
    Vif1 = 1,
    Gif  = 2,
    FromIpu = 3,
    ToIpu   = 4,
    Sif0 = 5,
    Sif1 = 6,
    Sif2 = 7,
    FromSpr = 8,
    ToSpr   = 9,
};

struct DmaController {
    void reset();
    void submit(DmaChannel channel, uint32_t madr, uint32_t qwc, uint32_t chcr);
};

} // namespace rr::hal
