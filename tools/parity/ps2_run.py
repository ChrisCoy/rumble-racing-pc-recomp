"""Run a parity scenario against the original game in PCSX2 (reference side).

Video pass (default): the scenario ticks at gs_swap_buffers (0x00122760), exactly where the native port presents.
At a tick stop the scenario runs (RAM reads via the DebugServer), the pad mailbox is written, and requested shots are
captured. The PCSX2 window shows the GS output with some display lag, so every shot is captured at the stops N,
N+1, N+2 (NAME@0..2.png); compare_video.py keeps the best match.
With the patched PCSX2 (non-stop recorder, tools/memdiff/README.md):
  * sparse stops: the EE free-runs and the recorder's break plan pauses it only on frames where the scenario acts
    (next_wake: end of a wait/press, an `until` condition - evaluated inside PCSX2 every frame - or its timeout,
    burst/shot frames); race_finish.scn: 55 stops instead of 1797, every output byte-identical;
  * trace.csv / car.log stay per frame: rebuilt from recorder probes (SPARSE_PROBES) + the stop segments;
  * `dump` / `watch` / `calls` go through the recorder (RecorderSide): no extra EE stops, ~5 ms dumps, exported
    from OUT/ps2.rrec at the end.
RR_PS2_EVERY_FRAME=1 (or an older PCSX2) = a breakpoint stop at every frame, as before.

Audio pass (--audio): the EE free-runs (no per-frame stops, so audio is not chopped), rr_loopback.exe records the
PCSX2 audio (process loopback, or endpoint loopback before Win build 20348), frames = the game swap counter
D_001EF384 polled from RAM (same tick as native), `until` polls RAM, marks carry QPC
timestamps converted to sample offsets in the recording.

Never run two PCSX2-driving scripts at once.
"""
from __future__ import annotations

import argparse
import csv
import ctypes
import json
import os
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
sys.path.insert(0, str(REPO / "ps2-decomp" / "tools"))
sys.path.insert(0, str(REPO / "ps2-decomp"))
sys.path.insert(0, str(HERE))

import drive  # noqa: E402
import scenario as scn  # noqa: E402

# scePadRead stub that serves port 1 from mailbox+0x80 (lui t0,0xF; andi t3,a0,1; sll t3,t3,7; addu t0,t0,t3; then the
# stock copy loop) so `p2:` buttons reach the game. The upstream stub ignores the port argument.
# NOT +0x40: that is ps2tr's DOORBELL word (0x000F0040). An idle pad is non-zero there, so the doorbell's conditional
# breakpoint at scePadRead (`[0xF0040]!=0`) fired on every pad read - an EE stop every frame, even in free-running
# passes (audio, sparse video).
PAD2 = 0x80
from ps2tr.pcsx2 import DOORBELL  # noqa: E402
assert not drive.MAILBOX + PAD2 <= DOORBELL < drive.MAILBOX + PAD2 + 32 and not DOORBELL < drive.MAILBOX + 32
drive.PAD_STUB = [0x3C08000F, 0x308B0001, 0x000B59C0, 0x010B4021] + drive.PAD_STUB[1:]
_orig_patch_pad = drive.patch_pad


def _patch_pad_2p(c):
    _orig_patch_pad(c)
    c.write(drive.MAILBOX + PAD2, drive.pad_bytes(set()))


drive.patch_pad = _patch_pad_2p

GS_SWAP = 0x00122760
NL = chr(10)
FRAME_COUNTER = 0x001EF384   # D_001EF384, incremented by gs_swap_buffers
FPS = 59.94


def pad_for(it: scn.Interp) -> tuple[bytes, bytes]:
    # port 0 pad at mailbox+0, port 1 pad at mailbox+PAD2 (see PAD_STUB); write_pad() never touches the doorbell
    return (drive.pad_bytes({b.upper() for b in it.buttons(0)}), drive.pad_bytes({b.upper() for b in it.buttons(1)}))


def write_pad(c, pad: tuple[bytes, bytes], last: tuple[bytes, bytes] | None) -> None:
    for port, off in ((0, 0), (1, PAD2)):
        if last is None or pad[port] != last[port]:
            c.write(drive.MAILBOX + off, pad[port])


def qpc100() -> int:
    c, f = ctypes.c_int64(), ctypes.c_int64()
    ctypes.windll.kernel32.QueryPerformanceCounter(ctypes.byref(c))
    ctypes.windll.kernel32.QueryPerformanceFrequency(ctypes.byref(f))
    return c.value * 10_000_000 // f.value


