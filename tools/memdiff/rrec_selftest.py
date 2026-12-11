#!/usr/bin/env python3
"""Self-test of the non-stop recorder in the patched PCSX2 (D:/programas/pcsx2-src, DebugServer `recorder_*`).

Boots the original game, measures the free-running frame rate, starts a recording (frame trace point =
gs_swap_buffers, all EE RAM + scratchpad, a call trace point on the scePadRead stub, a store watch on the swap
counter D_001EF384), lets the game run without any stop, then at each checkpoint stops the EE at gs_swap_buffers with
an ordinary breakpoint (the recorder snapshots that same frame first), reads RAM + GPRs over the DebugServer and
compares them with the state the .rrec reconstructs. Exit 0 = every checkpoint byte-identical.

  python tools/memdiff/rrec_selftest.py --exe D:/programas/pcsx2-src/bin/pcsx2-qt.exe [--run 20 --checks 2]
"""
from __future__ import annotations

import argparse
import struct
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
sys.path.insert(0, str(REPO / "ps2-decomp" / "tools"))
sys.path.insert(0, str(REPO / "ps2-decomp"))
sys.path.insert(0, str(HERE))

import drive  # noqa: E402
from ps2tr import load_config  # noqa: E402

import rrec  # noqa: E402

GS_SWAP = 0x00122760
FRAME_COUNTER = 0x001EF384
RAM = (0x00100000, 0x01F00000)


def counter(c) -> int:
    return int.from_bytes(c.read(FRAME_COUNTER, 4), "little")


def fps(c, seconds: float) -> float:
    a, t0 = counter(c), time.perf_counter()
    time.sleep(seconds)
    return (counter(c) - a) / (time.perf_counter() - t0)


def stop_at_swap(c) -> None:
    """Pause at the doorbell (safe), arm a temporary bp on gs_swap_buffers, run into it."""
    if not c.safe_pause(15):
        raise SystemExit("doorbell pause failed")
    c.bp_set(GS_SWAP, temporary=True)
    c.resume()
    if not c.wait_paused(15) or c.pc() != GS_SWAP:
        raise SystemExit(f"did not stop at gs_swap_buffers (pc={c.pc():08X})")


def load_frame(path: Path, frame: int, timeout: float = 20.0):
    end = time.time() + timeout
    while True:
        rec = rrec.Rec(path)
        try:
            return rec, rec.state(frame)
        except KeyError:
            if time.time() > end:
                raise
            time.sleep(0.5)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", default="D:/programas/pcsx2-src/bin/pcsx2-qt.exe")
    ap.add_argument("--out", default=str(REPO / "local" / "rrec" / "selftest.rrec"))
    ap.add_argument("--run", type=float, default=20.0, help="seconds of free running between checkpoints")
    ap.add_argument("--checks", type=int, default=2)
    ap.add_argument("--regions", default="ee,spr")
    a = ap.parse_args()

    cfg = load_config()
    cfg["pcsx2"]["exe"] = a.exe
    drive.load_config = lambda: cfg
    out = Path(a.out)
    out.parent.mkdir(parents=True, exist_ok=True)

    proc, stop, c = drive.launch(keep_alive=False)
    ok = True
    try:
        time.sleep(8)
        base_fps = fps(c, 10)
        print(f"[selftest] baseline: {base_fps:.2f} swaps/s (no recorder)", flush=True)

        r = c.call("recorder_start", path=out.as_posix(), frame_pc=f"0x{GS_SWAP:X}", regions=a.regions, every=1,
                   calls=f"0x{drive.SCE_PAD_READ:X}", watches=f"0x{FRAME_COUNTER:X}:4")
        print(f"[selftest] recorder_start: {r}", flush=True)
        time.sleep(2)
        rec_fps = fps(c, 10)
        st = c.call("recorder_status")
        print(f"[selftest] recording: {rec_fps:.2f} swaps/s; status {st}", flush=True)

        for k in range(a.checks):
            time.sleep(a.run)
            stop_at_swap(c)
            frame = c.call("recorder_status")["frames"]
            t0 = time.time()
            ram = c.read(*RAM)
            gpr = c.regs(0)
            print(f"[selftest] check {k + 1}: stopped at frame {frame}, read {len(ram) >> 20} MiB in "
                  f"{time.time() - t0:.1f} s", flush=True)
            rec, (mem, blob) = load_frame(out, frame)
            snap = rrec.ee_slice(rec, mem, *RAM)
            diffs = [i for i in range(0, len(ram), 4) if ram[i:i + 4] != snap[i:i + 4]]
            regs = rec.regs(blob)
            gdiff = [i for i in range(32) if (gpr[i] & (2**64 - 1)) != (regs["gpr"][i] & (2**64 - 1))]
            keys = sum(s.key for s in rec.snaps if s.frame <= frame)
            print(f"[selftest] check {k + 1}: frame {frame} ({len(rec.snaps)} snapshots, {keys} key) -> "
                  f"{len(diffs)} RAM words differ, GPR diffs {gdiff}, pc {regs['pc']:08X}", flush=True)
            for i in diffs[:10]:
                print(f"    {RAM[0] + i:08X}: live {ram[i:i + 4].hex()} rec {snap[i:i + 4].hex()}")
            ok &= not diffs and not gdiff and regs["pc"] == GS_SWAP
            c.bp_remove(GS_SWAP)   # "temporary" bps are not dropped on hit without the Qt debugger window
            c.resume()

        st = c.call("recorder_stop")
        print(f"[selftest] recorder_stop: {st}", flush=True)
        rec = rrec.Rec(out)
        frames = [s.frame for s in rec.snaps]
        gaps = [(x, y) for x, y in zip(frames, frames[1:]) if y != x + 1]
        vals = [int.from_bytes(w.watch_value(), "little") for w in rec.writes]
        steps = sum(1 for x, y in zip(vals, vals[1:]) if y != x + 1)
        print(f"[selftest] snapshots {len(frames)} (gaps {gaps[:5]}), calls {len(rec.calls)}, "
              f"counter writes {len(rec.writes)} (non +1 steps: {steps}), file {out.stat().st_size / 1e6:.1f} MB",
              flush=True)
        ok &= not gaps and steps == 0 and len(rec.writes) > 0
    finally:
        stop.set()
        proc.kill()
    print("[selftest] PASS" if ok else "[selftest] FAIL", flush=True)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
