#!/usr/bin/env python3
"""Compiler launcher for the legacy (decomp) C: EE FPU rounding per instruction kind.

The R5900 FPU rounds add.s/sub.s/mul.s (and VU0) toward zero and flushes denormals, but div.s/sqrt.s round to
nearest; libgcc soft-float doubles are IEEE round-to-nearest. The game thread runs with MXCSR = RZ+FTZ+DAZ
(`rr_ee_fpu_enter`, src/game/overrides/ee_fpu.c, the same mode PCSX2 uses for the EE), and this launcher compiles each
generated legacy_src/*.c to assembly and brackets every SSE divide / square root / double-precision arithmetic
instruction with `ldmxcsr rr_mxcsr_div` ... `ldmxcsr rr_mxcsr_game` (registers and flags untouched, so the rewrite is
exact). Both words default to the host mode (0x1F80), so binaries that never call rr_ee_fpu_enter behave as before.

Usage (CMake C_COMPILER_LAUNCHER): python ee_fpu_cc.py <cc> <args...> -o <obj> -c <src>
Files outside legacy_src/ are compiled unchanged.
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


def main(argv):
    cc, args = argv[0], argv[1:]
    try:
        src = args[args.index("-c") + 1]
        obj = args[args.index("-o") + 1]
    except (ValueError, IndexError):
        return subprocess.call([cc] + args)
    norm = src.replace("\\", "/")
    if "/legacy_src/" not in norm or not norm.endswith(".c"):
        return subprocess.call([cc] + args)
    asm_path = obj + ".s"
    s_args = list(args)
    s_args[s_args.index("-c")] = "-S"
    s_args[s_args.index("-o") + 1] = asm_path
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