def car_body_state(read) -> str:
    """Player-1 phys body (gp+0xBB0 -> +0xEC -> +0x0C): pos +0xD0, vel +0x60, angvel +0x80. Same format as the
    native RR_CAR_TRACE lines (tests/rr_game.cpp), '' outside a race."""
    import struct

    def ptr(a):
        if not 0x00100000 <= a < 0x02000000:
            return 0
        raw = read(a, 4)
        return int.from_bytes(raw, "little") if raw and len(raw) == 4 else 0
    body = ptr(ptr(ptr(scn.GP + 0xBB0) + 0xEC) + 0x0C)
    if not 0x00100000 <= body < 0x02000000:
        return ""
    raw = read(body + 0x60, 0x80)
    if not raw or len(raw) != 0x80:
        return ""
    dtb = read(scn.GP + 0xBC4, 4)
    dt = int.from_bytes(dtb, "little", signed=True) if dtb and len(dtb) == 4 else -1
    return car_fmt(raw, dt)


def car_fmt(raw: bytes, dt: int) -> str:
    """raw = 0x80 bytes at body+0x60 (vel +0x00, angvel +0x20, pos +0x70)."""
    import struct
    v = struct.unpack_from("<3f", raw, 0x00)
    w = struct.unpack_from("<3f", raw, 0x20)
    p = struct.unpack_from("<3f", raw, 0x70)
    return "pos=%.3f,%.3f,%.3f vel=%.3f,%.3f,%.3f ang=%.3f,%.3f,%.3f dt=%d" % (*p, *v, *w, dt)


# Sparse mode: values the per-frame trace.csv / car.log need, sampled by the recorder at every gs_swap_buffers
# (recorder probe specs BASE[>OFF...]/LEN): screen [gp+0x120C] s16, state gp+0xAF4 u8, player body
# (gp+0xBB0 -> +0xEC -> +0x0C) +0x60..+0xE0, dt gp+0xBC4.
SPARSE_PROBES = ";".join([f"0x{scn.GP + 0x120C:X}>0/2", f"0x{scn.GP + 0xAF4:X}/1",
                          f"0x{scn.GP + 0xBB0:X}>0xEC>0xC>0x60/128", f"0x{scn.GP + 0xBC4:X}/4"])


def until_cond(st) -> str:
    """Recorder break condition for an `until` step (PROBE|SIGNED|OP|VALUE), same read rules as read_value."""
    a = st.addr
    probe = f"0x{a.base:X}>0x{a.off:X}/{st.width}" if a.deref else f"0x{a.base:X}/{st.width}"
    return f"{probe}|{1 if st.signed else 0}|{st.cmp}|{st.value}"


def next_wake(it: scn.Interp, frame: int, pending: list) -> tuple[int, str]:
    """Sparse mode: the next frame at which Interp.tick() can do anything (plus an `until` condition that may
    make it earlier). Between those frames tick() is a no-op: `wait`/`press` only count frames, `until` only
    re-reads its value (checked by the recorder at every frame instead), bursts fire on known frames."""
    nxt = frame + 1
    if pending or it.pc >= len(it.steps):
        return nxt, ""
    cands = []
    if it.burst_left:
        cands.append(max(it.burst_next, nxt))
    st = it.steps[it.pc]
    cond = ""
    if not it.started:
        cands.append(nxt)               # the next step starts on the next frame
    elif st.op in ("wait", "press"):
        cands.append(max(it.step_start + st.n, nxt))
    elif st.op == "until":
        cands.append(max(it.step_start + st.n, nxt))   # timeout frame; the condition can stop it earlier
        cond = until_cond(st)
    elif not (st.op == "end" and it.burst_left):
        cands.append(nxt)
    return min(cands), cond


def write_dump(out: Path, ev, read) -> None:
    """`dump` directive: raw RAM [base, base+size) of this frame -> dumps/NAME.bin + NAME.json (tools/memdiff)."""
    name, base, size = ev.name.rsplit(":", 2)
    base, size = int(base, 16), int(size, 16)
    d = out / "dumps"
    d.mkdir(parents=True, exist_ok=True)
    t = time.time()
    data = read(base, size)
    (d / f"{name}.bin").write_bytes(data)
    (d / f"{name}.json").write_text(json.dumps({"side": "ps2", "frame": ev.frame, "line": ev.line, "base": base,
                                                "size": len(data)}))
    print(f"[ps2] dump {name} @frame {ev.frame}: {len(data) >> 10} KiB in {time.time() - t:.1f} s", flush=True)


STORE_OPS = {0x28: 1, 0x29: 2, 0x2B: 4, 0x3F: 8, 0x1F: 16, 0x39: 4, 0x3E: 16, 0x2A: 4, 0x2E: 4, 0x2C: 8, 0x2D: 8}


