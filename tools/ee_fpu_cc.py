#!/usr/bin/env python3
"""Compiler launcher for the legacy (decomp) C: EE FPU rounding per instruction kind.

The R5900 FPU rounds add.s/sub.s/mul.s (and VU0) toward zero and flushes denormals, but div.s/sqrt.s round to
nearest; libgcc soft-float doubles are IEEE round-to-nearest. The game thread runs with MXCSR = RZ+FTZ+DAZ
(`rr_ee_fpu_enter`, src/game/overrides/ee_fpu.c, the same mode PCSX2 uses for the EE), and this launcher compiles each
generated legacy_src/*.c to assembly and brackets every SSE divide / square root / double-precision arithmetic
instruction with `ldmxcsr rr_mxcsr_div` ... `ldmxcsr rr_mxcsr_game` (registers and flags untouched, so the rewrite is
exact). Both words default to the host mode (0x1F80), so binaries that never call rr_ee_fpu_enter behave as before.

Second rewrite, at the LLVM IR level: PCSX2 emulates the EE FPU's missing guard bits in add/sub (x86/iFPU.cpp
FPU_ADD_SUB: the operand with the smaller exponent loses its low expdiff-1 mantissa bits, only its sign at expdiff >= 25)
but not in VU0 macro ops. Files / source lines listed in tools/ee_fpu_mask.txt (FPU code, see ee_fpu_mask_gen.py) get
their scalar `fadd/fsub float` replaced by an always-inline masked helper (C -> -O2 IR without vectorizers -> rewrite
-> asm). RR_EE_FPU_MASK=0 disables it (A/B).

Usage (CMake C_COMPILER_LAUNCHER): python ee_fpu_cc.py <cc> <args...> -o <obj> -c <src>
Files outside legacy_src/ and src/mods/<mod>/ are compiled unchanged.
"""
import os
import re
import subprocess
import sys

NEAREST_OPS = ("divss", "divps", "sqrtss", "sqrtps",
               "divsd", "divpd", "sqrtsd", "sqrtpd", "addsd", "addpd", "subsd", "subpd", "mulsd", "mulpd",
               "cvtsd2ss", "cvtpd2ps")
_OP_RE = re.compile(r"^\s+(?:" + "|".join(NEAREST_OPS) + r")\s")


def rewrite(asm, x64):
    div = "rr_mxcsr_div(%rip)" if x64 else "_rr_mxcsr_div"
    game = "rr_mxcsr_game(%rip)" if x64 else "_rr_mxcsr_game"
    out, n, open_ = [], 0, False
    for line in asm.splitlines(keepends=True):
        hit = bool(_OP_RE.match(line))
        if hit and not open_:
            out.append("\tldmxcsr\t%s\n" % div)
            open_ = True
        elif not hit and open_:
            out.append("\tldmxcsr\t%s\n" % game)
            open_ = False
        if hit:
            n += 1
        out.append(line)
    if open_:
        out.append("\tldmxcsr\t%s\n" % game)
    return "".join(out), n


MASK_LIST = os.path.join(os.path.dirname(os.path.abspath(__file__)), "ee_fpu_mask.txt")

