/* @orig func_001C15E0 0x001C15E0 */
#include "ps2types.h"
extern void rr_spr_dma_kick(void);

/* Forward declarations */
extern u32 gs_payload_cursor(void); /* func_0012C750 */
extern void gs_payload_commit(s32 count); /* func_0012C770 */
extern void spr_vif_end_batch_a(void); /* func_001C19F0 */
extern void FlushCache(s32 mode); /* func_00109620 */

/* PS2 Hardware registers / globals */
extern u8* D_001ED950;

struct DmaContext {
    s32 buffer_index;      /* +0x00 */
    u32 spr_base;          /* +0x04 */
    u32 spr_ptr;           /* +0x08 */
    u32 unk_0c;            /* +0x0C */
    u32 unk_10;            /* +0x10 */
    s32 count_14;          /* +0x14 */
    s32 count_18;          /* +0x18 */
    u8 flag_1c;            /* +0x1C */
    u8 dma_pending;        /* +0x1D */
    u8 pad_1e[2];          /* +0x1E */
    u32 mem_addr;          /* +0x20 */
    s32 remaining_qwc;     /* +0x24 */
};

/*
 * func_001C15E0:
 * Packet batch processor that builds and transfers DMA tags / display data to SPR.
 * Buffers data in scratchpad memory, flushes DMA via DMAC Channel 8 (from SPR),
 * and dispatches render packet chunks in a loop until all input elements are processed.
 */
