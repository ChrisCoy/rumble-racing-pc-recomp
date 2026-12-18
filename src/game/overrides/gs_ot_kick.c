/* Override of func_0012C370 gs_ot_kick: instead of poking the VIF1 DMA registers, finalize the frame's layers and walk
 * the kick chain (4 CALL tags -> layer lists of NEXT/REF/RET tags, then END) in host memory. This is the entry of the
 * GS backend: for now it only counts tags/quadwords (rr_gs_stats) so progress is measurable; later it will feed VIF1/GIF
 * decoding. Identity arena: DMA addresses are real pointers. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

extern void gs_ot_finalize_frame(void);
typedef struct { uint32_t layers, kick_tags, current; int32_t layer, layer_offset, frame; } RrOtHead;
extern RrOtHead *g_gs_ot;

unsigned long long rr_gs_kicks, rr_gs_tags, rr_gs_refs, rr_gs_qwords;
static int rr_gs_trace_flag = -1;
static int rr_vu1_dump_flag = -1;
static inline int rr_gs_trace_on(void) {
    if (rr_gs_trace_flag < 0) rr_gs_trace_flag = getenv("RR_GS_TRACE") ? 1 : 0;
    return rr_gs_trace_flag;
}
static inline int rr_vu1_dump_on(void) {
    if (rr_vu1_dump_flag < 0) rr_vu1_dump_flag = getenv("RR_VU1_DUMP") ? 1 : 0;
    return rr_vu1_dump_flag;
}


/* ---- VIF1 / GIF decode (statistics only for now) ---- */
unsigned long long rr_vif_cmds[128], rr_vif_unpack_qw, rr_gif_tags[4], rr_gif_prims[8], rr_gif_ad_regs[256], rr_gif_images, rr_vif_bad;


/* ---- GS register decode: PACKED GIF data -> per-frame vertex list (rr_gs_verts) ---- */
unsigned long long rr_gs_packed_regs[16];
typedef struct { float x, y; uint32_t z; uint8_t r, g, b, a; float s, t, q, u, v; uint8_t prim, kick; uint64_t tex0; } RrGsVert;
typedef struct { float x, y, z, u, v, q; uint8_t r, g, b, a; } RrGsTriVert;
#define RR_GS_MAX_TRIV (1u << 20)
uint32_t rr_gs_nverts;
RrGsTriVert rr_gs_tri_verts[RR_GS_MAX_TRIV]; uint32_t rr_gs_ntriv;
uint64_t rr_gs_tri_tex0[RR_GS_MAX_TRIV / 3];
uint64_t rr_gs_tri_scissor[RR_GS_MAX_TRIV / 3];
uint8_t rr_gs_tri_flags[RR_GS_MAX_TRIV / 3];
/* GS TEST alpha test per triangle: 0 = off (ATE 0 / ATST ALWAYS), else bit 15 set | AFAIL << 12 | ATST << 8 | AREF */
uint16_t rr_gs_tri_atest[RR_GS_MAX_TRIV / 3];
uint8_t rr_gs_tri_clamp[RR_GS_MAX_TRIV / 3];   /* GS CLAMP: bit0 = WMS clamp, bit1 = WMT clamp */
unsigned long long rr_gs_tris, rr_gs_tris_total, rr_gs_vert_drop, rr_gs_prim_tris[8], rr_gs_tex0_writes, rr_gs_frame_tris;
static struct {
    uint32_t prim, prmode, prmodecont, nv;
    uint8_t r, g, b, a;
    float s, t, q, u, v;
    uint64_t tex0[2];
    uint32_t ofx[2], ofy[2];
    uint64_t test[2], zbuf[2], alpha[2], frame[2], scissor[2], clamp[2];
    int dirty;
} gsx = {0, 0, 1, 0, 128, 128, 128, 128, 0, 0, 1, 0, 0, {0, 0}, {0x6C00, 0x6C00}, {0x7200, 0x7200}, {0, 0}, {0, 0}, {0x44, 0x44}, {0, 0}, {0, 0}, {0, 0}, 1};
static struct {
    int skip, tme, fst, use_fix, inv_alpha, darken, subtract, flat, mask_draw, mask_sample;
    uint32_t ctxt;
    uint16_t atest;
    uint8_t clamp;
    uint8_t flags, fix_a;
    float x_scale, y_scale, ox, oy, inv_tw, inv_th;
    uint64_t tex0, sc_packed;
} gsc;
static RrGsVert gsq[3];
static void (*rr_gs_present_cb)(void) = NULL;
void rr_gs_set_present_cb(void (*cb)(void)) { rr_gs_present_cb = cb; }
void rr_gs_present(void) { if (rr_gs_present_cb) rr_gs_present_cb(); }
extern void rr_cd_poll(void);
extern void rr_force_save_tick(void);
static void gs_write_reg(uint32_t addr, const uint32_t *d);
/* The original gs_swap_buffers ends in sceGsSwapDBuffDc, which re-sends the double-buffer draw environment built by
 * gs_display_init's sceGsSetDefDBuffDc(db, CT24, 512, 224, ZGEQUAL, Z24, 0) for both contexts on every swap. Screens
 * that never set XYOFFSET/FRAME through the render shadow (render_init flushes them as 0) rely on it; without it the
 * first frontend screens land off-screen (black). Only the registers the backend consumes are replayed. */
static void gs_put_dbuff_draw_env(void) {
    static const struct { uint32_t addr, lo, hi; } env[] = {
        {0x4C, 0x01080000u, 0}, {0x4D, 0x01080000u, 0},                   /* FRAME: FBW 8, CT24, FBMSK 0 */
        {0x18, 0x7000u, 0x7900u}, {0x19, 0x7000u, 0x7900u},               /* XYOFFSET: 2048-256, 2048-112 */
        {0x40, 0x01FF0000u, 0x00DF0000u}, {0x41, 0x01FF0000u, 0x00DF0000u}, /* SCISSOR: 0..511 x 0..223 */
        {0x47, 0x00050000u, 0}, {0x48, 0x00050000u, 0},                   /* TEST: ZTE 1, ZTST GEQUAL */
        {0x1A, 1u, 0},                                                    /* PRMODECONT: AC 1 */
    };
    for (unsigned i = 0; i < sizeof(env) / sizeof(env[0]); i++) {
        const uint32_t d[2] = {env[i].lo, env[i].hi};
        gs_write_reg(env[i].addr, d);
    }
    for (int c = 0; c < 2; c++) { /* ZBUF: keep ZBP/PSM, ZMSK 0 */
        const uint32_t d[2] = {(uint32_t)gsx.zbuf[c], (uint32_t)(gsx.zbuf[c] >> 32) & ~1u};
        gs_write_reg(0x4E + c, d);
    }
}
extern void rr_clock_vsync(void);
extern int rr_clock_field(void);
extern int32_t D_001EF384; /* frame counter (gfx_begin_frame parity, track_render_env_passes spin, fx/debris phase) */
extern int16_t D_001EF380; /* interlace field parity: (sceGsSyncV() == 0) */
/* The original increments the frame counter and latches the field after its vsync wait; the override skipped both,
 * so every frame-counter consumer ran with frame 0 natively (env pass matrices all identical, memdiff #18). */
