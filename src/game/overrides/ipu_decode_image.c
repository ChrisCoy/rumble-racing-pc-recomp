/* Override of ps2-decomp/src/engine/video/ipu_decode_image.c (func_001A83A0).
 * Decodes a PS2 IPU IDEC intra-frame image (`ipum` header + 1-byte IPU_CTRL/DTD + MPEG-2 intra
 * macroblocks) into the IPU's RGB32 macroblock stream (bit-exact with PCSX2's IPU), allocates GS VRAM via gs_vram_alloc, and uploads it via
 * sceGsSetDefLoadImage / sceGsExecLoadImage so frontend loadscreens, bimg backgrounds, and UI
 * preview images render through the GS backend.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint64_t u64;
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;
typedef int32_t s32;
typedef int16_t s16;

typedef struct { int32_t val; int32_t len; } IpuVlc;
typedef struct { int32_t run; int32_t level; int32_t len; } IpuDct;
#include "../../../ps2-decomp/ps2tr/ipu_tables.h"

extern void *heap_alloc(u32 size, u32 type, u32 align);
extern void *gs_vram_alloc(void *heap, s32 size);
extern s32 sceGsSetDefLoadImage(void *pkt, s16 dbp, s16 dbw, s16 psm, s16 x, s16 y, s16 w, s16 h);
extern s32 sceGsExecLoadImage(void *pkt, const void *src_data);
extern u8 D_001F0260[];

struct TextureInfo {
    void *pixels;
    u32 flags;
    u32 width;
    u32 height;
    s32 blocks_x;
    s32 log2_width;
    s32 log2_height;
    float u_scale;
    float v_scale;
};

/* Integer IDCT of the IPU as PCSX2 models it (mpeg2dec: 11-bit W constants, row pass >> 8, column pass >> 17,
 * DC-only row shortcut), so the decoded macroblocks match the retail decode buffer bit for bit. */
#define IDCT_W1 2841
#define IDCT_W2 2676
#define IDCT_W3 2408
#define IDCT_W5 1609
#define IDCT_W6 1108
#define IDCT_W7 565

static inline void idct_butterfly(int *t0, int *t1, int w0, int w1, int d0, int d1) {
    int tmp = w0 * (d0 + d1);
    *t0 = tmp + (w1 - w0) * d1;
    *t1 = tmp - (w1 + w0) * d0;
}

