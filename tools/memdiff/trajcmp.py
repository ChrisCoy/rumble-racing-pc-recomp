#!/usr/bin/env python3
"""Behaviour diff of a memdiff run: does the native game DO the same thing as the original, not just hold the same words.

Two signals, both already produced by every scenario run (no extra PCSX2 time):
  * scenario timeline (`{ps2,native}/timeline.csv`): frame at which each step ran. Both sides start in lockstep, so
    the only thing that can shift a step is an `until` that waited a different number of frames (a menu that took
    longer, a load, a race that finished earlier / later). The first step whose wait length differs is reported.
  * player-car trajectory: PS2 `ps2/car.log` (ps2_run.py probes) vs native `native/stderr.log` `[car]` lines
    (RR_CAR_TRACE=1, set by run.py): phys body pos / vel / angvel per frame. Reported: the first frame where the
    position differs by more than each threshold (0.01, 0.1, 1, 10 world units; 0.001 is the print resolution) and the
    largest divergence. A growing trajectory gap is a logic divergence even when every RAM word is "explained".

  python tools/memdiff/trajcmp.py local/memdiff/runs/<scn>           # text summary
  python tools/memdiff/trajcmp.py RUN --around 5000 --context 5      # both sides' car lines around PS2 frame 5000
memdiff.py `run` puts the same summary at the top of memdiff.md ("Behaviour").
"""
from __future__ import annotations

import argparse
import csv
import re
import sys
from pathlib import Path

CAR_RE = re.compile(r"^\[car\] f=(\d+) pos=([-\d.e+naif]+),([-\d.e+naif]+),([-\d.e+naif]+) "
                    r"vel=([-\d.e+naif]+),([-\d.e+naif]+),([-\d.e+naif]+) ang=([-\d.e+naif]+),([-\d.e+naif]+),"
                    r"([-\d.e+naif]+) dt=(-?\d+)")
THRESHOLDS = (0.01, 0.1, 1.0, 10.0)   # 0.001 = the %.3f print resolution: noise


def read_timeline(path: Path) -> list[tuple[int, int, str, str]]:
    rows = []
    if not path.exists():
        return rows
    with path.open(newline="") as f:
        for r in csv.DictReader(f):
            try:
                rows.append((int(r["frame"]), int(r["line"]), r["event"], r.get("name") or ""))
            except (KeyError, ValueError):
                continue
    return rows


def timeline_diff(run: Path) -> dict:
    """Pair the steps of both timelines in order (same scenario text = same step sequence) and find the first one
    whose distance from the previous step differs (= an `until` / load that took a different time)."""
    p, n = read_timeline(run / "ps2" / "timeline.csv"), read_timeline(run / "native" / "timeline.csv")
    out = {"steps_ps2": len(p), "steps_native": len(n), "first": None, "shifts": [], "end": None}
    if not p or not n:
        return out
    k = min(len(p), len(n))
    prev_off = 0
    for i in range(k):
        (fp, lp, ep, np_), (fn, ln, en, nn) = p[i], n[i]
        if (lp, ep) != (ln, en):
            out["shifts"].append({"i": i, "line": lp, "event": ep, "name": np_.split(":")[0], "ps2": fp, "native": fn,
                                  "delta": None, "note": f"step order differs (native line {ln} {en})"})
            break
        off = fn - fp
        if off != prev_off:
            out["shifts"].append({"i": i, "line": lp, "event": ep, "name": np_.split(":")[0], "ps2": fp,
                                  "native": fn, "delta": off - prev_off, "total": off})
        prev_off = off
    out["first"] = out["shifts"][0] if out["shifts"] else None
    out["end"] = {"ps2": p[-1][0], "native": n[-1][0], "ps2_line": p[-1][1], "native_line": n[-1][1]}
    return out


def read_car(path: Path) -> dict[int, tuple]:
    rows: dict[int, tuple] = {}
    if not path.exists():
        return rows
    with path.open(errors="replace") as f:
        for ln in f:
            if not ln.startswith("[car]"):
                continue
            m = CAR_RE.match(ln)
            if not m:
                continue
            try:
                v = tuple(float(x) for x in m.groups()[1:10])
            except ValueError:
                continue
            rows[int(m.group(1))] = v + (int(m.group(11)),)
    return rows


def step_offsets(run: Path) -> list[tuple[int, int]]:
    """(ps2_frame, native - ps2) at every common timeline step: native frame -> PS2 frame with the last offset."""
    p, n = read_timeline(run / "ps2" / "timeline.csv"), read_timeline(run / "native" / "timeline.csv")
    pts = []
    for (fp, lp, ep, _), (fn, ln, en, _) in zip(p, n):
        if (lp, ep) != (ln, en):
            break
        pts.append((fp, fn - fp))
    return pts


def dist(a: tuple, b: tuple, lo: int, hi: int) -> float:
    return max(abs(a[i] - b[i]) for i in range(lo, hi))