extern void rr_audio_iop_frame_end(void);
void gs_swap_buffers(void) {
    rr_audio_iop_frame_end(); /* AUDIO.IRX transfer-done interrupts of this frame (memdiff #36) */
    rr_cd_poll(); rr_force_save_tick(); rr_gs_present();
    D_001EF384++;
    rr_clock_vsync();
    D_001EF380 = (int16_t)(rr_clock_field() == 0);
    gs_put_dbuff_draw_env();
}
const RrGsTriVert *rr_gs_get_tri_verts(uint32_t *count) { if (count) *count = rr_gs_ntriv; return rr_gs_tri_verts; }
const uint64_t *rr_gs_get_tri_tex0(void) { return rr_gs_tri_tex0; }
const uint64_t *rr_gs_get_tri_scissor(void) { return rr_gs_tri_scissor; }
const uint8_t *rr_gs_get_tri_flags(void) { return rr_gs_tri_flags; }
const uint16_t *rr_gs_get_tri_atest(void) { return rr_gs_tri_atest; }
const uint8_t *rr_gs_get_tri_clamp(void) { return rr_gs_tri_clamp; }
static uint8_t gs_col(uint8_t c) { return c >= 128 ? 255 : (uint8_t)(c << 1); }
static uint64_t rr_gs_tme0, rr_gs_tme1_z, rr_gs_tme1_nz;
static void gs_update_cached_state(void) {
    static const float inv_pow2[11] = {
        1.0f, 0.5f, 0.25f, 0.125f, 0.0625f, 0.03125f,
        0.015625f, 0.0078125f, 0.00390625f, 0.001953125f, 0.0009765625f
    };
    const uint32_t eff_prim = (gsx.prim & 7u) | ((gsx.prmodecont ? gsx.prim : gsx.prmode) & 0x7F8u);
    const uint32_t ctxt = (eff_prim >> 9) & 1u;
    gsc.ctxt = ctxt;
    const uint32_t fbmsk = (uint32_t)((gsx.frame[ctxt] >> 32) & 0x00FFFFFFu);
    gsc.skip = (fbmsk == 0x00FFFFFFu);
    /* RGB fully masked but alpha writable (FBMSK<31:24> != 0xFF): the dynamic car shadow silhouette, drawn into the
     * frame buffer's ALPHA channel; routed into an offscreen mask the shadow quads later sample (PSMT8H @ FBP). */
    gsc.mask_draw = gsc.skip && ((gsx.frame[ctxt] >> 56) & 0xFFu) != 0xFFu;
    if (gsc.mask_draw) gsc.skip = 0;
    const uint32_t fbw = (uint32_t)((gsx.frame[ctxt] >> 16) & 0x3Fu);
    gsc.x_scale = (fbw > 0u && fbw < 10u) ? (640.0f / (float)(fbw * 64u)) : 1.0f;
    /* The silhouette mask RT is 1:1 buffer pixels at a fixed 512-px stride (the sampling quads use u = px/512).
     * dyn_shadow sets FRAME.FBW = LOD width/64 (LODs 512x256, 256x256, 128x128, 64x64), so deriving x_scale from FBW
     * stretched the far LODs 2x/4x/8x horizontally: AI-car shadows shifted sideways and jumped on LOD switches. */
    if (gsc.mask_draw) gsc.x_scale = 640.0f / 512.0f;
    gsc.ox = gsx.ofx[ctxt] * (1.0f / 16.0f);
    gsc.oy = gsx.ofy[ctxt] * (1.0f / 16.0f);
    gsc.tme = (eff_prim >> 4) & 1;
    /* PRIM.IIP=0: flat shading, the whole primitive takes the colour of its last (drawing kick) vertex; sprites
     * are always flat */
    gsc.flat = !((eff_prim >> 3) & 1) || (eff_prim & 7u) == 6u;
    gsc.fst = (eff_prim >> 8) & 1;
    gsc.tex0 = (gsc.tme && !gsc.mask_draw) ? gsx.tex0[ctxt] : 0ull;
    {   /* texture = the frame buffer's own alpha channel as PSMT8H (dyn_shadow_flush_and_draw) */
        const uint64_t t0 = gsx.tex0[ctxt];
        gsc.mask_sample = gsc.tme && !gsc.mask_draw && ((t0 >> 20) & 0x3Fu) == 0x1Bu &&
                          (t0 & 0x3FFFu) == (uint32_t)((gsx.frame[ctxt] & 0x1FFu) * 32u);
    }
    uint32_t tw = (uint32_t)((gsc.tex0 >> 26) & 0xFu), th = (uint32_t)((gsc.tex0 >> 30) & 0xFu);
    if (tw > 10) tw = 10;
    if (th > 10) th = 10;
    gsc.inv_tw = inv_pow2[tw];
    gsc.inv_th = inv_pow2[th];
    float y_scale = 2.0f;
    /* The silhouette mask is an offscreen buffer in 1:1 buffer pixels (the sampling quads use v = px/448): never
     * apply the field 2x stretch to it. dyn_shadow LOD picks a 128- or 256-row region; with the scissor rule below a
     * 128-row region (scay1 <= 224) was drawn 2x tall, so the car shadow vanished/flickered on LOD switches
     * (race-intro camera orbit). */
    const int mask_1to1 = gsc.mask_draw;
    if (mask_1to1) y_scale = 1.0f;
    uint64_t sc_packed = 0;
    if (gsx.scissor[ctxt] != 0) {
        uint64_t sc = gsx.scissor[ctxt];
        uint32_t scax0 = (uint32_t)(sc & 0x7FFu);
        uint32_t scax1 = (uint32_t)((sc >> 16) & 0x7FFu);
        uint32_t scay0 = (uint32_t)((sc >> 32) & 0x7FFu);
        uint32_t scay1 = (uint32_t)((sc >> 48) & 0x7FFu);
        if (scay1 > 224u || mask_1to1) y_scale = 1.0f;
        /* pause menu: frame-mode scissor (0x1BF) but field-mode XYOFFSET (centre y=112) and 224-row coordinates; PS2 stretches the field 2x */
        if (y_scale == 1.0f && !gsc.mask_draw && !gsc.mask_sample && (2048.0f - gsc.oy) < 160.0f) y_scale = 2.0f;
        int sx0 = (int)(scax0 * gsc.x_scale);
        int sx1 = (int)((scax1 + 1u) * gsc.x_scale);
        int sy0 = (int)(scay0 * y_scale);
        int sy1 = (int)((scay1 + 1u) * y_scale);
        if (sx0 < 0) sx0 = 0;
        if (sx1 > 640) sx1 = 640;
        if (sy0 < 0) sy0 = 0;
        if (sy1 > 448) sy1 = 448;
        int sw = sx1 > sx0 ? sx1 - sx0 : 0;
        int sh = sy1 > sy0 ? sy1 - sy0 : 0;
        if (!(sx0 == 0 && sy0 == 0 && sw >= 640 && sh >= 448)) {
            sc_packed = (uint64_t)(uint16_t)sx0 | ((uint64_t)(uint16_t)sy0 << 16) |
                        ((uint64_t)(uint16_t)sw << 32) | ((uint64_t)(uint16_t)sh << 48);
        }
    }
    gsc.y_scale = y_scale;
    gsc.sc_packed = sc_packed;
    uint8_t flags = 0;
    uint32_t zte = (uint32_t)((gsx.test[ctxt] >> 16) & 1u);
    uint32_t ztst = (uint32_t)((gsx.test[ctxt] >> 17) & 3u);
    if (zte && ztst >= 2u) flags |= 1u; /* depth_test */
    if (!((gsx.zbuf[ctxt] >> 32) & 1u)) flags |= 2u; /* depth_write */
    {   /* TEST: ATE bit 0, ATST bits 1-3, AREF bits 4-11, AFAIL bits 12-13 */
        const uint64_t t = gsx.test[ctxt];
        const uint32_t ate = (uint32_t)(t & 1u), atst = (uint32_t)((t >> 1) & 7u);
        const uint32_t aref = (uint32_t)((t >> 4) & 0xFFu), afail = (uint32_t)((t >> 12) & 3u);
        gsc.atest = (ate && atst != 1u) ? (uint16_t)(0x8000u | (afail << 12) | (atst << 8) | aref) : 0u;
    }
    gsc.use_fix = 0;
    gsc.fix_a = 0;
    gsc.inv_alpha = 0;
    gsc.darken = 0;
    gsc.subtract = 0;
    if ((eff_prim >> 6) & 1u) {
        flags |= 4u; /* alpha_blend */
        uint32_t a_sel = (uint32_t)(gsx.alpha[ctxt] & 3u);
        uint32_t b_sel = (uint32_t)((gsx.alpha[ctxt] >> 2) & 3u);
        uint32_t c_sel = (uint32_t)((gsx.alpha[ctxt] >> 4) & 3u);
        uint32_t d_sel = (uint32_t)((gsx.alpha[ctxt] >> 6) & 3u);
        if (a_sel == 0u && b_sel == 2u && d_sel == 1u) flags |= 8u; /* additive */
        else if (a_sel == 1u && b_sel == 2u && d_sel == 2u) {
            /* ALPHA = (Cd - 0) * C + 0 = Cd * C (e.g. 0x89 fade/clear quad). */
            flags |= 16u;
            gsc.inv_alpha = 1;
        }
        if (a_sel == 2u && b_sel == 1u && d_sel == 1u) {
            /* ALPHA = (0 - Cd) * A + Cd = Cd * (1 - A): car blob shadow (0x46). Blend black with alpha A. */
            gsc.darken = 1;
        }
        static int no_sub = -1;
        if (no_sub < 0) no_sub = getenv("RR_GS_NO_SUBTRACT") != NULL;   /* A/B debugging aid: old plain-alpha path */
        if (!no_sub && a_sel == 2u && b_sel == 0u && d_sel == 1u) {
            /* ALPHA = (0 - Cs) * C + Cd = Cd - Cs * C: projected prop/breakable shadows (shadow_setup_gs_state 0x62,
             * C = FIX). Drawn as dst - src with src = Cs pre-scaled by C (else it was plain alpha: white squares). */
            flags |= 128u;
            gsc.subtract = 1;
        }
        if (c_sel == 2u) {
            gsc.use_fix = 1;
            gsc.fix_a = gs_col((uint8_t)((gsx.alpha[ctxt] >> 32) & 0xFFu));
        }
    }
    if (gsc.mask_draw) flags = 32u; /* opaque white silhouette into the mask RT, no depth */
    if (gsc.mask_sample) flags |= 64u;
    gsc.flags = flags;
    {   /* CLAMP_1/2: WMS bits 0-1, WMT bits 2-3 (0 REPEAT, 1 CLAMP, 2 REGION_CLAMP, 3 REGION_REPEAT); region modes
         * approximated by clamp / repeat. Projected blob shadows rely on CLAMP (edge texel = no shadow). */
        const uint32_t wms = (uint32_t)(gsx.clamp[ctxt] & 3u), wmt = (uint32_t)((gsx.clamp[ctxt] >> 2) & 3u);
        gsc.clamp = (uint8_t)(((wms == 1u || wms == 2u) ? 1u : 0u) | ((wmt == 1u || wmt == 2u) ? 2u : 0u));
        static int no_clamp = -1;
        if (no_clamp < 0) no_clamp = getenv("RR_GS_NO_CLAMP") != NULL;   /* A/B debugging aid: old always-repeat */
        if (no_clamp) gsc.clamp = 0;
    }
    gsx.dirty = 0;
}

