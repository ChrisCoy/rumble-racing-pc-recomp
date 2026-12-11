"""Parity orchestrator: run scenarios on native + PCSX2, compare video/audio/timing, write one report.

Per scenario tools/parity/scenarios/<name>.scn:
  1. PS2 reference (cached): local/parity/ref/<name>/{video,audio}; recorded with ps2_run.py when missing or with
     --refresh-ref. Only one PCSX2 driver may run at a time (this script never starts two).
  2. native: local/parity/runs/<name>/{video,audio} via native_run.py (always re-run: it is what changes).
  3. compare: compare_video.py (shots, SSIM), compare_audio.py (segments between `mark`s: lag/level/pitch/dropouts),
     timing (first frame each (screen, state) pair appears in trace.csv, native vs PS2).
  4. local/parity/runs/<name>/report.json + report.html (side-by-side + heat maps + spectrograms) and a summary line.
Exit code: 0 all match, 1 mismatch, 2 a run failed.

Scenario header directives (comment lines at the top of the .scn):
  #! passes video audio        which passes to run (default: video)
  #! memcard local/parity/memcard   RR_MC_DIR for native (PCSX2 uses its own card; extract it with mcd_extract.py)
  #! threshold 0.80            video SSIM threshold
  #! timing_tol 8              allowed frame offset for screen/state transitions
  #! timeout 300               seconds per pass

  python tools/parity/run.py boot_menu                 # one scenario
  python tools/parity/run.py --all                     # every scenario
  python tools/parity/run.py title --only video --refresh-ref
  python tools/parity/run.py --all --no-audio          # skip audio passes (or set RR_PARITY_NO_AUDIO=1 once)

Audio passes record PCSX2 with WASAPI loopback; before Windows build 20348 that is the whole desktop mix, so any
other sound on the PC ends up in the reference. --no-audio / RR_PARITY_NO_AUDIO=1 = video passes only (the last
audio results stay in the report, as with --only video).
  python tools/parity/run.py --list                    # scenarios + last report status
"""
from __future__ import annotations

import argparse
import csv
import hashlib
import html
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
SCN_DIR = HERE / "scenarios"
LOCAL = REPO / "local" / "parity"
sys.path.insert(0, str(HERE))

import compare_audio  # noqa: E402
import compare_video  # noqa: E402
import native_run  # noqa: E402


def directives(path: Path) -> dict:
    d = {"passes": ["video"], "memcard": None, "threshold": 0.80, "timing_tol": 8, "timeout": 300.0}
    for line in path.read_text().splitlines():
        if not line.startswith("#!"):
            continue
        k, _, v = line[2:].strip().partition(" ")
        v = v.strip()
        if k == "passes":
            d["passes"] = v.replace(",", " ").split()
        elif k == "memcard":
            d["memcard"] = str((REPO / v).resolve())
        elif k in ("threshold",):
            d[k] = float(v)
        elif k in ("timing_tol",):
            d[k] = int(v)
        elif k == "timeout":
            d[k] = float(v)
    return d


def scn_hash(scn: Path) -> str:
    return hashlib.sha1(scn.read_bytes().replace(bytes([13, 10]), bytes([10]))).hexdigest()[:12]


def ps2_ref(scn: Path, kind: str, out: Path, refresh: bool, timeout: float) -> int:
    """Cached reference is valid only if it was recorded successfully from this exact scenario text."""
    ok_file = out / "ok.json"
    if ok_file.exists() and not refresh and json.loads(ok_file.read_text()).get("scn") == scn_hash(scn):
        return 0
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    cmd = [sys.executable, str(HERE / "ps2_run.py"), str(scn), "--out", str(out)]
    if kind == "audio":
        cmd += ["--audio", "--max-seconds", str(timeout)]
    print(f"[parity] recording PS2 reference ({kind}) -> {out}", flush=True)
    with open(out / "ps2_run.log", "w") as log:
        rc = subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, cwd=str(REPO)).returncode
    if rc == 0:   # a failed recording keeps its log for diagnosis but is never cached
        ok_file.write_text(json.dumps({"scn": scn_hash(scn), "time": time.strftime("%Y-%m-%d %H:%M:%S")}))
    return rc


def first_frames(trace: Path) -> dict[str, int]:
    """First frame each (screen, state) pair appears."""
    out: dict[str, int] = {}
    if not trace.exists():
        return out
    for r in csv.DictReader(trace.open()):
        k = f"screen={r['screen']}/state={r['state_af4']}"
        out.setdefault(k, int(r["frame"]))
    return out


