/* @orig func_001C1A20 0x001C1A20 */
#include "ps2types.h"
extern void rr_spr_dma_kick(void);

/* Forward declarations */
extern u32 gs_payload_cursor(void);
extern void spr_vif_end_batch_b(void);
extern void FlushCache(s32 mode);
extern void gs_payload_commit(s32 count);

extern void *D_001ED950; /* -0x3da0($gp) */

typedef struct PacketContext {
    u32 buffer_index;      /* 0x00 */
    u32 spr_base;          /* 0x04 */
    u32 *spr_ptr;          /* 0x08 */
    u32 pad0C[2];          /* 0x0C, 0x10 */
    s32 count_a;           /* 0x14 */
    s32 count_b;           /* 0x18 */
    u8 flag_1c;            /* 0x1C */
    u8 dma_active;         /* 0x1D */
    u8 pad1E[2];           /* 0x1E, 0x1F */
    u32 dma_dest;          /* 0x20 */
    s32 dma_qwc_rem;       /* 0x24 */
} PacketContext;

/*
 * func_001C1A20:
 * Batches and transmits rendering/vertex data into scratchpad memory packets,
 * initiating DMAC channel 8 (from SPR) transfers when capacity thresholds are met.
 */
void spr_vif_submit_batch_b(u32 *param_1)
{
    PacketContext *ctx;
    s32 remaining;
    u128 *src;
    s32 need_flush;

    remaining = (s32)param_1[0];
    if (remaining == 0) {
        return;
    }

    ctx = *(PacketContext **)&D_001ED950;
    src = (u128 *)param_1[1];
    need_flush = 0;

    if (ctx->flag_1c != 0) {
        ctx->flag_1c = 0;
        need_flush = 1;
    }

    do {
        s32 batch;

        if (!need_flush) {
            s32 lim_a = (0xDF - ctx->count_a) / 3;
            s32 lim_b = (0xDF - ctx->count_b) / 12;
            batch = (lim_b < lim_a) ? lim_b : lim_a;
            if (batch <= 0) {
                need_flush = 1;
            }
        }

        if (need_flush) {
            spr_vif_end_batch_b();

            if (ctx->count_a != 0 || ctx->count_b != 0) {
                u32 *p = ctx->spr_ptr;
                ctx->spr_ptr = p + 4;
                p[0] = 0;
                p[1] = 0;
                p[2] = 0;
                p[3] = 0x17000000;
            }

            if (ctx->count_a != 0 || ctx->count_b != 0) {
                s32 diff = (s32)((u8 *)ctx->spr_ptr - (u8 *)ctx->spr_base);
                s32 qwc = diff >> 4;
                if (diff < 0) {
                    qwc = (diff + 0xF) >> 4;
                }

                /* $s3: a fresh destination is used for this transfer only (NOT stored back to +0x20); otherwise the
                 * transfer goes to the current +0x20 and +0x20 advances past it (0x1C1BA0..0x1C1BE4, MADR = $s3). */
                u32 dest;
                if (ctx->dma_dest == 0) {
                    dest = gs_payload_cursor() & 0xCFFFFFFF;
                    gs_payload_commit(qwc);
                } else {
                    dest = ctx->dma_dest;
                    ctx->dma_dest = dest + qwc * 0x10;
                    ctx->dma_qwc_rem -= qwc;
                }

                if (ctx->dma_active != 0) {
                    while ((*(volatile u32 *)0x1000E010 & 0x100) == 0) {
                        /* wait for DMA */
                    }
                    ctx->dma_active = 0;
                }

                FlushCache(0); /* FlushCache */

                *(volatile u32 *)0x1000D020 = qwc;
                *(volatile u32 *)0x1000D010 = dest;
                *(volatile u32 *)0x1000D080 = ctx->spr_base;
                *(volatile u8 *)0x1000E000 &= 0xFD;
                *(volatile u32 *)0x1000E010 = 0x100;
                rr_spr_dma_kick();

                ctx->dma_active = 1;
                ctx->buffer_index = 1 - ctx->buffer_index;
                ctx->spr_base = 0x70000000 + (ctx->buffer_index << 13);
                ctx->spr_ptr = (u32 *)ctx->spr_base;
            } else {
                ctx->buffer_index = ctx->buffer_index;
                ctx->spr_base = 0x70000000 + (ctx->buffer_index << 13);
                ctx->spr_ptr = (u32 *)ctx->spr_base;
            }

            ctx->count_a = 0;
            ctx->count_b = 0;

            {
                s32 lim_a = (0xDE - ctx->count_a) / 3;
                s32 lim_b = (0xDF - ctx->count_b) / 12;
                batch = (lim_b < lim_a) ? lim_b : lim_a;
            }

            {
                u32 *p = ctx->spr_ptr;
                ctx->spr_ptr = p + 4;
                p[0] = 0;
                p[1] = 0;
                p[2] = 0;
                p[3] = 0x6C018000;

                p = ctx->spr_ptr;
                ctx->spr_ptr = p + 4;
                ctx->count_a++;
                p[0] = 0;
                p[1] = 0;
                p[2] = 0;
                p[3] = 0;
            }

            need_flush = 0;
        }

        if (remaining < batch) {
            batch = remaining;
        }

        {
            u32 *p = ctx->spr_ptr;
            ctx->spr_ptr = p + 4;
            p[0] = 0;
            p[1] = 0;
            p[2] = 0;
            p[3] = 0x6C018000 | ctx->count_a;

            u64 *p64 = (u64 *)ctx->spr_ptr;
            ctx->spr_ptr = (u32 *)(p64 + 2);
            p64[0] = 0x3002400000008000ULL | (u64)(s64)batch;   /* dsll32+dsra32: batch sign-extended */
            p64[1] = 0x412;

            ctx->count_a++;
            ctx->count_b += batch * 12 + 1;

            p = ctx->spr_ptr;
            ctx->spr_ptr = p + 4;
            p[0] = 0;
            p[1] = 0;
            p[2] = 0;
            p[3] = 0x6C008000 | ((batch * 3) << 16) | ctx->count_a;

            u128 *dst = (u128 *)ctx->spr_ptr;
            ctx->spr_ptr = (u32 *)(dst + batch * 3);

            __builtin_prefetch((void *)((u8 *)src + 0x80), 0, 0);

            for (s32 i = batch; i > 0; i--) {
                __builtin_prefetch((void *)((u8 *)src + 0x100), 0, 0);
                /* original: lq/sq (low 4 address bits ignored); GCC's u128 copy is 2x ld/sd and reads an 8-aligned
                 * src 8 bytes off (car-select carousel vertices) */
                ps2_copy_qword((u32)&dst[0], (u32)&src[0]);
                ps2_copy_qword((u32)&dst[1], (u32)&src[1]);
                ps2_copy_qword((u32)&dst[2], (u32)&src[2]);
                src = (u128 *)((u8 *)src + 0x80);
                dst += 3;
            }

            remaining -= batch;
            ctx->count_a += batch * 3;
        }
    } while (remaining != 0);
}