static inline void gs_emit_tri(const RrGsVert *a, const RrGsVert *b, const RrGsVert *c) {
    if (rr_gs_ntriv + 3 > RR_GS_MAX_TRIV) return;
    if (__builtin_expect(gsx.dirty, 0)) gs_update_cached_state();
    if (gsc.skip) return;
    const int tme = gsc.tme, fst = gsc.fst, use_fix = gsc.use_fix, inv_alpha = gsc.inv_alpha, darken = gsc.darken, subtract = gsc.subtract, flat = gsc.flat;
    const uint8_t fix_a = gsc.fix_a;
    const float x_scale = gsc.x_scale, y_scale = gsc.y_scale, ox = gsc.ox, oy = gsc.oy, inv_tw = gsc.inv_tw, inv_th = gsc.inv_th;
    const uint64_t tex0 = gsc.tex0;
    const int mask_draw = gsc.mask_draw, mask_sample = gsc.mask_sample;
    if (__builtin_expect(rr_gs_trace_on(), 0)) {
        if (!tme) {
            rr_gs_tme0++;
            static int d0 = 0;
            if (rr_gs_kicks >= 1150 && d0 < 12) {
                d0++;
                fprintf(stderr, "[tme0] kick=%llu pmc=%u prim=0x%x prm=0x%x ctxt=%u tex0=0x%llx\n",
                        rr_gs_kicks, gsx.prmodecont, gsx.prim, gsx.prmode, gsc.ctxt, (unsigned long long)gsx.tex0[gsc.ctxt]);
            }
        } else if (!tex0) rr_gs_tme1_z++; else {
            rr_gs_tme1_nz++;
            static int d1 = 0;
            if (rr_gs_kicks >= 1170 && d1 < 10) {
                d1++;
                fprintf(stderr, "[st-dbg] fst=%d tex0=0x%llx a=(s=%.6g t=%.6g q=%.6g rgba=%u,%u,%u,%u) b=(s=%.6g t=%.6g q=%.6g)\n",
                        fst, (unsigned long long)tex0, a->s, a->t, a->q, a->r, a->g, a->b, a->a, b->s, b->t, b->q);
            }
        }
    }
    const uint32_t ti = rr_gs_ntriv / 3u;
    rr_gs_tri_tex0[ti] = tex0;
    rr_gs_tri_scissor[ti] = gsc.sc_packed;
    rr_gs_tri_flags[ti] = gsc.flags;
    rr_gs_tri_atest[ti] = gsc.atest;
    rr_gs_tri_clamp[ti] = gsc.clamp;
    const RrGsVert *vs[3] = {a, b, c};
    RrGsTriVert *out = &rr_gs_tri_verts[rr_gs_ntriv];
    rr_gs_ntriv += 3u;
    const float z_scale = 0.99f / 16777215.0f;
    for (int i = 0; i < 3; i++) {
        RrGsTriVert *o = &out[i];
        o->x = (vs[i]->x - ox) * x_scale; o->y = (vs[i]->y - oy) * y_scale;
        o->z = (float)(vs[i]->z & 0xFFFFFFu) * z_scale - 0.995f;
        if (mask_draw) {
            o->u = 0.0f; o->v = 0.0f; o->q = 1.0f;
            o->a = gs_col((flat ? c : vs[i])->a); o->r = o->g = o->b = o->a;/* ALPHA channel written as is (clears write 0) */
            continue;
        }
        if (mask_sample) {   /* mask RT is screen space (512x448 buffer px -> 640x448 RT (silhouette drawn with y_scale 1)), GL v is flipped */
            if (fst) {
                o->u = vs[i]->u * (1.0f / 512.0f); o->v = 1.0f - vs[i]->v * (1.0f / 448.0f); o->q = 1.0f;
            } else {   /* keep perspective: final v = 1 - (t/q)*k  =>  v_in = q - t*k, divided by q in the shader */
                const float ku = (float)(1u << ((tex0 >> 26) & 0xFu)) * (1.0f / 512.0f);
                const float kv = (float)(1u << ((tex0 >> 30) & 0xFu)) * (1.0f / 448.0f);
                o->u = vs[i]->s * ku; o->v = vs[i]->q - vs[i]->t * kv; o->q = vs[i]->q;
            }
        } else if (tme) {
            if (fst) { o->u = vs[i]->u * inv_tw; o->v = vs[i]->v * inv_th; o->q = 1.0f; }
            else { o->u = vs[i]->s; o->v = vs[i]->t; o->q = vs[i]->q; }
        } else {
            o->u = 0.0f; o->v = 0.0f; o->q = 1.0f;
        }
        const RrGsVert *cv = flat ? c : vs[i];
        const uint8_t a = use_fix ? fix_a : gs_col(cv->a);
        if (inv_alpha) {
            o->r = 0; o->g = 0; o->b = 0; o->a = (uint8_t)(255u - a);
        } else if (darken) {
            o->r = 0; o->g = 0; o->b = 0; o->a = a;
        } else if (subtract) {
            /* src factor ONE: fold C (FIX or As, 0x80 = 1.0) into the colour; TME=0 colours are not doubled */
            const uint32_t k = a;
            o->r = (uint8_t)(((tme ? gs_col(cv->r) : cv->r) * k) / 255u);
            o->g = (uint8_t)(((tme ? gs_col(cv->g) : cv->g) * k) / 255u);
            o->b = (uint8_t)(((tme ? gs_col(cv->b) : cv->b) * k) / 255u);
            o->a = 255;
        } else if (tme) {
            /* TFX MODULATE: Cv = Ct * Cf / 0x80, so 0x80 is 1.0 (the shader multiplies texel * vertex/255) */
            o->r = gs_col(cv->r); o->g = gs_col(cv->g); o->b = gs_col(cv->b); o->a = a;
        } else {
            /* TME=0: the GS writes the Gouraud/flat vertex colour as is (0xFF = full); alpha still blends in 0x80
             * units. Doubling here made every untextured prim 2x too bright (sandbox A/B: sky, floor, trainer box). */
            o->r = cv->r; o->g = cv->g; o->b = cv->b; o->a = a;
        }
    }
}
static inline void gs_set_prim(uint32_t v) { gsx.prim = v & 0x7FF; gsx.nv = 0; gsx.dirty = 1; }
static uint64_t rr_gs_stat_n, rr_gs_stat_in; static uint32_t rr_gs_stat_minx = 0xFFFF, rr_gs_stat_maxx, rr_gs_stat_miny = 0xFFFF, rr_gs_stat_maxy;
static void gs_vertex(uint32_t xw, uint32_t yw, uint32_t zw, int adc) {
    uint32_t type = gsx.prim & 7, need = type == 3 ? 3 : type == 6 ? 2 : type >= 4 ? 3 : type == 2 ? 2 : 1;
    RrGsVert cur;
    cur.x = (xw & 0xFFFF) / 16.0f; cur.y = (yw & 0xFFFF) / 16.0f; cur.z = zw;
    cur.r = gsx.r; cur.g = gsx.g; cur.b = gsx.b; cur.a = gsx.a; cur.s = gsx.s; cur.t = gsx.t; cur.q = gsx.q; cur.u = gsx.u; cur.v = gsx.v;
    cur.prim = (uint8_t)gsx.prim; cur.kick = !adc; cur.tex0 = gsx.tex0[0];
    if (type == 5) {
        if (gsx.nv == 0) gsq[0] = cur;
        else { gsq[1] = gsq[2]; gsq[2] = cur; }
    } else {
        gsq[0] = gsq[1]; gsq[1] = gsq[2]; gsq[2] = cur;
    }
    gsx.nv++; rr_gs_packed_regs[adc ? 8 : 9]++;
    if (adc) return;
    if (__builtin_expect(rr_gs_trace_on(), 0)) {
        uint32_t X = xw & 0xFFFF, Y = yw & 0xFFFF; rr_gs_stat_n++;
        if (X >= 0x6C00 && X < 0x9400 && Y >= 0x7000 && Y < 0x9000) rr_gs_stat_in++;
        if (X < rr_gs_stat_minx) rr_gs_stat_minx = X; if (X > rr_gs_stat_maxx) rr_gs_stat_maxx = X;
        if (Y < rr_gs_stat_miny) rr_gs_stat_miny = Y; if (Y > rr_gs_stat_maxy) rr_gs_stat_maxy = Y;
    }
    if (gsx.nv >= need && type >= 3) {
        int tri = 0;
        if (type == 3) { if ((gsx.nv % 3) == 0) { tri = 1; gs_emit_tri(&gsq[0], &gsq[1], &gsq[2]); } }
        else if (type == 4 || type == 5) { tri = 1; gs_emit_tri(&gsq[0], &gsq[1], &gsq[2]); }
        else if (type == 6) {
            if ((gsx.nv & 1) == 0) {
                tri = 2;
                RrGsVert a = gsq[1], b = gsq[2];
                RrGsVert c = b, d = b;
                c.x = a.x; c.y = b.y; c.u = a.u; c.v = b.v; c.s = a.s; c.t = b.t;
                d.x = b.x; d.y = a.y; d.u = b.u; d.v = a.v; d.s = b.s; d.t = a.t;
                gs_emit_tri(&a, &d, &b); gs_emit_tri(&a, &b, &c);
            } else goto push;
        }
        rr_gs_tris += tri; rr_gs_prim_tris[type] += tri;
    }
push:
    rr_gs_nverts++;
}
static void gs_write_reg(uint32_t addr, const uint32_t *d) { /* A+D semantics */
    if (addr == 0) gs_set_prim(d[0]);
    else if (addr == 6 || addr == 7) { gsx.tex0[addr - 6] = (uint64_t)d[0] | ((uint64_t)d[1] << 32); rr_gs_tex0_writes++; gsx.dirty = 1; }
    else if (addr == 1) { gsx.r = d[0]; gsx.g = d[0] >> 8; gsx.b = d[0] >> 16; gsx.a = d[0] >> 24; }
    else if (addr == 0x18 || addr == 0x19) { gsx.ofx[addr - 0x18] = d[0] & 0xFFFF; gsx.ofy[addr - 0x18] = d[1] & 0xFFFF; gsx.dirty = 1; }
    else if (addr == 0x1A) { gsx.prmodecont = d[0] & 1u; gsx.dirty = 1; }
    else if (addr == 0x1B) { gsx.prmode = d[0] & 0x7F8u; gsx.dirty = 1; }
    else if (addr == 0x40 || addr == 0x41) { gsx.scissor[addr - 0x40] = (uint64_t)d[0] | ((uint64_t)d[1] << 32); gsx.dirty = 1; }
    else if (addr == 0x08 || addr == 0x09) { gsx.clamp[addr - 0x08] = (uint64_t)d[0] | ((uint64_t)d[1] << 32); gsx.dirty = 1; }
    else if (addr == 0x42 || addr == 0x43) { gsx.alpha[addr - 0x42] = (uint64_t)d[0] | ((uint64_t)d[1] << 32); gsx.dirty = 1; }
    else if (addr == 0x47 || addr == 0x48) { gsx.test[addr - 0x47] = (uint64_t)d[0] | ((uint64_t)d[1] << 32); gsx.dirty = 1; }
    else if (addr == 0x4C || addr == 0x4D) { gsx.frame[addr - 0x4C] = (uint64_t)d[0] | ((uint64_t)d[1] << 32); gsx.dirty = 1; }
    else if (addr == 0x4E || addr == 0x4F) { gsx.zbuf[addr - 0x4E] = (uint64_t)d[0] | ((uint64_t)d[1] << 32); gsx.dirty = 1; }
}

