#pragma once

#include <cstddef>
#include <cstdint>

namespace rr::hal {

// Emotion Engine address space constants (PS2 retail hardware).
inline constexpr uint32_t kEeRamSizeBytes       = 32u * 1024u * 1024u; // 32 MiB main EE RAM
inline constexpr uint32_t kScratchpadBase       = 0x70000000u;
inline constexpr uint32_t kScratchpadSizeBytes  = 16u * 1024u;         // 16 KiB SPR
inline constexpr uint32_t kMmioBase             = 0x10000000u;
inline constexpr uint32_t kMmioEnd              = 0x14000000u;

struct MemorySystem {
    uint8_t* ee_ram     = nullptr;
    uint8_t* scratchpad = nullptr;

    bool init();
    void shutdown();

    uint8_t* translate(uint32_t guest_addr) const;
};

} // namespace rr::hal
