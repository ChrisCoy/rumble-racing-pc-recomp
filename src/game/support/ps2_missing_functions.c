/* Host stand-ins for PS2 functions that exist in the retail ELF but have no decompiled source, so no host symbol.
 * Their PS2 address appears as data (callback pointers); register a host function at that address. */
extern void rr_fn_register_ps2(unsigned addr, void *fn);

/* 0x001C0440 (60 insns, no decomp source): vertex callback of fx_mesh_grid_create (set by fx_subsystems_init /
 * fx_mesh_grid_sys_init). EABI f12=y, f13=x, f14=z, a0=out: the unit-sphere point at polar x / azimuth y from the
 * 16K sine LUT *D_001F2044 (cos = index + 0x1000), times z (VU0 vmulx.xyzw), w = 1.0:
 *   out = z * (sin x * sin y, cos x, sin x * cos y, 0); out.w = 1.0   (x == 0 -> (0, 1, 0); y == 0 -> (0, cos, sin))
 * The no-op stand-in left the grid's vertex buffer (and so its VIF packet) zero (memdiff #49). EE mul.s / VU0 mul round
 * toward zero and flush denormals, cvt.w.s truncates: done explicitly (as gen_host_shim's ps2_mul_s / ps2_cvt_w_s) so
 * the LUT index does not depend on the caller's MXCSR. */
typedef float rr_f32_;
extern rr_f32_ *D_001F2044; /* 0x954($gp): pointer to the 16384-entry sine table */

static rr_f32_ rr_ee_mul_s_(rr_f32_ a, rr_f32_ b) {
    double d = (double)a * (double)b;
    union { rr_f32_ f; unsigned u; } v;
    v.f = (rr_f32_)d;
    if ((d >= 0.0) ? ((double)v.f > d) : ((double)v.f < d)) v.u -= 1U;
    if ((v.u & 0x7F800000U) == 0U) v.u &= 0x80000000U;
    return v.f;
}
static int rr_ee_cvt_w_s_(rr_f32_ x) {
    if (x >= 2147483648.0f) return 0x7FFFFFFF;
    if (x <= -2147483648.0f) return (int)0x80000000U;
    return (int)x;
}

static void fx_mesh_grid_callback_001C0440(rr_f32_ y, rr_f32_ x, rr_f32_ z, void *out_vertex) {
    union { unsigned u; rr_f32_ f; } k = { 0x4522F983U };   /* 16384 / (2 pi) */
    rr_f32_ *out = (rr_f32_ *)out_vertex;
    int i;
    if (x == 0.0f) {
        out[1] = 1.0f;
        out[2] = 0.0f;
        out[0] = 0.0f;
    } else {
        const rr_f32_ *tab = D_001F2044;
        int a = rr_ee_cvt_w_s_(rr_ee_mul_s_(k.f, x));
        rr_f32_ sx = tab[a & 0x3FFF];
        rr_f32_ cx = tab[(a + 0x1000) & 0x3FFF];
        if (y == 0.0f) {
            out[0] = 0.0f;
            out[1] = cx;
            out[2] = sx;
        } else {
            int b = rr_ee_cvt_w_s_(rr_ee_mul_s_(k.f, y));
            rr_f32_ sy = tab[b & 0x3FFF];
            rr_f32_ cy = tab[(b + 0x1000) & 0x3FFF];
            out[1] = cx;
            out[0] = rr_ee_mul_s_(sx, sy);
            out[2] = rr_ee_mul_s_(sx, cy);
        }
    }
    out[3] = 0.0f;
    for (i = 0; i < 4; i++) out[i] = rr_ee_mul_s_(out[i], z);   /* lqc2 / vmulx.xyzw vf12, vf9, vf11x / sqc2 */
    out[3] = 1.0f;
}

/* 0x001C1560: byte-identical to spr_vif_set_gif_eop (func_001C0EE0): sets the EOP bit of D_001ED950->gif_tag_ptr when work is pending.
 * It is slot [2] of the colour-strip vtable D_001ED910 that spr_vif_flush calls. */
extern void spr_vif_set_gif_eop(void);

__attribute__((constructor)) static void rr_missing_functions_init(void) {
    rr_fn_register_ps2(0x001C0440u, (void *)fx_mesh_grid_callback_001C0440);
    rr_fn_register_ps2(0x001C1560u, (void *)spr_vif_set_gif_eop);
}