static void gs_reglist(uint32_t reg, uint64_t val) {
    rr_gs_packed_regs[reg & 15]++;
    switch (reg) {
    case 0: gs_set_prim((uint32_t)val); break;
    case 1: {
        uint32_t lo = (uint32_t)val, hi = (uint32_t)(val >> 32);
        gsx.r = lo & 0xFF; gsx.g = (lo >> 8) & 0xFF; gsx.b = (lo >> 16) & 0xFF; gsx.a = (lo >> 24) & 0xFF;
        memcpy(&gsx.q, &hi, 4);
        break;
    }
    case 2: {
        uint32_t lo = (uint32_t)val, hi = (uint32_t)(val >> 32);
        memcpy(&gsx.s, &lo, 4); memcpy(&gsx.t, &hi, 4);
        break;
    }
    case 3: gsx.u = (val & 0x3FFFu) / 16.0f; gsx.v = ((val >> 16) & 0x3FFFu) / 16.0f; break;
    case 4: gs_vertex((uint32_t)(val & 0xFFFFu), (uint32_t)((val >> 16) & 0xFFFFu), (uint32_t)((val >> 32) & 0xFFFFFFu), 0); break;
    case 5: gs_vertex((uint32_t)(val & 0xFFFFu), (uint32_t)((val >> 16) & 0xFFFFu), (uint32_t)(val >> 32), 0); break;
    case 6: gsx.tex0[0] = val; rr_gs_tex0_writes++; gsx.dirty = 1; break;
    case 7: gsx.tex0[1] = val; rr_gs_tex0_writes++; gsx.dirty = 1; break;
    case 0xC: gs_vertex((uint32_t)(val & 0xFFFFu), (uint32_t)((val >> 16) & 0xFFFFu), (uint32_t)((val >> 32) & 0xFFFFFFu), 1); break;
    case 0xD: gs_vertex((uint32_t)(val & 0xFFFFu), (uint32_t)((val >> 16) & 0xFFFFu), (uint32_t)(val >> 32), 1); break;
    default: break;
    }
}

