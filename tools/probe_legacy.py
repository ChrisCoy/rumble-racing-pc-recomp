#!/usr/bin/env python3
"""Probe which ps2-decomp C files compile on the host; write the source list for CMake.

Usage: probe_legacy.py <host_inc_dir> <out_list.txt> <dir-under-ps2-decomp/src> [...]
<host_inc_dir> holds the generated ps2types.h + patched headers (tools/gen_host_shim.py, gen_host_headers.py).
Files are prepped (tools/legacy_common.py) and compiled and assembled (-c: inline-asm errors
only show up at codegen). Passing files are written to out_list.txt; failures to out_list.txt.skipped.
"""
import fnmatch
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from legacy_common import prep  # noqa: E402

inc, out = sys.argv[1], sys.argv[2]
MODE32 = os.environ.get("RR_LEGACY_MODE32") == "1"  # target is a 32-bit process (use the cross compiler in RR_CC)
CC = os.environ.get("RR_CC", "gcc")
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ps2-decomp")
ok_all, bad_all = [], []
excl = []
xp = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "game", "legacy_exclude.txt")
if os.path.exists(xp):
    excl = [ln.strip() for ln in open(xp) if ln.strip() and not ln.startswith("#")]
tmp = tempfile.mkdtemp()
for d in sys.argv[3:]:
    base = os.path.join(root, "src", d)
    ok = bad = 0
    for f in sorted(os.listdir(base)):
        if not f.endswith(".c"):
            continue
        rel = d + "/" + f
        if any(fnmatch.fnmatch(rel, pat) for pat in excl):
            bad_all.append("%s: excluded (legacy_exclude.txt)" % rel)
            bad += 1
            continue
        t = open(os.path.join(base, f), newline="").read()
        tp = os.path.join(tmp, f)
        open(tp, "w", newline="\n").write(prep(t, MODE32))
        r = subprocess.run([CC, "-std=gnu11", "-c", "-o", os.devnull, "-DPS2_FULL_BUILD", "-w", "-Wno-error=int-conversion", "-Wno-error=incompatible-pointer-types", "-I" + inc] + (["-I" + os.path.join(root, "include")] if MODE32 else []) + [tp],
                           capture_output=True, text=True)
        if r.returncode == 0:
            ok_all.append(rel)
            ok += 1
        else:
            err = next((ln for ln in r.stderr.splitlines() if "error" in ln), "?").split("error:")[-1].strip()
            bad_all.append("%s: %s" % (rel, err))
            bad += 1
    print("%s: %d ok, %d skipped" % (d, ok, bad))
open(out, "w", newline="\n").write("\n".join(ok_all) + "\n")
open(out + ".skipped", "w", newline="\n").write("\n".join(bad_all) + "\n")
