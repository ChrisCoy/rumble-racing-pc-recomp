#!/usr/bin/env python3
"""Function-level lockstep between the native port and the retail R5900 code, on the exact same RAM.

Dumps (v2): 16-word header (magic, entry, f12..f15, a0..a3, frame, nf, np, ret kind 0/1/2 = void/int/float, ret,
skip pages) + EE RAM[0x100000, 0x2000000) before the call + the same range after it.

  1. rr_game.exe with RR_ORACLE_DUMP=FROM:TO dumps every player-1 call of a hooked physics callback
     (tests/rr_game.cpp oracle_dump; native "after").
  2. `oracle_lockstep.py DUMP...` loads "before", overlays the retail ELF's executable sections (the native arena
     holds x86 trampolines there), runs the original function in ps2tr's R5900/VU0 interpreter with the same
     arguments and diffs every word either side changed. --calls lists the original's call tree.
  3. Bisect into a callee: `--snap ADDR [--nth N] --sig NF:NP[:RET] --out X.bin` runs the original on the dump and
     records RAM + arguments at the callee's entry and RAM at its return (oracle "after"); `--native X.bin` then
     replays that callee natively (rr_game.exe RR_ORACLE_REPLAY) on the same RAM and diffs native vs oracle.

Floats are compared with a relative tolerance (the EE FPU rounds toward zero, x86 to nearest).
"""
from __future__ import annotations

import argparse
import csv
import math
import os
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "ps2-decomp"))
sys.path.insert(0, os.path.join(ROOT, "tools"))

from ps2tr.r5900 import Machine, Memory  # noqa: E402
from oracle_parity import load_vu0_microcode  # noqa: E402

GAME_GP = 0x001F16F0
BASE = 0x00100000
SIZE = 0x01F00000
MAGIC = 0x3252434C
RET_MAGIC_HIT = object()


def u2f(u: int) -> float:
    return struct.unpack("<f", struct.pack("<I", u & 0xFFFFFFFF))[0]


def names() -> dict[int, str]:
    out = {}
    with open(os.path.join(ROOT, "ps2-decomp", "symbols", "function_map.csv"), newline="") as f:
        for row in csv.DictReader(f):
            out[int(row["address"], 16)] = row["readable"] or row["original"]
    return out


def exec_sections(elf: bytes):
    e_shoff = struct.unpack_from("<I", elf, 32)[0]
    e_shentsize, e_shnum = struct.unpack_from("<HH", elf, 46)
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        _, sh_type, sh_flags, sh_addr, sh_offset, sh_size = struct.unpack_from("<6I", elf, off)
        if sh_type == 1 and (sh_flags & 4) and sh_addr:   # PROGBITS + EXECINSTR
            yield sh_addr, elf[sh_offset:sh_offset + sh_size]


def code_range(elf: bytes) -> tuple[int, int]:
    secs = list(exec_sections(elf))
    return min(a for a, _ in secs), max(a + len(d) for a, d in secs)


def read_dump(path: str):
    with open(path, "rb") as f:
        hdr = list(struct.unpack("<16I", f.read(64)))
        before = f.read(SIZE)
        after = f.read(SIZE)
    assert hdr[0] == MAGIC and len(before) == SIZE and len(after) == SIZE, f"bad dump {path}"
    return hdr, before, after


def write_dump(path: str, hdr, before: bytes, after: bytes):
    with open(path, "wb") as f:
        f.write(struct.pack("<16I", *hdr))
        f.write(before)
        f.write(after)


def find_free_stack(ram: bytearray) -> int:
    """Top of a 64 KB all-zero window near the top of RAM (the native game has no PS2 stack there)."""
    for top in range(0x01FF0000, 0x01000000, -0x10000):
        if not any(ram[top - 0x10000:top]):
            return top - 0x100
    raise SystemExit("no free stack window")


def describe(hdr) -> str:
    nf, np = hdr[11], hdr[12]
    fs = ",".join(f"{u2f(hdr[2 + i]):g}" for i in range(nf))
    ints = ",".join(f"{hdr[6 + i]:08X}" for i in range(np))
    return f"entry={hdr[1]:08X} frame={hdr[10]} f=({fs}) a=({ints})"


