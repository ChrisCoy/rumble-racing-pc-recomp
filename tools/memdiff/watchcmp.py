#!/usr/bin/env python3
"""memdiff step 2: who wrote the word? Align the PS2 and native write logs of `watch` directives.

Both sides log every write to a watched word to watch.csv (frame, name, addr, value, pc, callers):
  * PS2    tools/parity/ps2_run.py: PCSX2 write memcheck, pc = the store instruction, callers = PCSX2 stack walk
  * native tests/rr_watch.cpp: x86 debug register, pc = instruction after the store, callers = EBP chain
Every pc is turned into a function name (PS2: symbols/function_map.csv; native: llvm-nm of rr_game.exe, the
decomp functions keep their readable names), then per watch and per frame the two write sequences are compared:
first the writer functions, then the value the frame ends with. The first frame that differs is printed with both
sides' writes and call chains: that writer is where to look (then verify it with the function oracle, step 3).

`calls ADDR` logs (calls.csv: frame, function, caller, arguments; PS2 = entry breakpoint, native = build-32-trace
hooks) are compared the same way: per function and frame, the sequence of (caller function, arguments).

  watchcmp.py RUN_DIR [--name NAME] [--context 2]
"""
from __future__ import annotations

import argparse
import bisect
import csv
import sys
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import symbols as sy  # noqa: E402


class HostSyms:
    def __init__(self, exe: str | None = None):
        m = sy.host_functions(exe)
        self.a = sorted(m)
        self.n = [m[x] for x in self.a]

    def name(self, pc: int) -> str:
        i = bisect.bisect_right(self.a, pc) - 1
        if i < 0:
            return f"0x{pc:08X}"
        nm = self.n[i]
        return nm[len("__wrap_"):] if nm.startswith("__wrap_") else nm


class FrameMap:
    """PS2 and native frame numbers of the same scenario step differ by the length of `until` waits; the dump
    sidecars (dumps/*.json, one per `dump` step on both sides) give the offset. A row is mapped to the PS2 frame
    with the offset of the last dump at or before it (0 before the first dump)."""

    def __init__(self, run: Path):
        import json
        self.pts = []
        for j in sorted((run / "ps2" / "dumps").glob("*.json")):
            k = run / "native" / "dumps" / j.name
            if k.exists():
                p, n = json.loads(j.read_text())["frame"], json.loads(k.read_text())["frame"]
                self.pts.append((p, n))
        self.pts.sort()

    def to_ps2(self, side: str, f: int) -> int:
        off = 0
        for p, n in self.pts:
            if (p if side == "ps2" else n) <= f:
                off = n - p
        return f if side == "ps2" else f - off


MOD_LO, MOD_HI = sy.MOD_BASE, sy.MOD_BASE + 0x80000


def ps2_fn(a: int) -> str:
    """PS2 function name; the Debug Sandbox overlay (0x01F40000+, no symbols) is `mod` (its native twin is C)."""
    return "mod" if MOD_LO <= a < MOD_HI else sy.ps2_function_at(a).split("+")[0]


def same_fn(p: str, n: str) -> bool:
    return p == n or p == "mod"     # overlay code vs the native mod's C (other names; same calls/arguments)


def load(path: Path, side: str, hs: HostSyms | None, fm: FrameMap | None = None):
    rows = []
    if not path.exists():
        return rows
    for r in csv.DictReader(open(path, newline="")):
        try:
            pc = int(r["pc"], 16)
        except (ValueError, TypeError):
            continue
        callers = [int(x, 16) for x in (r.get("callers") or "").split()]
        fn = ps2_fn if side == "ps2" else hs.name
        chain = [fn(c) for c in callers]
        # drop host-only frames (scenario/tick plumbing) on the native side
        f = int(r["frame"])
        rows.append({"frame": fm.to_ps2(side, f) if fm else f, "name": r["name"], "addr": r["addr"], "value": r["value"],
                     "writer": fn(pc), "chain": chain})
    return rows


def by_frame(rows, name):
    out = defaultdict(list)
    for r in rows:
        if r["name"] == name:
            out[r["frame"]].append(r)
    return out


def fmt(rows) -> list[str]:
    return [f"    {r['writer']:40s} = {r['value']}   <- {' <- '.join(r['chain'][:5])}" for r in rows]


def load_calls(path: Path, side: str, hs: HostSyms, fm: FrameMap | None = None):
    rows = []
    if not path.exists():
        return rows
    for r in csv.DictReader(open(path, newline="")):
        try:
            caller = int(r["caller"], 16)
            fn = int(r["fn"], 16)
        except (ValueError, TypeError):
            continue
        cname = ps2_fn(caller) if side == "ps2" else hs.name(caller)
        f = int(r["frame"])
        rows.append({"frame": fm.to_ps2(side, f) if fm else f, "fn": fn, "caller": cname, "args": (r.get("args") or "").split()})
    return rows