static void ipu_idct_8x8(s16 *block) {
    for (int i = 0; i < 8; i++) {
        s16 *r = block + 8 * i;
        if (!(r[1] | r[2] | r[3] | r[4] | r[5] | r[6] | r[7])) {
            s16 dc = (s16)(u16)(r[0] << 3);
            for (int k = 0; k < 8; k++) r[k] = dc;
            continue;
        }
        int a0, a1, a2, a3, b0, b1, b2, b3, t0, t1, t2, t3;
        {
            const int d0 = (r[0] << 11) + 128, d1 = r[1], d2 = r[2] << 11, d3 = r[3];
            t0 = d0 + d2; t1 = d0 - d2;
            idct_butterfly(&t2, &t3, IDCT_W6, IDCT_W2, d3, d1);
            a0 = t0 + t2; a1 = t1 + t3; a2 = t1 - t3; a3 = t0 - t2;
        }
        {
            const int d0 = r[4], d1 = r[5], d2 = r[6], d3 = r[7];
            idct_butterfly(&t0, &t1, IDCT_W7, IDCT_W1, d3, d0);
            idct_butterfly(&t2, &t3, IDCT_W3, IDCT_W5, d1, d2);
            b0 = t0 + t2; b3 = t1 + t3;
            t0 -= t2; t1 -= t3;
            b1 = ((t0 + t1) * 181) >> 8;
            b2 = ((t0 - t1) * 181) >> 8;
        }
        r[0] = (s16)((a0 + b0) >> 8); r[1] = (s16)((a1 + b1) >> 8);
        r[2] = (s16)((a2 + b2) >> 8); r[3] = (s16)((a3 + b3) >> 8);
        r[4] = (s16)((a3 - b3) >> 8); r[5] = (s16)((a2 - b2) >> 8);
        r[6] = (s16)((a1 - b1) >> 8); r[7] = (s16)((a0 - b0) >> 8);
    }
    for (int i = 0; i < 8; i++) {
        s16 *c = block + i;
        int a0, a1, a2, a3, b0, b1, b2, b3, t0, t1, t2, t3;
        {
            const int d0 = (c[0] << 11) + 65536, d1 = c[8], d2 = c[16] << 11, d3 = c[24];
            t0 = d0 + d2; t1 = d0 - d2;
            idct_butterfly(&t2, &t3, IDCT_W6, IDCT_W2, d3, d1);
            a0 = t0 + t2; a1 = t1 + t3; a2 = t1 - t3; a3 = t0 - t2;
        }
        {
            const int d0 = c[32], d1 = c[40], d2 = c[48], d3 = c[56];
            idct_butterfly(&t0, &t1, IDCT_W7, IDCT_W1, d3, d0);
            idct_butterfly(&t2, &t3, IDCT_W3, IDCT_W5, d1, d2);
            b0 = t0 + t2; b3 = t1 + t3;
            t0 = (t0 - t2) >> 8; t1 = (t1 - t3) >> 8;
            b1 = (t0 + t1) * 181; b2 = (t0 - t1) * 181;
        }
        c[0] = (s16)((a0 + b0) >> 17); c[8] = (s16)((a1 + b1) >> 17);
        c[16] = (s16)((a2 + b2) >> 17); c[24] = (s16)((a3 + b3) >> 17);
        c[32] = (s16)((a3 - b3) >> 17); c[40] = (s16)((a2 - b2) >> 17);
        c[48] = (s16)((a1 - b1) >> 17); c[56] = (s16)((a0 - b0) >> 17);
    }
}

typedef struct {
    const u8 *data;
    size_t len;
    size_t bit;
    u32 ctrl;
    int32_t dc_pred[3];
    int err;
} IpuBitReader;

static inline uint32_t br_peek(IpuBitReader *br, int n) {
    uint32_t v = 0;
    size_t b = br->bit;
    for (int i = 0; i < n; ++i) {
        size_t idx = (b + (size_t)i) >> 3;
        uint32_t bit_val = (idx < br->len) ? ((br->data[idx] >> (7 - ((b + (size_t)i) & 7))) & 1u) : 0u;
        v = (v << 1) | bit_val;
    }
    return v;
}

static inline uint32_t br_get(IpuBitReader *br, int n) {
    uint32_t v = br_peek(br, n);
    br->bit += (size_t)n;
    return v;
}

static inline int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static int32_t decode_dc_diff(IpuBitReader *br, int chroma) {
    uint32_t c = br_peek(br, 5);
    IpuVlc e;
    if (!chroma) e = (c < 31) ? DClumtab0[c] : DClumtab1[br_peek(br, 9) - 0x1F0];
    else         e = (c < 31) ? DCchromtab0[c] : DCchromtab1[br_peek(br, 10) - 0x3E0];
    if (e.val < 0 || e.len <= 0) { br->err = 10; return 0; }
    br->bit += (size_t)e.len;
    if (e.val == 0) return 0;
    int32_t d = (int32_t)br_get(br, e.val);
    if (!(d & (1 << (e.val - 1)))) d -= (1 << e.val) - 1;
    return d;
}

static IpuDct decode_dct_tab(IpuBitReader *br, int b15) {
    uint32_t code = br_peek(br, 16);
    if (code >= 16384 && !b15) return DCTtabnext[(code >> 12) - 4];
    if (code >= 1024) return (b15 ? DCTtab0a : DCTtab0)[(code >> 8) - 4];
    if (code >= 512)  return (b15 ? DCTtab1a : DCTtab1)[(code >> 6) - 8];
    if (code >= 256)  return DCTtab2[(code >> 4) - 16];
    if (code >= 128)  return DCTtab3[(code >> 3) - 16];
    if (code >= 64)   return DCTtab4[(code >> 2) - 16];
    if (code >= 32)   return DCTtab5[(code >> 1) - 16];
    if (code >= 16)   return DCTtab6[code - 16];
    br->err = 20;
    IpuDct bad = {64, 0, 1};
    return bad;
}