def make_machine(hdr, before: bytes, elf: bytes):
    ram = bytearray(0x02000000)
    ram[BASE:BASE + SIZE] = before
    for addr, data in exec_sections(elf):
        ram[addr:addr + len(data)] = data
    sp = find_free_stack(ram)
    mem = Memory(ram)
    m = Machine(mem)
    load_vu0_microcode(mem, m)
    m.w(28, GAME_GP)
    m.w(29, sp)
    for i in range(4):
        m.fpr[12 + i] = hdr[2 + i]
        m.w32(4 + i, hdr[6 + i])   # EE ABI: 32-bit ints live sign-extended in the 64-bit GPRs (bgez a1 of -1, #47)
    return m, ram, sp


def compare(hdr, before: bytes, ref: bytes, got: bytes, elf: bytes, tol: float, show: int, sp: int | None,
            ref_name="oracle", got_name="native", skip: tuple[int, int] | None = None) -> int:
    lo, hi = skip if skip is not None else code_range(elf)
    words = []
    for c in range(0, SIZE, 0x1000):
        if before[c:c + 0x1000] != got[c:c + 0x1000] or got[c:c + 0x1000] != ref[c:c + 0x1000]:
            words.extend(range(c, c + 0x1000, 4))
    bad, agree = [], 0
    for i in words:
        b, n, o = before[i:i + 4], got[i:i + 4], ref[i:i + 4]
        if n == o:
            agree += n != b
            continue
        a = BASE + i
        if lo <= a < hi or (sp is not None and sp - 0x10000 <= a < sp + 0x100):
            continue
        nf, of = u2f(int.from_bytes(n, "little")), u2f(int.from_bytes(o, "little"))
        if all(map(math.isfinite, (nf, of))) and abs(nf - of) <= tol * max(1.0, abs(of)):
            agree += 1
            continue
        bad.append((a, b, n, o))
    print(f"== {describe(hdr)}: {agree} words agree, {len(bad)} differ")
    ptrs = [("a%d" % i, hdr[6 + i]) for i in range(hdr[12])]

    def rel(a):
        for name, base in ptrs:
            if 0x00100000 <= base and 0 <= a - base < 0x400:
                return f"{name}+0x{a - base:03X}"
        return ""
    for a, b, n, o in bad[:show]:
        fb, fn, fo = (u2f(int.from_bytes(x, "little")) for x in (b, n, o))
        print(f"  {a:08X} {rel(a):9s} before={b.hex()} ({fb:.6g})  {got_name}={n.hex()} ({fn:.6g})  "
              f"{ref_name}={o.hex()} ({fo:.6g})")
    return len(bad)


def run_oracle(path: str, elf: bytes, tol: float, show: int, calls: bool) -> int:
    hdr, before, after = read_dump(path)
    m, ram, sp = make_machine(hdr, before, elf)
    if calls:
        nm = names()
        for addr, name in nm.items():
            def hook(mm, addr=addr, name=name):
                fa = " ".join(f"{mm.f(k):.5g}" for k in (12, 13, 14))
                print(f"    call {name} ({addr:08X}) a0={mm.r(4) & 0xFFFFFFFF:08X} a1={mm.r(5) & 0xFFFFFFFF:08X} "
                      f"a2={mm.r(6) & 0xFFFFFFFF:08X} a3={mm.r(7) & 0xFFFFFFFF:08X} f12..14={fa} "
                      f"ra={mm.r(31) & 0xFFFFFFFF:08X}")
            m.hooks[addr] = hook
    m.call(hdr[1], max_insns=20_000_000)
    return compare(hdr, before, bytes(ram[BASE:BASE + SIZE]), after, elf, tol, show, sp)


