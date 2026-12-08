"""Sessions for the Sandbox A/B suite: the decomp's PCSX2 SandboxSession (+ audio) and its native counterpart.

The 54 tests live in the decomp (ps2-decomp/tests/sandbox/test_*.py) and only talk to a duck-typed session
(r8/r32/rf32/w32/sym/set_pad/hold_for_ticks/trainer_exec/capture_shot ...). Both classes here subclass the decomp's
SandboxSession, so every helper (tick waits, Trainer automation, telemetry readers) is shared 1:1; only the
transport differs:

  Ps2Session     original SLUS_201.74 + decomp mod (ps2-decomp/work/SLUS_201.74.modded) in PCSX2, DebugServer
                 memory access, pad mailbox, window shots. Adds: audio recording of the PCSX2 process
                 (build-32/rr_loopback.exe, WASAPI loopback) with per-test marks, AI-driver install/toggle
                 (tools/campaign.py --ai-driver RAM stub).
  NativeSession  build-32/rr_game.exe with RR_MOD=sandbox (src/mods/) and its control server (RR_CTL_PORT,
                 tests/rr_ctl_server.cpp): same memory/pad/shot operations; audio = RR_AUDIO_DUMP (exactly what the
                 device played) with per-test marks at the played-sample index.

Audio marks: `audio_mark()` returns a dict {"file", "sample"} (PS2: "sample" is resolved from the QPC time when
the recording is closed). The runner slices [start, end) of each test on both sides and compares them with
tools/parity/compare_audio.py.
"""
from __future__ import annotations

import ctypes
import json
import os
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path
from typing import Any

REPO = Path(__file__).resolve().parents[2]
DECOMP = REPO / "ps2-decomp"
for p in (str(REPO / "tools" / "parity"), str(DECOMP / "tools"), str(DECOMP)):
    if p not in sys.path:
        sys.path.insert(0, p)

from tests.sandbox.harness import (  # noqa: E402
    G_GAME_STATE, G_IS_FRONTEND, G_P1_CAR_PTR, SandboxSession, TestContext,
)

NATIVE_EXE = REPO / "build-32" / "rr_game.exe"
LOOPBACK_EXE = REPO / "build-32" / "rr_loopback.exe"
PS2_MODDED_ELF = DECOMP / "work" / "SLUS_201.74.modded"

# PS2 PadReadBuf active-high button mask (the native pad poll / control server format)
NATIVE_BTN = {"L2": 0x0001, "R2": 0x0002, "L1": 0x0004, "R1": 0x0008, "TRIANGLE": 0x0010, "CIRCLE": 0x0020,
              "CROSS": 0x0040, "SQUARE": 0x0080, "SELECT": 0x0100, "L3": 0x0200, "R3": 0x0400, "START": 0x0800,
              "UP": 0x1000, "RIGHT": 0x2000, "DOWN": 0x4000, "LEFT": 0x8000}

RR_MOD_AI_DRIVER = 1 << 1   # src/mods/rr_mods.h


def qpc100() -> int:
    c, f = ctypes.c_int64(), ctypes.c_int64()
    ctypes.windll.kernel32.QueryPerformanceCounter(ctypes.byref(c))
    ctypes.windll.kernel32.QueryPerformanceFrequency(ctypes.byref(f))
    return c.value * 10_000_000 // f.value


def free_port() -> int:
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


