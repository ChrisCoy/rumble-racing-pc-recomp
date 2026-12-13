#!/usr/bin/env python3
"""Generate a host-compilable ps2types.h from ps2-decomp/include/ps2types.h.

The decompiled PS2 C code includes "ps2types.h" (types, GP32() macros, VU0 math helpers). For the
native PC build we keep those semantics but replace the R5900 inline-asm primitives with portable
equivalents, and use 64-bit-safe typedefs for uintptr_t/size_t. Fixed PS2 addresses (ps2_gp,
D_XXXXXXXX) stay valid because rr_compat identity-maps the EE RAM range (see include/rr/compat).

Usage: gen_host_shim.py <ps2-decomp/include/ps2types.h> <out/ps2types.h>
"""
import sys

src, dst = sys.argv[1], sys.argv[2]
MODE32 = len(sys.argv) > 3 and sys.argv[3] == "32"  # optional 3rd arg: 32 = target is a 32-bit process
s = open(src, newline="").read().replace("\r\n", "\n")

def sub(old, new, required=True):
    global s
    if old not in s:
        if required:
            raise SystemExit("gen_host_shim: pattern not found:\n" + old)
        return
    s = s.replace(old, new, 1)

sub('    f32 r;\n    __asm__("sqrt.s %0, %1" : "=f"(r) : "f"(x));\n    return r;', "    return __builtin_sqrtf(x);")
sub('    f32 r;\n    __asm__("abs.s %0, %1" : "=f"(r) : "f"(x));\n    return r;', "    return __builtin_fabsf(x);")
for line in ("#define __builtin_sqrtf(x)  ps2_sqrtf(x)\n", "#define __builtin_fabsf(x)  ps2_fabsf(x)\n"):
    sub(line, "")  # would recurse into the __builtin_* used by the portable bodies; sqrtf()/fabsf() macros stay
sub('#define __builtin_mips_mfc0(reg, sel) ({ u32 _r; __asm__ volatile("mfc0 %0, $" #reg : "=r"(_r)); _r; })',
    "#define __builtin_mips_mfc0(reg, sel) 0u")
if MODE32 is False:  # 64-bit host: pointer-sized typedefs must be 64 bit; in a 32-bit build the originals are right
    sub("typedef u32                uintptr_t;", "typedef unsigned long long uintptr_t;")
    sub("typedef s32                intptr_t;", "typedef long long          intptr_t;")
    sub("typedef u32                size_t;", "typedef unsigned long long size_t;")
    sub("typedef s32                ssize_t;", "typedef long long          ssize_t;")
if MODE32:  # the 32-bit stack/heap are not guaranteed 16-byte aligned where the original had lq/sq: use unaligned vector accesses
    sub("typedef u64 __attribute__((__vector_size__(16), aligned(16))) u128;", "typedef u64 __attribute__((__vector_size__(16), aligned(1))) u128;")
sub("typedef s32                bool;\n#define true  1\n#define false 0\n", "")
i = s.index("/* One 128-bit transfer")
s = s[:i] + """extern void *rr_fn_resolve(u32 value); /* rr_compat: legacy function-pointer value -> host function */
extern u32 rr_fn_encode(void *fn);      /* rr_compat: host function -> value to store in legacy memory (PS2 address / synthetic id) */
#define RR_SLOT_RD(T, base, idx) ((T *)(uintptr_t)((u32 *)(uintptr_t)(base))[(idx)])
#define RR_SLOT_WR(base, idx, v) (((u32 *)(uintptr_t)(base))[(idx)] = (u32)(uintptr_t)(v))
#define ps2_copy_qword(dst, src) __builtin_memcpy((void *)(unsigned long)(dst), (const void *)(unsigned long)(src), 16)
extern u32 rr_cop0_count(void); /* host clock at 294.912 MHz (src/game/overrides/host_clock.c) */
static inline u32 ps2_mfc0_count(void) { return rr_cop0_count(); }
static inline u32 ps2_mfc0_status(void) { return 0; }
static inline void ps2_di(void) {}
static inline void ps2_ei(void) {}
static inline void ps2_sync_l(void) {}
static inline void ps2_sync_p(void) {}
static inline u32 ps2_cfc2_vi28(void) { return 0; }
static inline void ps2_ctc2_vi28(u32 v) { (void)v; }
static inline void ps2_call_00156830(const void *qptr, u32 mode) { (void)qptr; (void)mode; }
/* EE COP1 rounding (legacy_common.fix_ee_trig_index): mul.s rounds toward zero and flushes denormals; cvt.w.s
 * truncates and saturates. x86 SSE rounds to nearest, so a product just below an integer (pi/4 * 16384/(2*pi) =
 * 2047.99997) becomes 2048.0 natively but 2047.9998 on the EE: a different sin/cos table index. */
static inline f32 ps2_mul_s(f32 a, f32 b) {
    double d = (double)a * (double)b;      /* exact: 24x24 -> 48-bit mantissa */
    union { f32 f; u32 u; } v;
    v.f = (f32)d;                          /* round to nearest (overflow -> inf) */
    if ((d >= 0.0) ? ((double)v.f > d) : ((double)v.f < d)) v.u -= 1U;   /* one step toward zero */
    if ((v.u & 0x7F800000U) == 0U) v.u &= 0x80000000U;                    /* denormal -> signed zero */
    return v.f;
}
/* EE div.s by zero (or a denormal, read as zero) does not produce inf/NaN: the result is +-FLT_MAX with the xor of
 * both signs (also for 0/0). Natively 1/0 = inf and a later 0 * inf = NaN where the EE gets 0 * MAX = 0
 * (legacy_common.fix_ee_div_zero sites). Finite overflows already saturate to MAX under the game's RZ MXCSR. */
static inline f32 ps2_div_s(f32 a, f32 b) {
    union { f32 f; u32 u; } x, y;
    x.f = a; y.f = b;
    if ((y.u & 0x7F800000U) == 0U) { x.u = ((x.u ^ y.u) & 0x80000000U) | 0x7F7FFFFFU; return x.f; }
    return a / b;
}
static inline s32 ps2_cvt_w_s(f32 x) {
    if (x >= 2147483648.0f) return 0x7FFFFFFF;
    if (x <= -2147483648.0f) return (s32)0x80000000U;
    return (s32)x;
}
#endif
"""
open(dst, "w", newline="\n").write(s)
