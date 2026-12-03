#pragma once

#include <stdint.h>

// =============================================================================
// Compatibility layer for compiling ps2-decomp/src/**/*.c natively on PC (x64)
// =============================================================================
// PS2 Emotion Engine uses 32-bit pointers (ILP32 / R5900 EABI) and a flat 32 MiB
// guest address space (0x00000000..0x01FFFFFF) plus 16 KiB scratchpad (0x70000000).
// Native PC builds translate 32-bit guest addresses through the EE memory arena.

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t ee_addr_t;

typedef struct {
    float x, y, z, w;
} rr_vec4_t;

#ifdef __cplusplus
}
#endif
