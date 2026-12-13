#!/usr/bin/env python3
"""Regenerate the whole-file part of tools/ee_fpu_mask.txt from the original ELF (BYOD, ps2gamefiles/).

PCSX2 emulates the EE FPU's missing guard bits in add.s/sub.s/adda/suba/madd/msub (x86/iFPU.cpp FPU_ADD_SUB), not in
VU0 macro ops. In the decomp C both are plain float additions, so the launcher (tools/ee_fpu_cc.py) needs to know
which ones are FPU: a legacy file whose original function has FPU add-class ops and NO COP2 macro ops gets every
scalar float add/sub masked; files with both ("mixed") are listed here as a report and get explicit source lines in
the hand-kept section of ee_fpu_mask.txt.

usage: python tools/ee_fpu_mask_gen.py [build-32/legacy_src]   (rewrites the "auto" block, keeps the manual block)
"""
import csv
import re
import struct
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
ELF = REPO / "ps2gamefiles" / "extracted" / "SLUS_201.74"
MAP = REPO / "ps2-decomp" / "symbols" / "function_map.csv"
OUT = REPO / "tools" / "ee_fpu_mask.txt"
FPU_ADD_FNS = (0, 1, 24, 25, 28, 29, 30, 31)  # add sub adda suba madd msub madda msuba (.s)
AUTO_BEGIN, AUTO_END = "# --- auto (ee_fpu_mask_gen.py) ---", "# --- end auto ---"


def census(src_dir):
    elf = ELF.read_bytes()
    phoff, = struct.unpack_from("<I", elf, 0x1C)
    nph, = struct.unpack_from("<H", elf, 0x2C)
    segs = [struct.unpack_from("<IIII", elf, phoff + 32 * i)[:3] + (struct.unpack_from("<I", elf, phoff + 32 * i + 16)[0],)
            for i in range(nph)]
    segs = [(va, off, fsz) for t, off, va, fsz in segs if t == 1]

    def word(a):
        for va, off, fsz in segs:
            if va <= a < va + fsz:
                return struct.unpack_from("<I", elf, off + a - va)[0]
        return None

    rows = list(csv.DictReader(open(MAP, encoding="utf-8")))
    fmap = {r["original"]: r for r in rows}
    # files without an `@orig` header (231 in build-32, e.g. camera_depth_of_point.c, memdiff #48) are found through
    # function_map's `path` column (src/<rel> == legacy_src/<rel>)
    bypath = {}
    for r in rows:
        rel = r["path"].replace("\\", "/")
        if rel.startswith("src/"):
            bypath.setdefault(rel[4:], []).append(r)
    src_dir = Path(src_dir)
    res = {}
    for p in sorted(src_dir.rglob("*.c")):
        m = re.search(r"@orig (func_[0-9A-F]{8})", p.read_text(errors="ignore")[:300])
        if m and m.group(1) in fmap:
            funcs = [fmap[m.group(1)]]
        else:
            funcs = bypath.get(p.relative_to(src_dir).as_posix(), [])
        if not funcs:
            continue
        fadd = cop2 = 0
        for r in funcs:
            a, size = int(r["address"], 16), int(r["size"])
            for k in range(0, size, 4):
                w = word(a + k)
                if w is None:
                    break
                if w >> 26 == 0x11 and (w >> 21) & 31 == 16 and (w & 63) in FPU_ADD_FNS:
                    fadd += 1
                elif w >> 26 == 0x12 and (w >> 25) & 1:
                    cop2 += 1
        res[p.stem] = (fadd, cop2)
    return res


def main():
    src = Path(sys.argv[1]) if len(sys.argv) > 1 else REPO / "build-32" / "legacy_src"
    res = census(src)
    whole = sorted(k for k, (f, c) in res.items() if f and not c)
    mixed = sorted(k for k, (f, c) in res.items() if f and c)
    text = OUT.read_text(encoding="utf-8") if OUT.exists() else AUTO_BEGIN + "\n" + AUTO_END + "\n"
    head, rest = text.split(AUTO_BEGIN, 1)
    tail = rest.split(AUTO_END, 1)[1]
    auto = [AUTO_BEGIN, "# whole file: FPU add-class ops and no COP2 macro ops in the original (%d files)" % len(whole)]
    auto += whole
    auto += ["# mixed FPU + VU0 (%d files): only the source lines listed in the manual section are masked" % len(mixed)]
    auto += ["#   " + " ".join(mixed[i:i + 6]) for i in range(0, len(mixed), 6)]
    auto.append(AUTO_END)
    OUT.write_text(head + "\n".join(auto) + tail, encoding="utf-8", newline="\n")
    print("whole %d, mixed %d -> %s" % (len(whole), len(mixed), OUT))


if __name__ == "__main__":
    main()
