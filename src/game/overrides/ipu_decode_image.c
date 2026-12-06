/* Override of ps2-decomp/src/engine/video/ipu_decode_image.c (func_001A83A0).
 * Decodes a PS2 IPU IDEC intra-frame image (`ipum` header + 1-byte IPU_CTRL/DTD + MPEG-2 intra
 * macroblocks) into RGBA32, allocates GS VRAM via gs_vram_alloc, and uploads it via
 * sceGsSetDefLoadImage / sceGsExecLoadImage so frontend loadscreens, bimg backgrounds, and UI
 * preview images render through the GS backend.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static double g_idct_c[8][8];
static int g_idct_ready = 0;

static void idct_init(void) {
    if (g_idct_ready) return;
    const double pi = 3.14159265358979323846;
    for (int x = 0; x < 8; ++x) {
        for (int u = 0; u < 8; ++u) {
            double cu = (u == 0) ? (1.0 / sqrt(2.0)) : 1.0;
            g_idct_c[x][u] = 0.5 * cu * cos(((2.0 * x + 1.0) * u * pi) / 16.0);
        }
    }
    g_idct_ready = 1;
}

static void ipu_idct_8x8(const int32_t *blk, int32_t *out) {
    double tmp[64];
    memset(tmp, 0, sizeof(tmp));
    for (int v = 0; v < 8; ++v) {
        const int32_t *row = blk + v * 8;
        int any = 0;
        for (int u = 0; u < 8; ++u) {
            if (row[u]) { any = 1; break; }
        }
        if (!any) continue;
        for (int x = 0; x < 8; ++x) {
            double s = 0.0;
            for (int u = 0; u < 8; ++u) {
                if (row[u]) s += g_idct_c[x][u] * (double)row[u];
            }
            tmp[v * 8 + x] = s;
        }
    }
    for (int x = 0; x < 8; ++x) {
        for (int y = 0; y < 8; ++y) {
            double s = 0.0;
            for (int v = 0; v < 8; ++v) {
                s += g_idct_c[y][v] * tmp[v * 8 + x];
            }
            out[y * 8 + x] = (int32_t)floor(s + 0.5);
        }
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

static void decode_intra_block(IpuBitReader *br, int comp, int32_t qscale, int32_t *blk) {
    int mpeg1 = (br->ctrl & (1u << 23)) != 0;
    int idp = (int)((br->ctrl >> 16) & 3u);
    const int32_t *scan = ((br->ctrl & (1u << 20)) && !mpeg1) ? IPU_ALTERNATE : IPU_ZIGZAG;
    int b15 = ((br->ctrl & (1u << 21)) && !mpeg1) ? 1 : 0;
    const int32_t *w = IPU_DEFAULT_INTRA;

    memset(blk, 0, 64 * sizeof(int32_t));
    int cc = (comp < 4) ? 0 : (comp - 3);
    br->dc_pred[cc] += decode_dc_diff(br, cc != 0);
    if (br->err) return;
    blk[0] = br->dc_pred[cc] * (1 << (3 - (mpeg1 ? 0 : idp)));

    int i = 1;
    while (!br->err) {
        IpuDct t = decode_dct_tab(br, b15);
        if (br->err) return;
        br->bit += (size_t)t.len;
        if (t.run == 64) break;
        int32_t val;
        int sign;
        if (t.run == 65) {
            i += (int)br_get(br, 6);
            if (mpeg1) {
                val = (int32_t)br_get(br, 8);
                if (val == 0) val = (int32_t)br_get(br, 8);
                else if (val == 128) val = (int32_t)br_get(br, 8) - 256;
                else if (val > 128) val -= 256;
            } else {
                val = (int32_t)br_get(br, 12);
                if (!(val & 2047)) { br->err = 30; return; }
                if (val >= 2048) val -= 4096;
            }
            sign = val < 0;
            if (val < 0) val = -val;
        } else {
            i += t.run;
            val = t.level;
            sign = br_get(br, 1) != 0;
        }
        if (i >= 64) { br->err = 40; return; }
        int j = scan[i];
        if (mpeg1) {
            val = (val * qscale * w[j]) >> 3;
            if (val) val = (val - 1) | 1;
        } else {
            val = (val * qscale * w[j]) >> 4;
        }
        blk[j] = sign ? -val : val;
        i += 1;
    }

    if (!mpeg1) {
        int32_t s = 0;
        for (int k = 0; k < 64; ++k) {
            blk[k] = clamp_i32(blk[k], -2048, 2047);
            s += blk[k];
        }
        if (!(s & 1)) blk[63] ^= 1;
    } else {
        for (int k = 0; k < 64; ++k) blk[k] = clamp_i32(blk[k], -2048, 2047);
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

static int ipu_decode_idec_rgba(const u8 *src, size_t src_len, u32 width, u32 height, u8 *dst_rgba, int *out_err) {
    idct_init();
    memset(dst_rgba, 0, (size_t)width * (size_t)height * 4u);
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
    int32_t qsc = 1;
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
            qsc = (int32_t)br_get(&br, 5);
            while (br_get(&br, 1)) br_get(&br, 8);
            for (int i = 0; i < 3; ++i) br.dc_pred[i] = 1 << (7 + (mpeg1 ? 0 : idp));
        }

        /* PS2 IPU IDEC: mb==0 starts directly with macroblock_type; mb>0 has MBAI first. */
        if (mb > 0) {
            (void)decode_mbai(&br);
            if (br.err) break;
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
        if (has_quant) qsc = (int32_t)br_get(&br, 5);
        int32_t qscale = mpeg1 ? qsc : (qst ? IPU_NONLINEAR_Q[qsc & 31] : (qsc << 1));

        int32_t y_mb[16][16];
        int32_t cb[64], cr[64];
        for (int comp = 0; comp < 6 && !br.err; ++comp) {
            int32_t blk[64], pix[64];
            decode_intra_block(&br, comp, qscale, blk);
            if (br.err) break;
            ipu_idct_8x8(blk, pix);
            for (int k = 0; k < 64; ++k) pix[k] = clamp_i32(pix[k], 0, 255);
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

        u32 mx = (mb % mb_w) * 16u;
        u32 my = (mb / mb_w) * 16u;
        for (u32 py = 0; py < 16u; ++py) {
            u8 *drow = dst_rgba + ((size_t)(my + py) * width + mx) * 4u;
            for (u32 px = 0; px < 16u; ++px) {
                int32_t yy = y_mb[py][px];
                int ci = (int)((py >> 1) * 8u + (px >> 1));
                double u = (double)(cb[ci] - 128);
                double w = (double)(cr[ci] - 128);
                double lum = 1.164 * (double)(yy > 16 ? (yy - 16) : 0);
                int32_t r = clamp_i32((int32_t)(lum + 1.596 * w), 0, 255);
                int32_t g = clamp_i32((int32_t)(lum - 0.391 * u - 0.813 * w), 0, 255);
                int32_t b = clamp_i32((int32_t)(lum + 2.018 * u), 0, 255);
                drow[px * 4u + 0u] = (u8)r;
                drow[px * 4u + 1u] = (u8)g;
                drow[px * 4u + 2u] = (u8)b;
                drow[px * 4u + 3u] = 0x80u; /* PS2 opaque alpha */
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

struct TextureInfo *ipu_decode_image(u8 *src, u32 param_2) {
    if (!src) return 0;
    struct TextureInfo *t = (struct TextureInfo *)heap_alloc(0x24, 2, 0x10);
    if (!t) return 0;

    u32 w = *(u16 *)(src + 8);
    u32 h = *(u16 *)(src + 10);
    s32 log2_w = ceil_log2(w);
    s32 log2_h = ceil_log2(h);
    s32 blocks_x = ((1 << log2_w) + 0x3F) >> 6;
    s32 alloc_size = ((1 << log2_w) * (1 << log2_h) * 4) >> 8;

    t->width = w;
    t->height = h;
    t->flags = 0;
    t->log2_width = log2_w;
    t->log2_height = log2_h;
    t->blocks_x = blocks_x;
    t->pixels = gs_vram_alloc(D_001F0260, alloc_size);
    t->u_scale = (float)w / (float)(1 << log2_w);
    t->v_scale = (float)h / (float)(1 << log2_h);

    size_t src_len = param_2 ? (size_t)param_2 : ((size_t)(*(u32 *)(src + 4)) + 8u);
    if (w > 0 && h > 0 && w <= 1024 && h <= 1024) {
        u8 *rgba = (u8 *)malloc((size_t)w * (size_t)h * 4u);
        if (rgba) {
            int dec_err = 0;
            int mbs = ipu_decode_idec_rgba(src, src_len, w, h, rgba, &dec_err);
            if (getenv("RR_GS_TRACE")) {
                fprintf(stderr, "[ipu] %ux%u status=0x%02x mbs=%d/%u err=%d dbp=0x%x pix0=%02x%02x%02x%02x\n",
                        w, h, src[0x10], mbs, (w >> 4) * (h >> 4), dec_err, (unsigned)(uintptr_t)t->pixels,
                        rgba[0], rgba[1], rgba[2], rgba[3]);
            }
            u32 load_pkt[16];
            sceGsSetDefLoadImage(load_pkt, (s16)(uintptr_t)t->pixels, (s16)blocks_x, 0, 0, 0, (s16)w, (s16)h);
            sceGsExecLoadImage(load_pkt, rgba);
            free(rgba);
        }
    }
    return t;
}