/* IDEC intra block as PCSX2's get_intra_block: the intra matrix is the one sceIpuInit loads with SETIQ
 * (64 bytes at 0x001DBEE0), indexed by scan position; escape levels are dequantised signed (arithmetic shift);
 * SATURATE to [-2048, 2047]; no MPEG-2 mismatch control. */
extern u8 D_001DBEE0[];

static inline int32_t ipu_saturate(int32_t v) {
    return ((u32)(v + 2048) > 4095u) ? ((v >> 31) ^ 2047) : v;
}

static void decode_intra_block(IpuBitReader *br, int comp, int32_t qscale, s16 *blk) {
    int mpeg1 = (br->ctrl & (1u << 23)) != 0;
    int idp = (int)((br->ctrl >> 16) & 3u);
    const int32_t *scan = ((br->ctrl & (1u << 20)) && !mpeg1) ? IPU_ALTERNATE : IPU_ZIGZAG;
    int b15 = ((br->ctrl & (1u << 21)) && !mpeg1) ? 1 : 0;
    const u8 *iq = D_001DBEE0;

    memset(blk, 0, 64 * sizeof(s16));
    int cc = (comp < 4) ? 0 : (comp - 3);
    br->dc_pred[cc] += decode_dc_diff(br, cc != 0);
    if (br->err) return;
    blk[0] = (s16)(br->dc_pred[cc] << (3 - idp));

    for (int i = 1;; i++) {
        if (br_peek(br, 16) < 16) return;   /* PCSX2: invalid code ends the block */
        IpuDct t = decode_dct_tab(br, b15);
        if (br->err) return;
        br->bit += (size_t)t.len;
        if (t.run == 64) return;
        i += (t.run == 65) ? (int)br_get(br, 6) : t.run;
        if (i >= 64) return;
        /* IDCT input order of ipu_idct_8x8 (mpeg2dec): row coefficients 0 2 4 6 1 3 5 7 -> permuted position */
        int j = ((scan[i] & 0x36) >> 1) | ((scan[i] & 0x09) << 2);
        int32_t val;
        if (t.run == 65) {
            if (!mpeg1) {
                val = (int32_t)br_get(br, 12);
                if (val & 0x800) val -= 0x1000;
                val = (val * qscale * iq[i]) >> 4;
            } else {
                val = (int32_t)br_get(br, 8);
                if (val & 0x80) val -= 0x100;
                if (!(val & 0x7F)) val = (int32_t)br_get(br, 8) + 2 * val;
                val = (val * qscale * iq[i]) >> 4;
                val = (val + ~(val >> 31)) | 1;
            }
        } else {
            val = (t.level * qscale * iq[i]) >> 4;
            if (mpeg1) val = (val - 1) | 1;
            if (br_get(br, 1)) val = -val;
        }
        blk[j] = (s16)ipu_saturate(val);
    }
}

static int decode_mbai(IpuBitReader *br) {
    int inc = 0;
    for (;;) {
        if (br_peek(br, 1)) { br->bit += 1; return inc + 1; }
        uint32_t c = br_peek(br, 11);
        if (c == 0x00Fu) { br->bit += 11; continue; } /* stuffing */
        if (c == 0x008u) { br->bit += 11; inc += 33; continue; } /* escape */
        IpuVlc e;
        if (c >= 128) e = MBAtab1[(c >> 6) - 16];
        else if (c >= 24) e = MBAtab2[c - 24];
        else { br->err = 1; return 0; }
        if (e.val < 0 || e.len <= 0) { br->err = 10; return 0; }
        br->bit += (size_t)e.len;
        return inc + e.val;
    }
}