class Watcher:
    """`watch` directive, PS2 side: PCSX2 write memchecks (set only at a frame stop, while paused). Each memcheck
    stop logs frame, watch name, address, value, the storing instruction's pc (decoded: a store whose effective
    address hits the watch, at pc or pc-4) and the caller chain from PCSX2's stack walk -> watch.csv
    (same columns as tests/rr_watch.cpp; compare with tools/memdiff/watchcmp.py)."""

    def __init__(self, c, out: Path):
        self.c, self.out, self.w, self.f, self.hits = c, out, [], None, 0

    def add(self, name: str, addr: int, width: int):
        self.c.call("set_memcheck", cpu="ee", address=f"0x{addr:X}", end=f"0x{addr + width:X}", type="write",
                    action="break", description=f"memdiff {name}")
        self.w.append((name, addr, width))
        if self.f is None:
            self.f = open(self.out / "watch.csv", "w", newline="")
            self.f.write("frame,name,addr,value,pc,callers\n")

    def clear(self):
        for _, addr, width in self.w:
            try:
                self.c.call("remove_memcheck", cpu="ee", address=f"0x{addr:X}", end=f"0x{addr + width:X}")
            except Exception as e:  # noqa: BLE001
                print(f"[ps2] remove_memcheck {addr:08X}: {e}", flush=True)
        self.w = []
        if self.f:
            self.f.flush()

    def _store_target(self, pc: int, gpr: list[int]):
        for at in (pc, pc - 4):
            raw = self.c.read(at, 4)
            if not raw or len(raw) != 4:
                continue
            ins = int.from_bytes(raw, "little")
            op = ins >> 26
            if op in STORE_OPS:
                base = (gpr[(ins >> 21) & 31] if gpr else 0) & 0xFFFFFFFF
                off = ins & 0xFFFF
                off -= 0x10000 if off & 0x8000 else 0
                return at, (base + off) & 0xFFFFFFFF, STORE_OPS[op]
        return pc, None, 0

    def _stored_bytes(self, spc: int, pc: int, gpr: list[int], n: int) -> bytes | None:
        """PCSX2 memchecks stop BEFORE the store executes (pc == the store): memory still holds the old value, so
        rebuild the stored bytes from the source register (sb/sh/sw/sd/sq: GPR rt, swc1: FPR ft). None when the
        store already ran (stop at pc+4) or for partial/VU stores (swl/swr/sdl/sdr/sqc2: memory is used)."""
        if spc != pc:
            return None
        raw = self.c.read(spc, 4)
        ins = int.from_bytes(raw, "little")
        op, rt = ins >> 26, (ins >> 16) & 31
        try:
            if op in (0x28, 0x29, 0x2B, 0x3F, 0x1F) and gpr:
                return (gpr[rt] & ((1 << (8 * n)) - 1)).to_bytes(n, "little")
            if op == 0x39:
                return (self.c.regs(2)[rt] & 0xFFFFFFFF).to_bytes(4, "little")
        except Exception:  # noqa: BLE001
            return None
        return None

    def hit(self, frame: int) -> bool:
        if not self.w or self.f is None:
            return False
        pc = self.c.pc()
        try:
            gpr = self.c.regs(0)
        except Exception:  # noqa: BLE001
            gpr = []
        spc, ea, n = self._store_target(pc, gpr)
        names = [(nm, a, w) for nm, a, w in self.w if ea is not None and ea < a + w and a < ea + n]
        if not names:      # PCSX2 also stops on stores near the range (block-level checks): not a write to the word
            self.spurious = getattr(self, "spurious", 0) + 1
            return True
        try:
            frames = self.c.call("get_backtrace", cpu="ee", max_frames=12).get("frames", [])
        except Exception:  # noqa: BLE001
            frames = []

        def num(v):
            return int(v, 16) if isinstance(v, str) else int(v or 0)
        callers = " ".join(f"{num(f.get('pc')):08X}" for f in frames[1:])
        stored = self._stored_bytes(spc, pc, gpr, n)
        for nm, a, w in names:
            cur = bytearray(self.c.read(a, w))
            if stored is not None:   # stopped before the store: log the value it writes, not the old one
                for i in range(w):
                    if 0 <= a + i - ea < n:
                        cur[i] = stored[a + i - ea]
            v = int.from_bytes(bytes(cur), "little")
            self.f.write(f"{frame + 1},{nm},{a:08X},{v:0{w * 2}X},{spc:08X},{callers}\n")
            self.hits += 1
        return True


