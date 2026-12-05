/* Override of ps2-decomp/src/engine/core/util_mem_set.c (func_001209B0).
 * The decompiled version fills with 128-bit `sq` stores, which on i686 lower to unaligned vector-struct copies
 * and took seconds per heap_reset_ranges (30 MB arena wipe). Same semantics as memset(dest, (u8)val, count). */
#include <string.h>
typedef unsigned char u8;
typedef unsigned int u32;
void util_mem_set(u8 *dest, u32 val, u32 count) { memset(dest, (int)(u8)val, count); }
