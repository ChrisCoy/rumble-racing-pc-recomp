/*
 * Host override for func_001CB780 (O3D per-draw license plate texture hook,
 * installed at *D_001E9AB8 by gfx_set_o3d_hook).
 *
 * Decoded from SLUS_201.74 @ 0x001CB780..0x001CB85F:
 * When a1 == 0 and a2 == 0x1420 (the license plate texture tag), builds a
 * 64-bit GS TEX0 register from the active slot in *(u8**)0x001EDAA0 (D_001EDAA0)
 * and writes:
 *   *a3 = 1
 *   *t0 = tex0
 *   *t1 = 0
 *   *t2 = 5
 * returning 1; otherwise returns 0.
 */
#include <stdint.h>

typedef uint8_t  u8;
typedef uint32_t u32;
typedef uint64_t u64;

u32 func_001CB780(u32 a0, u32 a1, u32 a2, u32 *a3, u64 *t0, u64 *t1, u64 *t2)
{
    (void)a0;
    if (a1 != 0 || a2 != 0x1420u) {
        return 0;
    }

    u8 *base = *(u8 **)(uintptr_t)0x001EDAA0u;
    if (!base) {
        return 0;
    }

    u32 slot = *(u32 *)(base + 0x60u);
    u8 *ent = base + slot * 0x30u;

    *a3 = 1u;

    u64 tbp0 = (u64)(*(u32 *)(ent + 0x00u));
    u64 cbp  = (u64)(*(u32 *)(ent + 0x04u)) << 37;
    u64 psm  = (u64)(*(u32 *)(ent + 0x08u)) << 20;
    u64 tbw  = (u64)(*(u32 *)(ent + 0x0cu)) << 14;
    u64 tw   = (u64)(*(u32 *)(ent + 0x10u)) << 26;
    u64 th   = (u64)(*(u32 *)(ent + 0x14u)) << 30;
    u64 tcc  = 4ULL << 32;
    u64 cld  = 0x20000000ULL << 32;

    *t0 = tbp0 | tbw | psm | tw | th | tcc | cbp | cld;
    *t1 = 0ULL;
    *t2 = 5ULL;
    return 1u;
}