void spr_vif_submit_batch_a(u32 *param_1)
{
    volatile u32 *const DMAC_STAT = (volatile u32 *)0x1000E010;
    volatile u32 *const DMAC_CHCR8 = (volatile u32 *)0x1000D000;
    volatile u32 *const DMAC_MADR8 = (volatile u32 *)0x1000D010;
    volatile u32 *const DMAC_QWC8  = (volatile u32 *)0x1000D020;
    volatile u32 *const DMAC_SADR8 = (volatile u32 *)0x1000D080;
    volatile u8  *const DMAC_CTRL  = (volatile u8 *)0x1000E000;

    struct DmaContext *ctx;
    s32 remaining;
    u128 *src_data;
    s32 force_flush;

    remaining = (s32)param_1[0];
    if (remaining == 0) {
        return;
    }

    ctx = (struct DmaContext *)D_001ED950;
    src_data = (u128 *)param_1[1];

    force_flush = 0;
    if (ctx->flag_1c != 0) {
        ctx->flag_1c = 0;
        force_flush = 1;
    }

    do {
        s32 limit_a0;
        s32 limit_a2;
        s32 chunk_count;

        if (!force_flush) {
            s32 diff1 = 0xDF - ctx->count_14;
            s32 diff2 = 0xDF - ctx->count_18;

            limit_a0 = (diff1 < 0 ? diff1 + 1 : diff1) >> 1;
            limit_a2 = (diff2 < 0 ? diff2 + 1 : diff2) >> 1;

            if (limit_a2 < limit_a0) {
                limit_a0 = limit_a2;
            }

            if (limit_a0 <= 0) {
                force_flush = 1;
            }
        }

        if (force_flush) {
            s32 qwc;
            u32 dest_addr;

            spr_vif_end_batch_a();

            if (ctx->count_14 != 0 || ctx->count_18 != 0) {
                u32 *spr = (u32 *)ctx->spr_ptr;
                ctx->spr_ptr = (u32)(spr + 4);
                spr[0] = 0;
                spr[1] = 0;
                spr[2] = 0;
                spr[3] = 0x17000000;
            }

            if (ctx->count_14 != 0 || ctx->count_18 != 0) {
                s32 diff = (s32)(ctx->spr_ptr - ctx->spr_base);
                qwc = (diff < 0 ? diff + 0xF : diff) >> 4;

                dest_addr = ctx->mem_addr;
                if (dest_addr == 0) {
                    dest_addr = gs_payload_cursor() & 0xCFFFFFFF;
                    gs_payload_commit(qwc);
                } else {
                    ctx->mem_addr = dest_addr + (qwc << 4);
                    ctx->remaining_qwc -= qwc;
                }

                if (ctx->dma_pending != 0) {
                    while ((*DMAC_STAT & 0x100) == 0) {
                        /* wait for DMA completion */
                    }
                    ctx->dma_pending = 0;
                }

                FlushCache(0);

                *DMAC_QWC8  = qwc;
                *DMAC_MADR8 = dest_addr;
                *DMAC_SADR8 = ctx->spr_base;
                *DMAC_CTRL  = *DMAC_CTRL & ~2;
                *DMAC_STAT  = 0x100;
                rr_spr_dma_kick();

                ctx->dma_pending = 1;

                ctx->buffer_index = 1 - ctx->buffer_index;
                ctx->spr_base = 0x70000000 + (ctx->buffer_index << 13);
                ctx->spr_ptr = ctx->spr_base;
            } else {
                ctx->spr_base = 0x70000000 + (ctx->buffer_index << 13);
                ctx->spr_ptr = ctx->spr_base;
            }

            ctx->count_14 = 0;
            ctx->count_18 = 0;

            {
                s32 diff1 = 0xDE - ctx->count_14;
                s32 diff2 = 0xDF - ctx->count_18;

                limit_a0 = (diff1 < 0 ? diff1 + 1 : diff1) >> 1;
                limit_a2 = (diff2 < 0 ? diff2 + 1 : diff2) >> 1;

                if (limit_a2 < limit_a0) {
                    limit_a0 = limit_a2;
                }
            }

            {
                u32 *spr = (u32 *)ctx->spr_ptr;
                ctx->spr_ptr = (u32)(spr + 4);
                spr[0] = 0;
                spr[1] = 0;
                spr[2] = 0;
                spr[3] = 0x6C018000;
            }

            {
                u32 *spr = (u32 *)ctx->spr_ptr;
                ctx->spr_ptr = (u32)(spr + 4);
                ctx->count_14++;
                spr[0] = 0;
                spr[1] = 0;
                spr[2] = 0;
                spr[3] = 0;
            }
        }

        chunk_count = (remaining < limit_a0) ? remaining : limit_a0;

        {
            u32 *spr = (u32 *)ctx->spr_ptr;
            ctx->spr_ptr = (u32)(spr + 4);
            spr[0] = 0;
            spr[1] = 0;
            spr[2] = 0;
            spr[3] = 0x6C018000 | ctx->count_14;
        }

        {
            u64 *spr64 = (u64 *)ctx->spr_ptr;
            ctx->spr_ptr = (u32)(spr64 + 2);
            spr64[0] = ((u64)(s64)chunk_count) | 0x2000400000008000ULL;
            spr64[1] = 0x41;
        }

        ctx->count_14++;
        ctx->count_18 += (chunk_count * 2) + 1;

        {
            u32 *spr = (u32 *)ctx->spr_ptr;
            ctx->spr_ptr = (u32)(spr + 4);
            spr[0] = 0;
            spr[1] = 0;
            spr[2] = 0;
            spr[3] = 0x6C008000 | ((u32)chunk_count << 17) | ctx->count_14;
        }

        {
            u32 dst_addr = ctx->spr_ptr;
            u32 src_addr = (u32)src_data;
            s32 i;

            ctx->spr_ptr += (u32)(chunk_count * 32);

            for (i = chunk_count; i > 0; i--) {
                ps2_copy_qword(dst_addr, src_addr);
                ps2_copy_qword(dst_addr + 0x10, src_addr + 0x20);
                dst_addr += 0x20;
                src_addr += 0x80;
            }
            src_data = (u128 *)src_addr;
        }

        remaining -= chunk_count;
        ctx->count_14 += chunk_count * 2;
        force_flush = 0;

    } while (remaining != 0);
}