static void gs_packed(uint32_t reg, const uint32_t *d, uint32_t prim_hint) {
    rr_gs_packed_regs[reg & 15]++;
    switch (reg) {
    case 0: gs_set_prim(d[0]); break;
    case 1: gsx.r = d[0]; gsx.g = d[1]; gsx.b = d[2]; gsx.a = d[3]; break;
    case 2: { float f[3]; memcpy(f, d, 12); gsx.s = f[0]; gsx.t = f[1]; gsx.q = f[2]; break; }
    case 3: gsx.u = (d[0] & 0x3FFFu) / 16.0f; gsx.v = (d[1] & 0x3FFFu) / 16.0f; break;
    case 4: { static int dbg; if (rr_gs_trace_on() && dbg < 12) { dbg++; fprintf(stderr, "[xyzf] %08x %08x %08x %08x\n", d[0], d[1], d[2], d[3]); } } gs_vertex(d[0], d[1], (d[2] >> 4) & 0xFFFFFF, (d[3] >> 15) & 1); break;
    case 5: gs_vertex(d[0], d[1], d[2], (d[3] >> 15) & 1); break;
    case 6: gsx.tex0[0] = (uint64_t)d[0] | ((uint64_t)d[1] << 32); rr_gs_tex0_writes++; gsx.dirty = 1; break;
    case 7: gsx.tex0[1] = (uint64_t)d[0] | ((uint64_t)d[1] << 32); rr_gs_tex0_writes++; gsx.dirty = 1; break;
    case 0xE: gs_write_reg(d[2] & 0xFF, d); break;
    default: break;
    }
    (void)prim_hint;
}

/* RR_PROFILE breakdown of the kick: VU1 runs (incl. their XGKICK GIF parsing) and GIF parsing alone. */
static int64_t rr_gs_prof_vu1_ticks, rr_gs_prof_gif_ticks;
static uint64_t rr_gs_prof_mscal, rr_gs_prof_xgkicks;
static inline int64_t rr_gs_qpc(void) {
#ifdef _WIN32
    LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart;
#else
    return 0;
#endif
}
static void gif_parse_body(const uint32_t *p, uint32_t qw);
static void gif_parse(const uint32_t *p, uint32_t qw) {
    const int64_t t0 = rr_gs_qpc();
    gif_parse_body(p, qw);
    rr_gs_prof_gif_ticks += rr_gs_qpc() - t0;
}
static void gif_parse_body(const uint32_t *p, uint32_t qw) {
    while (qw) {
        uint64_t lo = ((const uint64_t *)p)[0];
        uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3, nreg = (lo >> 60) & 15;
        if (!nreg) nreg = 16;
        rr_gif_tags[flg]++;
        if (lo & (1ull << 46) /*PRE*/) { rr_gif_prims[(lo >> 47) & 7]++; gs_set_prim((lo >> 47) & 0x7FF); }
        p += 4; qw--;
        uint32_t n = 0;
        if (flg == 0) n = nloop * nreg;
        else if (flg == 1) n = (nloop * nreg + 1) / 2;
        else { n = nloop; rr_gif_images++; }
        if (n > qw) { rr_vif_bad++; return; }
        if (flg == 0) {
            uint64_t regs = ((const uint64_t *)(p - 4))[1];
            for (uint32_t i = 0; i < nloop; i++)
                for (uint32_t r = 0; r < nreg; r++)
                {
                    const uint32_t *d = p + (i * nreg + r) * 4; uint32_t rg = (regs >> (4 * r)) & 15;
                    if (rg == 0xE) rr_gif_ad_regs[((const uint8_t *)d)[8]]++;
                    gs_packed(rg, d, 0);
                }
        } else if (flg == 1) {
            uint64_t regs = ((const uint64_t *)(p - 4))[1];
            const uint64_t *d64 = (const uint64_t *)p;
            uint32_t idx = 0;
            for (uint32_t i = 0; i < nloop; i++)
                for (uint32_t r = 0; r < nreg; r++, idx++) {
                    uint32_t rg = (regs >> (4 * r)) & 15;
                    gs_reglist(rg, d64[idx]);
                }
        }
        p += n * 4; qw -= n;
    }
}

