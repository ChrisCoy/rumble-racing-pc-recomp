"""Sandbox & Trainer A/B suite: original game in PCSX2 vs the native port — telemetry, screenshots AND audio.

Port of ps2-decomp/tests/sandbox/run_sandbox_tests.py (which compares the original ELF against the decomp's
full-C ELF, both in PCSX2, and records no audio because PCSX2 plays the real IOP audio on both). Here side A is
the original SLUS_201.74 + decomp debug mod in PCSX2 (ps2-decomp/work/SLUS_201.74.modded) and side B is
build-32/rr_game.exe with the same mod ported to native (src/mods/, RR_MOD=sandbox). The test bodies are the
decomp's own (ps2-decomp/tests/sandbox/test_*.py, imported unchanged) plus tools/sandbox/test_ai_driver.py and test_collisions.py.

Every test is bracketed by audio marks on both sides; each [start, end) slice is compared with
tools/parity/compare_audio.py (level, envelope shape, pitch, dropouts, silence) and spectrograms are written.

  python tools/sandbox/run_ab.py --list
  python tools/sandbox/run_ab.py --category physics --shots          # both sides, report in local/sandbox/runs/
  python tools/sandbox/run_ab.py --test physics_straight_accel,ai_driver_sandbox_spline --shots
  python tools/sandbox/run_ab.py --side native --category powerups   # native only (no comparison)
  python tools/sandbox/run_ab.py --compare-only local/sandbox/runs/<stamp>
  python tools/sandbox/run_ab.py --reinject ...                      # rebuild ps2-decomp/work/SLUS_201.74.modded

Exit code: 0 all PASS with clean audio, 1 any FAIL/INVALID/ERROR or audio mismatch, 2 bad arguments.
Needs: PCSX2 (ps2-decomp/config.toml [pcsx2]), build-32/rr_game.exe + rr_loopback.exe. On Windows builds < 20348
the PS2 audio is an endpoint loopback: keep other apps quiet during the PS2 pass. Only one PCSX2 user at a time.
"""
from __future__ import annotations

import argparse
import datetime as dt_mod
import json
import subprocess
import sys
import time
import traceback
import wave
from pathlib import Path
from typing import Any

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import sessions  # noqa: E402  (sets up sys.path for the decomp + tools/parity)

from tests.sandbox import (  # noqa: E402, F401  (populate REGISTRY with the decomp's tests)
    test_ai_multi,
    test_physics,
    test_powerups,
    test_props_hazards,
    test_ramps_stunts,
    test_tracks_ui,
)
import test_ai_driver  # noqa: E402, F401
import test_collisions  # noqa: E402, F401
import test_map_props  # noqa: E402, F401
from tests.sandbox.harness import REGISTRY, SandboxTest, TestContext, compare_test_results  # noqa: E402

import numpy as np  # noqa: E402

REPO = sessions.REPO
RATE = 48000


# --------------------------------------------------------------------------------------------------------------
def select_tests(categories, names) -> list[SandboxTest]:
    tests = list(REGISTRY)
    if categories:
        cats = {c.strip().lower() for c in categories}
        tests = [t for t in tests if t.category.lower() in cats]
    if names:
        wanted = {n.strip().lower() for n in names}
        tests = [t for t in tests if t.name.lower() in wanted]
    # tracks_ui ends with ui_exit_to_main_menu_and_reenter (leaves the game in the frontend; a later in-arena reload
    # times out on the PS2): keep that category last, as in the decomp's own run order
    return sorted(tests, key=lambda t: t.category == "tracks_ui")


def _safe_mark(session) -> dict[str, Any] | None:
    try:
        return session.audio_mark()
    except Exception:   # dead session: the test reports its own error, the slice is just not compared
        return None


