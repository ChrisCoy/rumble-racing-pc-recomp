#!/usr/bin/env python3
"""memdiff orchestrator: run a scenario with `dump` directives on the original (PCSX2) and the native port, learn the
run-to-run noise of each side, and diff every dump pair word for word (tools/memdiff/memdiff.py).

  python tools/memdiff/run.py tools/memdiff/scenarios/boot_menu.scn            # PS2 ref (cached) + native + diff
  python tools/memdiff/run.py SCN --native-only                                # iterate on a fix (PS2 ref cached)
  python tools/memdiff/run.py SCN --noise 1                                    # + one extra native run -> noise mask
  python tools/memdiff/run.py SCN --noise 1 --noise-ps2 1                      # + one extra PS2 run too (slow)
  python tools/memdiff/run.py SCN --refresh-ps2                                # re-record the PS2 reference
  python tools/memdiff/run.py SCN --compare-only

Scenario header `#! mod sandbox` boots the Debug Sandbox Arena on both sides (PS2: ps2-decomp/work/SLUS_201.74.modded,
native: RR_MOD=sandbox); `#! mod ai_driver` (alone or with sandbox) lets the game's CPU driver drive the human car (PS2:
campaign.py RAM stub installed at the boot stop, native: RR_MOD=ai_driver); `#! memcard DIR` as in tools/parity; `#! field-phase 1` flips the native deterministic
interlace field phase (RR_DET_FIELD_PHASE; PS2 phase depends on CD timing during loads); `#! max-frames N` /
`#! timeout S` raise the PS2 frame budget / native time limit for long scenarios. Output: local/memdiff/runs/<scn>/
{ps2,native}/dumps/*.bin, noise/*.npy, memdiff.md / memdiff.json. Exit 0 = no game-side exact mismatch.
Only one PCSX2-driving tool at a time.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
PY = sys.executable
MODDED_ELF = REPO / "ps2-decomp" / "work" / "SLUS_201.74.modded"


def headers(scn: Path) -> dict:
    h = {}
    for ln in scn.read_text(encoding="utf-8").splitlines():
        if ln.startswith("#!"):
            t = ln[2:].split()
            if t:
                h[t[0]] = t[1:]
    return h


def native(scn: Path, out: Path, h: dict, timeout: float) -> int:
    if out.exists():
        shutil.rmtree(out)
    env = {"RR_DETERMINISTIC": "1",   # fixed game clock (src/game/overrides/host_clock.c): run-to-run identical
           "RR_CAR_TRACE": "1"}       # per-frame player-car [car] lines in stderr.log (trajcmp.py, = PS2 car.log)
    if any(ln.split()[:1] == ["calls"] for ln in scn.read_text(encoding="utf-8").splitlines()):
        env["RR_NATIVE_EXE"] = str(REPO / "build-32-trace" / "rr_game.exe")   # `calls` needs the instrumented build
    if "mod" in h:
        env["RR_MOD"] = ",".join(h["mod"])
    if "field-phase" in h:   # interlace field phase seeded by PCSX2's CD timing during loads (MEMDIFF.md #23)
        env["RR_DET_FIELD_PHASE"] = (h["field-phase"] or ["1"])[0]
    if "rand-seeds" in h:    # PCSX2's Count seeds of math_rand_sys_init, in call order (MEMDIFF.md #74)
        env["RR_DET_RAND_SEEDS"] = (h["rand-seeds"] or [""])[0]
    if "music-lag" in h:     # boot music stream start phase in vsyncs (PCSX2 IOP boot + SPU2 start, MEMDIFF.md #36)
        env["RR_DET_MUSIC_LAG"] = (h["music-lag"] or ["0"])[0]
    memcard = h.get("memcard", [None])[0]
    sys.path.insert(0, str(REPO / "tools" / "parity"))
    import native_run
    return native_run.run(str(scn), out, False, memcard and str(REPO / memcard), timeout, env)


def ps2(scn: Path, out: Path, h: dict, max_frames: int) -> int:
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    cmd = [PY, str(REPO / "tools" / "parity" / "ps2_run.py"), str(scn), "--out", str(out), "--lag", "1",
           "--max-frames", str(max_frames)]
    mods = h.get("mod", [])
    if any(m in ("sandbox", "debug_sandbox") for m in mods):
        cmd += ["--elf", str(MODDED_ELF)]
    if any(m in ("ai_driver", "ai") for m in mods):
        cmd += ["--ai-driver"]
    with open(out / "ps2.log", "w") as log:
        rc = subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, cwd=str(REPO)).returncode
    print(f"[ps2] rc={rc} -> {out}", flush=True)
    return rc


def learn_noise(run: Path, a: Path, b: Path, side: str) -> None:
    for f in sorted((a / "dumps").glob("*.bin")):
        g = b / "dumps" / f.name
        if g.exists():
            subprocess.run([PY, str(HERE / "memdiff.py"), "noise", str(f), str(g), "--side", side,
                            "--out", str(run / "noise" / f"{f.stem}.npy")], check=False)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("scenario")
    ap.add_argument("--native-only", action="store_true")
    ap.add_argument("--compare-only", action="store_true")
    ap.add_argument("--refresh-ps2", action="store_true")
    ap.add_argument("--noise", type=int, default=0, help="extra native runs to learn native run-to-run noise")
    ap.add_argument("--noise-ps2", type=int, default=0, help="extra PS2 runs to learn PS2 run-to-run noise")
    ap.add_argument("--timeout", type=float, default=300)
    ap.add_argument("--max-frames", type=int, default=20000)
    ap.add_argument("--out")
    a, rest = ap.parse_known_args()
    scn = Path(a.scenario).resolve()
    h = headers(scn)
    # long scenarios (whole races) carry their own limits: `#! max-frames N` (PS2 frame budget), `#! timeout S`
    # (native seconds); the larger of header and command line wins
    if h.get("max-frames"):
        a.max_frames = max(a.max_frames, int(h["max-frames"][0]))
    if h.get("timeout"):
        a.timeout = max(a.timeout, float(h["timeout"][0]))
    run = Path(a.out) if a.out else REPO / "local" / "memdiff" / "runs" / scn.stem
    run.mkdir(parents=True, exist_ok=True)
    digest = hashlib.sha1(scn.read_bytes()).hexdigest()[:12]
    ok = run / "ps2" / "ok.json"
    if not a.compare_only:
        cached = ok.exists() and json.loads(ok.read_text()).get("scn") == digest
        if not cached or a.refresh_ps2:
            if a.native_only:
                print("[memdiff] no cached PS2 reference for this scenario text; run without --native-only", flush=True)
                return 2
            if ps2(scn, run / "ps2", h, a.max_frames) != 0:
                return 2
            ok.write_text(json.dumps({"scn": digest}))
            if (run / "noise").exists():
                shutil.rmtree(run / "noise")
            for i in range(a.noise_ps2):
                if ps2(scn, run / f"ps2_n{i}", h, a.max_frames) == 0:
                    learn_noise(run, run / "ps2", run / f"ps2_n{i}", "ps2")
                shutil.rmtree(run / f"ps2_n{i}", ignore_errors=True)
        if native(scn, run / "native", h, a.timeout) != 0:
            return 2
        for i in range(a.noise):
            if native(scn, run / f"native_n{i}", h, a.timeout) == 0:
                learn_noise(run, run / "native", run / f"native_n{i}", "native")
            shutil.rmtree(run / f"native_n{i}", ignore_errors=True)
    return subprocess.run([PY, str(HERE / "memdiff.py"), "run", str(run), *rest]).returncode


if __name__ == "__main__":
    sys.exit(main())