/* Host copy of VU1 micro memory (16 KB = 2048 x 64-bit) filled by VIF MPG. */
uint32_t rr_vu1_micro[4096]; unsigned long long rr_vu1_mpg_words, rr_vu1_mpg_blocks;


/* ---- VIF1 state + UNPACK into VU1 data memory (1024 quadwords, 16 KB) ---- */
uint32_t rr_vu1_data[4096];
static uint32_t vif_cl = 1, vif_wl = 1, vif_base, vif_offset, vif_tops, vif_itop, vif_mode, vif_dbf;
static uint32_t vif_mask, vif_row[4], vif_col[4];
uint32_t rr_vu1_top;
uint32_t rr_vu1_itop;
unsigned long long rr_vu1_starts, rr_vu1_unpack_oob, rr_vu1_unpack_fmt[16], rr_vu1_mode_nz, rr_vu1_entry[256];

extern void rr_vu1_run(uint32_t pc, int cont);
extern void rr_vu1_invalidate_micro(void);
static void gif_parse(const uint32_t *p, uint32_t qw);
void rr_gs_take_kick_breakdown(double *vu1_ms, double *gif_ms, double *mscal, double *xgkicks) {
#ifdef _WIN32
    LARGE_INTEGER fq; QueryPerformanceFrequency(&fq);
    const double k = 1000.0 / (double)fq.QuadPart;
#else
    const double k = 0.0;
#endif
    *vu1_ms = (double)rr_gs_prof_vu1_ticks * k; *gif_ms = (double)rr_gs_prof_gif_ticks * k;
    extern unsigned long long rr_vu1_insns;
    static unsigned long long last_insns;
    *mscal = (double)rr_gs_prof_mscal; *xgkicks = (double)(rr_vu1_insns - last_insns);   /* VU1 instruction pairs */
    last_insns = rr_vu1_insns;
    rr_gs_prof_vu1_ticks = rr_gs_prof_gif_ticks = 0; rr_gs_prof_mscal = rr_gs_prof_xgkicks = 0;
}
/* XGKICK: GIF packet in VU1 data memory, runs until a tag with EOP (bounded by memory end). */
void rr_gif_xgkick(const uint32_t *p) {
    const uint32_t *end = rr_vu1_data + 4096; const uint32_t *q = p; uint32_t qw = 0;
    while (q < end) {
        uint64_t lo = ((const uint64_t *)q)[0];
        uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3, nreg = (lo >> 60) & 15; if (!nreg) nreg = 16;
        uint32_t n = 1 + (flg == 0 ? nloop * nreg : flg == 1 ? (nloop * nreg + 1) / 2 : nloop);
        q += n * 4; qw += n;
        if ((lo >> 15) & 1) break;
    }
    if (q > end) { rr_vif_bad++; return; }
    rr_gs_prof_xgkicks++;
    { static int dbg; if (rr_gs_trace_on() && dbg < 25) { dbg++; uint64_t t0 = ((const uint64_t *)p)[0]; fprintf(stderr, "[xgk] qoff=%u qw=%u nloop=%u nreg=%u v0=%08x %08x %08x %08x", (unsigned)((p - rr_vu1_data) / 4), qw, (unsigned)(t0 & 0x7FFF), (unsigned)((t0 >> 60) & 15), p[4*3+0], p[4*3+1], p[4*3+2], p[4*3+3]); fputc(10, stderr); if (dbg == 2) for (uint32_t k = 0; k < 20; k++) fprintf(stderr, "  xyzf[%u] %08x %08x %08x %08x%c", k, p[(2+2*k)*4], p[(2+2*k)*4+1], p[(2+2*k)*4+2], p[(2+2*k)*4+3], 10); } }
    gif_parse(p, qw);
}
static void vu1_start(int cont, uint32_t imm) {
    rr_vu1_starts++;
    if (rr_vu1_dump_on() && rr_vu1_starts >= 5000 && rr_vu1_starts < 5003) {
        int nz = 0; for (int i = 0; i < 4096; i++) nz += rr_vu1_data[i] != 0;
        fprintf(stderr, "[vu1dump] start=%llu cont=%d imm=%x tops=%x base=%x off=%x itop=%x nz=%d\n", rr_vu1_starts, cont, imm, vif_tops, vif_base, vif_offset, vif_itop, nz);
        for (int q = 0; q < 1024; q++) { const uint32_t *d = &rr_vu1_data[q*4]; if (d[0]|d[1]|d[2]|d[3]) { static int c; if (c++ < 40) fprintf(stderr, " q%d: %08x %08x %08x %08x\n", q, d[0], d[1], d[2], d[3]); } }
    }
    if (!cont) rr_vu1_entry[(imm >> 3) & 255]++;
    rr_vu1_top = vif_tops;
    rr_vu1_itop = vif_itop;
    vif_dbf ^= 1;
    vif_tops = vif_base + (vif_dbf ? vif_offset : 0);
    const int64_t t0 = rr_gs_qpc();
    rr_vu1_run(imm & 0x7FF, cont);
    rr_gs_prof_vu1_ticks += rr_gs_qpc() - t0;
    rr_gs_prof_mscal++;
}

