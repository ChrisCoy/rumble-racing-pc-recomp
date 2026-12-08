"""Category: collision — the player crashes into walls, into another car, and into objects.

Same tests on both sides (PS2 = retail + decomp sandbox mod in PCSX2, native = rr_game RR_MOD=sandbox), registered
into the decomp's test REGISTRY so tools/sandbox/run_ab.py runs, compares and records audio for them like the other
categories (the impact / scrape / smash sound effects end up in each test's audio slice and spectrogram).

Unlike the coarse decomp checks (physics_wall_collision: "contained"; ai_car_collision_and_ram: "cars are close"),
these record every frame around the impact (one block read per car per poll: velocity, angular velocity, matrix,
speed) and measure the collision response itself:
  - approach speed at impact, where it happened, how hard the car bounced back (restitution), speed kept, heading
    change, whether the car penetrated the obstacle;
  - car vs car: a second car is PARKED (unlinked from the CPU-driver list gp+0x1178, neutral controls, teleported
    with the same writes as the mod's teleport_car_to_saved) so the hit is repeatable; momentum handed to it,
    how far it was shoved, closest approach of the two car centres;
  - objects: the sandbox's destructible props (Zone E) and golden eggs (Zone C): which ones were hit, destroyed,
    how far they were thrown, and the speed the car lost at each one.
"""
from __future__ import annotations

import json
import math
import struct
import time
from typing import Any

from tests.sandbox.harness import (
    G_ACTOR_LIST_HEAD,
    G_CAR_ARRAY_LIVE,
    G_CAR_COUNT_LIVE,
    G_P1_CAR_PTR,
    GP,
    TestContext,
    Tolerance,
    register_test,
)

G_AI_LIST_HEAD = GP + 0x1178     # CPU-driver car list (linked by car+0x15C), see src/mods/ai_driver/ai_driver.c
WALL_N = 116.0                   # sandbox_map.h WALL_MAX_Z / WALL_MAX_X (the barrier faces)
WALL_E = 116.0
IMPACT_WINDOW = 100              # ticks (5 frames): a collision removes most of the approach speed within this
AFTER = 600                      # ticks (0.5 s) after the impact for the "after" metrics
AUDIO_CMD_QUEUE = 0x002400C0     # 2 double-buffered EE->IOP audio command buffers (audio_cmd_alloc.c): +0 count,
AUDIO_CMD_STRIDE = 0xCC0         # +0x40 + i*0x40 packets (byte 0 opcode, +2 u16 sfx id)
SFX_OPS = {0x03: "3d", 0x13: "2d", 0x1A: "impact", 0x21: "ui", 0x1C: "chan"}   # 0x1C: per-car looping channels
CONTACT_DIST = 3.2               # car centres closer than this = touching (car ~3 m long, ~2 m wide)


def _valid(a: int) -> bool:
    return 0x00100000 <= a < 0x02000000