def run_side(session, tests: list[SandboxTest], out_dir: Path, take_shots: bool) -> dict[str, dict[str, Any]]:
    label = session.label
    print(f"\n=== [{label}] {len(tests)} test(s) ===", flush=True)
    results: dict[str, dict[str, Any]] = {}
    t_suite = time.time()
    try:
        session.start()
        for idx, t in enumerate(tests, 1):
            t0 = time.time()
            ctx = TestContext(out_dir=out_dir / label, take_shots=take_shots, tag=t.name)
            print(f"  [{idx:2d}/{len(tests)}] {t.category:10s} | {t.name:38s} ... ", end="", flush=True)
            a0 = _safe_mark(session)
            session._audio_events = []   # tests may add {name, mark, t0_s, t1_s} windows (test_collisions: impacts)
            try:
                metrics = t.fn(session, ctx)
                err = None
            except Exception as exc:
                metrics, err = {}, f"{type(exc).__name__}: {exc}"
            a1 = _safe_mark(session)
            elapsed = round(time.time() - t0, 2)
            results[t.name] = {"name": t.name, "category": t.category, "elapsed_s": elapsed, "metrics": metrics,
                               "shots": ctx.shots, "error": err,
                               "audio": {"start": a0, "end": a1, "events": session._audio_events}}
            if err is None:
                print(f"OK ({elapsed:.1f}s)  {metrics}", flush=True)
                if t.requires_reload_after and idx < len(tests):
                    session._in_sandbox_arena = False   # force a clean reload before the next test
            else:
                results[t.name]["traceback"] = traceback.format_exc()
                print(f"ERROR ({elapsed:.1f}s): {err}", flush=True)
                try:   # restart a dead/frozen session (the marks above stay valid: they name their own file)
                    session.close()
                    if idx < len(tests):
                        session.start()
                except Exception as rec_exc:
                    print(f"  FATAL: could not restart the {label} session: {rec_exc}", flush=True)
                    break
    finally:
        session.close()   # PS2: resolves the audio marks of the last recording
    out_dir.mkdir(parents=True, exist_ok=True)
    (out_dir / f"{label}.json").write_text(json.dumps(
        {"label": label, "target": str(session.elf_path), "elapsed_s": round(time.time() - t_suite, 1),
         "results": results}, indent=2))
    print(f"Saved [{label}] -> {out_dir / (label + '.json')} ({time.time() - t_suite:.1f}s)", flush=True)
    return results


# --------------------------------------------------------------------------------------------------------------
_audio_cache: dict[str, np.ndarray] = {}