def compare_calls(run: Path, hs: HostSyms, context: int, fm: FrameMap) -> int:
    P = load_calls(run / "ps2" / "calls.csv", "ps2", hs, fm)
    N = load_calls(run / "native" / "calls.csv", "native", hs, fm)
    if not P and not N:
        return 0
    rc = 0
    for fn in sorted({r["fn"] for r in P} | {r["fn"] for r in N}):
        p = [r for r in P if r["fn"] == fn]
        n = [r for r in N if r["fn"] == fn]
        print(f"== calls {sy.ps2_function_at(fn)}: PS2 {len(p)}, native {len(n)}")
        for i in range(max(len(p), len(n))):
            x = p[i] if i < len(p) else None
            y = n[i] if i < len(n) else None
            same = x and y and x["frame"] == y["frame"] and same_fn(x["caller"], y["caller"]) and x["args"] == y["args"]
            if same:
                continue
            for k in range(max(0, i - context), i):
                print(f"  #{k} (same) frame {p[k]['frame']} {p[k]['caller']}({' '.join(p[k]['args'])})")
            fx = f"frame {x['frame']} {x['caller']}({' '.join(x['args'])})" if x else "(no call)"
            fy = f"frame {y['frame']} {y['caller']}({' '.join(y['args'])})" if y else "(no call)"
            print(f"  FIRST DIVERGENCE at call #{i}:")
            print(f"    PS2:    {fx}")
            print(f"    native: {fy}")
            rc = 1
            break
        else:
            print("  identical call sequence (frames, callers, arguments)")
    return rc


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("run_dir")
    ap.add_argument("--name", help="only this watch")
    ap.add_argument("--context", type=int, default=1, help="matching frames to print before the divergence")
    a = ap.parse_args()
    run = Path(a.run_dir)
    exe = (run / "native" / "exe.txt").read_text().strip() if (run / "native" / "exe.txt").exists() else None
    hs = HostSyms(exe)
    fm = FrameMap(run)
    ps2 = load(run / "ps2" / "watch.csv", "ps2", None, fm)
    nat = load(run / "native" / "watch.csv", "native", hs, fm)
    rc_calls = compare_calls(run, hs, a.context, fm)
    names = sorted({r["name"] for r in ps2} | {r["name"] for r in nat})
    if a.name:
        names = [a.name]
    rc = 0
    for name in names:
        P, N = by_frame(ps2, name), by_frame(nat, name)
        frames = sorted(set(P) | set(N))
        print(f"== watch {name}: PS2 {sum(len(v) for v in P.values())} writes, native "
              f"{sum(len(v) for v in N.values())} writes, frames {frames[0] if frames else '-'}..{frames[-1] if frames else '-'}")
        hist = []
        for f in frames:
            p, n = P.get(f, []), N.get(f, [])
            pw = [r["writer"] for r in p]
            nw = [r["writer"] if not (i < len(pw) and pw[i] == "mod") else "mod" for i, r in enumerate(n)]
            pv = p[-1]["value"] if p else None
            nv = n[-1]["value"] if n else None
            why = None
            if pw != nw:
                why = "writer sequence differs"
            elif pv != nv:
                why = "value differs"
            if why:
                for hf, hp, hn in hist[-a.context:]:
                    print(f"  frame {hf} (same):")
                    print("   PS2:")
                    print("\n".join(fmt(hp)))
                print(f"  FIRST DIVERGENCE at frame {f}: {why}")
                print("   PS2:")
                print("\n".join(fmt(p)) or "    (no write)")
                print("   native:")
                print("\n".join(fmt(n)) or "    (no write)")
                firsts = [(x, y) for x, y in zip(p, n) if not same_fn(x["writer"], y["writer"]) or x["value"] != y["value"]]
                if firsts:
                    x, y = firsts[0]
                    print(f"  -> first differing write: PS2 {x['writer']}={x['value']} vs native {y['writer']}={y['value']}")
                elif len(p) != len(n):
                    extra = (p if len(p) > len(n) else n)[min(len(p), len(n))]
                    side = "PS2" if len(p) > len(n) else "native"
                    print(f"  -> extra write on {side}: {extra['writer']}={extra['value']}")
                rc = 1
                break
            hist.append((f, p, n))
        else:
            print("  identical writers and values")
    return max(rc, rc_calls)


if __name__ == "__main__":
    sys.exit(main())
