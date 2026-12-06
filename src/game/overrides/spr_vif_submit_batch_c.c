/* @orig func_001C1F40 0x001C1F40 */
#include "ps2types.h"
extern void rr_spr_dma_kick(void);

/* Forward declarations */
struct GpuContext;
struct InputData;

extern struct GpuContext *D_FFFFC260;
extern u32 gs_payload_cursor(void); /* func_0012C750 */
extern void FlushCache(s32 mode); /* func_00109620 */
extern void gs_payload_commit(s32 count); /* func_0012C770 */
extern void spr_vif_end_batch_c(void); /* func_001C2550 */

typedef struct Vector4 {
    f32 x, y, z, w;
} __attribute__((aligned(16))) Vector4;

struct InputData {
    s32 count;
    s32 flags;
    Vector4 *verts;
    Vector4 *norms;
};

struct GpuContext {
    s32 buf_idx;          /* 0x00 */
    u32 spr_base;         /* 0x04 */
    u8 *spr_ptr;          /* 0x08 */
    u32 unk0C;            /* 0x0C */
    u32 unk10;            /* 0x10 */
    s32 count_14;         /* 0x14 */
    s32 count_18;         /* 0x18 */
    u8  flag_1c;          /* 0x1C */
    u8  dma_active;       /* 0x1D */
    u8  pad1E[2];         /* 0x1E */
    u32 dma_madr;         /* 0x20 */
    s32 dma_qwc;          /* 0x24 */
    u32 *tag_ptrs[2];     /* 0x28 */
};

static inline void vu0_midpoint(Vector4 *dst, const Vector4 *p0, const Vector4 *p1) {
    dst->x = p0->x + (p1->x - p0->x) * 0.5f;
    dst->y = p0->y + (p1->y - p0->y) * 0.5f;
    dst->z = p0->z + (p1->z - p0->z) * 0.5f;
    dst->w = p0->w + (p1->w - p0->w) * 0.5f;
}

/* Reserve one quadword in the scratchpad packet, zeroed, and return it. */
static inline u32 *spr_alloc_qw_zero(struct GpuContext *ctx) {
    u32 *qw = (u32 *)ctx->spr_ptr;
    ctx->spr_ptr += 0x10;
    *(u128 *)qw = (u128){0, 0};
    return qw;
}

/*
 * func_001C1F40:
 * Batches triangle strip vertices and normals into scratchpad memory (SPR),
 * interpolating boundary vertices when subdividing strips into chunks,
 * formatting GIF packets with DMA tags, and initiating DMA transfers to the GIF.
 */