# ----------------------------------------------------------------------------------------------------------------
# Per-frame sampling
# ----------------------------------------------------------------------------------------------------------------
class _Tracker:
    """Fast per-car sampler: one 0x100-byte read of body+0x60 per car (vel 0x60, angvel 0x80, up 0xB0, fwd 0xC0,
    pos 0xD0, speed 0x154). Pointers are resolved once."""

    def __init__(self, s, cars: list[int]):
        self.s = s
        self.mark = None          # audio mark taken when the first record() starts, and the race tick at that mark
        self.mark_tick = 0
        self.sfx: dict[str, dict[str, Any]] = {}   # "<kind>:0x<id>" -> first tick, frames seen, max raw volume
        self._last_bufs: list[bytes] = [b"", b""]
        self.bodies = []
        for car in cars:
            phys = s.r32(car + 0xEC)
            body = s.r32(phys + 0x0C) if _valid(phys) else 0
            if not _valid(body):
                raise RuntimeError(f"car {car:#x}: no physics body")
            self.bodies.append(body)

    def sniff_sfx(self, t: int) -> None:
        """Sound-effect requests the game queued for the IOP (same EE code on both sides: the PS2's AUDIO.IRX and the
        native audio host get the same commands, so a missing / quieter sound with the same requests is a mixing bug).
        Both buffers are read: the one being sent stays intact for a whole frame, so one poll per frame sees all."""
        for b in range(2):
            base = AUDIO_CMD_QUEUE + b * AUDIO_CMD_STRIDE
            cnt = struct.unpack("<i", self.s.c.read(base, 4))[0]
            if not 0 < cnt <= 40:
                continue
            raw = self.s.c.read(base + 0x40, cnt * 0x40)
            if raw == self._last_bufs[b]:
                continue
            self._last_bufs[b] = raw
            for i in range(cnt):
                pkt = raw[i * 0x40:(i + 1) * 0x40]
                kind = SFX_OPS.get(pkt[0])
                if kind is None:
                    continue
                sid = struct.unpack_from("<H", pkt, 2)[0]
                # 0x1A: impact strength * 16 (audio_cmd_update_3d_pos); 0x03 / 0x1C: volume 16.16
                vol = struct.unpack_from("<i", pkt, 0x10 if pkt[0] == 0x1A else 0x14)[0]
                if pkt[0] == 0x1C:
                    if pkt[1] >= 2 or vol <= 0:      # stop, or an update at volume 0 (idle loop): not a sound event
                        continue
                    kind = "chan_start" if pkt[1] == 0 else "chan"
                e = self.sfx.setdefault(f"{kind}:0x{sid:x}", {"t": t, "n": 0, "vol_max": vol})
                e["n"] += 1
                e["vol_max"] = max(e["vol_max"], vol)

    def snap(self) -> dict[str, Any]:
        t = self.s.race_ticks()
        self.sniff_sfx(t)
        cars = []
        for body in self.bodies:
            f = struct.unpack("<64f", self.s.c.read(body + 0x60, 0x100))
            cars.append({
                "vel": f[0:3], "angvel": f[8:11], "up": f[20:23], "fwd": f[24:27], "pos": f[28:31], "speed": f[61],
            })
        return {"t": t, "cars": cars}

    def audio_event(self, name: str, t_lo: int, t_hi: int) -> None:
        """Ask run_ab.py to compare the audio of race ticks [t_lo, t_hi) on both sides (impact sound windows)."""
        if self.mark is None:
            return
        ev = getattr(self.s, "_audio_events", None)
        if ev is None:
            ev = self.s._audio_events = []
        ev.append({"name": name, "mark": self.mark, "t0_s": (t_lo - self.mark_tick) / 1200.0,
                   "t1_s": (t_hi - self.mark_tick) / 1200.0})

    def record(self, buttons, ticks: int, lx: int = 128, ly: int = 128) -> list[dict[str, Any]]:
        """Hold `buttons` for `ticks` race ticks, sampling every car as often as the link allows (deduped by tick)."""
        s = self.s
        out: list[dict[str, Any]] = []
        if self.mark is None:
            try:
                self.mark = s.audio_mark()
            except Exception:
                self.mark = None
            self.mark_tick = s.race_ticks()
        t0 = s.race_ticks()
        target = t0 + ticks
        s.set_pad(buttons, lx=lx, ly=ly)
        wall0 = time.time()
        try:
            while time.time() - wall0 < max(20.0, ticks / 400.0 + 10.0):
                snap = self.snap()
                if not out or snap["t"] != out[-1]["t"]:
                    out.append(snap)
                if snap["t"] >= target:
                    break
                time.sleep(0.002)
        finally:
            s.release_pad()
        if out[-1]["t"] < target:
            raise TimeoutError(f"collision record({ticks}) timed out at {out[-1]['t']} target={target}")
        return out


def _dot_xz(v, d) -> float:
    return v[0] * d[0] + v[2] * d[1]


def _yaw_deg(fwd) -> float:
    return math.degrees(math.atan2(fwd[0], fwd[2]))


def _dyaw(a: float, b: float) -> float:
    return (b - a + 180.0) % 360.0 - 180.0


def _at(samples, t: int, car: int = 0) -> dict[str, Any]:
    """Car state of the first sample at or after tick t (last sample if none)."""
    for smp in samples:
        if smp["t"] >= t:
            return smp["cars"][car]
    return samples[-1]["cars"][car]


def _impact(samples, d, car: int = 0, min_speed: float = 2.0) -> dict[str, Any] | None:
    """Biggest collapse of the approach speed a = vel . d within IMPACT_WINDOW ticks. Returns the tick the speed
    started to collapse at, the approach speed just before it and the drop, or None (no impact)."""
    a = [_dot_xz(smp["cars"][car]["vel"], d) for smp in samples]
    t = [smp["t"] for smp in samples]
    best = None
    for k in range(1, len(samples)):
        js = [j for j in range(k) if t[k] - IMPACT_WINDOW <= t[j] < t[k]]
        if not js:
            continue
        jmax = max(js, key=lambda j: a[j])
        drop = a[jmax] - a[k]
        if a[jmax] >= min_speed and (best is None or drop > best["drop"]):
            best = {"k_pre": jmax, "k": k, "drop": drop, "pre": a[jmax]}
    if best is None or best["drop"] < max(1.5, 0.3 * best["pre"]):
        return None
    # first sample after the pre-impact maximum that lost half of the drop = contact tick
    k_hit = next(j for j in range(best["k_pre"] + 1, best["k"] + 1) if a[j] <= best["pre"] - 0.5 * best["drop"])
    return {"t": t[best["k_pre"]], "t_hit": t[k_hit], "speed": best["pre"], "k_pre": best["k_pre"], "a": a}


