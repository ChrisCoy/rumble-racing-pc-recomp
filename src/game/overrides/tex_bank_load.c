/* Override of ps2-decomp/src/engine/graphics/texture/tex_bank_load.c (func_00128090).
 *
 * The original unpacks a 'txf ' bank into a TexBank (header + word table + 0x48-byte texture records + 12-byte CLUT
 * records) and uploads every mip and CLUT to GS VRAM. The game logic only reads the TexBank tables; the upload is
 * the renderer's job (the native renderer decodes txf banks itself, see src/engine/graphics/txf.cpp). So this
 * keeps the exact legacy TexBank layout (32-bit pointer fields) and skips the GS transfers.
 *
 * TexBank (0x20): +0 s16 vram_blocks, +2 s16 n_textures, +4 s8 n_cluts, +5 s8 n_groups, +6 s8 n_words,
 *                 +8 words*, +0xC textures*, +0x10 cluts*, +0x14 vram_base, +0x18 pixel_copy, +0x1C clut_copy
 */
#include "ps2types.h"

extern u32 heap_alloc(u32 size, s32 mode, u32 alignment);

u32 tex_bank_load(u8 *src, s32 secondary) {
    u8 *hdr = src + 0x10;
    u8 *p = src + 0x18;
    s32 n_textures = *(s16 *)(hdr + 2);
    s32 n_cluts = (s8)hdr[4];
    s32 n_groups = (s8)hdr[5];
    s32 n_words = (s8)hdr[6];
    u32 bank_addr = heap_alloc((u32)(n_words * 4 + 0x20 + n_textures * 0x48 + n_cluts * 12), 2, 0x10);
    u8 *bank = (u8 *)(uintptr_t)bank_addr;
    s32 i, j, rec = 0;

    (void)secondary;
    if (bank == NULL) {
        return 0;
    }
    *(s16 *)(bank + 0) = *(s16 *)(hdr + 0);
    *(s16 *)(bank + 2) = *(s16 *)(hdr + 2);
    *(s16 *)(bank + 4) = *(s16 *)(hdr + 4);
    *(s16 *)(bank + 6) = *(s16 *)(hdr + 6);
    *(u32 *)(bank + 0x08) = bank_addr + 0x20;                              /* words */
    *(u32 *)(bank + 0x0C) = bank_addr + 0x20 + (u32)n_words * 4;           /* textures */
    *(u32 *)(bank + 0x10) = bank_addr + 0x20 + (u32)n_words * 4 + (u32)n_textures * 0x48; /* cluts */
    *(u32 *)(bank + 0x14) = 0; /* vram_base: nothing allocated in GS VRAM */
    *(u32 *)(bank + 0x18) = 0;
    *(u32 *)(bank + 0x1C) = 0;

    for (i = 0; i < n_words; i++) {
        *(u32 *)(bank + 0x20 + i * 4) = *(u32 *)p;
        p += 4;
    }
    for (i = 0; i < n_groups; i++) {
        s32 n = *(s32 *)(p + 8);
        p += 0xC;
        for (j = 0; j < n; j++) {
            u8 *d = (u8 *)(uintptr_t)(*(u32 *)(bank + 0x0C)) + rec;
            s32 k;
            for (k = 0; k < 0x48; k++) {
                d[k] = p[k];
            }
            p += 0x48;
            rec += 0x48;
        }
    }
    for (i = 0; i < n_cluts; i++) {
        u8 *s = p + 8 + i * 12;
        u8 *d = (u8 *)(uintptr_t)(*(u32 *)(bank + 0x10)) + i * 12;
        s32 k;
        for (k = 0; k < 12; k++) {
            d[k] = s[k];
        }
    }
    return bank_addr;
}
