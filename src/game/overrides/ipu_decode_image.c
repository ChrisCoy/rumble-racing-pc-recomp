/* Override of ps2-decomp/src/engine/video/ipu_decode_image.c (func_001A83A0).
 * The original decodes an IPU image (MPEG-2 I-frame) into GS VRAM. Until the IPU/GS boundary exists this
 * builds the same TextureInfo (dims, log2, uv scales) from the header without decoding; pixels = NULL. */
#include <stdint.h>
typedef uint32_t u32; typedef uint16_t u16; typedef uint8_t u8; typedef int32_t s32;
extern void *heap_alloc(u32 size, u32 type, u32 align);
struct TextureInfo { void *pixels; u32 flags, width, height; s32 blocks_x, log2_width, log2_height; float u_scale, v_scale; };
static s32 ceil_log2(u32 v) { s32 l = 0; while ((1u << l) < v) l++; return l; }
struct TextureInfo *ipu_decode_image(u8 *src, u32 param_2) {
    (void)param_2;
    if (!src) return 0;
    struct TextureInfo *t = (struct TextureInfo *)heap_alloc(0x24, 2, 0x10);
    u32 w = *(u16 *)(src + 8), h = *(u16 *)(src + 10);
    t->pixels = 0; t->flags = 0; t->width = w; t->height = h;
    t->log2_width = ceil_log2(w); t->log2_height = ceil_log2(h);
    t->blocks_x = ((1 << t->log2_width) + 0x3F) >> 6;
    t->u_scale = (float)w / (float)(1 << t->log2_width);
    t->v_scale = (float)h / (float)(1 << t->log2_height);
    return t;
}
