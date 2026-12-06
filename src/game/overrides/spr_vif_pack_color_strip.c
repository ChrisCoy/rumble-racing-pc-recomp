/* @orig func_001C0F60 0x001C0F60 */
#include "ps2types.h"
extern void rr_spr_dma_kick(void);

/*
 * Callee declarations
 */
extern u32 gs_payload_cursor(void);
extern void gs_payload_commit(u32);
extern void spr_vif_set_gif_eop(void);
extern void FlushCache(s32 mode);

/*
 * Global context pointer
 */
extern u32 *D_001ED950; // -0x3da0($gp)

/*
 * DMAC registers
 */
#define REG_DMAC_CTRL              (*(volatile u8  *)0x1000E000)
#define REG_DMAC_STAT              (*(volatile u32 *)0x1000E010)
#define REG_DMAC_8_SPR_FROM_CHCR   (*(volatile u32 *)0x1000D000)
#define REG_DMAC_8_SPR_FROM_MADR   (*(volatile u32 *)0x1000D010)
#define REG_DMAC_8_SPR_FROM_QWC    (*(volatile u32 *)0x1000D020)
#define REG_DMAC_8_SPR_FROM_SADR   (*(volatile u32 *)0x1000D080)

/*
 * func_001C0F60
 * Batches and packets geometry / vertex strip data into DMA/GIF buffers.
 */