void spr_vif_submit_batch_c(struct InputData *input)
{
    struct GpuContext *ctx = D_FFFFC260;
    s32 step_norm;
    Vector4 *verts;
    Vector4 *norms;
    s32 remaining;
    s32 first_batch;
    s32 is_split;
    s32 need_flush;
    s32 avail;
    s32 space_14;
    s32 space_18;
    Vector4 prev_mid_v;
    Vector4 prev_mid_n;
    Vector4 mid_v;
    Vector4 mid_n;

    need_flush = 0;
    first_batch = 0;
    if (input->count < 2) {
        return;
    }

    step_norm = (input->flags & 1) ? 0 : 1;
    verts = input->verts;
    norms = input->norms;
    remaining = input->count;

    if (ctx->flag_1c != 0) {
        ctx->flag_1c = 0;
        need_flush = 1;
    }

    while (1) {
        s32 cur_strip_len;
        s32 copied;
        s32 i;
        u32 *qw;
        u8 *dst;

        is_split = 0; /* 001C1FBC delay slot of 001C1FB8: cleared every iteration */

        if (!need_flush) {
            space_14 = (0xdf - ctx->count_14) / 2;
            space_18 = (0xdf - ctx->count_18) / 6;
            avail = (space_18 < space_14) ? space_18 : space_14;
            if (avail < 4) {
                need_flush = 1;
            }
        }

        if (need_flush) {
            spr_vif_end_batch_c();

            if (ctx->count_14 != 0 || ctx->count_18 != 0) {
                /* terminate the packet: END tag */
                qw = spr_alloc_qw_zero(ctx);
                qw[3] = 0x17000000;
            }

            if (ctx->count_14 != 0 || ctx->count_18 != 0) {
                s32 qwc = ((s32)ctx->spr_ptr - (s32)ctx->spr_base) / 16;
                u32 madr = ctx->dma_madr;

                if (madr == 0) {
                    madr = gs_payload_cursor() & 0xcfffffff;
                    gs_payload_commit(qwc);
                } else {
                    ctx->dma_madr = madr + (qwc << 4);
                    ctx->dma_qwc -= qwc;
                }

                if (ctx->dma_active != 0) {
                    while ((*(volatile u32 *)0x1000E010 & 0x100) == 0) {
                    }
                    ctx->dma_active = 0;
                }

                FlushCache(0);

                *(volatile u32 *)0x1000D020 = qwc;
                *(volatile u32 *)0x1000D010 = madr;
                *(volatile u32 *)0x1000D080 = ctx->spr_base;
                *(volatile u8 *)0x1000E000 &= ~2;
                *(volatile u32 *)0x1000E010 = 0x100;
                rr_spr_dma_kick();

                ctx->dma_active = 1;
                ctx->buf_idx = 1 - ctx->buf_idx;
            } else {
                ctx->buf_idx = ctx->buf_idx;
            }
            ctx->spr_base = 0x70000000 + (ctx->buf_idx << 13);
            ctx->spr_ptr = (u8 *)ctx->spr_base;

            ctx->count_14 = 0;
            ctx->count_18 = 0;

            space_14 = (0xde - ctx->count_14) / 2;
            space_18 = (0xdf - ctx->count_18) / 6;
            avail = (space_18 < space_14) ? space_18 : space_14;

            qw = spr_alloc_qw_zero(ctx);
            qw[3] = 0x6c018000;
            qw = (u32 *)ctx->spr_ptr;
            ctx->spr_ptr += 0x10;
            ctx->tag_ptrs[0] = qw;
            ctx->count_14++;
            *(u128 *)qw = (u128){0, 0};
            need_flush = 0;
        }

        (*ctx->tag_ptrs[0])++;
        cur_strip_len = remaining + first_batch;

        if (avail < cur_strip_len) {
            Vector4 *v1 = &verts[avail - first_batch - 1];
            s32 norm_idx = (avail - first_batch - 1) * step_norm;
            Vector4 *n1 = &norms[norm_idx];

            vu0_midpoint(&mid_v, v1 - 1, v1);
            vu0_midpoint(&mid_n, n1 - step_norm, n1);

            is_split = 1;
            cur_strip_len = avail;
        }

        {
            u64 giftag_lo = (u64)(s64)cur_strip_len | ((u64)0x30024000 << 32);

            qw = spr_alloc_qw_zero(ctx);
            qw[3] = (ctx->count_14 | 0x8000) | 0x6c010000;

            qw = (u32 *)ctx->spr_ptr;
            ctx->spr_ptr += 0x10;
            ctx->tag_ptrs[1] = qw;
            *(u64 *)qw = giftag_lo;
            *(u64 *)(qw + 2) = 0x412;
        }

        ctx->count_14++;
        ctx->count_18 += cur_strip_len * 6 + 1;

        qw = spr_alloc_qw_zero(ctx);
        qw[3] = (cur_strip_len << 17) | (ctx->count_14 | 0x8000) | 0x6c000000;

        dst = ctx->spr_ptr;
        ctx->spr_ptr = dst + cur_strip_len * 32;

        if (first_batch != 0) {
            *(u128 *)dst = *(u128 *)&prev_mid_v;
            *(u128 *)(dst + 0x10) = *(u128 *)&prev_mid_n;
            dst += 0x20;
        }

        for (i = cur_strip_len - first_batch - is_split; i > 0; i--) {
            ps2_copy_qword((u32)dst, (u32)verts);
            ps2_copy_qword((u32)(dst + 0x10), (u32)norms);
            verts++;
            dst += 0x20;
            norms += step_norm;
        }

        if (is_split != 0) {
            *(u128 *)dst = *(u128 *)&mid_v;
            *(u128 *)(dst + 0x10) = *(u128 *)&mid_n;
        }

        copied = cur_strip_len - first_batch - is_split;
        remaining -= copied;
        ctx->count_14 += cur_strip_len * 2;

        if (remaining == 0) {
            break;
        }

        first_batch = 1;
        *(u128 *)&prev_mid_v = *(u128 *)&mid_v;
        *(u128 *)&prev_mid_n = *(u128 *)&mid_n;
    }
}