class CallLogger:
    """`calls` directive, PS2 side: a breakpoint at the function entry (set at a frame stop); each hit logs frame,
    function, caller (ra) and the arguments to calls.csv (same columns as tests/rr_trace.cpp)."""

    def __init__(self, c, out: Path):
        self.c, self.out, self.fns, self.f = c, out, {}, None

    def add(self, addr: int, ni: int, nf: int):
        self.c.bp_set(addr, temporary=False)
        self.fns[addr] = (ni, nf)
        if self.f is None:
            self.f = open(self.out / "calls.csv", "w", newline="")
            self.f.write("frame,fn,caller,args" + NL)

    def clear(self):
        for a in list(self.fns):
            try:
                self.c.bp_remove(a)
            except Exception as e:  # noqa: BLE001
                print(f"[ps2] bp_remove {a:08X}: {e}", flush=True)
        self.fns = {}
        if self.f:
            self.f.flush()

    def hit(self, pc: int, frame: int) -> bool:
        if pc not in self.fns:
            return False
        ni, nf = self.fns[pc]
        g = self.c.regs(0)
        args = [f"{g[4 + i] & 0xFFFFFFFF:08X}" for i in range(min(ni, 8))]
        if nf:
            fr = self.c.regs(2)
            args += [f"f{fr[12 + i] & 0xFFFFFFFF:08X}" for i in range(nf)]
        self.f.write(f"{frame + 1},{pc:08X},{(g[31] & 0xFFFFFFFF) - 8:08X}," + " ".join(args) + NL)
        # RR_PS2_CALL_DUMP=N: full RAM at the entry of the first N calls of each logged function ->
        # calldumps/<fn>_<k>.bin (base 0x00100000), the PS2 counterpart of the native fnoracle capture:
        # python tools/memdiff/fnoracle.py inputs CAPTURE.lcr PS2_DUMP.bin
        self.ndump = getattr(self, "ndump", {})
        k = self.ndump.get(pc, 0)
        if k < int(os.environ.get("RR_PS2_CALL_DUMP", "0") or 0):
            self.ndump[pc] = k + 1
            d = self.out / "calldumps"
            d.mkdir(parents=True, exist_ok=True)
            (d / f"{pc:08X}_{k}.bin").write_bytes(self.c.read(0x00100000, 0x01F00000))
            print(f"[ps2] call dump {pc:08X} #{k} @frame {frame + 1}", flush=True)
        return True