static void vu1_unpack(uint32_t fmt, uint32_t m_bit, uint32_t cnt, uint32_t imm, const uint32_t *src) {
    uint32_t addr = imm & 0x3FF, usn = (imm >> 14) & 1;
    if ((imm >> 15) & 1) addr = (addr + vif_tops) & 0x3FF;
    rr_vu1_unpack_fmt[fmt]++;
    if (vif_mode) rr_vu1_mode_nz++;
    uint32_t cl = vif_cl, wl = vif_wl ? vif_wl : 1;
    static const uint8_t comps[16] = {1, 1, 1, 0, 2, 2, 2, 0, 3, 3, 3, 0, 4, 4, 4, 4};
    static const uint8_t width[16] = {32, 16, 8, 0, 32, 16, 8, 0, 32, 16, 8, 0, 32, 16, 8, 5};
    uint32_t vn = comps[fmt], w = width[fmt];
    if (!vn) return;
    if (!m_bit && cl <= wl && w == 32) {
        if (addr + cnt > 1024) {
            if (addr >= 1024) { rr_vu1_unpack_oob++; return; }
            cnt = 1024 - addr;
            rr_vu1_unpack_oob++;
        }
        uint32_t *out = &rr_vu1_data[addr * 4];
        if (vn == 4) {
            memcpy(out, src, cnt * 16u);
        } else if (vn == 3) {
            for (uint32_t i = 0; i < cnt; i++, out += 4, src += 3) {
                out[0] = src[0]; out[1] = src[1]; out[2] = src[2]; out[3] = 0;
            }
        } else if (vn == 2) {
            for (uint32_t i = 0; i < cnt; i++, out += 4, src += 2) {
                out[0] = src[0]; out[1] = src[1]; out[2] = 0; out[3] = 0;
            }
        } else {
            for (uint32_t i = 0; i < cnt; i++, out += 4, src += 1) {
                uint32_t x = src[0];
                out[0] = x; out[1] = x; out[2] = x; out[3] = x;
            }
        }
        return;
    }
    uint32_t bitpos = 0, dst = addr, cyc = 0;
    const uint32_t skip = (cl > wl) ? (cl - wl) : 0u;
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t v[4] = {0, 0, 0, 0};
        for (uint32_t c = 0; c < vn; c++) {
            uint32_t x;
            if (w == 32) x = src[bitpos >> 5];
            else if (w == 16) { x = (src[bitpos >> 5] >> (bitpos & 31)) & 0xFFFF; if (!usn) x = (uint32_t)(int32_t)(int16_t)x; }
            else if (w == 8) { x = (src[bitpos >> 5] >> (bitpos & 31)) & 0xFF; if (!usn) x = (uint32_t)(int32_t)(int8_t)x; }
            else { uint32_t q = (src[bitpos >> 5] >> (bitpos & 31)) & 0xFFFF; /* RGBA5551 */
                   x = (c == 0) ? (q & 31) << 3 : (c == 1) ? ((q >> 5) & 31) << 3 : (c == 2) ? ((q >> 10) & 31) << 3 : ((q >> 15) & 1) << 7; }
            bitpos += (w == 5) ? (c == 3 ? 16 : 0) : w;
            v[c] = x;
        }
        if (vn == 1) v[1] = v[2] = v[3] = v[0];
        else if (vn == 2) { v[2] = v[3] = 0; }
        else if (vn == 3) v[3] = 0;
        if (dst >= 1024) { rr_vu1_unpack_oob++; return; }
        uint32_t *out = &rr_vu1_data[dst * 4];
        if (!m_bit) {
            out[0] = v[0]; out[1] = v[1]; out[2] = v[2]; out[3] = v[3];
        } else {
            uint32_t mc = cyc > 3 ? 3 : cyc;
            uint32_t mask = vif_mask >> (mc * 8u);
            for (uint32_t c = 0; c < 4; c++) {
                uint32_t m = (mask >> (c * 2u)) & 3u;
                if (m == 0u) out[c] = v[c];
                else if (m == 1u) out[c] = vif_row[c];
                else if (m == 2u) out[c] = vif_col[mc];
            }
        }
        dst++;
        if (++cyc == wl) { cyc = 0; dst += skip; }
    }
}

static void vif_parse_w(const uint32_t *p, uint32_t words) {
    const uint32_t *end = p + words;
    while (p < end) {
        uint32_t w = *p++, cmd = (w >> 24) & 0x7F, num = (w >> 16) & 0xFF, imm = w & 0xFFFF;
        rr_vif_cmds[cmd]++;
        if (cmd == 0x50 || cmd == 0x51) {
            uint32_t n = imm ? imm : 65536;
            if (p + n * 4 > end) { rr_vif_bad++; return; }
            gif_parse(p, n); p += n * 4;
        } else if (cmd >= 0x60) {
            static const uint8_t bits[16] = {32, 16, 8, 4, 32 * 2, 16 * 2, 8 * 2, 16, 32 * 3, 16 * 3, 8 * 3, 16, 32 * 4, 16 * 4, 8 * 4, 16};
            uint32_t b = bits[cmd & 15], cnt = num ? num : 256;
            uint32_t words = (cnt * b + 31) / 32;
            rr_vif_unpack_qw += cnt;
            vu1_unpack(cmd & 15, (cmd >> 4) & 1, cnt, imm, p);
            p += words;
        } else if (cmd == 0x01) { vif_cl = imm & 255; vif_wl = (imm >> 8) & 255;
        } else if (cmd == 0x02) vif_offset = imm & 0x3FF;
        else if (cmd == 0x03) { vif_base = imm & 0x3FF; vif_tops = vif_base; vif_dbf = 0; }
        else if (cmd == 0x04) vif_itop = imm & 0x3FF;
        else if (cmd == 0x05) vif_mode = imm & 3;
        else if (cmd == 0x14 || cmd == 0x17) vu1_start(cmd == 0x17, imm);
        else if (cmd == 0x4A) {
            uint32_t n = (num ? num : 256) * 2, dst = imm * 2;   /* imm = dest in 64-bit instr units */
            if (p + n > end) { rr_vif_bad++; return; }
            for (uint32_t i = 0; i < n; i++) rr_vu1_micro[(dst + i) & 4095] = p[i];
            rr_vu1_invalidate_micro();
            rr_vu1_mpg_words += n; rr_vu1_mpg_blocks++; p += n;
        }
        else if (cmd == 0x20) { if (p < end) vif_mask = *p++; }               /* STMASK */
        else if (cmd == 0x30) { if (p + 4 <= end) { memcpy(vif_row, p, 16); p += 4; } else p = end; } /* STROW */
        else if (cmd == 0x31) { if (p + 4 <= end) { memcpy(vif_col, p, 16); p += 4; } else p = end; } /* STCOL */
    }
}

/* Host equivalent of the scratchpad VIF1 packet BASE/OFFSET sent by vu1_init_double_buffer. */
void rr_vif_set_double_buffer(uint32_t base, uint32_t off) { vif_base = base & 0x3FF; vif_offset = off & 0x3FF; vif_tops = vif_base; vif_dbf = 0; }

static void vif_parse(const uint32_t *p, uint32_t qw) { vif_parse_w(p, qw * 4); }
/* Chain tag with inline data (CNT/NEXT/CALL/END): TTE VIF codes in tag words 2-3, then qwc quadwords right after the tag. */
static void tag_payload(const uint32_t *t, uint32_t qwc) { vif_parse_w(t + 2, 2 + qwc * 4); }

void rr_vif_walk(uint32_t tadr) {
    uint32_t ret[8]; int sp = 0, guard = 0;
    for (;;) {
        if (tadr < 0x10000u || (tadr & 0xF) || ++guard > 2000000) return;
        const uint32_t *t = (const uint32_t *)(uintptr_t)tadr;
        uint32_t id = (t[0] >> 28) & 7, qwc = t[0] & 0xFFFF, addr = t[1];
        rr_gs_tags++;
        switch (id) {
        case 3: rr_gs_refs++; rr_gs_qwords += qwc; if (addr >= 0x10000u && qwc) vif_parse((const uint32_t *)(uintptr_t)addr, qwc); tadr += 16; break;          /* REF: data at addr */
        case 2: rr_gs_qwords += qwc; tag_payload(t, qwc); tadr = addr; break;                        /* NEXT */
        case 5: if (sp < 8) ret[sp++] = tadr + 16 + qwc * 16; rr_gs_qwords += qwc; tag_payload(t, qwc); tadr = addr; break; /* CALL */
        case 6: if (!sp) return; tadr = ret[--sp]; break;                       /* RET */
        case 7: tag_payload(t, qwc); return;                                                          /* END */
        default: tag_payload(t, qwc); tadr += 16 + qwc * 16; break;                                   /* CNT etc. */
        }
    }
}

