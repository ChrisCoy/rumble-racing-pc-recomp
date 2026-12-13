#!/usr/bin/env python3
"""Word-level EE RAM diff between the original (PCSX2) and the native port, from scenario `dump` snapshots.

Both sides run the game's own code on the same addresses (identity arena + the game's newlib malloc natively), so a
dump pair taken at the same gs_swap_buffers tick compares word for word. What is factored out:
  * code [0x00100000, 0x001D7C00): native holds x86 jump trampolines there        (--code to compare anyway)
  * the PS2 main-thread stack and the unused RAM above the break (sandbox overlay) (never compared)
  * native host function pointers -> PS2 address of the function with the same name (llvm-nm of rr_game.exe)
  * learned noise: words that differ between two runs of the SAME side (timing / host state), see `noise`
Float words that differ by at most --ulp units in the last place are reported separately ("ulp") from real
mismatches ("exact"): the EE FPU rounds toward zero, x86 to nearest, so a lone 1-ulp diff is expected; growth is not.

  memdiff.py diff PS2.bin NATIVE.bin [--noise N.npy ...]      one pair
  memdiff.py run RUN_DIR                                      every dump pair of RUN_DIR/{ps2,native}/dumps, in frame
                                                              order, + first frame each object diverged -> report.md/json
  memdiff.py noise A.bin B.bin --out N.npy                    words that differ between two same-side runs (OR-merged)
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
from collections import OrderedDict
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import symbols as sy  # noqa: E402

RUN_GAP = 2          # words: diffs closer than this merge into one run


def load(path: Path) -> tuple[np.ndarray, int, dict]:
    meta = {}
    j = path.with_suffix(".json")
    if j.exists():
        meta = json.loads(j.read_text())
    base = int(meta.get("base", sy.RAM_BASE))
    w = np.fromfile(path, dtype="<u4")
    return w, base, meta


NATIVE_EXE: str | None = None   # exe the native run used (native/exe.txt): build-32-trace for `calls` scenarios


def native_exe_of(native_dir: Path) -> str | None:
    f = native_dir / "exe.txt"
    return f.read_text().strip() if f.exists() else None


def normalize_native(w: np.ndarray, ps2: np.ndarray | None = None) -> np.ndarray:
    """Native words that are host function addresses -> the PS2 address of the same function (nm of the exe that
    produced the dumps: the trace build has a different layout, so build-32's nm leaves its pointers unmapped).
    With `ps2` (the PS2 words of the same dump), words already equal to the PS2 word stay as they are: audio sample
    data that happens to look like a host function address was mapped away from an identical PS2 word (memdiff #36)."""
    m = sy.host_to_ps2(NATIVE_EXE)
    if not m:
        return w
    keys = np.array(sorted(m), dtype=np.uint32)
    vals = np.array([m[int(k)] for k in keys], dtype=np.uint32)
    inr = (w >= keys[0]) & (w <= keys[-1])
    if ps2 is not None:
        inr &= w != ps2[:len(w)]
    cand = np.nonzero(inr)[0]
    if len(cand):
        v = w[cand]
        pos = np.clip(np.searchsorted(keys, v), 0, len(keys) - 1)
        hit = keys[pos] == v
        if hit.any():
            w = w.copy()
            w[cand[hit]] = vals[pos[hit]]
    return w


def fixed_mask(n: int, base: int, lay: sy.Layout, code: bool) -> np.ndarray:
    """True = not compared."""
    m = np.zeros(n, dtype=bool)

    def span(lo, hi):
        i, j = max(0, (lo - base) >> 2), min(n, (hi - base) >> 2)
        if i < j:
            m[i:j] = True
    if not code:
        span(sy.RAM_BASE, sy.CODE_END)
    top = lay.brk if sy.BSS_END < lay.brk < sy.STACK_BASE else sy.STACK_BASE
    span(max(top, lay.arena_end if lay.arena_size else 0), sy.RAM_END)
    return m


def ordered(u: np.ndarray) -> np.ndarray:
    """IEEE-754 bit pattern -> monotonic signed integer (ulp distance = difference)."""
    s = u.astype(np.int64)
    return np.where(s & 0x80000000, 0x80000000 - s, s)


def is_float(u: np.ndarray) -> np.ndarray:
    e = (u >> 23) & 0xFF
    return (e > 0x20) & (e < 0xFF) & (u != 0)     # normal, not tiny garbage, not inf/nan


CLOCK_FILE = Path(__file__).resolve().parent / "clock_words.txt"
SDK_FILE = Path(__file__).resolve().parent / "sdk_words.txt"


def clock_mask(ps2: np.ndarray, base: int, path: Path = CLOCK_FILE) -> np.ndarray:
    """True = word listed in `path`: clock_words.txt = raw COP0 Count reading / hardware timing (reported as `clock`),
    sdk_words.txt = SDK-internal state inside game bss (IOP DMA areas, ...; reported as `hal`)."""
    m = np.zeros(len(ps2), dtype=bool)
    if not path.exists():
        return m
    for line in path.read_text().splitlines():
        f = line.split("#")[0].split()
        if len(f) < 2:
            continue
        spec, cnt = f[0], int(f[1])
        if spec.startswith("["):
            ptr, off = spec[1:].split("]")
            pi = (int(ptr, 16) - base) >> 2
            if not 0 <= pi < len(ps2) or ps2[pi] == 0:
                continue
            addr = int(ps2[pi]) + int(off.lstrip("+"), 16)
        else:
            addr = int(spec, 16)
        i = (addr - base) >> 2
        if 0 <= i < len(m):
            m[i:i + cnt] = True
    return m


def diff_pair(a: np.ndarray, b: np.ndarray, base: int, *, noise: np.ndarray | None = None, code: bool = False,
              ulp: int = 16, lay: sy.Layout | None = None) -> dict:
    n = min(len(a), len(b))
    a, b = a[:n], normalize_native(b[:n], a[:n])
    lay = lay or sy.Layout(a, base)
    mask = fixed_mask(n, base, lay, code)
    if noise is not None and len(noise) >= n:
        mask |= noise[:n]
    clk = clock_mask(a, base).astype(np.int8)       # word class: 0 by symbol, 1 clock, 2 SDK (hal)
    clk[clock_mask(a, base, SDK_FILE)] = 2
    d = np.nonzero((a != b) & ~mask)[0]
    kind = np.zeros(len(d), dtype=np.int8)             # 0 exact, 1 ulp
    if len(d):
        av, bv = a[d], b[d]
        fl = is_float(av) & is_float(bv) & ((av ^ bv) < 0x80000000)
        dist = np.abs(ordered(av) - ordered(bv))
        kind[fl & (dist <= ulp)] = 1
    runs = []
    if len(d):
        dc = clk[d]
        # a run never mixes clock and non-clock words: break where the class changes too
        brk = np.nonzero((np.diff(d) > RUN_GAP) | (dc[1:] != dc[:-1]))[0]
        starts = np.concatenate(([0], brk + 1))
        ends = np.concatenate((brk + 1, [len(d)]))
        for s, e in zip(starts, ends):
            idx = d[s:e]
            addr = base + (int(idx[0]) << 2)
            k = kind[s:e]
            sample = [(base + (int(i) << 2), int(a[i]), int(b[i])) for i in idx[:6]]
            runs.append({"addr": addr, "words": int(e - s), "span": int(idx[-1] - idx[0] + 1),
                         "exact": int((k == 0).sum()), "ulp": int((k == 1).sum()),
                         "region": lay.region(addr),
                         "owner": ("clock" if dc[s] == 1 else "hal") if dc[s] else sy.owner(addr, lay.region(addr)),
                         "name": lay.name(addr), "sample": sample})
    return {"compared_words": int(n - mask.sum()), "masked_words": int(mask.sum()), "diff_words": int(len(d)),
            "exact": int((kind == 0).sum()), "ulp": int((kind == 1).sum()), "runs": runs,
            "heap": {"brk": lay.brk, "arena_base": lay.arena_base, "arena_size": lay.arena_size}}


def obj_key(name: str) -> str:
    if name.startswith("*(") and ")" in name:
        return name[:name.index(")") + 1]
    for sep in ("+0x", "-hdr"):
        if sep in name:
            return name.split(sep)[0]
    return name


def summarize(res: dict) -> "OrderedDict[str, dict]":
    objs: OrderedDict[str, dict] = OrderedDict()
    for r in res["runs"]:
        k = (r["region"], obj_key(r["name"]) + (" (clock)" if r.get("owner") == "clock" else ""))
        o = objs.setdefault(k, {"region": r["region"], "owner": r.get("owner", "game"), "object": k[1],
                                "addr": r["addr"], "words": 0, "exact": 0,
                                "ulp": 0, "first": r})
        o["words"] += r["words"]
        o["exact"] += r["exact"]
        o["ulp"] += r["ulp"]
    return objs


def f32(u: int) -> str:
    v = struct.unpack("<f", struct.pack("<I", u))[0]
    return f"{v:.6g}" if abs(v) < 1e9 else "-"


def fmt_sample(s) -> str:
    return ", ".join(f"{a:08X}: {p:08X}/{q:08X} ({f32(p)}/{f32(q)})" for a, p, q in s[:3])


def counts(res: dict, owner: str) -> tuple[int, int, int]:
    objs = [o for o in summarize(res).values() if o["owner"] == owner]
    return sum(o["exact"] for o in objs), sum(o["ulp"] for o in objs), len(objs)


def report_md(pairs: list[tuple[str, dict, dict, dict]], first_seen: dict, out: Path) -> str:
    L = ["# memdiff: PS2 (PCSX2) vs native", "",
         "`exact` = real word mismatches, `ulp` = float words within a few units in the last place.",
         "**game** = memory owned by decomp code the port compiles (or the heap): every exact diff is a bug candidate.",
         "**hal** = SDK / hardware-layer state the port replaces (sif/pad/mc/GS env, stubbed code): expected to differ.",
         "**clock** = raw COP0 Count readings / hardware timing listed in tools/memdiff/clock_words.txt (values derived"
         " from them stay game).", "",
         "| dump | frame ps2/native | compared words | game exact | game ulp | game objects | hal exact | clock exact |",
         "|---|---|---|---|---|---|---|---|"]
    for name, mp, mn, res in pairs:
        ge, gu, go = counts(res, "game")
        he, _, _ = counts(res, "hal")
        ce, cu, _ = counts(res, "clock")
        L.append(f"| {name} | {mp.get('frame')}/{mn.get('frame')} | {res['compared_words']} | {ge} | {gu} | {go} | {he} |"
                 f" {ce + cu} |")
    for owner in ("game", "hal", "clock"):
        L += ["", f"## {owner}: objects in first-divergence order", "",
              "| first dump | region | object | exact | ulp | first words (ps2/native) |", "|---|---|---|---|---|---|"]
        for (reg, obj), (dname, o, _) in sorted(first_seen.items(), key=lambda kv: (kv[1][2], kv[1][1]["addr"])):
            if o["owner"] == owner:
                L.append(f"| {dname} | {reg} | `{obj}` | {o['exact']} | {o['ulp']} | {fmt_sample(o['first']['sample'])} |")
    text = "\n".join(L) + "\n"
    out.write_text(text, encoding="utf-8")
    return text


def load_noise(paths) -> np.ndarray | None:
    m = None
    for p in paths or []:
        p = Path(p)
        if p.exists():
            x = np.load(p)
            m = x if m is None else (m | x[:len(m)] if len(x) >= len(m) else m[:len(x)] | x)
    return m


def cmd_diff(a) -> int:
    global NATIVE_EXE
    NATIVE_EXE = native_exe_of(Path(a.native).resolve().parent.parent)
    pa, base, _ = load(Path(a.ps2))
    pn, _, _ = load(Path(a.native))
    res = diff_pair(pa, pn, base, noise=load_noise(a.noise), code=a.code, ulp=a.ulp)
    print(f"compared {res['compared_words']} words: exact {res['exact']}, ulp {res['ulp']}, runs {len(res['runs'])}")
    for o in list(summarize(res).values())[:a.top]:
        print(f"  {o['region']:8s} {o['object']:48s} exact={o['exact']:6d} ulp={o['ulp']:5d}  {fmt_sample(o['first']['sample'])}")
    if a.json:
        Path(a.json).write_text(json.dumps(res, indent=1))
    return 1 if res["exact"] else 0


def noise_path_for(run: Path, dump: str) -> list[Path]:
    """Noise masks for a dump: <run>/noise/<dump>.npy and the scenario-wide <run>/noise/_all.npy."""
    return [run / "noise" / f"{dump}.npy", run / "noise" / "_all.npy"]


def cmd_run(a) -> int:
    global NATIVE_EXE
    run = Path(a.run_dir)
    NATIVE_EXE = native_exe_of(run / "native")
    dp, dn = run / "ps2" / "dumps", run / "native" / "dumps"
    pairs = []
    for f in sorted(dp.glob("*.bin")):
        g = dn / f.name
        if not g.exists():
            print(f"[memdiff] {f.stem}: no native dump")
            continue
        pa, base, mp = load(f)
        pn, _, mn = load(g)
        res = diff_pair(pa, pn, base, noise=load_noise(noise_path_for(run, f.stem) + list(a.noise or [])),
                        code=a.code, ulp=a.ulp)
        pairs.append((f.stem, mp, mn, res))
    pairs.sort(key=lambda p: (p[1].get("frame", 0), p[0]))
    first_seen: dict = {}
    for i, (name, mp, mn, res) in enumerate(pairs):
        for k, o in summarize(res).items():
            if o["exact"] or a.with_ulp:
                first_seen.setdefault(k, (name, o, i))
        ge, gu, go = counts(res, "game")
        he, _, ho = counts(res, "hal")
        print(f"[memdiff] {name} (frame {mp.get('frame')}/{mn.get('frame')}): game exact {ge} ulp {gu} in {go} objects;"
              f" hal exact {he} in {ho} objects")
    fs = {k: (v[0], v[1], v[2]) for k, v in first_seen.items()}
    report_md(pairs, fs, run / "memdiff.md")
    (run / "memdiff.json").write_text(json.dumps(
        {"pairs": [{"dump": n, "ps2": mp, "native": mn, **{k: v for k, v in r.items()}} for n, mp, mn, r in pairs]},
        indent=1))
    top = [kv for kv in sorted(fs.items(), key=lambda kv: (kv[1][2], kv[1][1]["addr"]))
           if a.hal or kv[1][1]["owner"] == "game"][:a.top]
    for (reg, obj), (dname, o, _) in top:
        print(f"  first@{dname:14s} {reg:8s} {obj:48s} exact={o['exact']:6d} ulp={o['ulp']:5d}  {fmt_sample(o['first']['sample'])}")
    print(f"[memdiff] report: {run / 'memdiff.md'}")
    return 1 if any(counts(r, "game")[0] for *_, r in pairs) else 0


def cmd_noise(a) -> int:
    x, base, _ = load(Path(a.a))
    y, _, _ = load(Path(a.b))
    n = min(len(x), len(y))
    if a.side == "native":
        x, y = normalize_native(x[:n]), normalize_native(y[:n])
    m = (x[:n] != y[:n])
    out = Path(a.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    if out.exists():
        old = np.load(out)
        k = min(len(old), n)
        m[:k] |= old[:k]
    np.save(out, m)
    print(f"[memdiff] noise {out}: {int(m.sum())} words")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name in ("diff", "run"):
        p = sub.add_parser(name)
        if name == "diff":
            p.add_argument("ps2")
            p.add_argument("native")
            p.add_argument("--json")
        else:
            p.add_argument("run_dir")
            p.add_argument("--with-ulp", action="store_true", help="list objects with only ulp diffs too")
            p.add_argument("--hal", action="store_true", help="print HAL-side objects too (always in the report)")
        p.add_argument("--noise", nargs="*")
        p.add_argument("--code", action="store_true")
        p.add_argument("--ulp", type=int, default=16)
        p.add_argument("--top", type=int, default=40)
    p = sub.add_parser("noise")
    p.add_argument("a")
    p.add_argument("b")
    p.add_argument("--out", required=True)
    p.add_argument("--side", choices=["ps2", "native"], default="native")
    a = ap.parse_args()
    return {"diff": cmd_diff, "run": cmd_run, "noise": cmd_noise}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