class RecorderSide:
    """`dump` / `watch` / `calls` through the patched PCSX2's non-stop recorder (tools/memdiff/README.md,
    "Non-stop recording"): call trace points and store watches log inside PCSX2 without stopping the EE (the old
    Watcher / CallLogger stop at every hit), a `dump` is a ~5 ms snapshot at the current frame stop instead of a
    ~16 s DebugServer read. Everything lands in OUT/ps2.rrec and is exported at the end of the run to the same
    dumps/NAME.bin+json, watch.csv and calls.csv. The recorder's frame trace point is gs_swap_buffers, armed at the
    same boot stop as the frame breakpoint, so its frame count equals `frame` (checked at every dump).
    Old DebugServer builds (no recorder) or RR_PS2_NO_RECORDER=1 -> the stop-based classes above."""

    RAM_END = 0x02000000

    def __init__(self, c, out: Path):
        self.c, self.out, self.path = c, out, out / "ps2.rrec"
        self.dumps: list[tuple[str, int, int, int, int]] = []   # name, frame, line, base, size
        self.sigs: dict[int, tuple[int, int]] = {}
        self.names: dict[int, str] = {}
        self.active = False
        self.misaligned = 0

    def start(self, c, probes: str = "") -> bool:
        if os.environ.get("RR_PS2_NO_RECORDER", "0") == "1":
            return False
        try:
            c.call("recorder_start", path=self.path.as_posix(), frame_pc=f"0x{GS_SWAP:X}", regions="ee", every=0,
                   probes=probes)
        except Exception as e:  # noqa: BLE001
            print(f"[ps2] no recorder in this PCSX2 ({e}): stop-based dump/watch/calls", flush=True)
            return False
        self.active = True
        print(f"[ps2] recorder on -> {self.path}", flush=True)
        return True

    def frames(self) -> int:
        return int(self.c.call("recorder_status")["frames"])

    def arm_break(self, frame: int, cond: str = "") -> None:
        self.c.call("recorder_break", frame=frame, conds=cond)

    def export_trace(self, segs: list[tuple[int, int, int]], last_frame: int) -> None:
        """Sparse mode: per-frame trace.csv / car.log from the recorder's probes (SPARSE_PROBES) and the
        (frame, line, pad mask) segments of the stops; line and pad do not change between stops."""
        sys.path.insert(0, str(REPO / "tools" / "memdiff"))
        import bisect
        import rrec
        rec = rrec.Rec(self.path)
        starts = [s[0] for s in segs]
        n = 0
        with open(self.out / "trace.csv", "w", newline="") as tr, open(self.out / "car.log", "w") as carf:
            trw = csv.writer(tr)
            trw.writerow(["frame", "line", "screen", "state_af4", "pad"])
            for frame, vals in rec.probes:
                if frame > last_frame:
                    break
                i = bisect.bisect_right(starts, frame) - 1
                if i < 0:
                    continue
                _, line, mask = segs[i]
                screen, state, car, dt = vals
                sp = int.from_bytes(screen, "little", signed=True) if screen else None
                st = state[0] if state else None
                trw.writerow([frame, line, -1 if sp is None else sp, st, f"0x{mask:04X}"])
                if car:
                    d = int.from_bytes(dt, "little", signed=True) if dt else -1
                    carf.write(f"[car] f={frame} " + car_fmt(car, d) + "\n")
                n += 1
        print(f"[ps2] trace.csv / car.log: {n} frames from probes", flush=True)

    def dump(self, ev, frame: int) -> bool:
        name, base, size = ev.name.rsplit(":", 2)
        base, size = int(base, 16), int(size, 16)
        if base + size > self.RAM_END:
            return False
        r = self.c.call("recorder_snapshot", frame=frame)
        if r.get("frames") != frame:
            self.misaligned += 1
            print(f"[ps2] WARNING recorder frame {r.get('frames')} != scenario frame {frame}", flush=True)
        self.dumps.append((name, frame, ev.line, base, size))
        if os.environ.get("RR_PS2_RECORDER_VERIFY", "0") == "1":   # also read live RAM at this stop (slow)
            d = self.out / "dumps_live"
            d.mkdir(parents=True, exist_ok=True)
            (d / f"{name}.bin").write_bytes(self.c.read(base, size))
        return True

    def watch(self, name: str, addr: int, width: int) -> None:
        self.c.call("recorder_add", watches=f"0x{addr:X}:{width}")
        self.names[addr] = name

    def calls(self, addr: int, ni: int, nf: int) -> None:
        self.c.call("recorder_add", calls=f"0x{addr:X}")
        self.sigs[addr] = (ni, nf)

    def drop(self, calls: bool, watches: bool) -> None:
        self.c.call("recorder_remove", calls=calls, watches=watches)

    def stop(self) -> None:
        try:
            st = self.c.call("recorder_stop")
            print(f"[ps2] recorder: {st.get('frames')} frames, {st.get('snapshots')} snapshots, "
                  f"{st.get('calls')} calls, {st.get('writes')} writes", flush=True)
        except Exception as e:  # noqa: BLE001
            print(f"[ps2] recorder_stop failed ({e}): exporting what was flushed", flush=True)

    def export(self) -> None:
        sys.path.insert(0, str(REPO / "tools" / "memdiff"))
        import rrec
        rec = rrec.Rec(self.path)
        if self.dumps:
            d = self.out / "dumps"
            d.mkdir(parents=True, exist_ok=True)
            by_frame: dict[int, list] = {}
            for dm in self.dumps:
                by_frame.setdefault(dm[1], []).append(dm)
            for frame, mem, _ in rec.iter_states(set(by_frame)):
                for name, _, line, base, size in by_frame[frame]:
                    (d / f"{name}.bin").write_bytes(rrec.ee_slice(rec, mem, base, size))
                    (d / f"{name}.json").write_text(json.dumps({"side": "ps2", "frame": frame, "line": line,
                                                                "base": base, "size": size, "recorder": True}))
            print(f"[ps2] exported {len(self.dumps)} dumps from {self.path.name}", flush=True)
            for name, *_ in self.dumps:
                live = self.out / "dumps_live" / f"{name}.bin"
                if live.exists():
                    a, b = live.read_bytes(), (d / f"{name}.bin").read_bytes()
                    bad = sum(a[i:i + 4] != b[i:i + 4] for i in range(0, len(a), 4))
                    print(f"[ps2] verify {name}: recorder vs live read at the same stop: {bad} words differ",
                          flush=True)
        if self.sigs:
            n = rrec.export_calls(rec, self.out / "calls.csv", self.sigs)
            print(f"[ps2] calls.csv: {n} calls", flush=True)
        if self.names:
            n = rrec.export_watch(rec, self.out / "watch.csv", self.names)
            print(f"[ps2] watch.csv: {n} writes", flush=True)