/* IDEC to the IPU's RGB32 output stream: one 16x16 macroblock (0x400 bytes, rows of 16 RGBA pixels) after the
 * other, = what ipu_dma_from_ipu_start lands in the retail decode buffer. */
static int ipu_decode_idec_mbs(const u8 *src, size_t src_len, u32 width, u32 height, u8 *dst_mbs, int *out_err) {
    if (out_err) *out_err = 0;
    if (src_len <= 0x11) return 0;

    u8 ipu_status = src[0x10];
    u32 ctrl = (u32)(ipu_status & ~4u) << 16;
    int dtd = (ipu_status >> 2) & 1;
    int mpeg1 = (ctrl & (1u << 23)) != 0;
    int idp = (int)((ctrl >> 16) & 3u);
    int qst = (ctrl & (1u << 22)) != 0;

    IpuBitReader br;
    br.data = src + 0x11;
    br.len = src_len - 0x11;
    br.bit = 0;
    br.ctrl = ctrl;
    br.err = 0;
    for (int i = 0; i < 3; ++i) br.dc_pred[i] = 1 << (7 + (mpeg1 ? 0 : idp));

    u32 mb_w = width >> 4;
    u32 mb_h = height >> 4;
    u32 total_mbs = mb_w * mb_h;
    /* PCSX2 ipuIDEC: quantizer_scale = the command's QSC as is (ipu_decode_image sends QSC 1); only a
     * macroblock quantiser_scale_code maps it (non-linear table or code << 1). */
    int32_t qscale = 1;
    int mbs_done = 0;

    for (u32 mb = 0; mb < total_mbs && !br.err; ++mb) {
        if ((br.bit >> 3) >= br.len) break;
        if (br_peek(&br, 23) == 0) {
            /* Slice boundary / end of slice: align to byte, check for 0x000001XX slice start code */
            br.bit = (br.bit + 7u) & ~7u;
            while ((br.bit >> 3) + 4 <= br.len && br_peek(&br, 24) != 1u) {
                br.bit += 8u;
            }
            if ((br.bit >> 3) + 4 > br.len) break;
            br.bit += 24u;
            uint32_t sc = br_get(&br, 8);
            if (sc < 0x01u || sc > 0xAFu) break;
            int32_t code = (int32_t)br_get(&br, 5);
            qscale = qst ? IPU_NONLINEAR_Q[code & 31] : (code << 1);
            while (br_get(&br, 1)) br_get(&br, 8);
            for (int i = 0; i < 3; ++i) br.dc_pred[i] = 1 << (7 + (mpeg1 ? 0 : idp));
        }

        /* PS2 IPU IDEC: mb==0 starts directly with macroblock_type; mb>0 has MBAI first. */
        if (mb > 0) {
            int inc = decode_mbai(&br);
            if (br.err) break;
            if (inc > 1)   /* skipped macroblocks reset the DC predictors (PCSX2: mbaCount != 0) */
                for (int i = 0; i < 3; ++i) br.dc_pred[i] = 1 << (7 + (mpeg1 ? 0 : idp));
        }
        int has_quant = 0;
        if (br_peek(&br, 1)) {
            br.bit += 1;
        } else if (br_peek(&br, 2) == 1) {
            br.bit += 2;
            has_quant = 1;
        } else {
            br.err = 50;
            break;
        }

        int dt = dtd ? (int)br_get(&br, 1) : 0;
        if (has_quant) {
            int32_t code = (int32_t)br_get(&br, 5);
            qscale = qst ? IPU_NONLINEAR_Q[code & 31] : (code << 1);
        }

        int32_t y_mb[16][16];
        int32_t cb[64], cr[64];
        for (int comp = 0; comp < 6 && !br.err; ++comp) {
            s16 blk[64];
            int32_t pix[64];
            decode_intra_block(&br, comp, qscale, blk);
            if (br.err) break;
            ipu_idct_8x8(blk);
            for (int k = 0; k < 64; ++k) pix[k] = clamp_i32(blk[k], 0, 255);
            if (comp < 4) {
                int x0 = 8 * (comp & 1);
                for (int r = 0; r < 8; ++r) {
                    int row = dt ? (2 * r + (comp >> 1)) : (r + 8 * (comp >> 1));
                    for (int k = 0; k < 8; ++k) y_mb[row][x0 + k] = pix[8 * r + k];
                }
            } else {
                memcpy(comp == 4 ? cb : cr, pix, sizeof(pix));
            }
        }
        if (br.err) break;

        /* CSC as PCSX2 yuv2rgb_reference (6-bit fixed point, (x + 1) >> 1); TH0 = TH1 = 0 (sceIpuInit SETTH), so
         * alpha is always 0x80; IDEC SGN = 0. */
        u8 *dmb = dst_mbs + (size_t)mb * 0x400u;
        for (u32 py = 0; py < 16u; ++py) {
            for (u32 px = 0; px < 16u; ++px) {
                int32_t yy = y_mb[py][px];
                int ci = (int)((py >> 1) * 8u + (px >> 1));
                int32_t ucb = cb[ci] - 128, vcr = cr[ci] - 128;
                int32_t lum = (0x95 * (yy > 16 ? yy - 16 : 0)) >> 6;
                int32_t rcr = (0xCC * vcr) >> 6, gcr = (-0x68 * vcr) >> 6;
                int32_t gcb = (-0x32 * ucb) >> 6, bcb = (0x102 * ucb) >> 6;
                u8 *o = dmb + (py * 16u + px) * 4u;
                o[0] = (u8)clamp_i32((lum + rcr + 1) >> 1, 0, 255);
                o[1] = (u8)clamp_i32((lum + gcr + gcb + 1) >> 1, 0, 255);
                o[2] = (u8)clamp_i32((lum + bcb + 1) >> 1, 0, 255);
                o[3] = 0x80u;
            }
        }
        mbs_done++;
    }
    if (out_err) *out_err = br.err;
    if (br.err && getenv("RR_GS_TRACE")) {
        fprintf(stderr, "[ipu-err] mb=%d bit=%zu/%zu peek24=0x%06x\n",
                mbs_done, br.bit, br.len * 8, br_peek(&br, 24));
    }
    return mbs_done;
}