def compare_timing(nat: Path, ps2: Path, tol: int) -> dict:
    a, b = first_frames(nat / "trace.csv"), first_frames(ps2 / "trace.csv")
    rows = []
    for k in sorted(set(a) | set(b), key=lambda k: min(a.get(k, 1 << 30), b.get(k, 1 << 30))):
        r = {"key": k, "native": a.get(k), "ps2": b.get(k)}
        if r["native"] is None or r["ps2"] is None:
            r["status"] = "MISSING_" + ("NATIVE" if r["native"] is None else "PS2")
        else:
            r["delta"] = r["native"] - r["ps2"]
            r["status"] = "ok" if abs(r["delta"]) <= tol else "MISMATCH"
        rows.append(r)
    return {"tolerance": tol, "transitions": rows, "mismatches": sum(r["status"] != "ok" for r in rows)}


def write_html(name: str, rep: dict, out: Path):
    h = [f"<!doctype html><meta charset=utf-8><title>parity {html.escape(name)}</title>",
         "<style>body{font:13px sans-serif;background:#111;color:#ddd}img{max-width:100%}"
         ".bad{color:#f66}.ok{color:#6c6}td,th{padding:2px 8px;text-align:left}</style>",
         f"<h1>{html.escape(name)}</h1><p>{html.escape(rep['summary'])}</p>"]
    v = rep.get("video")
    if v:
        h.append("<h2>video</h2><table><tr><th>shot<th>status<th>ssim<th>mad<th>offset<th>ps2 frame</tr>")
        for s in v["shots"]:
            c = "ok" if s["status"] == "ok" else "bad"
            h.append(f"<tr class={c}><td>{s['name']}<td>{s['status']}<td>{s.get('ssim')}<td>{s.get('mad')}"
                     f"<td>({s.get('dx')},{s.get('dy')})<td>{s.get('ps2', '')}</tr>")
        h.append("</table>")
        for s in v["shots"]:
            if s.get("diff"):
                h.append(f"<h3 class={'ok' if s['status'] == 'ok' else 'bad'}>{s['name']} ssim={s.get('ssim')}</h3>"
                         f"<p>native | PS2 | diff</p><img src='cmp_video/{s['diff']}'>")
    t = rep.get("timing")
    if t:
        h.append("<h2>timing (first frame of each screen/state)</h2><table><tr><th>transition<th>native<th>ps2"
                 "<th>delta<th>status</tr>")
        for r in t["transitions"]:
            h.append(f"<tr class={'ok' if r['status'] == 'ok' else 'bad'}><td>{r['key']}<td>{r['native']}"
                     f"<td>{r['ps2']}<td>{r.get('delta', '')}<td>{r['status']}</tr>")
        h.append("</table>")
    a = rep.get("audio")
    if a:
        h.append("<h2>audio</h2><table><tr><th>segment<th>flags<th>lag ms<th>env corr<th>level dB<th>cents"
                 "<th>dropout ms</tr>")
        for s in a["segments"]:
            h.append(f"<tr class={'bad' if s.get('flags') else 'ok'}><td>{s['name']}<td>{','.join(s.get('flags', []))}"
                     f"<td>{s.get('lag_ms')}<td>{s.get('env_corr')}<td>{s.get('level_db')}<td>{s.get('cents')}"
                     f"<td>{s.get('dropout_ms')}</tr>")
        h.append("</table>")
        for s in a["segments"]:
            if s.get("spectrogram"):
                h.append(f"<h3>{s['name']} (top native, bottom PS2)</h3><img src='cmp_audio/{s['spectrogram']}'>")
    (out / "report.html").write_text("\n".join(h), encoding="utf-8")