class SpeedMeter:
    """Emulation speed while the EE runs: wait_paused polls `status` every 5 ms anyway; the EE cycle counter
    (32-bit, wraps every 14.6 s at 294.912 MHz) is accumulated per poll. OUT/speed.csv: one row per ~1 s of
    running (speed % of real PS2 time) and one row per stop (time spent paused there)."""
    EE_HZ = 294_912_000

    def __init__(self, c, path: Path):
        self.c, self.f = c, open(path, "w", newline="")
        self.w = csv.writer(self.f)
        self.w.writerow(["wall_s", "kind", "frame", "speed_pct", "seconds"])
        self.t_start = time.time()
        self.t_resume = None
        self.win_t = self.win_cyc = self.last_cyc = None

    def wait_paused(self, timeout: float, frame: int) -> bool:
        end = time.time() + timeout
        while time.time() < end:
            st = self.c.status()
            now = time.time()
            cyc = int(st.get("cycles", 0)) & 0xFFFFFFFF
            if self.last_cyc is None:
                self.win_t, self.win_cyc = now, 0
            else:
                self.win_cyc += (cyc - self.last_cyc) & 0xFFFFFFFF
            self.last_cyc = cyc
            if now - self.win_t >= 1.0 or st["paused"]:
                if now > self.win_t and self.win_cyc:
                    self.w.writerow([f"{now - self.t_start:.2f}", "run", frame,
                                     f"{self.win_cyc / (now - self.win_t) / self.EE_HZ * 100:.1f}",
                                     f"{now - self.win_t:.2f}"])
                self.win_t, self.win_cyc = now, 0
            if st["paused"]:
                self.t_stop = now
                return True
            time.sleep(0.005)
        return False

    def resumed(self, frame: int) -> None:
        now = time.time()
        self.w.writerow([f"{now - self.t_start:.2f}", "stop", frame, "", f"{now - self.t_stop:.3f}"])
        self.f.flush()
        self.last_cyc = None   # cycles do not advance while paused; restart the window after resume

    def close(self) -> None:
        self.f.close()