static double rr_gs_kick_ms_accum = 0.0;
double rr_gs_take_kick_ms(void) { double v = rr_gs_kick_ms_accum; rr_gs_kick_ms_accum = 0.0; return v; }

extern uint32_t rr_cop0_count(void);
extern void rr_clock_pause(void);
extern void rr_clock_resume(void);
void gs_ot_kick(void) {
    rr_clock_pause(); /* host GS/VU1 emulation time is not EE time (see host_clock.c) */
    uint32_t cop0_before = rr_cop0_count();
#ifdef _WIN32
    LARGE_INTEGER t0, t1, fq;
    QueryPerformanceCounter(&t0);
#endif
    gs_ot_finalize_frame();
    if (!g_gs_ot) { rr_clock_resume(); return; }
    rr_gs_kicks++;
    rr_gs_frame_tris = rr_gs_tris; rr_gs_tris_total += rr_gs_tris; rr_gs_tris = 0;
    /* frame's vertex list is complete only after VU1 ran inside the walk below; consumers read it next kick */
    rr_gs_nverts = 0;
    rr_gs_ntriv = 0;
    gsx.prmodecont = 0;
    gsx.dirty = 1;
    rr_vif_walk(g_gs_ot->kick_tags + (uint32_t)g_gs_ot->frame * 0x50u);
    {   /* RR_GS_HASH=1: per-kick FNV-1a of the translated triangle stream (interpreter vs AOT VU1 equivalence runs) */
        static int hash_on = -1;
        if (hash_on < 0) hash_on = getenv("RR_GS_HASH") != NULL;
        if (__builtin_expect(hash_on, 0)) {
            uint64_t h = 1469598103934665603ull;
            const uint8_t *b = (const uint8_t *)rr_gs_tri_verts;
            const size_t nb = (size_t)rr_gs_ntriv * sizeof(rr_gs_tri_verts[0]);
            for (size_t i = 0; i < nb; i++) { h ^= b[i]; h *= 1099511628211ull; }
            extern uint32_t rr_vu1_data[4096];
            uint64_t hv = 1469598103934665603ull;
            for (int i = 0; i < 4096; i++) { hv ^= rr_vu1_data[i]; hv *= 1099511628211ull; }
            fprintf(stderr, "[gshash] kick=%llu ntriv=%u tri=%016llx vu1mem=%016llx\n", rr_gs_kicks, rr_gs_ntriv,
                    (unsigned long long)h, (unsigned long long)hv);
        }
    }
    /* Exclude synchronous host VU1/GS kick time from D_001F4AD0.last_count so perf_frame_end measures EE CPU
     * time (async DMA on PS2 takes ~0 EE cycles) instead of triggering PS2 >81% emergency object culling. */
    *(uint32_t *)(uintptr_t)0x001F4AD0u += (rr_cop0_count() - cop0_before);
    rr_clock_resume();
#ifdef _WIN32
    QueryPerformanceCounter(&t1);
    QueryPerformanceFrequency(&fq);
    rr_gs_kick_ms_accum += (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)fq.QuadPart;
#endif
    if (rr_gs_trace_on() && (rr_gs_kicks % 600) == 1) {
        fprintf(stderr, "[vif] MSCAL=%llu MSCNT=%llu DIRECT=%llu UNPACK_qw=%llu MPG=%llu bad=%llu | gif PACKED=%llu REGLIST=%llu IMAGE=%llu prims:",
                rr_vif_cmds[0x14], rr_vif_cmds[0x17], rr_vif_cmds[0x50] + rr_vif_cmds[0x51], rr_vif_unpack_qw, rr_vif_cmds[0x4A],
                rr_vif_bad, rr_gif_tags[0], rr_gif_tags[1], rr_gif_tags[2] + rr_gif_tags[3]);
        for (int i = 0; i < 8; i++) fprintf(stderr, " %llu", rr_gif_prims[i]);
        fprintf(stderr, "\n[vif] A+D regs:");
        for (int i = 0; i < 256; i++) if (rr_gif_ad_regs[i]) fprintf(stderr, " %02x=%llu", i, rr_gif_ad_regs[i]);
        fprintf(stderr, "\n[vu1] starts=%llu unpack_oob=%llu mode_nz=%llu entries:", rr_vu1_starts, rr_vu1_unpack_oob, rr_vu1_mode_nz);
        for (int i = 0; i < 256; i++) if (rr_vu1_entry[i]) fprintf(stderr, " %x=%llu", i * 8, rr_vu1_entry[i]);
        { extern unsigned long long rr_vu1_insns, rr_vu1_xgkicks, rr_vu1_runaway, rr_vu1_unsup_op[256];
          fprintf(stderr, "\n[vu1x] insns=%llu xgkick=%llu runaway=%llu unsup:", rr_vu1_insns, rr_vu1_xgkicks, rr_vu1_runaway);
          for (int i = 0; i < 256; i++) if (rr_vu1_unsup_op[i]) fprintf(stderr, " %x=%llu", i, rr_vu1_unsup_op[i]); }
        fprintf(stderr, "\n[gsv] nonadc=%llu inscreen=%llu x=[%x,%x] y=[%x,%x]", (unsigned long long)rr_gs_stat_n, (unsigned long long)rr_gs_stat_in, rr_gs_stat_minx, rr_gs_stat_maxx, rr_gs_stat_miny, rr_gs_stat_maxy);
        fprintf(stderr, "\n[gs] tris/frame(last)=%llu total=%llu verts(last)=%u tex0=%llu by prim: tri=%llu strip=%llu fan=%llu sprite=%llu",
                rr_gs_frame_tris, rr_gs_tris_total, rr_gs_nverts, rr_gs_tex0_writes, rr_gs_prim_tris[3], rr_gs_prim_tris[4], rr_gs_prim_tris[5], rr_gs_prim_tris[6]);
        fprintf(stderr, "\n[gs] packed regs:"); for (int i = 0; i < 16; i++) if (rr_gs_packed_regs[i]) fprintf(stderr, " %x=%llu", i, rr_gs_packed_regs[i]);
        fprintf(stderr, "\n[gs] kicks=%llu tags=%llu refs=%llu qwords=%llu tme0=%llu tme1_z=%llu tme1_nz=%llu pmc=%u prm=0x%x\n",
                rr_gs_kicks, rr_gs_tags, rr_gs_refs, rr_gs_qwords,
                (unsigned long long)rr_gs_tme0, (unsigned long long)rr_gs_tme1_z, (unsigned long long)rr_gs_tme1_nz,
                gsx.prmodecont, gsx.prmode);
    }
}