def load_audio(path: str) -> np.ndarray:
    if path not in _audio_cache:
        p = Path(path)
        if p.suffix == ".wav":
            with wave.open(str(p), "rb") as w:
                n, ch = w.getnframes(), w.getnchannels()
                data = np.frombuffer(w.readframes(n), dtype="<i2").reshape(-1, ch).astype(np.float32) / 32768.0
        else:
            raw = np.fromfile(p, dtype="<f4")
            data = raw[: len(raw) // 2 * 2].reshape(-1, 2).astype(np.float32)
        _audio_cache[path] = data
    return _audio_cache[path]


def audio_slice(res: dict[str, Any]) -> np.ndarray | None:
    a = (res or {}).get("audio") or {}
    s, e = a.get("start"), a.get("end")
    if not s or not e or "sample" not in s or "sample" not in e or s.get("file") != e.get("file"):
        return None
    if not Path(s["file"]).exists():
        return None
    data = load_audio(s["file"])
    lo, hi = max(0, int(s["sample"])), min(len(data), int(e["sample"]))
    return data[lo:hi] if hi > lo else None


def event_slice(ev: dict[str, Any]) -> np.ndarray | None:
    m = ev.get("mark") or {}
    if "sample" not in m or not Path(m.get("file", "")).exists():
        return None
    data = load_audio(m["file"])
    lo = max(0, int(m["sample"] + ev["t0_s"] * RATE))
    hi = min(len(data), int(m["sample"] + ev["t1_s"] * RATE))
    return data[lo:hi] if hi - lo > RATE // 10 else None


def strip_load_silence(x: np.ndarray, min_s: float = 0.2, thr: float = 1e-4) -> tuple[np.ndarray, float, int]:
    """Drop runs of digital silence >= min_s: on the PS2 an in-place reload / track load is seconds of CD streaming
    with the SPU2 muted (a test takes ~15 s there vs ~9 s natively), which the native port does not have. Comparing
    through those gaps made every reload test look 7-17 dB quieter on the PS2 with a broken envelope."""
    blk = RATE // 100
    n = len(x) // blk
    if n == 0:
        return x, 0.0, 0
    quiet = np.abs(x[: n * blk]).reshape(n, -1).max(axis=1) < thr
    keep = np.ones(n, dtype=bool)
    gaps = 0   # silent runs >= 50 ms: reload/load gaps that pair with the native reload gap
    i = 0
    while i < n:
        if quiet[i]:
            j = i
            while j < n and quiet[j]:
                j += 1
            if (j - i) * blk >= min_s * RATE:
                keep[i:j] = False
            if (j - i) * blk >= 0.05 * RATE:
                gaps += 1
            i = j
        else:
            i += 1
    y = x[: n * blk].reshape(n, blk, -1)[keep].reshape(-1, x.shape[1])
    return y, round(float((~keep).sum() * blk / RATE), 2), gaps


def compare_audio_for(test: SandboxTest, res_ps2: dict, res_nat: dict, out: Path) -> dict[str, Any] | None:
    import compare_audio
    a, b = audio_slice(res_nat), audio_slice(res_ps2)
    if a is None or b is None:
        return None
    b, cut, gaps = strip_load_silence(b)   # PS2 only: native silence stays visible as DROPOUT/underruns
    out.mkdir(parents=True, exist_ok=True)
    try:
        r = compare_audio.compare_segment(test.name, a, b, out)
        r["ps2_load_silence_s"] = cut
        # a native exact-zero gap where the PS2 also went silent (reload: voices reset, ~70 ms natively vs seconds of
        # CD loading on the PS2) is the same behaviour, not an underrun: pair the longest native gaps with PS2 gaps
        und = sorted(r.get("underruns", []), key=lambda u: -u["ms"])
        r["reload_gaps"], r["underruns"] = und[:gaps], sorted(und[gaps:], key=lambda u: u["t_s"])
        r["dropout_ms"] = sum(d["ms"] for d in r.get("dropouts", []) if d["t_s"] > 0.5 or not r["reload_gaps"])             + round(sum(u["ms"] for u in r["underruns"]))
        r["flags"] = [f for f in r["flags"] if f != "DROPOUT"] + (["DROPOUT"] if r["dropout_ms"] > 60 else [])
        # event windows (same race-tick span on both sides, e.g. 0.25 s before to 0.75 s after a collision)
        ev_n = {e["name"]: e for e in ((res_nat.get("audio") or {}).get("events") or [])}
        ev_p = {e["name"]: e for e in ((res_ps2.get("audio") or {}).get("events") or [])}
        r["events"] = {}
        for name in sorted(set(ev_n) & set(ev_p)):
            ea, eb = event_slice(ev_n[name]), event_slice(ev_p[name])
            if ea is None or eb is None:
                r["events"][name] = {"flags": ["NOT_CAPTURED"]}
                continue
            re_ = compare_audio.compare_segment(f"{test.name}__{name}", ea, eb, out)
            r["events"][name] = {k: re_.get(k) for k in ("level_db", "env_corr", "cents", "lag_ms", "native_active", "ps2_active", "flags", "spectrogram")}
            r["flags"] += [f"{name.upper()}:{f}" for f in re_.get("flags", []) if f not in ("DROPOUT",)]
        return r
    except Exception as exc:
        return {"name": test.name, "flags": ["ERROR"], "error": f"{type(exc).__name__}: {exc}"}


def relabel(s: str) -> str:
    return s.replace("orig=", "ps2=").replace("full=", "native=").replace("orig_err=", "ps2_err=") \
            .replace("full_err=", "native_err=").replace("on the original build", "on the PS2")


def compare_all(tests: list[SandboxTest], res_ps2: dict, res_nat: dict, out_dir: Path) -> list[dict[str, Any]]:
    comps = []
    for t in tests:
        c = compare_test_results(t, res_ps2.get(t.name, {"error": "missing"}), res_nat.get(t.name, {"error": "missing"}),
                                 diff_dir=out_dir / "ab_shots")
        c["diffs"] = [relabel(d) for d in c["diffs"]]
        c["audio"] = compare_audio_for(t, res_ps2.get(t.name, {}), res_nat.get(t.name, {}), out_dir / "audio_cmp")
        comps.append(c)
    return comps


def audio_cell(a: dict[str, Any] | None) -> str:
    if a is None:
        return "n/a"
    if a.get("flags"):
        return "**" + ",".join(a["flags"]) + "**"
    return "ok"


def write_report(out_dir: Path, comps: list[dict[str, Any]], meta: dict[str, Any]) -> Path:
    (out_dir / "ab_report.json").write_text(json.dumps({"meta": meta, "results": comps}, indent=2, default=str))
    st = {k: sum(1 for c in comps if c["status"] == k) for k in ("PASS", "FAIL", "INVALID", "ERROR")}
    au_bad = sum(1 for c in comps if c.get("audio") and c["audio"].get("flags"))
    au_na = sum(1 for c in comps if not c.get("audio"))
    lines = [
        "# Sandbox A/B: original (PCSX2) vs native port",
        "",
        f"- **PS2:** `{meta.get('ps2')}`  ",
        f"- **Native:** `{meta.get('native')}`  ",
        f"- **Telemetry:** **{st['PASS']} PASS** / **{st['FAIL']} FAIL** / **{st['INVALID']} INVALID** / "
        f"**{st['ERROR']} ERROR** (total {len(comps)})",
        f"- **Audio:** **{len(comps) - au_bad - au_na} ok** / **{au_bad} mismatch** / {au_na} not captured "
        "(flags: LEVEL >6 dB, SHAPE env corr <0.6, PITCH >25 cents, DROPOUT >60 ms, SILENT; spectrograms in "
        "`audio_cmp/`, native top / PS2 bottom)",
        "",
        "| Status | Audio | Category | Test | Img MAD | Audio: level dB / corr / cents / dropout ms | Event audio "
        "(level dB / corr) | Diffs |",
        "| :--- | :--- | :--- | :--- | ---: | :--- | :--- | :--- |",
    ]
    for c in comps:
        mad = f"{c['img']['mad']:.2f}" if c.get("img") else "-"
        a = c.get("audio") or {}
        ad = (f"{a.get('level_db')} / {a.get('env_corr')} / {a.get('cents')} / {a.get('dropout_ms')}"
              if a else "-")
        note = "; ".join(c["diffs"]) if c["diffs"] else "match"
        evs = "; ".join(f"{k}: {v.get('level_db')} / {v.get('env_corr')}" for k, v in (a.get("events") or {}).items())
        lines.append(f"| **{c['status']}** | {audio_cell(c.get('audio'))} | {c['category']} | `{c['name']}` | {mad} "
                     f"| {ad} | {evs or '-'} | {note} |")
    md = out_dir / "ab_report.md"
    md.write_text("\n".join(lines) + "\n")
    return md


# --------------------------------------------------------------------------------------------------------------
def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--category", help="comma list: physics,stunts,powerups,props,ai,tracks_ui,ai_driver,collision,map_props")
    ap.add_argument("--test", help="comma list of test names")
    ap.add_argument("--side", choices=("both", "ps2", "native"), default="both")
    ap.add_argument("--shots", action="store_true", help="screenshots + side-by-side PNGs")
    ap.add_argument("--no-audio", action="store_true", help="skip audio capture/comparison")
    ap.add_argument("--show", action="store_true", help="visible PCSX2 / native windows")
    ap.add_argument("--reinject", action="store_true", help="rebuild ps2-decomp/work/SLUS_201.74.modded first")
    ap.add_argument("--ps2-elf", type=Path, default=sessions.PS2_MODDED_ELF)
    ap.add_argument("--native-exe", type=Path, default=sessions.NATIVE_EXE)
    ap.add_argument("--out", type=Path, help="default local/sandbox/runs/<timestamp>")
    ap.add_argument("--compare-only", type=Path, metavar="RUN_DIR", help="re-compare ps2.json + native.json of a run")
    a = ap.parse_args()

    if a.list:
        by: dict[str, list[SandboxTest]] = {}
        for t in REGISTRY:
            by.setdefault(t.category, []).append(t)
        print(f"{len(REGISTRY)} tests in {len(by)} categories\n")
        for cat, items in by.items():
            print(f"[{cat}] ({len(items)})")
            for t in items:
                print(f"  - {t.name:40s} {t.description}")
        return 0

    tests = select_tests(a.category.split(",") if a.category else None, a.test.split(",") if a.test else None)
    if not tests:
        print("no tests matched (--list)", file=sys.stderr)
        return 2

    if a.compare_only:
        out_dir = a.compare_only
        ja = json.loads((out_dir / "ps2.json").read_text())
        jb = json.loads((out_dir / "native.json").read_text())
        tests = [t for t in tests if t.name in ja["results"] or t.name in jb["results"]]
        comps = compare_all(tests, ja["results"], jb["results"], out_dir)
        md = write_report(out_dir, comps, {"ps2": ja.get("target"), "native": jb.get("target")})
        print(md.read_text())
        return 0 if all(c["status"] == "PASS" and not (c.get("audio") or {}).get("flags") for c in comps) else 1

    if a.reinject:
        cmd = [sys.executable, str(sessions.DECOMP / "mods" / "debug_sandbox" / "inject_mod.py"),
               "--input", _retail_elf(), "--output", str(a.ps2_elf)]
        subprocess.run(cmd, check=True, cwd=str(sessions.DECOMP))

    out_dir = (a.out or (REPO / "local" / "sandbox" / "runs" / dt_mod.datetime.now().strftime("%Y%m%d_%H%M%S"))).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    audio = not a.no_audio
    res_ps2 = res_nat = None
    if a.side in ("both", "ps2"):
        if not a.ps2_elf.exists():
            print(f"{a.ps2_elf} missing: run with --reinject", file=sys.stderr)
            return 2
        res_ps2 = run_side(sessions.Ps2Session(a.ps2_elf, out_dir, show=a.show, audio=audio), tests, out_dir, a.shots)
    if a.side in ("both", "native"):
        res_nat = run_side(sessions.NativeSession(a.native_exe, out_dir, show=a.show, audio=audio), tests, out_dir,
                           a.shots)
    if res_ps2 is None or res_nat is None:
        res = res_ps2 if res_ps2 is not None else res_nat
        return 0 if all(not r.get("error") for r in res.values()) else 1

    comps = compare_all(tests, res_ps2, res_nat, out_dir)
    md = write_report(out_dir, comps, {"ps2": str(a.ps2_elf), "native": str(a.native_exe)})
    print("\n" + "=" * 78)
    print(md.read_text())
    print(f"Report: {md}")
    return 0 if all(c["status"] == "PASS" and not (c.get("audio") or {}).get("flags") for c in comps) else 1


def _retail_elf() -> str:
    from ps2tr import load_config
    return str(load_config()["inputs"]["elf"])


if __name__ == "__main__":
    raise SystemExit(main())