void spr_vif_pack_color_strip(u32 *param_1)
{
    s32 count = (s32)param_1[0];
    u32 *ctx;
    u32 stride1, stride2;
    u8 *src_v, *src_c;
    u32 *batch_header_ptr;
    u32 batch_len;
    u32 step1_offset, step2_offset;
    u32 need_flush;

    if (count < 3) {
        return;
    }

    ctx = (u32 *)*(u32 **)((u8 *)&D_001ED950); // lw $s1, -0x3da0($gp)
    stride1 = param_1[1];
    stride2 = param_1[3];
    src_v = (u8 *)(param_1[5] + (param_1[2] << 4));
    src_c = (u8 *)(param_1[6] + (param_1[4] << 2));

    batch_header_ptr = ctx + 10; // 0x28($s1)

    need_flush = *(u8 *)((u8 *)ctx + 0x1c);
    if (need_flush != 0) {
        *(u8 *)((u8 *)ctx + 0x1c) = 0;
        need_flush = 1;
    }

    step1_offset = stride1 << 4;
    step2_offset = stride2 << 2;

    while (1) {
        if (!need_flush) {
            s32 lim1 = (0xdf - (s32)ctx[5]) / 3;
            s32 lim2 = (0xdf - (s32)ctx[6]) / 3;
            batch_len = (lim1 < lim2) ? lim1 : lim2;
            batch_len &= ~3;
            if ((s32)batch_len < 3) {
                need_flush = 1;
            }
        }

        if (need_flush) {
            spr_vif_set_gif_eop();

            if (ctx[5] != 0 || ctx[6] != 0) {
                u128 *p = (u128 *)ctx[2];
                ctx[2] += 0x10;
                *p = (u128){0, 0};
                ((u32 *)p)[3] = 0x17000000;
            }

            if (ctx[5] != 0 || ctx[6] != 0) {
                s32 qwc = (s32)(ctx[2] - ctx[1]);
                if (qwc < 0) {
                    qwc += 0xf;
                }
                qwc >>= 4;

                u32 madr = ctx[8];
                if (madr == 0) {
                    /* original leaves qwc in $a0; callee ignores it. NOTE: ctx[8] is NOT updated here. */
                    madr = gs_payload_cursor() & 0xcfffffff;
                    gs_payload_commit(qwc);
                } else {
                    ctx[8] = madr + (qwc << 4);
                    ctx[9] -= qwc;
                }

                if (*(u8 *)((u8 *)ctx + 0x1d) != 0) {
                    while ((REG_DMAC_STAT & 0x100) == 0) {
                        /* wait for DMA channel */
                    }
                    *(u8 *)((u8 *)ctx + 0x1d) = 0;
                }

                FlushCache(0); // FlushCache

                REG_DMAC_8_SPR_FROM_QWC = qwc;
                REG_DMAC_8_SPR_FROM_MADR = madr;
                REG_DMAC_8_SPR_FROM_SADR = ctx[1];
                REG_DMAC_CTRL = (REG_DMAC_CTRL & ~2);
                REG_DMAC_STAT = 0x100;
                rr_spr_dma_kick();

                *(u8 *)((u8 *)ctx + 0x1d) = 1;

                ctx[0] = 1 - ctx[0];
                ctx[1] = 0x70000000 + (ctx[0] << 13);
                ctx[2] = ctx[1];
            } else {
                ctx[1] = 0x70000000 + (ctx[0] << 13);
                ctx[2] = ctx[1];
            }

            ctx[5] = 0;
            ctx[6] = 0;

            {
                s32 lim1 = (0xde - (s32)ctx[5]) / 3;
                s32 lim2 = (0xdf - (s32)ctx[6]) / 3;
                batch_len = (lim1 < lim2) ? lim1 : lim2;
                batch_len &= ~3;
            }

            {
                u128 *p = (u128 *)ctx[2];
                ctx[2] += 0x10;
                *p = (u128){0, 0};
                ((u32 *)p)[3] = 0x6c018000;
            }

            {
                u32 *p = (u32 *)ctx[2];
                ctx[2] += 0x10;
                *batch_header_ptr = (u32)p;
                ctx[5]++;
                *(u128 *)p = (u128){0, 0};
            }

            need_flush = 0;
        }

        (*(u32 *)*batch_header_ptr)++;

        if (count < (s32)batch_len) {
            batch_len = count;
        }

        {
            u128 *p = (u128 *)ctx[2];
            ctx[2] += 0x10;
            *p = (u128){0, 0};
            ((u32 *)p)[3] = 0x6c018000 | ctx[5];
        }

        {
            u64 *p = (u64 *)ctx[2];
            ctx[2] += 0x10;
            ctx[11] = (u32)p;
            p[0] = (u64)(u32)batch_len | 0x3002400000000000ULL;
            p[1] = 0x412;
        }

        ctx[5]++;
        ctx[6] += batch_len * 3 + 1;

        {
            u128 *p = (u128 *)ctx[2];
            ctx[2] += 0x10;
            *p = (u128){0, 0};
            ((u32 *)p)[3] = 0x6c008000 | (batch_len << 16) | ctx[5];
        }

        {
            u128 *dst = (u128 *)ctx[2];
            u8 *src = src_v;
            s32 n = (s32)batch_len >> 1;

            ctx[2] += batch_len << 4;

            while (n > 0) {
                ps2_copy_qword((u32)&dst[0], (u32)src);
                ps2_copy_qword((u32)&dst[1], (u32)(src + 0x10));
                dst += 2;
                src += 0x10 + step1_offset;   /* pairs overlap: next pair starts 0x10 (+stride) on */
                n--;
            }
        }

        {
            s32 advance = ((s32)(batch_len - 2)) >> 1;
            u32 step = (stride1 + 1) << 4;
            src_v += advance * step;
        }

        ctx[5] += batch_len;
        ctx[5] += batch_len;   /* original adds the count twice before the 0x6e tag */

        {
            u128 *p = (u128 *)ctx[2];
            ctx[2] += 0x10;
            *p = (u128){0, 0};
            ((u32 *)p)[3] = 0x6e00c000 | (batch_len << 16) | ctx[5];
        }

        {
            s32 qwords = (s32)batch_len >> 2;
            if ((s32)batch_len < 0) {
                qwords = (s32)(batch_len + 3) >> 2;
            }
            qwords++;

            u8 *dst_c = (u8 *)ctx[2];
            ctx[2] += qwords << 4;

            *(u128 *)(dst_c + ((qwords - 1) << 4)) = (u128){0, 0};

            u8 *src = src_c;
            u32 rem = batch_len;

            if (stride2 == 1) {
                s32 n = (s32)batch_len >> 2;
                while (n > 0) {
                    ps2_copy_qword((u32)dst_c, (u32)src);
                    dst_c += 0x10;
                    src += 0x10;
                    n--;
                }
                rem = batch_len - (((s32)batch_len >> 2) << 2);
            }

            {
                s32 n = (s32)rem >> 1;
                while (n > 0) {
                    ((u32 *)dst_c)[0] = ((u32 *)src)[0];
                    ((u32 *)dst_c)[1] = ((u32 *)src)[1];
                    dst_c += 8;
                    src += 4 + step2_offset;   /* overlapping pairs */
                    n--;
                }
            }

            {
                s32 advance = ((s32)(batch_len - 2)) >> 1;
                u32 step = (stride2 + 1) << 2;
                src_c += advance * step;
            }

            u8 *tag_ptr = (u8 *)ctx[2] - (qwords << 4);
            tag_ptr[2] &= 0xfe;
            tag_ptr[6] &= 0xfe;
        }

        ctx[5] += batch_len;
        count -= batch_len;

        if (count == 0) {
            break;
        }

        count += 2;
    }
}