def _decel_events(samples, car: int = 0, thr: float = 1.0) -> list[dict[str, Any]]:
    """Separate speed-loss events (|speed| falls by > thr within IMPACT_WINDOW ticks), merged when they overlap."""
    sp = [abs(smp["cars"][car]["speed"]) for smp in samples]
    t = [smp["t"] for smp in samples]
    ev: list[dict[str, Any]] = []
    for k in range(1, len(samples)):
        js = [j for j in range(k) if t[k] - IMPACT_WINDOW <= t[j] < t[k]]
        if not js:
            continue
        drop = max(sp[j] for j in js) - sp[k]
        if drop > thr:
            if ev and t[k] - ev[-1]["t_end"] <= IMPACT_WINDOW:
                ev[-1]["t_end"] = t[k]
                ev[-1]["drop"] = max(ev[-1]["drop"], drop)
            else:
                ev.append({"t": t[k], "t_end": t[k], "drop": drop})
    return ev


def _sfx_metrics(tr: _Tracker, t_lo: int | None = None) -> dict[str, Any]:
    """Sound requests during the recording (from t_lo on: only those after the impact started)."""
    ev = {k: v for k, v in tr.sfx.items() if t_lo is None or v["t"] >= t_lo}
    return {
        "sfx_requests": sorted(ev),
        "sfx_detail": {k: {"after_ticks": v["t"] - (t_lo or 0), "frames": v["n"], "vol_max": v["vol_max"]}
                       for k, v in sorted(ev.items())},
    }


_SFX_TOL = {"sfx_requests": Tolerance("set"), "sfx_detail": Tolerance("info")}


def _save_trace(ctx: TestContext, samples) -> None:
    """Per-frame trace next to the shots: <run>/<side>/traces/<test>.json (t, per car: pos, vel, speed, yaw)."""
    try:
        path = ctx.out_dir / "traces" / f"{ctx.tag}.json"
        path.parent.mkdir(parents=True, exist_ok=True)
        rows = [{"t": smp["t"], "cars": [{"pos": [round(v, 3) for v in c["pos"]],
                                          "vel": [round(v, 3) for v in c["vel"]],
                                          "speed": round(c["speed"], 3), "yaw": round(_yaw_deg(c["fwd"]), 2),
                                          "up_y": round(c["up"][1], 3)} for c in smp["cars"]]} for smp in samples]
        path.write_text(json.dumps(rows))
    except OSError:
        pass


# ----------------------------------------------------------------------------------------------------------------
# Scene setup helpers
# ----------------------------------------------------------------------------------------------------------------
def _other_cars(s) -> list[int]:
    p1 = s.r32(G_P1_CAR_PTR)
    n = min(8, s.r32(G_CAR_COUNT_LIVE))
    return [a for a in (s.r32(G_CAR_ARRAY_LIVE + i * 4) for i in range(n)) if _valid(a) and a != p1]


def _unlink_cpu_driver(s, car: int) -> bool:
    """Remove `car` from the CPU-driver list so no AI routine steers/throttles it any more."""
    prev = 0
    cur = s.r32(G_AI_LIST_HEAD)
    guard = 0
    while _valid(cur) and guard < 16:
        nxt = s.r32(cur + 0x15C)
        if cur == car:
            if prev == 0:
                s.w32(G_AI_LIST_HEAD, nxt)
            else:
                s.w32(prev + 0x15C, nxt)
            s.w32(car + 0x15C, 0)
            return True
        prev, cur = cur, nxt
        guard += 1
    return False


def _neutral_controls(s, car: int) -> None:
    ec = s.r32(car + 0xEC)
    s.w8(ec + 0x34, 1)                                       # flags: steer only (no gas 4/2, no brake 8)
    s.wfloats(ec + 0x38, [0.0, 0.0, 0.0])                    # steer, throttle, brake