# --------------------------------------------------------------------------------------------------------------
# PCSX2 (original game + decomp mod)
# --------------------------------------------------------------------------------------------------------------
class Ps2Session(SandboxSession):
    """Decomp SandboxSession + audio capture + AI driver (campaign.py RAM stub)."""

    label = "ps2"

    def __init__(self, elf_path: Path = PS2_MODDED_ELF, out_dir: Path | None = None, show: bool = False,
                 audio: bool = True):
        super().__init__(elf_path, show=show)
        self.out_dir = Path(out_dir or REPO / "local" / "sandbox")
        self.audio = audio
        self._rec: subprocess.Popen | None = None
        self._wav: Path | None = None
        self._pending_marks: list[dict[str, Any]] = []
        self._seg = 0
        self._ai_installed = False

    def start(self) -> None:
        super().start()
        self._ai_installed = False
        if self.audio:
            self._start_recording()

    def close(self) -> None:
        self._stop_recording()
        super().close()

    # -- audio --
    def _start_recording(self) -> None:
        if not LOOPBACK_EXE.exists():
            raise RuntimeError(f"{LOOPBACK_EXE} missing (cmake --build build-32 --target rr_loopback)")
        self._seg += 1
        adir = self.out_dir / "audio"
        adir.mkdir(parents=True, exist_ok=True)
        self._wav = adir / f"ps2_{self._seg:02d}.wav"
        for suffix in ("", ".json", ".stop"):
            Path(str(self._wav) + suffix).unlink(missing_ok=True)
        # process loopback needs Windows build >= 20348; older builds record the default endpoint (keep the desktop
        # quiet while the PS2 side runs)
        mode = [] if sys.getwindowsversion().build >= 20348 else ["--system"]
        self._rec = subprocess.Popen([str(LOOPBACK_EXE), *mode, "--pid", str(self.proc.pid), "--out", str(self._wav),
                                      "--seconds", "36000"], stdout=subprocess.PIPE, text=True)
        line = self._rec.stdout.readline() if self._rec.stdout else ""
        if "RECORDING" not in line:
            self._rec.kill()
            self._rec = None
            raise RuntimeError(f"rr_loopback failed: {line.strip()}")

    def _stop_recording(self) -> None:
        if self._rec is None or self._wav is None:
            return
        Path(str(self._wav) + ".stop").write_text("stop")
        try:
            self._rec.wait(20)
        except subprocess.TimeoutExpired:
            self._rec.kill()
        self._rec = None
        meta_p = Path(str(self._wav) + ".json")
        meta = json.loads(meta_p.read_text()) if meta_p.exists() else None
        for m in self._pending_marks:
            if meta:
                m["sample"] = round((m.pop("qpc100") - meta["origin_qpc100"]) * meta["sample_rate"] / 10_000_000)
            else:
                m["error"] = "no recording metadata"
        self._pending_marks = []

    def audio_mark(self) -> dict[str, Any] | None:
        if self._rec is None or self._wav is None:
            return None
        m = {"file": str(self._wav), "qpc100": qpc100()}
        self._pending_marks.append(m)
        return m

    # -- screenshots: crop the PCSX2 window capture to the 4:3 display at the native 640x448 --
    def capture_shot(self, ctx: TestContext, suffix: str = "") -> str | None:
        path = super().capture_shot(ctx, suffix)
        if path:
            try:
                from PIL import Image
                import compare_video
                img = Image.open(path).convert("RGB")
                if img.size != (compare_video.W, compare_video.H):
                    img.crop(compare_video.ps2_display_rect(img)).resize((compare_video.W, compare_video.H),
                                                                         Image.LANCZOS).save(path)
            except Exception:
                pass
        return path

    # -- AI driver (tools/campaign.py --ai-driver v2 RAM stub) --
    def set_ai_driver(self, on: bool) -> None:
        import campaign
        assert self.c is not None
        if on and not self._ai_installed:
            self.c.pause()
            self.c.wait_paused(5.0)
            try:
                msg = campaign.install_ai_driver(self.c)
            finally:
                self.c.resume()
            if "NOT installed" in msg:
                raise RuntimeError(msg)
            self._ai_installed = True
        if self._ai_installed:
            self.w32(campaign.AI_DATA + 4, 1 if on else 0)

    def ai_driver_runs(self) -> int:
        import campaign
        return self.r32(campaign.AI_DATA + 0x10) if self._ai_installed else 0