def snap(path: str, elf: bytes, addr: int, nth: int, sig: str, out: str) -> int:
    """Run the original on the dump; record RAM + args at the nth entry of `addr` and RAM at its return."""
    hdr, before, _ = read_dump(path)
    m, ram, sp = make_machine(hdr, before, elf)
    parts = sig.split(":")
    nf, np = int(parts[0]), int(parts[1])
    rk = {"v": 0, "i": 1, "f": 2}[parts[2]] if len(parts) > 2 else 0
    state = {"n": 0, "entry": None, "done": None}

    def on_entry(mm):
        state["n"] += 1
        if state["n"] != nth or state["entry"] is not None:
            return
        h = [MAGIC, addr] + [mm.fpr[12 + i] for i in range(4)] + [mm.r(4 + i) & 0xFFFFFFFF for i in range(4)]
        h += [hdr[10], nf, np, rk, 0, 0]
        state["entry"] = (h, bytes(ram[BASE:BASE + SIZE]), mm.r(29) & 0xFFFFFFFF)
        ra = mm.r(31) & 0xFFFFFFFF

        def on_ret(m2):
            if state["done"] is None and (m2.r(29) & 0xFFFFFFFF) == state["entry"][2]:
                h2 = list(state["entry"][0])
                h2[14] = (m2.fpr[0] if rk == 2 else m2.r(2)) & 0xFFFFFFFF
                state["done"] = (h2, bytes(ram[BASE:BASE + SIZE]))
        m.hooks[ra] = on_ret
    m.hooks[addr] = on_entry
    m.call(hdr[1], max_insns=20_000_000)
    if state["done"] is None and state["entry"] is not None and addr == hdr[1]:   # top-level: returned to the caller
        h2 = list(state["entry"][0])
        h2[14] = (m.fpr[0] if rk == 2 else m.r(2)) & 0xFFFFFFFF
        state["done"] = (h2, bytes(ram[BASE:BASE + SIZE]))
    if state["done"] is None:
        print(f"callee {addr:08X} hit {state['n']} time(s), nth={nth} not captured")
        return 2
    h, entry_ram, _ = state["entry"]
    h2, ret_ram = state["done"]
    lo, hi = code_range(elf)
    h2[15] = ((lo >> 12) << 16) | ((hi + 0xFFF) >> 12)
    write_dump(out, h2, entry_ram, ret_ram)
    print(f"snapped {describe(h2)} ret={h2[14]:08X} -> {out}")
    return 0


def run_native(path: str, elf: bytes, tol: float, show: int) -> int:
    hdr, before, oracle_after = read_dump(path)
    if not hdr[15]:
        lo, hi = code_range(elf)
        hdr[15] = ((lo >> 12) << 16) | ((hi + 0xFFF) >> 12)
        write_dump(path, hdr, before, oracle_after)
    out = path + ".native"
    env = dict(os.environ, RR_ORACLE_REPLAY=os.path.abspath(path), RR_ORACLE_OUT=os.path.abspath(out),
               RR_NO_VIDEO="1", RR_NO_AUDIO="1", RR_STUB_QUIET="1", RR_GAME_SECONDS="60",
               RR_DISC_DIR=os.environ.get("RR_DISC_DIR", os.path.join(ROOT, "ps2gamefiles", "extracted")))
    p = subprocess.run([os.path.join(ROOT, "build-32", "rr_game.exe")], env=env, cwd=ROOT, capture_output=True, text=True)
    print("\n".join(l for l in p.stderr.splitlines() if l.startswith("[oracle]")))
    if p.returncode != 0 or not os.path.exists(out):
        print(p.stderr[-2000:])
        return 2
    nh, _, native_after = read_dump(out)
    rk = hdr[13]
    if rk:
        fmt = (lambda v: f"{u2f(v):g}") if rk == 2 else (lambda v: f"{v:08X}")
        print(f"   return: native={fmt(nh[14])} oracle={fmt(hdr[14])}")
    return compare(hdr, before, oracle_after, native_after, elf, tol, show, None)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dumps", nargs="+")
    ap.add_argument("--elf", default=os.path.join(ROOT, "ps2gamefiles", "extracted", "SLUS_201.74"))
    ap.add_argument("--tol", type=float, default=1e-3)
    ap.add_argument("--show", type=int, default=40)
    ap.add_argument("--calls", action="store_true", help="print every function the original calls (slow path)")
    ap.add_argument("--snap", type=lambda s: int(s, 16), help="callee entry (hex) to snapshot in the original")
    ap.add_argument("--nth", type=int, default=1)
    ap.add_argument("--sig", default="0:4:v", help="NF:NP[:v|i|f] float/int argument counts and return kind")
    ap.add_argument("--out")
    ap.add_argument("--native", action="store_true", help="replay the dump natively and diff vs its oracle after")
    a = ap.parse_args()
    if a.calls:
        os.environ["PS2TR_PY_ONLY"] = "1"
    with open(a.elf, "rb") as f:
        elf = f.read()
    if a.snap is not None:
        os.environ["PS2TR_PY_ONLY"] = "1"   # hooks need the Python interpreter
        return snap(a.dumps[0], elf, a.snap, a.nth, a.sig, a.out)
    worst = 0
    for p in a.dumps:
        worst = max(worst, run_native(p, elf, a.tol, a.show) if a.native else run_oracle(p, elf, a.tol, a.show, a.calls))
    return 1 if worst else 0


if __name__ == "__main__":
    sys.exit(main())
