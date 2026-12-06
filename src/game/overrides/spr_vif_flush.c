/* @orig func_001C0530 0x001C0530 */
#include "ps2types.h"
extern void rr_spr_dma_kick(void);

/*
 * func_001C0530
 * Handles scratchpad buffer double-buffering / DMAC transfer synchronization
 * for DMA channel 8 (SPR from memory). Flushes cache, programs DMA registers,
 * and toggles the active buffer.
 */

extern u32 gs_payload_cursor(void);
extern void gs_payload_commit(s32 count);
extern void FlushCache(s32 mode);

extern void* D_001ED950;

struct BufferContext {
    s32 buffer_idx;       /* 0x00 */
    u32 buffer_base;      /* 0x04 */
    u32 buffer_ptr;       /* 0x08 */
    void (**callback_table)(void); /* 0x0C */
    u8 callback_flag;     /* 0x10 */
    u8 pad11[3];          /* 0x11 */
    s32 pending_count1;   /* 0x14 */
    s32 pending_count2;   /* 0x18 */
    u8 active_flag;       /* 0x1C */
    u8 dma_busy;          /* 0x1D */
    u8 pad1E[2];          /* 0x1E */
    u32 mem_addr;         /* 0x20 */
    s32 qwc_remaining;    /* 0x24 */
};

void spr_vif_flush(void) {
    struct BufferContext *ctx = (struct BufferContext *)D_001ED950;
    s32 qwc;
    u32 mem_addr;
    u32 new_idx;

    if (ctx->callback_flag != 0) {
        ctx->callback_table[2]();
    }

    if ((ctx->pending_count1 != 0) || (ctx->pending_count2 != 0)) {
        u32 *p = (u32 *)ctx->buffer_ptr;
        ctx->buffer_ptr += 0x10;
        /* sq $zero then sw: clear the whole quadword tag first */
        ((volatile u64 *)p)[0] = 0;
        ((volatile u64 *)p)[1] = 0;
        p[3] = 0x17000000;
    }

    if ((ctx->pending_count1 != 0) || (ctx->pending_count2 != 0)) {
        s32 diff = (s32)(ctx->buffer_ptr - ctx->buffer_base);
        if (diff < 0) {
            diff += 0xF;
        }
        qwc = diff >> 4;

        mem_addr = ctx->mem_addr;
        if (mem_addr == 0) {
            mem_addr = gs_payload_cursor() & 0xCFFFFFFF;
            gs_payload_commit(qwc);
        } else {
            ctx->mem_addr = mem_addr + (qwc << 4);
            ctx->qwc_remaining -= qwc;
        }

        if (ctx->dma_busy != 0) {
            while ((*(volatile u32 *)0x1000E010 & 0x100) == 0) {
                /* wait for DMA completion */
            }
            ctx->dma_busy = 0;
        }

        FlushCache(0); /* FlushCache */

        *(volatile u32 *)0x1000D020 = qwc;                /* D8_QWC */
        *(volatile u32 *)0x1000D010 = mem_addr;           /* D8_MADR */
        *(volatile u32 *)0x1000D080 = ctx->buffer_base;   /* D8_SADR */

        *(volatile u8 *)0x1000E000 &= 0xFD;              /* D_CTRL */
        *(volatile u32 *)0x1000E010 = 0x100;              /* D_STAT */
        rr_spr_dma_kick();

        ctx->dma_busy = 1;

        new_idx = 1 - ctx->buffer_idx;
        ctx->buffer_idx = new_idx;
        ctx->buffer_base = (new_idx << 13) + 0x70000000;
        ctx->buffer_ptr = ctx->buffer_base;
    } else {
        u32 idx = ctx->buffer_idx;
        ctx->buffer_idx = idx;
        ctx->buffer_base = (idx << 13) + 0x70000000;
        ctx->buffer_ptr = ctx->buffer_base;
    }

    ctx->active_flag = 1;
    ctx->pending_count1 = 0;
    ctx->pending_count2 = 0;

    {
        u32 *p = (u32 *)ctx->buffer_ptr;
        ctx->buffer_ptr += 0x10;
        /* sq $zero then sw: clear the whole quadword tag first */
        ((volatile u64 *)p)[0] = 0;
        ((volatile u64 *)p)[1] = 0;
        p[3] = 0x13000000;
    }

    if (ctx->dma_busy != 0) {
        while ((*(volatile u32 *)0x1000E010 & 0x100) == 0) {
            /* wait for DMA completion */
        }
        ctx->dma_busy = 0;
    }
}