# --------------------------------------------------------------------------------------------------------------
# Native port (rr_game.exe + src/mods)
# --------------------------------------------------------------------------------------------------------------
class _CtlClient:
    """Line protocol of tests/rr_ctl_server.cpp; exposes read/write like ps2tr.pcsx2.PCSX2."""

    def __init__(self, port: int, timeout: float = 60.0):
        self.lock = threading.Lock()
        t0 = time.time()
        while True:
            try:
                self.sock = socket.create_connection(("127.0.0.1", port), timeout=10.0)
                break
            except OSError:
                if time.time() - t0 > timeout:
                    raise
                time.sleep(0.2)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.f = self.sock.makefile("rb")

    def cmd(self, line: str) -> str:
        with self.lock:
            self.sock.sendall((line + "\n").encode())
            reply = self.f.readline().decode().strip()
        if not reply.startswith("ok"):
            raise RuntimeError(f"rr_ctl '{line[:60]}': {reply or 'connection closed'}")
        return reply[3:]

    def read(self, addr: int, n: int) -> bytes:
        return bytes.fromhex(self.cmd(f"r {addr:x} {n}"))

    def write(self, addr: int, data: bytes) -> None:
        self.cmd(f"w {addr:x} {data.hex()}")

    def close(self) -> None:
        try:
            self.sock.close()
        except OSError:
            pass