static s32 ceil_log2(u32 v) {
    s32 l = 0;
    while ((1u << l) < v) l++;
    return l;
}

extern void heap_free(void *ptr);
extern void ipu_img_alloc_buffers(void);
extern void ipu_img_free_buffers(void);
extern void fmv_dma_build_frame(void *ctx, u32 buf, u32 dbp, s32 width, s32 height, u8 mode);
extern u32 *D_001ECE10;   /* IpuDecoderCtx: +0 src-chain tag buffer (0x810), +4 FmvDmaCtx */

/* ipu_build_src_chain (0x001A7F90): toIPU REF/REFE tags over the bitstream, written through the uncached alias
 * on the EE (same RAM; the identity arena has no 0x20000000 mirror). */
static void ipu_src_chain_build(u32 tag_buf, u32 data_addr, s32 size) {
    u64 addr = data_addr & 0x0FFFFFFFu;
    u32 p = tag_buf & 0x0FFFFFFFu;
    while (size > 0) {
        s32 chunk = size <= 0xFFFF0 ? size : 0xFFFF0;
        *(u64 *)(uintptr_t)(p + 8) = 0;
        size -= chunk;
        *(u64 *)(uintptr_t)p = (addr << 32) | (u64)(u32)((chunk + 15) / 16) | (size == 0 ? 0u : 3u);
        addr += (u64)chunk;
        p += 16;
    }
}

/* Same heap traffic and EE-visible buffers as retail (src-chain + FMV DMA tag/packet buffers, the IDEC decode
 * buffer filled in IPU output order, GIF upload chain built by fmv_dma_build_frame, all freed again); only the
 * IPU and the DMA kick are host work: the decoded buffer goes to GS VRAM via sceGsExecLoadImage. */
