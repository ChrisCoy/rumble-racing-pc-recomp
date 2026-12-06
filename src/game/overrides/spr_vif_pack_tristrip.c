/* @orig func_001C07B0 0x001C07B0 */
#include "ps2types.h"
extern void rr_spr_dma_kick(void);

/*
 * func_001C07B0 (FUN_001c07b0)
 *
 * Packs a triangle-strip mesh (positions, normals/STs, texcoords) into VIF
 * packets in the scratchpad double buffer and kicks them to the GIF/VIF via
 * DMA (fromSPR) whenever the current buffer cannot hold another batch.
 * Consecutive batches overlap by 2 vertices (strip continuation).
 */

struct DmaBufferContext {
    s32 buffer_index;      /* 0x00 */
    u32 spr_base_addr;     /* 0x04 */
    u32 spr_ptr;           /* 0x08 */
    u32 unk_0c;            /* 0x0C */
    u32 unk_10;            /* 0x10 */
    s32 tag_count1;        /* 0x14: qwords used in VU memory */
    s32 tag_count2;        /* 0x18 */
    u8  force_flush;       /* 0x1C */
    u8  dma_active;        /* 0x1D */
    u8  pad_1e[2];         /* 0x1E */
    u32 dma_mem_addr;      /* 0x20 */
    s32 dma_qwc_rem;       /* 0x24 */
    u32 *packet_head;      /* 0x28 */
    u64 *gif_tag;          /* 0x2C */
};

struct MeshBatchParams {
    s32 vertex_count;      /* 0x00 */
    s32 stride_v;          /* 0x04 */
    s32 offset_v;          /* 0x08 */
    s32 stride_t;          /* 0x0C */
    s32 offset_t;          /* 0x10 */
    s32 stride_n;          /* 0x14 */
    s32 offset_n;          /* 0x18 */
    u8 *src_vertices;      /* 0x1C */
    u8 *src_normals;       /* 0x20 */
    u8 *src_texcoords;     /* 0x24 */
};

extern struct DmaBufferContext *D_FFFFC260;   /* gp-0x3DA0 */
extern u32 gs_payload_cursor(void);  /* original passes qwc in $a0; callee ignores it */
extern void gs_payload_commit(s32 count); /* func_0012C770 */
/* FlushCache syscall stub: candidate declares (void) but the stub reads $a0 (mode). */
extern void FlushCache(s32 mode); /* func_00109620 */
extern void spr_vif_set_gif_eop(void); /* func_001C0EE0 */

/* Reserve one qword in the scratchpad packet, cleared (sq $zero). */
static u32 *spr_alloc_qword(struct DmaBufferContext *ctx)
{
    u32 *p = (u32 *)ctx->spr_ptr;
    ctx->spr_ptr += 0x10;
    *(u128 *)p = (u128){0, 0};
    return p;
}

