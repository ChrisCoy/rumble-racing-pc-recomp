#!/usr/bin/env python3
"""Resolve code addresses printed by rr_game / rr_legacy_exp into function names.

Usage: python tools/resolve_addrs.py <exe> <log file>   (or log on stdin with '-')

The log must contain an anchor line '... anchor <symbol>=0x<addr>' (runtime address of a known symbol); the load
slide is anchor_runtime - anchor_nm. Every 0x/8-hex-digit address after 'eip=', 'ret=', 'rip=' or 'at ' is
annotated with <function>+0xoff.
"""
import bisect
import re
import shutil
import subprocess
import sys


def load_syms(exe):
    nm = shutil.which("llvm-nm") or shutil.which("nm")
    out = subprocess.run([nm, "-n", exe], capture_output=True, text=True, check=True).stdout
    addrs, names = [], []
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1] in "tTwW":
            addrs.append(int(parts[0], 16))
            names.append(parts[2].lstrip("_") if parts[2].startswith("_") else parts[2])
    return addrs, names


def main():
    exe, log = sys.argv[1], sys.argv[2]
    text = sys.stdin.read() if log == "-" else open(log, encoding="utf-8", errors="replace").read()
    addrs, names = load_syms(exe)
    m = re.search(r"anchor (\w+)=(?:0x)?([0-9A-Fa-f]+)", text)
    slide = 0
    if m:
        sym = m.group(1)
        if sym in names:
            slide = int(m.group(2), 16) - addrs[names.index(sym)]
    pat = re.compile(r"((?:eip|ret|rip)=|at )(?:0x)?([0-9A-Fa-f]{8,16})")

    def annotate(mm):
        a = int(mm.group(2), 16) - slide
        i = bisect.bisect_right(addrs, a) - 1
        where = f"{names[i]}+0x{a - addrs[i]:x}" if i >= 0 else "?"
        return f"{mm.group(0)} <{where}>"

    for line in text.splitlines():
        print(pat.sub(annotate, line))


if __name__ == "__main__":
    main()