struct TextureInfo *ipu_decode_image(u8 *src, u32 param_2) {
    if (!src) return 0;

    ipu_img_alloc_buffers();
    struct TextureInfo *t = (struct TextureInfo *)heap_alloc(0x24, 2, 0x10);

    u32 w = *(u16 *)(src + 8);
    u32 h = *(u16 *)(src + 10);
    s32 num_blocks = (s32)(w >> 4) * (s32)(h >> 4);
    u8 *decode_buf = (u8 *)heap_alloc((u32)num_blocks * 0x400u, 1, 0x40);

    ipu_src_chain_build(*D_001ECE10, (u32)(uintptr_t)(src + 0x10), (s32)param_2);

    size_t src_len = param_2 ? (size_t)param_2 : ((size_t)(*(u32 *)(src + 4)) + 8u);
    int dec_err = 0, mbs = 0;
    if (decode_buf && num_blocks > 0) mbs = ipu_decode_idec_mbs(src, src_len, w, h, decode_buf, &dec_err);

    s32 log2_w = ceil_log2(w);
    s32 log2_h = ceil_log2(h);
    t->width = w;
    t->height = h;
    t->flags = 0;
    t->log2_width = log2_w;
    t->log2_height = log2_h;
    t->blocks_x = ((1 << log2_w) + 0x3F) >> 6;
    s32 alloc_size = ((1 << log2_w) * (1 << log2_h) * 4) >> 8;
    t->pixels = gs_vram_alloc(D_001F0260, alloc_size);
    t->u_scale = (float)w / (float)(1 << log2_w);
    t->v_scale = (float)h / (float)(1 << log2_h);

    fmv_dma_build_frame(D_001ECE10 + 1, (u32)(uintptr_t)decode_buf, (u32)(uintptr_t)t->pixels, (s32)w, (s32)h, 1);

    /* fmv_dma_kick (0x001A7EB0): its RAM effect = the last tag becomes REFE (id bits cleared); the GIF chain itself
     * is host work: the 16x16 macroblocks -> one raster image upload */
    {
        s32 *fmv = (s32 *)(D_001ECE10 + 1);   /* FmvDmaCtx: tag_count, tag_buf */
        if (fmv[1] && fmv[0] > 0) *(u64 *)(uintptr_t)((u32)fmv[1] + ((u32)fmv[0] << 4) - 0x10u) &= 0xFFFFFFFF8FFFFFFFull;
    }
    u32 mb_w = w >> 4;
    if (decode_buf && num_blocks > 0) {
        u8 *rgba = (u8 *)malloc((size_t)num_blocks * 0x400u);
        if (rgba) {
            for (s32 mb = 0; mb < num_blocks; ++mb) {
                u32 mx = ((u32)mb % mb_w) * 16u, my = ((u32)mb / mb_w) * 16u;
                for (u32 py = 0; py < 16u; ++py)
                    memcpy(rgba + ((size_t)(my + py) * (mb_w * 16u) + mx) * 4u, decode_buf + (size_t)mb * 0x400u + py * 64u, 64u);
            }
            if (getenv("RR_GS_TRACE")) {
                fprintf(stderr, "[ipu] %ux%u status=0x%02x mbs=%d/%d err=%d dbp=0x%x pix0=%02x%02x%02x%02x\n",
                        w, h, src[0x10], mbs, num_blocks, dec_err, (unsigned)(uintptr_t)t->pixels,
                        rgba[0], rgba[1], rgba[2], rgba[3]);
            }
            u32 load_pkt[16];
            sceGsSetDefLoadImage(load_pkt, (s16)(uintptr_t)t->pixels, (s16)t->blocks_x, 0, 0, 0, (s16)(mb_w * 16u),
                                 (s16)((h >> 4) * 16u));
            sceGsExecLoadImage(load_pkt, rgba);
            free(rgba);
        }
    }

    ipu_img_free_buffers();
    heap_free(decode_buf);
    return t;
}
