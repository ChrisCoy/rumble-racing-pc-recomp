/* Host implementation of PS2 GS image upload (sceGsSetDefLoadImage / sceGsExecLoadImage)
 * and TEX0 -> RGBA8 texture decoding.
 *
 * Stores uploaded pixel/CLUT data into a host pool indexed by (dbp, psm) so overlapping
 * PSMT4HL (0x24) and PSMT4HH (0x2C) uploads at the same dbp do not clobber each other.
 */
#include "ps2types.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RR_GS_VRAM_SIZE (4u * 1024u * 1024u)
#define RR_GS_POOL_SIZE (32u * 1024u * 1024u)
#define RR_GS_MAX_UPLOADS 4096

typedef struct {
    uint32_t magic;
    int16_t dbp;
    int16_t dbw;
    int16_t psm;
    int16_t x;
    int16_t y;
    int16_t w;
    int16_t h;
} RrGsLoadImageDesc;

typedef struct {
    uint16_t dbp;
    uint16_t dbw;
    uint16_t psm;
    uint16_t w;
    uint16_t h;
    uint32_t vram_off;
    uint32_t pool_off;
    uint32_t size_bytes;
} RrGsVramImage;

#define RR_GS_LOAD_MAGIC 0x52524C49u /* 'RRLI' */

uint8_t rr_gs_vram[RR_GS_VRAM_SIZE];
static uint8_t rr_gs_pool[RR_GS_POOL_SIZE];
static uint32_t rr_gs_pool_used = 0;
RrGsVramImage rr_gs_vram_images[RR_GS_MAX_UPLOADS];
uint32_t rr_gs_vram_image_count = 0;
uint32_t rr_gs_upload_count = 0;
uint64_t rr_gs_upload_bytes = 0;
uint32_t rr_gs_vram_gen = 1;

static uint32_t psm_bits_per_pixel(int psm) {
    switch (psm & 0x3F) {
        case 0x00: return 32; /* PSMCT32 */
        case 0x01: return 24; /* PSMCT24 */
        case 0x02:
        case 0x0A: return 16; /* PSMCT16 / 16S */
        case 0x13:
        case 0x1B: return 8;  /* PSMT8 / 8H */
        case 0x14:
        case 0x24:
        case 0x2C: return 4;  /* PSMT4 / 4HL / 4HH */
        default:   return 32;
    }
}

/* Last full-screen-sized PSMCT32 upload (e.g. .LSC loadscreen): the original scans it out of VRAM. */
static uint8_t rr_gs_last_big_px[1024u * 1024u * 4u];
static uint32_t rr_gs_last_big_w, rr_gs_last_big_h, rr_gs_last_big_gen;
const uint8_t *rr_gs_get_last_big_image(uint32_t *w, uint32_t *h, uint32_t *gen) {
    if (w) *w = rr_gs_last_big_w;
    if (h) *h = rr_gs_last_big_h;
    if (gen) *gen = rr_gs_last_big_gen;
    return rr_gs_last_big_gen ? rr_gs_last_big_px : 0;
}

s32 sceGsSetDefLoadImage(void *pkt, s16 dbp, s16 dbw, s16 psm, s16 x, s16 y, s16 w, s16 h) {
    if (!pkt) return -1;
    RrGsLoadImageDesc *d = (RrGsLoadImageDesc *)pkt;
    d->magic = RR_GS_LOAD_MAGIC;
    d->dbp = dbp;
    d->dbw = dbw;
    d->psm = psm;
    d->x = x;
    d->y = y;
    d->w = w;
    d->h = h;
    return 0;
}