def _teleport_any(s, car: int, x: float, y: float, z: float, yaw_deg: float) -> None:
    """The mod's teleport_car_to_saved, as memory writes (works for any car, not only P1)."""
    rad = math.radians(yaw_deg)
    c_a, s_a = math.cos(rad), math.sin(rad)
    mtx = [c_a, 0.0, -s_a, 0.0, 0.0, 1.0, 0.0, 0.0, s_a, 0.0, c_a, 0.0, x, y, z, 1.0]
    phys = s.r32(car + 0xEC)
    body = s.r32(phys + 0x0C)
    blk = bytearray(s.c.read(body, 0xE0))
    blk[0x00:0x50] = bytes(0x50)                             # forces & torques
    blk[0x60:0x70] = bytes(0x10)                             # linear velocity
    blk[0x80:0x90] = bytes(0x10)                             # angular velocity
    blk[0xA0:0xE0] = struct.pack("<16f", *mtx)
    s.c.write(body, bytes(blk))
    s.wfloats(phys + 0xA60, mtx)
    s.wfloats(car + 0x40, [x, y, z, 1.0])
    col = s.r32(phys + 0x10)
    if _valid(col):
        s.wfloats(col + 0x130, [x, y, z, 1.0])
    s.w32(body + 0x144, s.r32(body + 0x144) & ~0x40000000)
    s.w32(phys + 0x1C, s.r32(phys + 0x1C) & ~0x00100000)


def _park_car(s, car: int, x: float, z: float, yaw_deg: float) -> bool:
    """Turn `car` into a still obstacle at (x, z) facing yaw_deg. The writes race the running game (DebugServer /
    control server write immediately), so they are repeated over a few frames."""
    unlinked = _unlink_cpu_driver(s, car)
    for _ in range(4):
        _neutral_controls(s, car)
        _teleport_any(s, car, x, 0.2, z, yaw_deg)
        s.wait_ticks(20)
    # The wheels keep the spin they had while the AI drove: after landing the car rolls ~2 m/s and coasts down.
    # Teleport again once it has slowed, then let the residual roll die out (~2 s).
    s.wait_ticks(3600)
    for _ in range(3):
        _teleport_any(s, car, x, 0.2, z, yaw_deg)
        s.wait_ticks(20)
    s.wait_ticks(2400)
    _neutral_controls(s, car)
    return unlinked


def _actors_near(s, box: tuple[float, float, float, float], types: set[int]) -> list[dict[str, Any]]:
    """Actors of the given types whose position (+0x40) lies in box = (x0, x1, z0, z1)."""
    out = []
    cur = s.r32(G_ACTOR_LIST_HEAD)
    guard = 0
    while _valid(cur) and guard < 512:
        tp = s.r8(cur + 0xC6)
        if tp in types:
            x, y, z = s.rfloats(cur + 0x40, 3)
            if box[0] <= x <= box[1] and box[2] <= z <= box[3]:
                out.append({"addr": cur, "type": tp, "id": s.rs32(cur + 0xB0), "pos": (x, y, z)})
        cur = s.r32(cur + 0xA0)
        guard += 1
    return out


def _actor_state(s, a: dict[str, Any]) -> dict[str, Any]:
    """Alive = still in the actor list with the same id and a live state (harness egg rule: +0xB0 > 0, +0xC4 >= 0)."""
    cur = s.r32(G_ACTOR_LIST_HEAD)
    guard = 0
    while _valid(cur) and guard < 512:
        if cur == a["addr"]:
            same = s.rs32(cur + 0xB0) == a["id"]
            alive = same and a["id"] > 0 and s.rs16(cur + 0xC4) >= 0
            pos = s.rfloats(cur + 0x40, 3) if same else list(a["pos"])
            return {"alive": alive, "moved": math.dist(pos, a["pos"]), "pos": pos}
        cur = s.r32(cur + 0xA0)
        guard += 1
    return {"alive": False, "moved": 0.0, "pos": list(a["pos"])}