def video_pass(steps, out: Path, max_frames: int, lag: int, stall: float = 240, elf: str | None = None,
               ai_driver: bool = False) -> int:
    shots = out / "shots"
    shots.mkdir(parents=True, exist_ok=True)
    it = scn.Interp(steps)
    rec = RecorderSide(None, out)
    # sparse: the EE free-runs and the recorder pauses it only on frames where the scenario acts (next_wake);
    # RR_PS2_EVERY_FRAME=1 or an older PCSX2 -> a breakpoint stop at every gs_swap_buffers (previous behaviour)
    want_sparse = os.environ.get("RR_PS2_EVERY_FRAME", "0") != "1"
    mode = {"sparse": False}

    def arm(cc):   # boot stop: frame stop + recorder frame trace point start counting together
        if ai_driver:   # campaign.py --ai-driver RAM stub (the CPU driver drives the human car), = native RR_MOD=ai_driver
            import campaign
            print(f"[ps2] {campaign.install_ai_driver(cc)}", flush=True)
        if rec.start(cc, SPARSE_PROBES if want_sparse else "") and want_sparse:
            rec.c = cc
            rec.arm_break(1)
            mode["sparse"] = True
        else:
            cc.bp_set(GS_SWAP, temporary=False)
    proc, stop, c = drive.launch(elf=elf, keep_alive=False, on_paused=arm)
    rec.c = c
    sparse = mode["sparse"]
    print(f"[ps2] frame stops: {'sparse (recorder break plan)' if sparse else 'every frame'}", flush=True)
    segs: list[tuple[int, int, int]] = []   # sparse: (first frame, line, pad mask) after each stop
    target, stops, last_report = 1, 0, 0
    # RR_PS2_CALL_DUMP needs full-RAM dumps at call entries: keep the stop-based call logger for that
    rec_calls = rec.active and int(os.environ.get("RR_PS2_CALL_DUMP", "0") or 0) == 0
    tl = open(out / "timeline.csv", "w", newline="")
    tw = csv.writer(tl)
    tw.writerow(["frame", "line", "event", "name", "audio_frames"])
    tr = open(out / "trace.csv", "w", newline="")
    trw = csv.writer(tr)
    trw.writerow(["frame", "line", "screen", "state_af4", "pad"])
    carf = open(out / "car.log", "w")
    pending: list[tuple[str, int]] = []   # (name, captures left)
    frame, rc, last_pad = 0, 0, None
    watch = Watcher(c, out)
    calls = CallLogger(c, out)
    t0 = time.time()
    meter = SpeedMeter(c, out / "speed.csv")
    try:
        while frame < max_frames:
            # FMVs (host_play_flm on native) do not swap buffers: long gaps are normal; sparse: + the frames to go
            limit = stall + (max(0, target - frame) / 30.0 if sparse else 0.0)
            if not meter.wait_paused(limit, frame):
                print(f"[ps2] no frame stop within {limit:.0f} s (frame={frame}, pc={c.pc():08X})", flush=True)
                rc = 3
                break
            pc = c.pc()
            if pc != GS_SWAP:          # call bp, memcheck (watch), doorbell or other stop: log, continue
                if not calls.hit(pc, frame):
                    watch.hit(frame)
                c.resume()
                continue
            if sparse:
                frame = rec.frames()
            else:
                frame += 1
            stops += 1
            read = c.read
            for ev in it.tick(frame, read, c.write):
                tw.writerow([ev.frame, ev.line, ev.kind, ev.name, 0])
                if ev.kind == "shot":
                    pending.append((ev.name, lag))
                elif ev.kind == "dump":
                    if not (rec.active and rec.dump(ev, frame)):
                        write_dump(out, ev, read)
                elif ev.kind == "watch":
                    nm, addr, width = ev.name.rsplit(":", 2)
                    if rec.active:
                        rec.watch(nm, int(addr, 16), int(width))
                    else:
                        watch.add(nm, int(addr, 16), int(width))
                elif ev.kind == "calls":
                    fa, ni, nf = ev.name.split(":")
                    if rec_calls:
                        rec.calls(int(fa, 16), int(ni), int(nf))
                    else:
                        calls.add(int(fa, 16), int(ni), int(nf))
                elif ev.kind == "uncalls":
                    calls.clear()
                    if rec_calls:
                        rec.drop(calls=True, watches=False)
                elif ev.kind in ("unwatch", "end"):
                    watch.clear()
                    if ev.kind == "end":
                        calls.clear()
                    if rec.active:
                        rec.drop(calls=ev.kind == "end" and rec_calls, watches=True)
            tl.flush()
            mask = sum(scn.NATIVE_MASK[b] for b in it.buttons(0))
            if sparse:   # trace.csv / car.log are rebuilt per frame from the recorder probes at the end
                segs.append((frame, it.current_line(), mask))
            else:
                sp = scn.read_value(read, scn.parse_addr("[gp+0x120C]", {}), 2, True)
                st = scn.read_value(read, scn.parse_addr("gp+0xAF4", {}), 1, False)
                trw.writerow([frame, it.current_line(), -1 if sp is None else sp, st, f"0x{mask:04X}"])
                tr.flush()
                car = car_body_state(read)
                if car:
                    carf.write(f"[car] f={frame} " + car + "\n")
                    carf.flush()
            pad = pad_for(it)
            if pad != last_pad:
                write_pad(c, pad, last_pad)
                last_pad = pad
            still = []
            for name, left in pending:
                k = lag - left
                res = drive.shot(str(shots / f"{name}@{k}.png"))
                if "lit=" not in res:
                    print(f"[ps2] shot {name}@{k} failed: {res}", flush=True)
                if left > 1:
                    still.append((name, left - 1))
            pending = still
            if frame // 300 > last_report:
                last_report = frame // 300
                print(f"[ps2] frame {frame} line {it.current_line()} {frame / (time.time() - t0):.1f} f/s "
                      f"({stops} stops)", flush=True)
            if it.finished and not pending:
                break
            if sparse and frame < max_frames:
                target, cond = next_wake(it, frame, pending)
                target = min(target, max_frames)
                rec.arm_break(target, cond)
            meter.resumed(frame)
            c.resume()
        if it.failed:
            print(f"[ps2] scenario failed: {it.failed}", flush=True)
            rc = 2
        print(f"[ps2] finished at frame={frame} rc={rc} ({stops} frame stops, {time.time() - t0:.1f} s)", flush=True)
    finally:
        tl.close()
        tr.close()
        carf.close()
        meter.close()
        try:
            if c.is_paused():
                c.bp_remove(GS_SWAP)
        except Exception:
            pass
        if rec.active:
            rec.stop()
        stop.set()
        proc.kill()
        if rec.active:
            rec.export()
            if sparse:
                rec.export_trace(segs, frame)
            if rec.misaligned:
                print(f"[ps2] WARNING {rec.misaligned} dumps with recorder/scenario frame mismatch", flush=True)
    return rc