s32 sceGsExecLoadImage(void *pkt, const void *src_data) {
    if (!pkt || !src_data) return -1;
    const RrGsLoadImageDesc *d = (const RrGsLoadImageDesc *)pkt;
    if (d->magic != RR_GS_LOAD_MAGIC) return -1;

    uint16_t psm = (uint16_t)(d->psm & 0x3F);
    uint32_t bpp = psm_bits_per_pixel(psm);
    int w = d->w > 0 ? d->w : 0;
    int h = d->h > 0 ? d->h : 0;
    int dbw_px = (d->dbw > 0 ? d->dbw : 1) * 64;
    uint32_t base_off = ((uint32_t)(uint16_t)d->dbp * 256u) % RR_GS_VRAM_SIZE;

    uint32_t src_row_bytes = ((uint32_t)w * bpp + 7u) / 8u;
    uint32_t dst_row_bytes = ((uint32_t)dbw_px * bpp + 7u) / 8u;
    uint32_t x_off_bytes = ((uint32_t)(d->x > 0 ? d->x : 0) * bpp) / 8u;
    const uint8_t *src = (const uint8_t *)src_data;
    uint32_t total_copied = src_row_bytes * (uint32_t)h;

    /* Copy into flat rr_gs_vram (best-effort fallback) */
    if (d->x == 0 && d->y == 0 && src_row_bytes == dst_row_bytes) {
        uint32_t n = total_copied;
        if (base_off + n > RR_GS_VRAM_SIZE) n = RR_GS_VRAM_SIZE - base_off;
        memcpy(rr_gs_vram + base_off, src, n);
    } else {
        for (int row = 0; row < h; ++row) {
            uint32_t dst_off = base_off + (uint32_t)(d->y + row) * dst_row_bytes + x_off_bytes;
            if (dst_off >= RR_GS_VRAM_SIZE) break;
            uint32_t n = src_row_bytes;
            if (dst_off + n > RR_GS_VRAM_SIZE) n = RR_GS_VRAM_SIZE - dst_off;
            memcpy(rr_gs_vram + dst_off, src + (uint32_t)row * src_row_bytes, n);
        }
    }

    /* Record or update metadata keyed by (dbp, psm) with exact linear pixel copy in rr_gs_pool */
    uint32_t slot = rr_gs_vram_image_count;
    for (uint32_t i = 0; i < rr_gs_vram_image_count; ++i) {
        if (rr_gs_vram_images[i].dbp == (uint16_t)d->dbp && rr_gs_vram_images[i].psm == psm) {
            slot = i;
            break;
        }
    }
    if (slot == rr_gs_vram_image_count && slot < RR_GS_MAX_UPLOADS) {
        rr_gs_vram_image_count++;
    }
    if (slot < RR_GS_MAX_UPLOADS) {
        uint32_t pool_off = rr_gs_vram_images[slot].pool_off;
        if (rr_gs_vram_images[slot].size_bytes < total_copied || pool_off + total_copied > RR_GS_POOL_SIZE) {
            uint32_t aligned = (rr_gs_pool_used + 15u) & ~15u;
            if (aligned + total_copied <= RR_GS_POOL_SIZE) {
                pool_off = aligned;
                rr_gs_pool_used = aligned + total_copied;
            } else {
                pool_off = 0;
            }
        }
        if (total_copied > 0 && pool_off + total_copied <= RR_GS_POOL_SIZE) {
            memcpy(rr_gs_pool + pool_off, src, total_copied);
        }
        rr_gs_vram_images[slot].dbp = (uint16_t)d->dbp;
        rr_gs_vram_images[slot].dbw = (uint16_t)d->dbw;
        rr_gs_vram_images[slot].psm = psm;
        rr_gs_vram_images[slot].w = (uint16_t)w;
        rr_gs_vram_images[slot].h = (uint16_t)h;
        rr_gs_vram_images[slot].vram_off = base_off;
        rr_gs_vram_images[slot].pool_off = pool_off;
        rr_gs_vram_images[slot].size_bytes = total_copied;
    }

    if (psm == 0 && w >= 320 && h >= 224 && total_copied > 0 && total_copied <= sizeof(rr_gs_last_big_px)) {
        memcpy(rr_gs_last_big_px, src, total_copied);
        rr_gs_last_big_w = (uint32_t)w;
        rr_gs_last_big_h = (uint32_t)h;
        rr_gs_last_big_gen++;
    }
    rr_gs_upload_count++;
    rr_gs_upload_bytes += total_copied;
    rr_gs_vram_gen++;

    static int trace = -1;
    if (trace < 0) {
        const char *e = getenv("RR_GS_TRACE");
        trace = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    if (trace && rr_gs_upload_count <= 32) {
        fprintf(stderr, "[gs-upload] #%u dbp=0x%04x dbw=%d psm=0x%02x rect=(%d,%d %dx%d) bytes=%u\n",
                rr_gs_upload_count, (uint16_t)d->dbp, d->dbw, psm,
                d->x, d->y, w, h, total_copied);
    }
    return 0;
}

static const RrGsVramImage *find_vram_image(uint16_t dbp, uint16_t psm) {
    for (uint32_t i = 0; i < rr_gs_vram_image_count; ++i) {
        if (rr_gs_vram_images[i].dbp == dbp && rr_gs_vram_images[i].psm == psm) {
            return &rr_gs_vram_images[i];
        }
    }
    /* Fallback: match dbp alone */
    for (uint32_t i = 0; i < rr_gs_vram_image_count; ++i) {
        if (rr_gs_vram_images[i].dbp == dbp) {
            return &rr_gs_vram_images[i];
        }
    }
    return NULL;
}

static uint8_t ps2_alpha(uint8_t a) {
    return a >= 128 ? 255 : (uint8_t)(a << 1);
}

static void decode_ct16(uint16_t c16, uint8_t *dst) {
    dst[0] = (uint8_t)((c16 & 31u) << 3);
    dst[1] = (uint8_t)(((c16 >> 5) & 31u) << 3);
    dst[2] = (uint8_t)(((c16 >> 10) & 31u) << 3);
    /* PS2 TEXA from render_init: TA0=0x80 (opaque), TA1=0x40 (half), AEM=1 (black=0) */
    if (c16 & 0x8000u) dst[3] = 128;
    else if ((c16 & 0x7FFFu) == 0u) dst[3] = 0;
    else dst[3] = 255;
}

uint32_t rr_gs_get_vram_gen(void) {
    return rr_gs_vram_gen;
}

/* Decode a PS2 GS TEX0_1 register value into RGBA8 (tw x th). Returns 1 on success, 0 if not found. */
int rr_gs_decode_tex0(uint64_t tex0, uint32_t *out_w, uint32_t *out_h, uint8_t *out_rgba, uint32_t max_bytes) {
    uint16_t tbp0 = (uint16_t)(tex0 & 0x3FFFu);
    uint16_t psm  = (uint16_t)((tex0 >> 20) & 0x3Fu);
    uint32_t tw   = (uint32_t)((tex0 >> 26) & 0x0Fu);
    uint32_t th   = (uint32_t)((tex0 >> 30) & 0x0Fu);
    uint32_t tcc  = (uint32_t)((tex0 >> 34) & 1u);
    uint16_t cbp  = (uint16_t)((tex0 >> 37) & 0x3FFFu);
    uint16_t cpsm = (uint16_t)((tex0 >> 51) & 0x0Fu);
    uint32_t csa  = (uint32_t)((tex0 >> 56) & 0x1Fu);

    if (tw > 10) tw = 10;
    if (th > 10) th = 10;
    uint32_t w = 1u << tw;
    uint32_t h = 1u << th;
    if (w * h * 4u > max_bytes) return 0;

    const RrGsVramImage *img = find_vram_image(tbp0, psm);
    if (!img || img->size_bytes == 0) {
        static int miss_dbg = 0;
        if (miss_dbg < 16 && getenv("RR_GS_TRACE")) {
            miss_dbg++;
            fprintf(stderr, "[gs-tex-miss] tex0=0x%016llx tbp0=0x%04x psm=0x%02x %ux%u cbp=0x%04x (uploads=%u)\n",
                    (unsigned long long)tex0, tbp0, psm, w, h, cbp, rr_gs_upload_count);
        }
        return 0;
    }

    const uint8_t *pix = rr_gs_pool + img->pool_off;
    uint32_t src_w = img->w;
    uint32_t src_h = img->h;
    uint32_t bpp = psm_bits_per_pixel(psm);
    uint32_t src_row_bytes = (src_w * bpp + 7u) / 8u;

    const RrGsVramImage *clut_img = find_vram_image(cbp, cpsm == 2 ? 0x02 : 0x00);
    const uint8_t *clut = clut_img ? (rr_gs_pool + clut_img->pool_off) : (rr_gs_vram + ((uint32_t)cbp * 256u) % RR_GS_VRAM_SIZE);
    uint32_t clut_bytes = clut_img ? clut_img->size_bytes : 1024u;

    memset(out_rgba, 0, w * h * 4u);

    uint32_t copy_h = src_h < h ? src_h : h;
    uint32_t copy_w = src_w < w ? src_w : w;

    for (uint32_t y = 0; y < copy_h; ++y) {
        const uint8_t *srow = pix + y * src_row_bytes;
        uint8_t *drow = out_rgba + y * w * 4u;
        if (psm == 0x14 || psm == 0x24 || psm == 0x2C) {
            /* 4-bit indexed */
            for (uint32_t x = 0; x < copy_w; ++x) {
                uint8_t b = srow[x >> 1];
                uint32_t idx = (x & 1) ? (b >> 4) : (b & 0x0Fu);
                uint32_t ci = idx + csa * 16u;
                if (cpsm == 0) {
                    if ((ci + 1u) * 4u <= clut_bytes) {
                        drow[x * 4 + 0] = clut[ci * 4 + 0];
                        drow[x * 4 + 1] = clut[ci * 4 + 1];
                        drow[x * 4 + 2] = clut[ci * 4 + 2];
                        drow[x * 4 + 3] = ps2_alpha(clut[ci * 4 + 3]);
                    }
                } else {
                    if ((ci + 1u) * 2u <= clut_bytes) {
                        uint16_t c16 = (uint16_t)(clut[ci * 2] | (clut[ci * 2 + 1] << 8));
                        decode_ct16(c16, &drow[x * 4]);
                    }
                }
                if (!tcc) drow[x * 4 + 3] = 255;
            }
        } else if (psm == 0x13 || psm == 0x1B) {
            /* 8-bit indexed (CSM1 bit3 <-> bit4 swap) */
            for (uint32_t x = 0; x < copy_w; ++x) {
                uint32_t raw = srow[x];
                uint32_t idx = (raw & 0xE7u) | ((raw & 0x08u) << 1) | ((raw & 0x10u) >> 1);
                if (cpsm == 0) {
                    if ((idx + 1u) * 4u <= clut_bytes) {
                        drow[x * 4 + 0] = clut[idx * 4 + 0];
                        drow[x * 4 + 1] = clut[idx * 4 + 1];
                        drow[x * 4 + 2] = clut[idx * 4 + 2];
                        drow[x * 4 + 3] = ps2_alpha(clut[idx * 4 + 3]);
                    }
                } else {
                    if ((idx + 1u) * 2u <= clut_bytes) {
                        uint16_t c16 = (uint16_t)(clut[idx * 2] | (clut[idx * 2 + 1] << 8));
                        decode_ct16(c16, &drow[x * 4]);
                    }
                }
                if (!tcc) drow[x * 4 + 3] = 255;
            }
        } else if (psm == 0x00) {
            /* 32-bit RGBA */
            for (uint32_t x = 0; x < copy_w; ++x) {
                drow[x * 4 + 0] = srow[x * 4 + 0];
                drow[x * 4 + 1] = srow[x * 4 + 1];
                drow[x * 4 + 2] = srow[x * 4 + 2];
                drow[x * 4 + 3] = tcc ? ps2_alpha(srow[x * 4 + 3]) : 255;
            }
        } else if (psm == 0x02 || psm == 0x0A) {
            /* 16-bit RGBA5551 */
            for (uint32_t x = 0; x < copy_w; ++x) {
                uint16_t c16 = (uint16_t)(srow[x * 2] | (srow[x * 2 + 1] << 8));
                decode_ct16(c16, &drow[x * 4]);
                if (!tcc) drow[x * 4 + 3] = 255;
            }
        }
    }

    *out_w = w;
    *out_h = h;
    return 1;
}
