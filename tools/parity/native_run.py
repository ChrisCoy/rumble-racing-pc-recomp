"""Run a parity scenario on the native port (build-32/rr_game.exe).

Video: headless, unpaced (fast), RR_NO_AUDIO. Audio (--audio): paced at 60 Hz with real audio output, the miniaudio
callback stream dumped to audio.f32 (interleaved stereo float32 @ 48 kHz) so dropouts/pitch are captured as heard.
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent.parent


def run(scenario: str, out: Path, audio: bool, memcard: str | None, timeout: float, extra_env: dict | None = None) -> int:
    out.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ)
    env.update({
        "RR_DISC_DIR": str(REPO / "ps2gamefiles" / "extracted"),
        "RR_MC_DIR": memcard or str(REPO / "local" / "memcard_empty"),
        "RR_STUB_QUIET": "1",
        "RR_GAME_SECONDS": str(int(timeout)),
        "RR_SCENARIO": str(Path(scenario).resolve()),
        "RR_PARITY_OUT": str(out.resolve()),
    })
    for k in ("RR_NO_AUDIO", "RR_PACING", "RR_AUDIO_DUMP", "RR_INPUT_SCRIPT", "RR_WINDOW"):
        env.pop(k, None)
    if audio:
        env["RR_PACING"] = "1"
        env["RR_AUDIO_DUMP"] = str((out / "audio.f32").resolve())
    else:
        env["RR_NO_AUDIO"] = "1"
    env.update(extra_env or {})
    with open(out / "stderr.log", "w") as log:
        try:
            exe = str(REPO / env.get("RR_NATIVE_EXE", "build-32/rr_game.exe"))   # build-32-trace for `calls`
            (Path(out) / "exe.txt").write_text(exe)
            p = subprocess.run([exe], env=env, stdout=log, stderr=subprocess.STDOUT,
                               timeout=timeout + 30, cwd=str(REPO))
            rc = p.returncode
        except subprocess.TimeoutExpired:
            rc = 124
    print(f"[native] {'audio' if audio else 'video'} pass rc={rc} -> {out}", flush=True)
    return rc


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("scenario")
    ap.add_argument("--out", required=True)
    ap.add_argument("--audio", action="store_true")
    ap.add_argument("--memcard", help="RR_MC_DIR (default local/memcard_empty)")
    ap.add_argument("--timeout", type=float, default=300)
    a = ap.parse_args()
    return run(a.scenario, Path(a.out), a.audio, a.memcard, a.timeout)


if __name__ == "__main__":
    sys.exit(main())