def car_diff(run: Path) -> dict:
    ps2 = read_car(run / "ps2" / "car.log")
    nat = read_car(run / "native" / "stderr.log")
    out = {"ps2_frames": len(ps2), "native_frames": len(nat), "first": {}, "max": None, "trace_shift": None}
    if not ps2 or not nat:
        out["note"] = ("no native [car] lines (re-run: run.py sets RR_CAR_TRACE=1)" if ps2 else
                       "no PS2 car.log" if nat else "no car trace on either side")
        return out
    offs = step_offsets(run)

    def native_of(fp: int, shift: int) -> int:
        off = 0
        for p, o in offs:
            if p <= fp:
                off = o
        return fp + off + shift

    # The native [car] counter (presents since boot) and the scenario frame counter can differ by a constant:
    # pick the shift that best matches the first 120 PS2 frames with a car (mostly the grid / launch)
    first = sorted(ps2)[:120]
    best = None
    for s in range(-4, 5):
        pairs = [(ps2[f], nat.get(native_of(f, s))) for f in first]
        pairs = [(a, b) for a, b in pairs if b is not None]
        if len(pairs) < max(10, len(first) // 2):
            continue
        err = sum(dist(a, b, 0, 6) for a, b in pairs) / len(pairs)
        if best is None or err < best[0]:
            best = (err, s)
    if best is None:
        out["note"] = "car traces do not overlap"
        return out
    shift = best[1]
    out["trace_shift"] = shift
    worst = (0.0, None)
    common = 0
    for f in sorted(ps2):
        b = nat.get(native_of(f, shift))
        if b is None:
            continue
        common += 1
        d = dist(ps2[f], b, 0, 3)
        for t in THRESHOLDS:
            if d > t and t not in out["first"]:
                out["first"][t] = {"ps2_frame": f, "native_frame": native_of(f, shift), "d": d,
                                   "ps2": ps2[f], "native": b}
        if d > worst[0]:
            worst = (d, f)
    out["common_frames"] = common
    if worst[1] is not None:
        out["max"] = {"d": worst[0], "ps2_frame": worst[1]}
    out["_ps2"], out["_nat"], out["_map"] = ps2, nat, (lambda f: native_of(f, shift))
    return out


def fmt_car(v: tuple) -> str:
    return "pos=%.3f,%.3f,%.3f vel=%.3f,%.3f,%.3f dt=%d" % (*v[:6], v[9])


def summary_lines(run: Path) -> list[str]:
    tl, cd = timeline_diff(run), car_diff(run)
    L = []
    if not tl["steps_ps2"] or not tl["steps_native"]:
        L.append("- timeline: missing on one side")
    elif not tl["shifts"]:
        L.append(f"- timeline: all {min(tl['steps_ps2'], tl['steps_native'])} steps at the same frames on both sides")
    else:
        f = tl["first"]
        if f.get("delta") is None:
            L.append(f"- timeline: step #{f['i']} (scn line {f['line']}): {f['note']}")
        else:
            L.append(f"- timeline: FIRST shifted step = scn line {f['line']} `{f['event']}` {f['name']} at PS2 frame "
                     f"{f['ps2']} / native {f['native']} ({f['delta']:+d} frames: the wait before it took longer "
                     f"{'natively' if f['delta'] > 0 else 'on PS2'})")
        more = [s for s in tl["shifts"][1:] if s.get("delta") is not None]
        if more:
            L.append("  later shifts: " + ", ".join(f"line {s['line']} {s['event']} {s['name']} {s['delta']:+d}"
                                                   for s in more[:6]))
        e = tl["end"]
        L.append(f"  end: PS2 frame {e['ps2']} / native {e['native']}")
    if cd.get("note"):
        L.append(f"- car trajectory: {cd['note']}")
    else:
        L.append(f"- car trajectory: {cd['common_frames']} common frames (native trace shift {cd['trace_shift']:+d})"
                 + (f", max |pos| gap {cd['max']['d']:.3f} at PS2 frame {cd['max']['ps2_frame']}" if cd["max"] else ""))
        if not cd["first"]:
            L.append("  within 0.01 on every common frame")
        for t in THRESHOLDS:
            x = cd["first"].get(t)
            if x:
                L.append(f"  first |pos| gap > {t:g}: PS2 frame {x['ps2_frame']} (native {x['native_frame']}),"
                         f" gap {x['d']:.3f}; PS2 {fmt_car(x['ps2'])} | native {fmt_car(x['native'])}")
    return L


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("run_dir")
    ap.add_argument("--around", type=int, help="print both car traces around this PS2 frame")
    ap.add_argument("--context", type=int, default=4)
    a = ap.parse_args()
    run = Path(a.run_dir)
    print("\n".join(summary_lines(run)))
    if a.around is not None:
        cd = car_diff(run)
        if "_ps2" in cd:
            for f in range(a.around - a.context, a.around + a.context + 1):
                p, n = cd["_ps2"].get(f), cd["_nat"].get(cd["_map"](f))
                print(f"  {f:6d} ps2    {fmt_car(p) if p else '-'}")
                print(f"  {cd['_map'](f):6d} native {fmt_car(n) if n else '-'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