void spr_vif_pack_tristrip(struct MeshBatchParams *params)
{
    struct DmaBufferContext *ctx;
    s32 count;
    u8 *vert_ptr;
    u8 *norm_ptr;
    u8 *tex_ptr;
    s32 stride_v, stride_n, stride_t;
    s32 step_v, step_n, step_t;
    s32 need_flush;
    s32 max_batch;

    count = params->vertex_count;
    ctx = D_FFFFC260;
    if (count < 3) {
        return;
    }
    need_flush = 0;

    vert_ptr = params->src_vertices + (params->offset_v << 4);
    stride_v = params->stride_v;
    tex_ptr = params->src_texcoords + (params->offset_t << 2);
    stride_t = params->stride_t;
    norm_ptr = params->src_normals + (params->offset_n << 3);
    stride_n = params->stride_n;

    if (ctx->force_flush != 0) {
        ctx->force_flush = 0;
        need_flush = 1;
    }

    step_v = stride_v << 4;
    step_n = stride_n << 3;
    step_t = stride_t << 2;

    for (;;) {
        u32 *p;
        s32 batch;
        s32 half;
        s32 span;

        if (need_flush == 0) {
            s32 rem1 = (0xDF - ctx->tag_count1) / 3;
            s32 rem2 = (0xDF - ctx->tag_count2) / 3;
            max_batch = (rem2 < rem1) ? rem2 : rem1;
            max_batch &= ~3;
            if (max_batch < 3) {
                need_flush = 1;
            }
        }

        if (need_flush != 0) {
            spr_vif_set_gif_eop();

            if (ctx->tag_count1 != 0 || ctx->tag_count2 != 0) {
                p = spr_alloc_qword(ctx);
                p[3] = 0x17000000;                       /* VIF MSCNT */
            }

            if (ctx->tag_count1 != 0 || ctx->tag_count2 != 0) {
                s32 qwc = (s32)(ctx->spr_ptr - ctx->spr_base_addr) / 16;
                u32 mem_addr = ctx->dma_mem_addr;

                if (mem_addr == 0) {
                    mem_addr = gs_payload_cursor() & 0xCFFFFFFF;
                    gs_payload_commit(qwc);
                } else {
                    ctx->dma_mem_addr = mem_addr + (qwc << 4);
                    ctx->dma_qwc_rem -= qwc;
                }

                if (ctx->dma_active != 0) {
                    while ((*(volatile u32 *)0x1000E010 & 0x100) == 0) {
                    }
                    ctx->dma_active = 0;
                }

                FlushCache(0);                        /* FlushCache(0) */

                *(volatile u32 *)0x1000D020 = (u32)qwc;  /* D8_QWC  */
                *(volatile u32 *)0x1000D010 = mem_addr;  /* D8_MADR */
                *(volatile u32 *)0x1000D080 = ctx->spr_base_addr; /* D8_SADR */
                *(volatile u8 *)0x1000E000 &= ~2;        /* D_CTRL */
                *(volatile u32 *)0x1000E010 = 0x100;     /* D_STAT: clear ch8 */
                rr_spr_dma_kick();
                ctx->dma_active = 1;

                ctx->buffer_index = 1 - ctx->buffer_index;
            }
            ctx->spr_base_addr = (ctx->buffer_index << 13) + 0x70000000;
            ctx->spr_ptr = ctx->spr_base_addr;

            ctx->tag_count1 = 0;
            ctx->tag_count2 = 0;
            {
                s32 rem1 = (0xDE - ctx->tag_count1) / 3;
                s32 rem2 = (0xDF - ctx->tag_count2) / 3;
                max_batch = (rem2 < rem1) ? rem2 : rem1;
                max_batch &= ~3;
            }

            p = spr_alloc_qword(ctx);
            p[3] = 0x6C018000;                           /* UNPACK V4-32, 1 qw @0 */
            ctx->packet_head = spr_alloc_qword(ctx);
            ctx->tag_count1++;
            need_flush = 0;
        }

        ctx->packet_head[0]++;

        batch = (max_batch < count) ? max_batch : count;

        p = spr_alloc_qword(ctx);
        p[3] = (ctx->tag_count1 | 0x8000) | 0x6C010000;

        {
            u64 *tag = (u64 *)ctx->spr_ptr;
            ctx->spr_ptr += 0x10;
            ctx->gif_tag = tag;
            tag[0] = (u64)(s64)batch | 0x3002400000000000ULL;   /* GIF tag: NLOOP=batch, 3 regs */
            tag[1] = 0x412;                                      /* ST, RGBAQ, XYZF2 */
        }
        ctx->tag_count1++;
        ctx->tag_count2 += batch * 3 + 1;

        /* positions: UNPACK V4-32 */
        p = spr_alloc_qword(ctx);
        p[3] = (batch << 16) | ctx->tag_count1 | 0x8000 | 0x6C000000;
        {
            u128 *dst = (u128 *)ctx->spr_ptr;
            u8 *src = vert_ptr;
            s32 i;

            ctx->spr_ptr += batch * 0x10;
            half = batch >> 1;
            for (i = half; i > 0; i--) {
                ps2_copy_qword((u32)&dst[0], (u32)src);
                src += 0x10;
                ps2_copy_qword((u32)&dst[1], (u32)src);
                dst += 2;
                src += step_v;
            }
        }

        span = (batch - 2) >> 1;
        ctx->tag_count1 += batch;

        /* normals: STCYCL/UNPACK V2-32 */
        p = spr_alloc_qword(ctx);
        p[1] = 0x20000000;
        p[2] = 0x50;
        p[3] = (batch << 16) | ctx->tag_count1 | 0x8000 | 0x74000000;

        vert_ptr += span * (stride_v + 1) * 0x10;

        {
            u64 *dst = (u64 *)ctx->spr_ptr;
            u64 *src = (u64 *)norm_ptr;
            s32 rem = batch;
            s32 i;

            ctx->spr_ptr += (batch / 2) * 0x10;
            if (stride_n == 1) {
                for (i = half; i > 0; i--) {
                    ps2_copy_qword((u32)dst, (u32)src);
                    dst += 2;
                    src += 2;
                }
                rem -= half * 2;
            }
            for (i = rem >> 1; i > 0; i--) {
                dst[0] = src[0];
                src = (u64 *)((u8 *)src + 8);
                dst[1] = src[0];
                dst += 2;
                src = (u64 *)((u8 *)src + step_n);
            }
        }

        norm_ptr += span * (stride_n + 1) * 8;
        ctx->tag_count1 += batch;

        /* texcoords: UNPACK V2-16 (unsigned) */
        p = spr_alloc_qword(ctx);
        p[3] = (batch << 16) | ctx->tag_count1 | 0xC000 | 0x6E000000;
        {
            u32 *area = (u32 *)ctx->spr_ptr;
            u32 *dst = area;
            u32 *src = (u32 *)tex_ptr;
            s32 quads = batch / 4;
            s32 rem = batch;
            s32 i;

            ctx->spr_ptr += (quads + 1) * 0x10;
            *(u128 *)(area + (quads + 1) * 4 - 4) = (u128){0, 0};   /* clear the padding qword */

            if (stride_t == 1) {
                for (i = batch >> 2; i > 0; i--) {
                    ps2_copy_qword((u32)dst, (u32)src);
                    dst += 4;
                    src += 4;
                }
                rem -= (batch >> 2) * 4;
            }
            for (i = rem >> 1; i > 0; i--) {
                dst[0] = src[0];
                src++;
                dst[1] = src[0];
                dst += 2;
                src = (u32 *)((u8 *)src + step_t);
            }

            ((u8 *)area)[2] &= ~1;   /* clear the ADC bit of the first two vertices */
            ((u8 *)area)[6] &= ~1;
        }
        tex_ptr += span * (stride_t + 1) * 4;
        ctx->tag_count1 += batch;

        count -= batch;
        if (count == 0) {
            break;
        }
        count += 2;
    }
}