# fadd/fsub with the PCSX2 FPU_ADD_SUB operand masking; shl by an out-of-range amount only feeds unselected arms
_HELPER = """
define internal float @rr_ee_%(op)s_s(float %%a, float %%b) #%(attr)s {
  %%ia = bitcast float %%a to i32
  %%ib = bitcast float %%b to i32
  %%sa = lshr i32 %%ia, 23
  %%xa = and i32 %%sa, 255
  %%sb = lshr i32 %%ib, 23
  %%xb = and i32 %%sb, 255
  %%d = sub i32 %%xa, %%xb
  %%nd = sub i32 0, %%d
  %%db = add i32 %%d, -1
  %%da = add i32 %%nd, -1
  %%shb = shl i32 -1, %%db
  %%sha = shl i32 -1, %%da
  %%bpos = icmp sgt i32 %%d, 0
  %%bbig = icmp sgt i32 %%d, 24
  %%mb0 = select i1 %%bpos, i32 %%shb, i32 -1
  %%mb = select i1 %%bbig, i32 -2147483648, i32 %%mb0
  %%apos = icmp slt i32 %%d, 0
  %%abig = icmp slt i32 %%d, -24
  %%ma0 = select i1 %%apos, i32 %%sha, i32 -1
  %%ma = select i1 %%abig, i32 -2147483648, i32 %%ma0
  %%ja = and i32 %%ia, %%ma
  %%jb = and i32 %%ib, %%mb
  %%fa = bitcast i32 %%ja to float
  %%fb = bitcast i32 %%jb to float
  %%r = %(fop)s
  ret float %%r
}
"""
# -frounding-math (CMakeLists: no compile-time folding of inexact float ops, memdiff #12) emits constrained intrinsics
_CONSTRAINED = ('call float @llvm.experimental.constrained.f%(op)s.f32(float %%fa, float %%fb, '
                'metadata !"round.dynamic", metadata !"fpexcept.ignore") #%(sattr)s')
_SATTR_ID = 9998
_ATTR_ID = 9999
_FOP_RE = re.compile(r"^(\s*%[-\w.$]+ = )f(add|sub)(?: [a-z]+)* float ([^,]+), ([^,]+?)((?:, !dbg !\d+)?)\s*$")
_CFOP_RE = re.compile(r"^(\s*%[-\w.$]+ = )(?:tail )?call float @llvm\.experimental\.constrained\.f(add|sub)\.f32\("
                      r"float ([^,]+), float ([^,]+), metadata !\"round\.(?:dynamic|towardzero)\", metadata !\"fpexcept\.ignore\"\)"
                      r"((?: #\d+)?)((?:, !dbg !\d+)?)\s*$")
_DBG_RE = re.compile(r"^!(\d+) = !DILocation\(line: (\d+),")


def mask_policy(stem):
    """None (no masking), True (whole file) or a set of source lines."""
    if os.environ.get("RR_EE_FPU_MASK", "1") == "0":
        return None
    try:
        lines = open(MASK_LIST, encoding="utf-8").read().splitlines()
    except OSError:
        return None
    for ln in lines:
        ln = ln.split("#", 1)[0].strip()
        if not ln:
            continue
        name, _, rest = ln.partition(":")
        if name.strip() == stem:
            return _LinePolicy(rest) if rest.strip() else True
    return None


class _LinePolicy:
    """`L1,A-B,...` = only those lines; `~A-B,...` = every line except those (e.g. the file's VU0 helpers)."""

    def __init__(self, spec):
        spec = spec.strip()
        self.invert = spec.startswith("~")
        self.lines = set()
        for x in spec.lstrip("~").split(","):
            a, _, b = x.strip().partition("-")
            if a:
                self.lines.update(range(int(a), int(b or a) + 1))

    def __contains__(self, line):
        return line is not None and ((line in self.lines) != self.invert)


