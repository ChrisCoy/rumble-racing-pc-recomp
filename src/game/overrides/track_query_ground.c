/* Override of ps2-decomp/src/game/track/track_query_ground.c (func_00162520).
 *
 * Same algorithm as the decompiled function, written with explicit 4-byte slot reads instead of the
 * register-pinned `r_sN` emulation, an anonymous-struct pointer global and `u16 **` out parameter (which on a
 * 64-bit host would read/write 8-byte pointers).
 *
 * Track world (pointed to by *(D_001F1EBC + 0xC)):
 *   +0x10 u16 width, +0x12 u16 height (grid cells), +0x20 f32 minX, +0x28 f32 minZ,
 *   +0x40 u32 vertices (16-byte records), +0x48 u32 polys (16-byte records: u16 v[4] at +0..+6, u16 flags at +0xE),
 *   +0x50 u32 grid[width*height]: each cell = pointer to {u8 count; u16 poly_index[count] at +2}, or 0.
 *
 * Returns the ground height under `pos` (x, y, z) or -65536.0f; fills `outNormal` (unit, w = 0) and stores the
 * polygon in the 4-byte slot at address `last_poly_slot` (0 = none) so the next query can try it first. Polygons with flags bit 0 set are
 * "ambiguous" (overpasses / stacked surfaces): the closest one below `pos[1]` wins unless one above is close.
 */
#include "ps2types.h"

extern s32 track_point_in_quad(void *poly, s32 vertices, f32 *pos);                             /* func_001623A0 */
extern f32 track_tri_height_normal(void *v0, void *v1, void *v2, f32 *pos, f32 *normal);        /* func_00162450 */

#define TRACK_DESC_SLOT 0x001F1EBCu /* D_001F1EBC: holds a pointer to the track descriptor; world = *(desc + 0xC) */

/* EE FPU sub.s as PCSX2 runs it (x86/iFPU.cpp FPU_ADD_SUB): the smaller-exponent operand loses its low expdiff-1
   mantissa bits first (same as the launcher's rr_ee_sub_s in tools/ee_fpu_cc.py, which only covers legacy_src).
   Used for the original's four sub.s; the normal's normalize is VU0 code and stays unmasked. */
static f32 ee_sub_s(f32 a, f32 b) {
    union { f32 f; u32 u; } x, y;
    s32 d;
    x.f = a;
    y.f = b;
    d = (s32)((x.u >> 23) & 0xFF) - (s32)((y.u >> 23) & 0xFF);
    if (d > 24) y.u &= 0x80000000u;
    else if (d > 0) y.u &= 0xFFFFFFFFu << (d - 1);
    else if (d < -24) x.u &= 0x80000000u;
    else if (d < 0) x.u &= 0xFFFFFFFFu << (-d - 1);
    return x.f - y.f;
}

static void normalize3(f32 *n) {
    f32 nx = n[0], ny = n[1], nz = n[2];
    f32 lsq = (nx * nx + ny * ny) + nz * nz;
    f32 inv = ps2_rsqrtf_rz(lsq);
    n[0] = nx * inv;
    n[1] = ny * inv;
    n[2] = nz * inv;
    n[3] = 0.0f;
}

static f32 tri_height(u8 *vertices, const u16 *poly, s32 corner_case, f32 *pos, f32 *normal) {
    if (corner_case == 1) {
        return track_tri_height_normal(vertices + ((u32)poly[0] << 4), vertices + ((u32)poly[1] << 4),
                                       vertices + ((u32)poly[3] << 4), pos, normal);
    }
    return track_tri_height_normal(vertices + ((u32)poly[1] << 4), vertices + ((u32)poly[2] << 4),
                                   vertices + ((u32)poly[3] << 4), pos, normal);
}

static void copy4(f32 *dst, const f32 *src) {
    dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = src[3];
}