class NativeSession(SandboxSession):
    """Same API as the PCSX2 SandboxSession, driving build-32/rr_game.exe (RR_MOD=sandbox) over RR_CTL_PORT."""

    label = "native"

    def __init__(self, exe: Path = NATIVE_EXE, out_dir: Path | None = None, show: bool = False, audio: bool = True,
                 extra_env: dict[str, str] | None = None):
        # SandboxSession.__init__ loads the PS2 mod ELF's symbols: not needed here (the control server answers `sym`)
        self.elf_path = Path(exe)
        self.show = show
        self.syms: dict[str, int] = {}
        self.proc: subprocess.Popen | None = None
        self.stop_event = None
        self.c: _CtlClient | None = None
        self._pad_target_extra = None
        self._in_sandbox_arena = True
        self._num_cars_cur = 1
        self._car_id_cur = 0
        self._car_class_cur = 0
        self.out_dir = Path(out_dir or REPO / "local" / "sandbox")
        self.audio = audio
        self.extra_env = extra_env or {}
        self._seg = 0
        self._dump: Path | None = None
        self._log = None

    def start(self) -> None:
        if not self.elf_path.exists():
            raise RuntimeError(f"{self.elf_path} missing (cmake --build build-32 --target rr_game)")
        self._seg += 1
        self.out_dir.mkdir(parents=True, exist_ok=True)
        port = free_port()
        env = dict(os.environ)
        for k in ("RR_NO_AUDIO", "RR_AUDIO_DUMP", "RR_INPUT_SCRIPT", "RR_SCENARIO", "RR_MAX_FRAMES", "RR_WINDOW",
                  "RR_SCREENSHOT"):
            env.pop(k, None)
        env.update({
            "RR_DISC_DIR": str(REPO / "ps2gamefiles" / "extracted"),
            "RR_MC_DIR": str(REPO / "local" / "memcard_empty"),
            "RR_STUB_QUIET": "1",
            "RR_GAME_SECONDS": "0",
            "RR_PACING": "1",          # real-time 60 Hz like PCSX2: the tests wait on wall clock + race ticks
            "RR_MOD": "sandbox",
            "RR_CTL_PORT": str(port),
        })
        if self.show:
            env["RR_WINDOW"] = "1"
        if self.audio:
            adir = self.out_dir / "audio"
            adir.mkdir(parents=True, exist_ok=True)
            self._dump = adir / f"native_{self._seg:02d}.f32"
            self._dump.unlink(missing_ok=True)
            env["RR_AUDIO_DUMP"] = str(self._dump)
        else:
            env["RR_NO_AUDIO"] = "1"
            self._dump = None
        env.update(self.extra_env)
        self._log = open(self.out_dir / f"native_{self._seg:02d}.log", "w")
        self.proc = subprocess.Popen([str(self.elf_path)], env=env, cwd=str(REPO), stdout=self._log,
                                     stderr=subprocess.STDOUT)
        self.c = _CtlClient(port, timeout=60.0)
        self.syms = {}
        self.wait_race_ready(timeout=120.0, min_ticks=5400)

    def close(self) -> None:
        if self.c is not None:
            try:
                self.c.sock.sendall(b"quit\n")
            except OSError:
                pass
            self.c.close()
        if self.proc is not None:
            try:
                self.proc.wait(10)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        if self._log:
            self._log.close()
            self._log = None
        self.proc = None
        self.c = None

    def sym(self, name: str) -> int:
        if name not in self.syms:
            assert self.c is not None
            self.syms[name] = int(self.c.cmd(f"sym {name}"), 16)
        return self.syms[name]

    def set_pad(self, buttons=(), lx: int = 128, ly: int = 128, rx: int = 128, ry: int = 128) -> None:
        assert self.c is not None
        mask = 0
        for b in buttons:
            mask |= NATIVE_BTN[b.upper()]
        if mask:
            self._ticks_at_press = self.race_ticks()
        self.c.cmd(f"pad 0 {mask:x} {lx} {ly} {rx} {ry}")

    def wait_reload_complete(self, timeout: float = 45.0, min_ticks: int = 5400) -> None:
        """The native in-place reload has no CD latency: it is done (clock reset, game state back to 4) within the
        0.15 s Trainer CROSS tap, before the harness samples its 'old' clock, so the base waiter never sees the
        reset. The reset is detected against the clock read when the button went down."""
        pressed = getattr(self, "_ticks_at_press", None)
        wall0 = time.time()
        saw_reset = False
        while time.time() - wall0 < timeout:
            if self.proc is not None and self.proc.poll() is not None:
                raise RuntimeError(f"rr_game exited with {self.proc.returncode} during reload")
            cur = self.race_ticks()
            gs = self.r8(G_GAME_STATE)
            if (pressed is not None and cur < pressed) or gs != 4:
                saw_reset = True
            if saw_reset and gs == 4 and cur >= min_ticks and self.r8(G_IS_FRONTEND) == 0:
                car = self.r32(G_P1_CAR_PTR)
                if 0x00100000 <= car < 0x02000000:
                    phys = self.r32(car + 0xEC)
                    if 0x00100000 <= phys < 0x02000000 and 0x00100000 <= self.r32(phys + 0x0C) < 0x02000000:
                        return
            time.sleep(0.05)
        raise TimeoutError("Reload did not complete within timeout")

    def wait_race_ready(self, timeout: float = 120.0, min_ticks: int = 5400) -> None:
        if self.proc is not None and self.proc.poll() is not None:
            raise RuntimeError(f"rr_game exited with {self.proc.returncode} (see {self.out_dir})")
        super().wait_race_ready(timeout=timeout, min_ticks=min_ticks)

    def capture_shot(self, ctx: TestContext, suffix: str = "") -> str | None:
        if not ctx.take_shots:
            return None
        path = ctx.shot_path(suffix)
        path.parent.mkdir(parents=True, exist_ok=True)
        try:
            assert self.c is not None
            self.c.cmd(f"shot {path.resolve()}")
            if path.exists():
                ctx.shots.append(str(path))
                return str(path)
        except Exception:
            pass
        return None

    def audio_mark(self) -> dict[str, Any] | None:
        if self._dump is None or self.c is None:
            return None
        _, audio_frames = self.c.cmd("frame").split()
        return {"file": str(self._dump), "sample": int(audio_frames)}

    # -- AI driver (src/mods/ai_driver) --
    def set_ai_driver(self, on: bool) -> None:
        a = self.sym("rr_mod_flags")
        f = self.r32(a)
        self.w32(a, (f | RR_MOD_AI_DRIVER) if on else (f & ~RR_MOD_AI_DRIVER))

    def ai_driver_runs(self) -> int:
        return self.r32(self.sym("ai_drv_runs"))


__all__ = ["Ps2Session", "NativeSession", "G_P1_CAR_PTR", "PS2_MODDED_ELF", "NATIVE_EXE"]
