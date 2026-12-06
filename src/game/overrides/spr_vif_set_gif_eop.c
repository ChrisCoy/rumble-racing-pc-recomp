/* @orig func_001C0EE0 0x001C0EE0 */
#include "ps2types.h"
extern void rr_spr_dma_kick(void);

struct SprVifCtx {
    u8 pad_0x00[0x14];
    u32 count_a;
    u32 count_b;
    u8 pad_0x1C[0x10];
    u8 *gif_tag_ptr;
};

extern struct SprVifCtx *D_001ED950;

/**
 * Sets the GIF tag EOP bit (bit 7 of byte 1 in `D_001ED950->gif_tag_ptr`)
 * if either pending strip counter (`count_a` or `count_b`) is non-zero.
 *
 * @orig func_001C0EE0
 */
void spr_vif_set_gif_eop(void)
{
    struct SprVifCtx *ctx = D_001ED950;
    u8 has_pending = (u8)((u32)ctx->count_a > 0U);
    if (!has_pending) {
        has_pending = (u8)((u32)ctx->count_b > 0U);
    }
    if (has_pending) {
        u8 *gif_tag = ctx->gif_tag_ptr;
        u8 b = gif_tag[1];
        gif_tag[1] = (b & (u8)0x7F) | (u8)0x80;
    }
}
