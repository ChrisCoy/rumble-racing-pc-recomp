#!/usr/bin/env python3
"""Write host-prepped copies of the legacy sources listed in a text file.

Usage: legacy_prep.py <repo_root> <list.txt> <out_dir>
list.txt: one path per line, relative to ps2-decomp/src (e.g. game/physics/phys_body_init.c).
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from legacy_common import prep  # noqa: E402

root, lst, out = sys.argv[1:4]
MODE32 = len(sys.argv) > 4 and sys.argv[4] == "32"
n = 0
for line in open(lst):
    rel = line.strip()
    if not rel:
        continue
    t = open(os.path.join(root, "ps2-decomp", "src", rel), newline="").read()
    dst = os.path.join(out, rel)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    new = prep(t, MODE32)
    if not (os.path.exists(dst) and open(dst, newline="").read() == new):  # keep mtimes stable
        open(dst, "w", newline="\n").write(new)
    n += 1
print("legacy_prep: %d files" % n)
