/* Override of func_00168170 (tail callee of render_obj_init, func_00168230), decoded from the SLUS asm.
 * obj+0x70 = sub, obj+0x78 = flags. If sub != NULL and (flags & 0x11) == 0x11:
 *   obj+0x7C = shadow_obj_alloc();  (0x25E0-byte projected-shadow object)
 *   shadow+0x25B0 = 16 bytes copied from sub+0x40 (lq/sq)
 *   shadow+0x25D0 = *(f32*)(sub+0x60)?? -- asm stores f0 (= sub->scale, lwc1 0x60(v0 base sub+0x40 -> +0x60 of sub)),
 *   shadow+0x25D8 = 0, shadow+0x25D4 = 1.3f * shadow+0x25D0
 *   shadow+0x25C0 = vf9(copy) * vf11.x  (VU0 macro vmulx; vf11 is leftover VU0 state, not modelled -> zeroed)
 * The shadow is only consumed by the (not yet native) shadow renderer. */
extern void *shadow_obj_alloc(void);

void func_00168170(void *objv)
{
    unsigned char *obj = (unsigned char *)objv;
    unsigned char *sub = *(unsigned char **)(obj + 0x70);
    unsigned flags = *(unsigned *)(obj + 0x78);
    if (!sub || (flags & 0x11u) != 0x11u) return;
    unsigned char *sh = (unsigned char *)shadow_obj_alloc();
    *(void **)(obj + 0x7C) = sh;
    if (!sh) return;
    for (int i = 0; i < 16; i++) sh[0x25B0 + i] = sub[0x40 + i];
    float s = *(float *)(sub + 0x60);
    *(float *)(sh + 0x25D0) = s;
    sh[0x25D8] = 0;
    *(float *)(sh + 0x25D4) = 1.3f * s;
    for (int i = 0; i < 16; i++) sh[0x25C0 + i] = 0;
}
