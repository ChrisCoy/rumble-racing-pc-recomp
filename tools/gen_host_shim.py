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
#endif
"""
open(dst, "w", newline="\n").write(s)