def run_scenario(name: str, args) -> int:
    scn = SCN_DIR / f"{name}.scn"
    if not scn.exists():
        print(f"[parity] no scenario {scn}")
        return 2
    d = directives(scn)
    passes = [p for p in d["passes"] if not args.only or p == args.only]
    ref, run = LOCAL / "ref" / name, LOCAL / "runs" / name
    run.mkdir(parents=True, exist_ok=True)
    rep: dict = {"scenario": name, "time": time.strftime("%Y-%m-%d %H:%M:%S"), "passes": passes, "errors": []}
    if args.only and (run / "report.json").exists():   # keep the other pass's last results in the report
        old = json.loads((run / "report.json").read_text())
        keep = ("audio",) if args.only == "video" else ("video", "timing")
        rep.update({k: old[k] for k in keep if k in old})
    timeout = args.timeout or d["timeout"]
    for kind in passes:
        if args.native_only:
            if not (ref / kind / "ok.json").exists():
                rep["errors"].append(f"no cached PS2 {kind} reference (run without --native-only)")
                continue
        else:
            rc = ps2_ref(scn, kind, ref / kind, args.refresh_ref, timeout)
            if rc != 0:
                rep["errors"].append(f"ps2 {kind} rc={rc} (see {ref / kind / 'ps2_run.log'})")
                continue
        if not args.compare_only:
            if (run / kind).exists():
                shutil.rmtree(run / kind)
            rc = native_run.run(str(scn), run / kind, kind == "audio", d["memcard"], timeout)
            if rc not in (0,):
                rep["errors"].append(f"native {kind} rc={rc} (see {run / kind / 'stderr.log'})")
        if kind == "video":
            rep["video"] = compare_video.compare(run / "video", ref / "video", run / "cmp_video", d["threshold"])
            rep["timing"] = compare_timing(run / "video", ref / "video", d["timing_tol"])
            for s in rep["video"]["shots"]:
                s.pop("ssim_map", None)
        elif kind == "audio":
            if (run / "audio" / "audio.f32").exists() and (ref / "audio" / "audio.wav").exists():
                rep["audio"] = compare_audio.compare(run / "audio", ref / "audio", run / "cmp_audio")
            else:
                rep["errors"].append("audio files missing")
    mv = rep.get("video", {}).get("mismatches", 0)
    mt = rep.get("timing", {}).get("mismatches", 0)
    ma = rep.get("audio", {}).get("mismatches", 0)
    nshots = len(rep.get("video", {}).get("shots", []))
    bad_shots = [s["name"] for s in rep.get("video", {}).get("shots", []) if s["status"] != "ok"]
    bad_audio = [f"{s['name']}:{'/'.join(s['flags'])}" for s in rep.get("audio", {}).get("segments", [])
                 if s.get("flags")]
    bad_timing = [f"{r['key']}:{r.get('delta', r['status'])}" for r in rep.get("timing", {}).get("transitions", [])
                  if r["status"] != "ok"]
    rep["summary"] = ((f"{name}: video {nshots - mv}/{nshots} ok" if "video" in rep else f"{name}:")
                      + (f" bad={bad_shots}" if bad_shots else "")
                      + ((f"; timing {mt} off" + (f" {bad_timing}" if bad_timing else "")) if "timing" in rep else "")
                      + (f"; audio {ma} bad {bad_audio}" if "audio" in rep else "")
                      + (f"; ERRORS {rep['errors']}" if rep["errors"] else ""))
    rep["status"] = "error" if rep["errors"] else ("mismatch" if mv or mt or ma else "ok")
    (run / "report.json").write_text(json.dumps(rep, indent=1))
    write_html(name, rep, run)
    print(f"[parity] {rep['status'].upper():8} {rep['summary']}", flush=True)
    print(f"[parity] report: {run / 'report.html'}", flush=True)
    return {"ok": 0, "mismatch": 1}.get(rep["status"], 2)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("scenarios", nargs="*")
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--only", choices=["video", "audio"])
    ap.add_argument("--refresh-ref", action="store_true", help="re-record the PS2 reference")
    ap.add_argument("--native-only", action="store_true", help="do not touch PCSX2 (reference must be cached)")
    ap.add_argument("--compare-only", action="store_true", help="re-run the comparison on existing outputs")
    ap.add_argument("--timeout", type=float)
    ap.add_argument("--no-audio", action="store_true",
                    help="skip audio passes (default when RR_PARITY_NO_AUDIO=1): the PC can be used meanwhile")
    a = ap.parse_args()
    if a.no_audio or os.environ.get("RR_PARITY_NO_AUDIO", "0") == "1":
        if a.only == "audio":
            ap.error("--only audio with --no-audio / RR_PARITY_NO_AUDIO=1")
        a.only = "video"
        print("[parity] audio passes skipped (--no-audio / RR_PARITY_NO_AUDIO=1)", flush=True)
    names = sorted(p.stem for p in SCN_DIR.glob("*.scn"))
    if a.list:
        for n in names:
            rj = LOCAL / "runs" / n / "report.json"
            st = json.loads(rj.read_text())["summary"] if rj.exists() else "(never run)"
            h = scn_hash(SCN_DIR / f"{n}.scn")
            refs = [k for k in ("video", "audio") if (LOCAL / "ref" / n / k / "ok.json").exists()
                    and json.loads((LOCAL / "ref" / n / k / "ok.json").read_text()).get("scn") == h]
            print(f"{n:20} passes={directives(SCN_DIR / f'{n}.scn')['passes']} ref={refs}  {st}")
        return 0
    todo = names if a.all else a.scenarios
    if not todo:
        ap.error("name a scenario or use --all")
    worst = 0
    for n in todo:
        worst = max(worst, run_scenario(n, a))
    return worst


if __name__ == "__main__":
    sys.exit(main())
