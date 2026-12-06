/* Host implementation of PS2 GS image upload (sceGsSetDefLoadImage / sceGsExecLoadImage).
 *
 * Stores uploaded pixel/CLUT data into a 4 MB host GS VRAM buffer (rr_gs_vram) and records
 * upload metadata indexed by destination block pointer (dbp) so the GS backend can decode
 * textures when TEX0 references TBP0/CBP.
 */
#include "ps2types.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RR_GS_VRAM_SIZE (4u * 1024u * 1024u)
#define RR_GS_MAX_UPLOADS 512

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
    uint32_t size_bytes;
} RrGsVramImage;

#define RR_GS_LOAD_MAGIC 0x52524C49u /* 'RRLI' */

uint8_t rr_gs_vram[RR_GS_VRAM_SIZE];
RrGsVramImage rr_gs_vram_images[RR_GS_MAX_UPLOADS];
uint32_t rr_gs_vram_image_count = 0;
uint32_t rr_gs_upload_count = 0;
uint64_t rr_gs_upload_bytes = 0;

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

    uint32_t bpp = psm_bits_per_pixel(d->psm);
    int w = d->w > 0 ? d->w : 0;
    int h = d->h > 0 ? d->h : 0;
    int dbw_px = (d->dbw > 0 ? d->dbw : 1) * 64;
    uint32_t base_off = ((uint32_t)(uint16_t)d->dbp * 256u) % RR_GS_VRAM_SIZE;

    uint32_t src_row_bytes = ((uint32_t)w * bpp + 7u) / 8u;
    uint32_t dst_row_bytes = ((uint32_t)dbw_px * bpp + 7u) / 8u;
    uint32_t x_off_bytes = ((uint32_t)(d->x > 0 ? d->x : 0) * bpp) / 8u;
    const uint8_t *src = (const uint8_t *)src_data;
    uint32_t total_copied = 0;

    if (d->x == 0 && d->y == 0 && src_row_bytes == dst_row_bytes) {
        uint32_t n = src_row_bytes * (uint32_t)h;
        if (base_off + n > RR_GS_VRAM_SIZE) {
            n = RR_GS_VRAM_SIZE - base_off;
        }
        memcpy(rr_gs_vram + base_off, src, n);
        total_copied = n;
    } else {
        for (int row = 0; row < h; ++row) {
            uint32_t dst_off = base_off + (uint32_t)(d->y + row) * dst_row_bytes + x_off_bytes;
            if (dst_off >= RR_GS_VRAM_SIZE) break;
            uint32_t n = src_row_bytes;
            if (dst_off + n > RR_GS_VRAM_SIZE) n = RR_GS_VRAM_SIZE - dst_off;
            memcpy(rr_gs_vram + dst_off, src + (uint32_t)row * src_row_bytes, n);
            total_copied += n;
        }
    }

    rr_gs_upload_count++;
    rr_gs_upload_bytes += total_copied;

    /* Record or update metadata for this dbp */
    uint32_t slot = rr_gs_vram_image_count;
    for (uint32_t i = 0; i < rr_gs_vram_image_count; ++i) {
        if (rr_gs_vram_images[i].dbp == (uint16_t)d->dbp) {
            slot = i;
            break;
        }
    }
    if (slot == rr_gs_vram_image_count && slot < RR_GS_MAX_UPLOADS) {
        rr_gs_vram_image_count++;
    }
    if (slot < RR_GS_MAX_UPLOADS) {
        rr_gs_vram_images[slot].dbp = (uint16_t)d->dbp;
        rr_gs_vram_images[slot].dbw = (uint16_t)d->dbw;
        rr_gs_vram_images[slot].psm = (uint16_t)d->psm;
        rr_gs_vram_images[slot].w = (uint16_t)w;
        rr_gs_vram_images[slot].h = (uint16_t)h;
        rr_gs_vram_images[slot].vram_off = base_off;
        rr_gs_vram_images[slot].size_bytes = total_copied;
    }

    static int trace = -1;
    if (trace < 0) {
        const char *e = getenv("RR_GS_TRACE");
        trace = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    if (trace && rr_gs_upload_count <= 32) {
        fprintf(stderr, "[gs-upload] #%u dbp=0x%04x dbw=%d psm=0x%02x rect=(%d,%d %dx%d) bytes=%u\n",
                rr_gs_upload_count, (uint16_t)d->dbp, d->dbw, d->psm & 0x3F,
                d->x, d->y, w, h, total_copied);
    }
    return 0;
}