def rewrite_ir(ir, policy):
    """Route scalar fadd/fsub float through @rr_ee_add_s/@rr_ee_sub_s (whole file, or the given debug lines)."""
    lines = ir.splitlines(keepends=True)
    dbg_line = {}
    if policy is not True:
        for ln in lines:
            m = _DBG_RE.match(ln)
            if m:
                dbg_line[m.group(1)] = int(m.group(2))
    strict = any(_CFOP_RE.match(ln) for ln in lines)   # -frounding-math IR: constrained intrinsics, strictfp
    out, n = [], 0
    for ln in lines:
        m = _FOP_RE.match(ln)
        if m and (policy is True or (m.group(5) and dbg_line.get(m.group(5).rsplit("!", 1)[1]) in policy)):
            ln = "%scall float @rr_ee_%s_s(float %s, float %s)%s\n" % m.group(1, 2, 3, 4, 5)
            n += 1
        m = _CFOP_RE.match(ln)
        if m and (policy is True or (m.group(6) and dbg_line.get(m.group(6).rsplit("!", 1)[1]) in policy)):
            ln = "%scall float @rr_ee_%s_s(float %s, float %s)%s%s\n" % m.group(1, 2, 3, 4, 5, 6)
            n += 1
        out.append(ln)
    if n:
        for op in ("add", "sub"):
            fop = (_CONSTRAINED % {"op": op, "sattr": _SATTR_ID}) if strict else "f%s float %%fa, %%fb" % op
            out.append(_HELPER % {"op": op, "attr": _ATTR_ID, "fop": fop})
            decl = "@llvm.experimental.constrained.f%s.f32(" % op
            if strict and not any(ln.startswith("declare") and decl in ln for ln in lines):
                out.append("declare float %sfloat, float, metadata, metadata)\n" % decl)
        out.append("attributes #%d = { alwaysinline nounwind%s }\n" % (_ATTR_ID, " strictfp" if strict else ""))
        if strict:
            out.append("attributes #%d = { strictfp }\n" % _SATTR_ID)
    return "".join(out), n


def main(argv):
    cc, args = argv[0], argv[1:]
    try:
        src = args[args.index("-c") + 1]
        obj = args[args.index("-o") + 1]
    except (ValueError, IndexError):
        return subprocess.call([cc] + args)
    norm = src.replace("\\", "/")
    # EE code = the generated decomp C, plus the debug mods (src/mods/<mod>/*.c), which the PS2 side runs as
    # ee-gcc -msingle-float FPU code (memdiff #42); src/mods/rr_mods.c is native-only glue
    if not norm.endswith(".c") or ("/legacy_src/" not in norm and not re.search(r"/src/mods/[^/]+/", norm)):
        return subprocess.call([cc] + args)
    asm_path = obj + ".s"
    s_args = list(args)
    s_args[s_args.index("-c")] = "-S"
    s_args[s_args.index("-o") + 1] = asm_path
    policy = mask_policy(os.path.splitext(os.path.basename(norm))[0])
    if policy is not None:
        ll_path = obj + ".ll"
        ir_args = list(s_args)
        ir_args[ir_args.index("-o") + 1] = ll_path
        rc = subprocess.call([cc] + ir_args + ["-emit-llvm", "-fno-vectorize", "-fno-slp-vectorize"])
        if rc:
            return rc
        with open(ll_path, "r", encoding="utf-8", errors="surrogateescape") as f:
            ir = f.read()
        ir, _ = rewrite_ir(ir, policy)
        with open(ll_path, "w", encoding="utf-8", errors="surrogateescape", newline="\n") as f:
            f.write(ir)
        # IR input: drop the source-only args (dependency files, defines, includes are ignored with a warning)
        ll_args = [a for a in s_args if a != src]
        for flag in ("-MD", "-MMD"):
            while flag in ll_args:
                ll_args.remove(flag)
        for flag in ("-MT", "-MF"):
            while flag in ll_args:
                i = ll_args.index(flag)
                del ll_args[i:i + 2]
        rc = subprocess.call([cc] + ll_args + [ll_path, "-Wno-unused-command-line-argument"])
        if rc:
            return rc
        os.remove(ll_path)
    else:
        rc = subprocess.call([cc] + s_args)
        if rc:
            return rc
    with open(asm_path, "r", encoding="utf-8", errors="surrogateescape") as f:
        asm = f.read()
    x64 = "x86_64" in os.path.basename(cc) or "-m64" in args
    asm, _ = rewrite(asm, x64)
    with open(asm_path, "w", encoding="utf-8", errors="surrogateescape", newline="\n") as f:
        f.write(asm)
    rc = subprocess.call([cc, "-c", asm_path, "-o", obj])
    if rc == 0:
        os.remove(asm_path)
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