# ----------------------------------------------------------------------------------------------------------------
# Wall
# ----------------------------------------------------------------------------------------------------------------
def _wall_metrics(samples, normal, wall_coord: float, axis: int, tr: _Tracker | None = None) -> dict[str, Any]:
    """normal = unit XZ direction INTO the wall."""
    imp = _impact(samples, normal)
    first, last = samples[0]["cars"][0], samples[-1]["cars"][0]
    max_into = max(smp["cars"][0]["pos"][axis] * (1 if normal[axis // 2] > 0 else -1) for smp in samples)
    out: dict[str, Any] = {
        "hit_wall": imp is not None,
        "contained": max_into <= wall_coord + 1.5,
        "max_reach": round(max_into, 2),
        "upright": last["up"][1] > 0.7,
    }
    if imp is None:
        return out
    a, t_hit = imp["a"], imp["t_hit"]
    if tr is not None:
        tr.audio_event("impact", t_hit - 300, t_hit + 900)
        out.update(_sfx_metrics(tr, t_hit - 300))
    after = [i for i, smp in enumerate(samples) if t_hit <= smp["t"] <= t_hit + AFTER]
    rebound = -min(a[i] for i in after)
    st_pre = samples[imp["k_pre"]]["cars"][0]
    st_after = _at(samples, t_hit + AFTER)
    out.update({
        "impact_speed": round(imp["speed"], 2),
        "impact_at": round(st_pre["pos"][axis], 2),
        "rebound_speed": round(rebound, 2),
        "restitution": round(max(0.0, rebound) / imp["speed"], 3),
        "speed_after_0_5s": round(abs(st_after["speed"]), 2),
        "yaw_change_deg": round(abs(_dyaw(_yaw_deg(st_pre["fwd"]), _yaw_deg(st_after["fwd"]))), 1),
        "spin_rate": round(max(abs(samples[i]["cars"][0]["angvel"][1]) for i in after), 2),
        "impact_tick": imp["t_hit"] - samples[0]["t"],
        "end_pos": [round(last["pos"][0], 1), round(last["pos"][2], 1)],
    })
    return out


_WALL_TOL = {
    "hit_wall": Tolerance("bool"),
    "contained": Tolerance("bool"),
    "upright": Tolerance("bool"),
    "max_reach": Tolerance("abs", 1.0),
    "impact_speed": Tolerance("rel", 0.10),
    "impact_at": Tolerance("abs", 1.5),
    "rebound_speed": Tolerance("abs", 1.5),
    "restitution": Tolerance("abs", 0.12),
    "speed_after_0_5s": Tolerance("abs", 2.5),
    "yaw_change_deg": Tolerance("abs", 10.0),
    "spin_rate": Tolerance("abs", 1.0),
    "impact_tick": Tolerance("abs", 120),
    "end_pos": Tolerance("info"),
    **_SFX_TOL,
}


@register_test(
    name="collision_wall_headon_fast",
    category="collision",
    description="Nitro, 44 m run-up, head-on into the North barrier (z=+116): impact speed, bounce, heading kept.",
    tolerances=_WALL_TOL,
    expect={"hit_wall": True, "contained": True},
)
def test_collision_wall_headon_fast(s, ctx: TestContext) -> dict[str, Any]:
    s.reset_to_clean_sandbox(x=95.0, y=0.2, z=70.0, yaw_deg=0.0)
    s.trainer_exec(cursor=4, button="SQUARE", set_vars={"g_powerup_id": 6}, close_after=True, settle_ticks=40)
    tr = _Tracker(s, [s.r32(G_P1_CAR_PTR)])
    samples = tr.record({"CROSS"}, ticks=6000)
    _save_trace(ctx, samples)
    s.capture_shot(ctx, "wall_fast")
    return _wall_metrics(samples, (0.0, 1.0), WALL_N, axis=2, tr=tr)


@register_test(
    name="collision_wall_headon_slow",
    category="collision",
    description="No boost, 8 m run-up, head-on into the North barrier: low-speed bump and push against the wall.",
    tolerances=_WALL_TOL,
    expect={"hit_wall": True, "contained": True},
)
def test_collision_wall_headon_slow(s, ctx: TestContext) -> dict[str, Any]:
    s.reset_to_clean_sandbox(x=95.0, y=0.2, z=106.0, yaw_deg=0.0)
    tr = _Tracker(s, [s.r32(G_P1_CAR_PTR)])
    samples = tr.record({"CROSS"}, ticks=4800)
    _save_trace(ctx, samples)
    s.capture_shot(ctx, "wall_slow")
    return _wall_metrics(samples, (0.0, 1.0), WALL_N, axis=2, tr=tr)


@register_test(
    name="collision_wall_glancing",
    category="collision",
    description="Hit the East barrier (x=+116) at 30 deg: the car must deflect and slide along the wall, not stop.",
    tolerances={
        **_WALL_TOL,
        "tangential_kept": Tolerance("abs", 0.15),
        "slid_along_wall": Tolerance("bool"),
        "slide_dist": Tolerance("abs", 4.0),
    },
    expect={"hit_wall": True, "contained": True},
)
def test_collision_wall_glancing(s, ctx: TestContext) -> dict[str, Any]:
    # heading 60 deg from North = 30 deg to the East wall face
    s.reset_to_clean_sandbox(x=86.0, y=0.2, z=-80.0, yaw_deg=60.0)
    s.trainer_exec(cursor=4, button="SQUARE", set_vars={"g_powerup_id": 6}, close_after=True, settle_ticks=40)
    tr = _Tracker(s, [s.r32(G_P1_CAR_PTR)])
    samples = tr.record({"CROSS"}, ticks=6000)
    _save_trace(ctx, samples)
    s.capture_shot(ctx, "wall_glancing")
    m = _wall_metrics(samples, (1.0, 0.0), WALL_E, axis=0, tr=tr)
    imp = _impact(samples, (1.0, 0.0))
    if imp is not None:
        pre = samples[imp["k_pre"]]["cars"][0]
        post = _at(samples, imp["t_hit"] + 300)
        tan_pre = _dot_xz(pre["vel"], (0.0, 1.0))
        tan_post = _dot_xz(post["vel"], (0.0, 1.0))
        z_hit = _at(samples, imp["t_hit"])["pos"][2]
        z_after = _at(samples, imp["t_hit"] + AFTER)["pos"][2]
        m["tangential_kept"] = round(tan_post / tan_pre, 3) if abs(tan_pre) > 0.5 else 0.0
        m["slide_dist"] = round(z_after - z_hit, 2)
        m["slid_along_wall"] = z_after - z_hit > 1.0
    return m


# ----------------------------------------------------------------------------------------------------------------
# Car vs car
# ----------------------------------------------------------------------------------------------------------------
def _car_crash(s, ctx: TestContext, park_yaw: float, p1_z: float, nitro: bool, tag: str) -> dict[str, Any]:
    s.reload_sandbox(track_idx=0, num_cars=2, car_id=0, car_class=0)
    p1 = s.r32(G_P1_CAR_PTR)
    others = _other_cars(s)
    if not others:
        raise RuntimeError("2-car race has no second car")
    ai = others[0]
    unlinked = _park_car(s, ai, 95.0, 70.0, park_yaw)
    s.clear_all_buffs()
    # Aim at where the parked car actually came to rest (it creeps ~0.5 m along its heading while parking, and
    # car-vs-car contact only fires when the centres pass within ~0.5 m: a fixed lane would hit on one side and
    # miss on the other).
    ai_x = s.rfloats(s.r32(s.r32(ai + 0xEC) + 0x0C) + 0xD0, 1)[0]
    s.teleport_car(ai_x, 0.2, p1_z, yaw_deg=0.0, settle_ticks=200)
    if nitro:
        s.trainer_exec(cursor=4, button="SQUARE", set_vars={"g_powerup_id": 6}, close_after=True, settle_ticks=40)
    tr = _Tracker(s, [p1, ai])
    parked0 = tr.snap()["cars"][1]
    samples = tr.record({"CROSS"}, ticks=4800)
    samples += tr.record((), ticks=1200)                       # let both cars come to rest
    _save_trace(ctx, samples)
    s.capture_shot(ctx, tag)

    d = (0.0, 1.0)
    gaps = [math.dist(smp["cars"][0]["pos"], smp["cars"][1]["pos"]) for smp in samples]
    last = samples[-1]["cars"]
    k_c = next((k for k, g in enumerate(gaps) if g < CONTACT_DIST), None)
    out: dict[str, Any] = {
        "cpu_driver_unlinked": unlinked,
        "parked_still": abs(parked0["speed"]) < 0.3,
        "park_creep": round(math.dist((parked0["pos"][0], parked0["pos"][2]), (95.0, 70.0)), 2),
        "collided": k_c is not None,
        "min_center_dist": round(min(gaps), 2),
        "p1_upright": last[0]["up"][1] > 0.7,
        "other_upright": last[1]["up"][1] > 0.7,
    }
    if k_c is None:
        return out
    t_c = samples[k_c]["t"]
    tr.audio_event("impact", t_c - 300, t_c + 900)
    out.update(_sfx_metrics(tr, t_c - 300))
    pre = samples[max(0, k_c - 1)]["cars"]
    p1_v = _dot_xz(pre[0]["vel"], d)
    win = [smp for smp in samples if t_c <= smp["t"] <= t_c + AFTER]
    post = [smp for smp in samples if smp["t"] >= t_c]
    ai_peak = max(math.hypot(smp["cars"][1]["vel"][0], smp["cars"][1]["vel"][2]) for smp in win)
    # first tick the parked car moves at > 1 m/s: how deep P1 got before the response
    k_r = next((k for k in range(k_c, len(samples))
                if math.hypot(samples[k]["cars"][1]["vel"][0], samples[k]["cars"][1]["vel"][2]) > 1.0), None)
    p1_after = _at(samples, t_c + AFTER, 0)
    # time the two cars stay stuck together (centres < 2 m: interpenetrating / riding on top)
    stuck = sum(b["t"] - a["t"] for a, b in zip(post, post[1:])
                if math.dist(a["cars"][0]["pos"], a["cars"][1]["pos"]) < 2.0)
    out.update({
        "contact_tick": t_c - samples[0]["t"],
        "p1_impact_speed": round(p1_v, 2),
        "p1_speed_kept": round(_dot_xz(p1_after["vel"], d) / p1_v, 3) if p1_v > 0.5 else 0.0,
        "response_gap": round(gaps[k_r], 2) if k_r is not None else None,
        "other_peak_speed": round(ai_peak, 2),
        "momentum_ratio": round(ai_peak / p1_v, 3) if p1_v > 0.5 else 0.0,
        "other_max_height": round(max(smp["cars"][1]["pos"][1] for smp in post), 2),
        "other_flipped": min(smp["cars"][1]["up"][1] for smp in post) < 0.0,
        "other_spin_rate": round(max(math.hypot(*smp["cars"][1]["angvel"]) for smp in win), 2),
        "stuck_together_ticks": stuck,
        "other_shoved_dist": round(math.dist(parked0["pos"], last[1]["pos"]), 2),
        "other_yaw_change_deg": round(abs(_dyaw(_yaw_deg(parked0["fwd"]), _yaw_deg(last[1]["fwd"]))), 1),
        "p1_yaw_change_deg": round(abs(_dyaw(_yaw_deg(pre[0]["fwd"]), _yaw_deg(p1_after["fwd"]))), 1),
        "other_end_pos": [round(last[1]["pos"][0], 1), round(last[1]["pos"][2], 1)],
    })
    return out


_CAR_TOL = {
    "cpu_driver_unlinked": Tolerance("bool"),
    "parked_still": Tolerance("bool"),
    "park_creep": Tolerance("info"),
    "collided": Tolerance("bool"),
    "min_center_dist": Tolerance("abs", 0.6),
    "p1_upright": Tolerance("bool"),
    "other_upright": Tolerance("bool"),
    "contact_tick": Tolerance("abs", 120),
    "p1_impact_speed": Tolerance("rel", 0.12),
    "p1_speed_kept": Tolerance("abs", 0.15),
    "response_gap": Tolerance("abs", 0.7),
    "other_peak_speed": Tolerance("rel", 0.25),
    "momentum_ratio": Tolerance("abs", 0.15),
    "other_max_height": Tolerance("abs", 0.6),
    "other_flipped": Tolerance("bool"),
    "other_spin_rate": Tolerance("info"),       # peak of a tumbling car: chaotic (6.9 vs 22 rad/s run to run)
    "stuck_together_ticks": Tolerance("abs", 360),
    "other_shoved_dist": Tolerance("rel", 0.35),
    "other_yaw_change_deg": Tolerance("abs", 25.0),
    "p1_yaw_change_deg": Tolerance("abs", 15.0),
    "other_end_pos": Tolerance("info"),
    **_SFX_TOL,
}


@register_test(
    name="collision_car_tbone",
    category="collision",
    description="2 cars: park the CPU car broadside at (95, 70); P1 (Nitro) drives 20 m straight into its side.",
    tolerances=_CAR_TOL,
    requires_reload_after=True,
    expect={"collided": True, "parked_still": True, "cpu_driver_unlinked": True},
)
def test_collision_car_tbone(s, ctx: TestContext) -> dict[str, Any]:
    return _car_crash(s, ctx, park_yaw=90.0, p1_z=50.0, nitro=True, tag="car_tbone")


@register_test(
    name="collision_car_rear_end",
    category="collision",
    description="2 cars: park the CPU car facing North at (95, 70); P1 rear-ends it with Nitro from 30 m behind.",
    tolerances=_CAR_TOL,
    requires_reload_after=True,
    expect={"collided": True, "parked_still": True, "cpu_driver_unlinked": True},
)
def test_collision_car_rear_end(s, ctx: TestContext) -> dict[str, Any]:
    return _car_crash(s, ctx, park_yaw=0.0, p1_z=40.0, nitro=True, tag="car_rear_end")


# ----------------------------------------------------------------------------------------------------------------
# Objects
# ----------------------------------------------------------------------------------------------------------------
def _object_run(s, ctx: TestContext, start: tuple[float, float, float], box, types: set[int], d, ticks: int,
                tag: str) -> dict[str, Any]:
    s.reset_to_clean_sandbox(x=start[0], y=0.2, z=start[1], yaw_deg=start[2])
    s.trainer_exec(cursor=4, button="SQUARE", set_vars={"g_powerup_id": 6}, close_after=True, settle_ticks=40)
    objs = _actors_near(s, box, types)
    tr = _Tracker(s, [s.r32(G_P1_CAR_PTR)])
    samples = tr.record({"CROSS"}, ticks=ticks)
    _save_trace(ctx, samples)
    s.wait_ticks(240)
    states = [_actor_state(s, o) for o in objs]
    s.capture_shot(ctx, tag)

    path = [smp["cars"][0]["pos"] for smp in samples]
    # an object counts as hit when the car's centre passed within 2.5 m of it
    near = [[smp["t"] for smp in samples
             if math.dist((smp["cars"][0]["pos"][0], smp["cars"][0]["pos"][2]), (o["pos"][0], o["pos"][2])) < 2.5]
            for o in objs]
    hit = [bool(n) for n in near]
    t_hits = sorted(n[0] for n in near if n)
    if t_hits:
        tr.audio_event("impact", t_hits[0] - 300, t_hits[-1] + 900)
    ev = _decel_events(samples, thr=0.8)
    a = [_dot_xz(smp["cars"][0]["vel"], d) for smp in samples]
    return {
        "objects_in_lane": len(objs),
        "objects_hit": sum(hit),
        "objects_destroyed": sum(1 for st in states if not st["alive"]),
        "objects_knocked": sum(1 for st in states if st["alive"] and st["moved"] > 0.5),
        "max_throw_dist": round(max([st["moved"] for st in states if st["alive"]] + [0.0]), 2),
        "speed_loss_events": len(ev),
        "total_speed_loss": round(sum(e["drop"] for e in ev), 2),
        "exit_speed": round(abs(samples[-1]["cars"][0]["speed"]), 2),
        "peak_speed": round(max(a), 2),
        "upright": samples[-1]["cars"][0]["up"][1] > 0.7,
        "per_object": [{"hit": h, "alive": st["alive"], "moved": round(st["moved"], 1)} for h, st in zip(hit, states)],
        **_sfx_metrics(tr, t_hits[0] - 300 if t_hits else None),
    }


_OBJ_TOL = {
    "objects_in_lane": Tolerance("exact"),
    "objects_hit": Tolerance("abs", 1.0),
    "objects_destroyed": Tolerance("abs", 1.0),
    "objects_knocked": Tolerance("abs", 1.0),
    "max_throw_dist": Tolerance("abs", 4.0),
    "speed_loss_events": Tolerance("abs", 1.0),
    "total_speed_loss": Tolerance("abs", 3.0),
    "exit_speed": Tolerance("rel", 0.15),
    "peak_speed": Tolerance("rel", 0.10),
    "upright": Tolerance("bool"),
    "per_object": Tolerance("info"),
    **_SFX_TOL,
}


@register_test(
    name="collision_objects_props",
    category="collision",
    description="Nitro down the x=46 line of Zone E destructible props: which props were hit/destroyed, speed lost.",
    tolerances=_OBJ_TOL,
    requires_reload_after=True,
    max_img_mad=28.0,
    expect={"objects_in_lane": 4},
)
def test_collision_objects_props(s, ctx: TestContext) -> dict[str, Any]:
    return _object_run(s, ctx, (46.0, -52.0, 0.0), (44.0, 48.0, -42.0, -20.0), {2}, (0.0, 1.0), 4800, "props")


@register_test(
    name="collision_objects_eggs",
    category="collision",
    description="Nitro East through the 3 Zone C golden eggs at z=-48: which eggs were hit/smashed, speed lost.",
    tolerances=_OBJ_TOL,
    requires_reload_after=True,
    expect={"objects_in_lane": 3},
)
def test_collision_objects_eggs(s, ctx: TestContext) -> dict[str, Any]:
    return _object_run(s, ctx, (-34.0, -48.0, 90.0), (-28.0, -12.0, -50.0, -46.0), {2}, (1.0, 0.0), 4200, "eggs")