def audio_pass(steps, out: Path, max_seconds: float) -> int:
    out.mkdir(parents=True, exist_ok=True)
    loop_exe = REPO / "build-32" / "rr_loopback.exe"
    it = scn.Interp(steps)
    proc, stop, c = drive.launch(keep_alive=False)
    wav = out / "audio.wav"
    # process loopback needs Windows build >= 20348; older builds record silence -> endpoint loopback (keep the
    # desktop quiet while recording)
    mode = [] if sys.getwindowsversion().build >= 20348 else ["--system"]
    rec = subprocess.Popen([str(loop_exe), *mode, "--pid", str(proc.pid), "--out", str(wav),
                            "--seconds", str(int(max_seconds) + 5)], stdout=subprocess.PIPE, text=True)
    line = rec.stdout.readline()
    if "RECORDING" not in line:
        print(f"[ps2] loopback failed: {line}", flush=True)
        proc.kill()
        return 4
    t_start = time.perf_counter()
    marks = []
    rc, last_pad = 0, None

    def read(a, n):
        return c.read(a, n)
    try:
        # frame clock = the game's own swap counter (D_001EF384, ++ per gs_swap_buffers), the same tick the native
        # scenario uses; FMVs do not swap on either side, so a wall clock would drift by the movie length
        frame, base = 0, None
        while not it.finished and time.perf_counter() - t_start < max_seconds:
            raw = c.read(FRAME_COUNTER, 4)
            cur = int.from_bytes(raw, "little") if raw and len(raw) == 4 else None
            if cur is None:
                time.sleep(0.004)
                continue
            if base is None:
                base = cur
            target = cur - base + 1
            if target <= frame:
                time.sleep(0.002)
                continue
            while frame < target and not it.finished:   # catch up one tick at a time (polling may skip frames)
                frame += 1
                for ev in it.tick(frame, read, c.write):
                    marks.append({"frame": frame, "line": ev.line, "event": ev.kind, "name": ev.name,
                                  "qpc100": qpc100()})
            pad = pad_for(it)
            if pad != last_pad:
                write_pad(c, pad, last_pad)
                last_pad = pad
        if it.failed:
            rc = 2
        elif not it.finished:   # e.g. the EE stayed paused (2026-12-09 doorbell bug): never cache that as ok
            print(f"[ps2] ERROR: scenario not finished after {max_seconds:.0f} s (frame={frame}, "
                  f"paused={c.is_paused()})", flush=True)
            rc = 6
    finally:
        (Path(str(wav) + ".stop")).write_text("stop")
        try:
            rec.wait(15)
        except subprocess.TimeoutExpired:
            rec.kill()
        stop.set()
        proc.kill()
    meta = json.loads(Path(str(wav) + ".json").read_text())
    rate = meta["sample_rate"]
    for m in marks:
        m["sample"] = round((m["qpc100"] - meta["origin_qpc100"]) * rate / 10_000_000)
    (out / "marks.json").write_text(json.dumps({"marks": marks, "failed": it.failed, **meta}, indent=1))
    # Reject pure-silence captures (e.g. PCSX2 muted in Windows Volume Mixer) so they are never cached as ok.json.
    if rc == 0 and wav.exists() and wav.stat().st_size > 44:
        with open(wav, "rb") as wf:
            wf.seek(44)
            nonzero = any(chunk.strip(b"\x00") for chunk in iter(lambda: wf.read(65536), b""))
        if not nonzero:
            print("[ps2] ERROR: audio.wav is pure silence (all zeros) — check Windows Volume Mixer / PCSX2 SPU2 mute",
                  flush=True)
            rc = 5
    print(f"[ps2] audio pass done: {len(marks)} events, {meta['frames'] / rate:.1f} s rc={rc}", flush=True)
    return rc


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("scenario")
    ap.add_argument("--out", required=True)
    ap.add_argument("--audio", action="store_true", help="free-run audio pass instead of the stepped video pass")
    ap.add_argument("--max-frames", type=int, default=20000)
    ap.add_argument("--max-seconds", type=float, default=300)
    ap.add_argument("--lag", type=int, default=3, help="captures per shot (stops N..N+lag-1)")
    ap.add_argument("--elf", help="ELF to boot instead of config.toml [inputs].elf (e.g. the sandbox-modded one)")
    ap.add_argument("--ai-driver", action="store_true",
                    help="install the campaign.py AI-driver stub at the boot stop (CPU driver on the human car)")
    a = ap.parse_args()
    steps = scn.load(a.scenario)
    out = Path(a.out)
    if a.audio:
        return audio_pass(steps, out, a.max_seconds)
    return video_pass(steps, out, a.max_frames, a.lag, elf=a.elf, ai_driver=a.ai_driver)


if __name__ == "__main__":
    sys.exit(main())