f32 track_query_ground(u32 last_poly_slot, f32 *pos, f32 *outNormal) {
    /* callers declare the first argument as a u32 (address of a 4-byte slot, or 0): keep that signature so the upper
       half of the argument register is never read */
    u32 *pLastPoly = (u32 *)(uintptr_t)last_poly_slot;
    u8 *desc = (u8 *)(uintptr_t) * (u32 *)(uintptr_t)TRACK_DESC_SLOT;
    u8 *world = (u8 *)(uintptr_t) * (u32 *)(desc + 0xC);
    u8 *vertices = (u8 *)(uintptr_t) * (u32 *)(world + 0x40);
    u16 *poly;
    f32 dist;
    s32 res;
    s32 gridX, gridZ;
    u32 width, height;

    /* 1) try the polygon found last time */
    if (pLastPoly != NULL) {
        poly = (u16 *)(uintptr_t)*pLastPoly;
        if (poly != NULL && (poly[7] & 1) == 0) {
            res = track_point_in_quad(poly, (s32)(uintptr_t)vertices, pos);
            if (res != 0) {
                dist = tri_height(vertices, poly, res, pos, outNormal);
                goto normalize_normal;
            }
        }
    }

    /* 2) look the grid cell up */
    width = *(u16 *)(world + 0x10);
    height = *(u16 *)(world + 0x12);
    gridX = (s32)ee_sub_s(pos[0], *(f32 *)(world + 0x20));
    gridZ = (s32)ee_sub_s(pos[2], *(f32 *)(world + 0x28));
    if (gridX >= 0 && gridX < (s32)width && gridZ >= 0 && gridZ < (s32)height) {
        u16 *cell = (u16 *)(uintptr_t) * (u32 *)(world + 0x50 + (((u32)gridX + width * (u32)gridZ) << 2));
        if (cell != NULL) {
            u8 *polys = (u8 *)(uintptr_t) * (u32 *)(world + 0x48);
            const u16 *cellList = (const u16 *)((u8 *)cell + 2);
            s32 count = *(u8 *)cell;
            f32 maxBelow = -65536.0f, minAbove = 65536.0f;
            u16 *polyBelow = NULL, *polyAbove = NULL;
            f32 normBelow[4], normAbove[4];
            normBelow[0] = normBelow[1] = normBelow[2] = normBelow[3] = 0.0f;
            normAbove[0] = normAbove[1] = normAbove[2] = normAbove[3] = 0.0f;
            while (count > 0) {
                count--;
                poly = (u16 *)(polys + ((u32)*cellList << 4));
                cellList++;
                res = track_point_in_quad(poly, (s32)(uintptr_t)vertices, pos);
                if (res == 0) {
                    continue;
                }
                dist = tri_height(vertices, poly, res, pos, outNormal);
                if ((poly[7] & 1) == 0) { /* plain surface: take it straight away */
                    goto update_last_poly;
                }
                if (dist <= pos[1]) {
                    if (dist > maxBelow) {
                        maxBelow = dist;
                        polyBelow = poly;
                        if (outNormal != NULL) copy4(normBelow, outNormal);
                    }
                } else if (dist < minAbove) {
                    minAbove = dist;
                    polyAbove = poly;
                    if (outNormal != NULL) copy4(normAbove, outNormal);
                }
            }
            if (maxBelow != -65536.0f || minAbove != 65536.0f) {
                const f32 *norm;
                if (maxBelow == -65536.0f) {
                    dist = minAbove; poly = polyAbove; norm = normAbove;
                } else if (minAbove == 65536.0f) {
                    dist = maxBelow; poly = polyBelow; norm = normBelow;
                } else if (ee_sub_s(minAbove, maxBelow) < 0.75f || ee_sub_s(minAbove, 0.125f) < pos[1]) {
                    dist = minAbove; poly = polyAbove; norm = normAbove;
                } else {
                    dist = maxBelow; poly = polyBelow; norm = normBelow;
                }
                if (outNormal != NULL) copy4(outNormal, norm);
            update_last_poly:
                if (pLastPoly != NULL) {
                    *pLastPoly = (u32)(uintptr_t)poly;
                }
                goto normalize_normal;
            }
        }
    }

    /* nothing under the point */
    if (outNormal != NULL) {
        outNormal[0] = 0.0f;
        outNormal[1] = 1.0f;
        outNormal[2] = 0.0f;
        outNormal[3] = 0.0f;
    }
    if (pLastPoly != NULL) {
        *pLastPoly = 0;
    }
    return -65536.0f;

normalize_normal:
    if (outNormal != NULL) {
        normalize3(outNormal);
    }
    return dist;
}
