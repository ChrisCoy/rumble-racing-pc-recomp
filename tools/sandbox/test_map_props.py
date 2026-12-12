"""Category: map_props — the retail tracks' own breakable props, driven into on the Sandbox Arena.

The arena variants "SANDBOX ARENA + <TRK> PROPS" (debug_sandbox kTracks indexes 16-27, is_custom == 2; GALLERIES
below) load a retail track under the arena terrain. While the track loads, the mod captures every smashable-prop record (actor class
2, actor_prop_dispatch) that RR_HandleCact creates, keeps one per model set and respawns them unchanged (hit
points, flags, intact/broken models, orientation) in Zone F: a grid in the empty south-west quadrant,
x = -100 + 6.5 * col (10 columns), z = -104 / -86 / -68 by row (sandbox_map.h "Map Prop Gallery"). Same records
on both sides: PS2 = retail + the decomp mod (JAL hook in RR_HandleCact), native = rr_game (--wrap=actor_create_id).

Tests:
  - inventory: how many records the track spawned, how many distinct props reached the gallery, each prop's hit
    points / flags, all alive and standing on the arena floor;
  - smash, one test per gallery row: every prop is respawned fresh, then the car starts 14 m north of it facing south,
    fires Nitro and drives full throttle through it. Per prop: hit, outcome at the end of the run (broken /
    launched are merged, pushed, untouched), speed at contact, speed lost in the impact, plus a screenshot of the debris /
    broken model. The car is then moved away and the prop read again 1.5 s later ("broke after settling").

Run-to-run noise, the same on PS2 and native (investigated 2026-12-11 with repeated p01 / p02 runs on both sides):
  - a launched prop breaks or not depending on how it lands -> broken and launched (car speed loss < LAUNCH_LOSS) are
    one outcome; the knock distance is information only (row-0 props stop against the south wall at ~12 m);
  - a pushed prop is killed by the game once its physics body comes to rest (actor_prop_dispatch event 6: rest ->
    timer -> hp -1). While the car is parked against it, it never rests: the car is moved off before the settle read.
    Whether a borderline prop (SE1 p01, hp 100, pushed ~1.9 m) counts as at rest is chaotic on both sides (5 runs:
    PS2 3 / native 4 broke), so the settled state is information only;
  - leftover car / prop state from the previous run changes the next one (SE1 p02 was driven past without contact):
    fresh props via g_gallery_reset before every run, car moved away after it;
  - rarely the car drives straight through a prop (no slowdown, prop nudged < GHOST_MOVE), on both sides: that run is redone
    once (pNN_retried, info).
"""
from __future__ import annotations

import math
from typing import Any

from tests.sandbox.harness import TestContext, Tolerance, register_test
from test_collisions import IMPACT_WINDOW, _actor_state, _decel_events, _save_trace, _Tracker, G_P1_CAR_PTR

# (track, kTracks index of "SANDBOX ARENA + <track> PROPS (Zone F)", gallery rows of 10). Gallery sizes (2026-12-12,
# same on both sides): SE1 19, DA2 2, MA1 4, MA2 3, MP1 12, MP2 6, BB1 12, BB2 14, BL1 18, BL2 7, SE2 5, JT2 4.
# No gallery: JT1 (no breakable props), DA1 / DA3 (their only one is a flags-0x480 record, which no track spawns at
# load; one per track, it is also the 20th SE1 model missing from the SE1 gallery). Csac-spawned props (DA2 25, BL1 2)
# are not captured: those come from runtime spawners, not the track load.
GALLERIES = [
    ("SE1", 16, 2), ("DA2", 17, 1), ("MA1", 18, 1), ("MA2", 19, 1), ("MP1", 20, 2), ("MP2", 21, 1),
    ("BB1", 22, 2), ("BB2", 23, 2), ("BL1", 24, 2), ("BL2", 25, 1), ("SE2", 26, 1), ("JT2", 27, 1),
]
STRIDE = 224                # sizeof(GallerySlot): 96 bytes of fields + 16-aligned u8 tact[0x78], padded to 16
COLS = 10
TACT = 96                   # GallerySlot.tact offset (tact + 0x18 = hit points, + 0x14 = flags)
APPROACH = 14.0             # m north of the prop where each run starts (rows are 18 m apart)
RUN_TICKS = 3000            # 2.5 s of full throttle with Nitro (a standing start without it reaches only ~4.5 m/s
                            # at the prop: most props are then just pushed aside)
CONTACT = 2.5               # car centre within this of the prop = hit
SETTLE_TICKS = 1800          # after the car is moved off: a pushed prop's physics rests, then its death timer runs
GHOST_MOVE = 0.6            # see "pass-through" in _smash_row (MA1 p00 rides over at 0.84 m on both sides)
LAUNCH_LOSS = 0.5           # car speed lost below this (m/s): it went straight through, the prop was launched
                            # (2026-12-12, 12 tracks: launched 0.0, pushed >= 0.87 on both sides)


def _ensure_gallery(s, track_idx: int) -> None:
    if getattr(s, "_in_gallery", None) != track_idx or s.rs32(s.sym("g_custom_map_active")) != 2:
        s.reload_sandbox(track_idx=track_idx, num_cars=1, car_id=0, car_class=0)
        s._in_gallery = track_idx
    s.clear_all_buffs()


def _slots(s) -> list[dict[str, Any]]:
    g = s.sym("g_gallery")
    out = []
    for i in range(s.rs32(s.sym("g_gallery_count"))):
        b = g + i * STRIDE
        a = s.r32(b)
        out.append({"i": i, "addr": a, "x": s.rf32(b + 4), "z": s.rf32(b + 8), "n_refs": s.r32(b + 24),
                    "hp": s.rs16(b + TACT + 0x18), "flags": s.r32(b + TACT + 0x14),
                    "id": s.rs32(a + 0xB0) if a else 0, "pos": tuple(s.rfloats(a + 0x40, 3)) if a else None})
    return out


def _after_reload(s) -> None:
    """Gallery tests leave the arena on SE1: the next regular test reloads the DA1 arena. The gallery itself stays
    loaded for the next map_props test (smashed props respawn after 5 s)."""
    s._in_sandbox_arena = False


def _inventory(s, ctx: TestContext, track_idx: int) -> dict[str, Any]:
    _ensure_gallery(s, track_idx)
    slots = _slots(s)
    s.teleport_car(-70.0, 0.2, -55.0, yaw_deg=180.0, settle_ticks=200)   # north of the rows, looking south
    s.capture_shot(ctx, "zone_f")
    return {
        "records_seen": s.rs32(s.sym("g_gallery_seen")),
        "gallery_count": len(slots),
        "props": [f"hp={sl['hp']} flags={sl['flags']:#x} refs={sl['n_refs']}" for sl in slots],
        "all_alive": bool(slots) and all(sl["addr"] and sl["id"] > 0 for sl in slots),
        "max_floor_offset": round(max([abs(sl["pos"][1]) for sl in slots if sl["pos"]] + [0.0]), 2),
    }


def _smash_row(s, ctx: TestContext, track_idx: int, row: int) -> dict[str, Any]:
    _ensure_gallery(s, track_idx)
    slots = [sl for sl in _slots(s) if sl["i"] // COLS == row]
    out: dict[str, Any] = {"props_in_row": len(slots)}
    destroyed = launched = 0
    for sl in slots:
        k = f"p{sl['i']:02d}"
        # fresh props at the gallery spots before every run: a prop pushed / damaged by an earlier run (this test, a
        # neighbour's run, a previous test) would otherwise be missed or pre-damaged (SE1 p02: 1st run hit, 7 later
        # runs drove past the pushed prop, identically on PS2 and native)
        for attempt in range(2):
            s.ws32(s.sym("g_gallery_reset"), 1)
            s.wait_ticks(120)
            sl = next(x for x in _slots(s) if x["i"] == sl["i"])
            px, pz = sl["x"], sl["z"]
            s.teleport_car(px, 0.2, pz + APPROACH, yaw_deg=180.0, settle_ticks=200)
            s.trainer_exec(cursor=4, button="SQUARE", set_vars={"g_powerup_id": 6}, close_after=True, settle_ticks=40)
            tr = _Tracker(s, [s.r32(G_P1_CAR_PTR)])
            samples = tr.record({"CROSS"}, ticks=RUN_TICKS)
            st = _actor_state(s, {"addr": sl["addr"], "id": sl["id"], "pos": sl["pos"]})
            s.capture_shot(ctx, k)
            s.teleport_car(-70.0, 0.2, -55.0, yaw_deg=180.0, settle_ticks=200)   # off the prop, clear of the rows
            s.wait_ticks(SETTLE_TICKS)
            st_settled = _actor_state(s, {"addr": sl["addr"], "id": sl["id"], "pos": sl["pos"]})
            _save_trace(TestContext(out_dir=ctx.out_dir, take_shots=ctx.take_shots, tag=f"{ctx.tag}_{k}"), samples)
            d = [math.dist((smp["cars"][0]["pos"][0], smp["cars"][0]["pos"][2]), (px, pz)) for smp in samples]
            near = [smp for smp, dd in zip(samples, d) if dd < CONTACT]
            t_hit = near[0]["t"] if near else None
            ev = [e for e in _decel_events(samples, thr=0.8)
                  if t_hit is not None and t_hit - IMPACT_WINDOW <= e["t"] <= t_hit + 4 * IMPACT_WINDOW]
            if t_hit is not None:
                tr.audio_event(f"impact_{k}", t_hit - 300, t_hit + 900)
            # pass-through: car not slowed, prop alive and barely moved (a launched prop flies metres or breaks). Rare,
            # seen on BOTH sides (PS2 SE1 p02 2 of 6 repeats, native SE1 p05 1 of ~180 runs): redo the run once
            ghost = (st["alive"] and st["moved"] < GHOST_MOVE
                     and round(max([e["drop"] for e in ev] + [0.0]), 2) < LAUNCH_LOSS)
            if not ghost:
                break
        out[f"{k}_retried"] = attempt > 0
        end_z = samples[-1]["cars"][0]["pos"][2] if samples else pz + APPROACH
        out[f"{k}_hit"] = bool(near)
        out[f"{k}_destroyed"] = not st["alive"]
        out[f"{k}_passed"] = end_z < pz - 2.0
        out[f"{k}_broke_after_settling"] = st["alive"] and not st_settled["alive"]
        out[f"{k}_contact_speed"] = round(abs(near[0]["cars"][0]["speed"]), 2) if near else 0.0
        out[f"{k}_speed_loss"] = round(max([e["drop"] for e in ev] + [0.0]), 2)
        out[f"{k}_knocked"] = round(st["moved"], 2) if st["alive"] else 0.0
        # launched props break or not on landing (both sides): broken and launched are one outcome. Launched is told
        # by the car's speed loss, not the distance: row-0 props fly into the south wall (z -116, ~12 m) and stop or
        # slide along it, so distance said "pushed" (11.9 m) on one side and "thrown" (13-16 m) on the other.
        if not st["alive"] or out[f"{k}_speed_loss"] < LAUNCH_LOSS:
            outcome = "broken_or_launched"
        elif st["moved"] > 0.3:
            outcome = "pushed"
        else:
            outcome = "untouched"
        out[f"{k}_outcome"] = outcome
        destroyed += not st["alive"]
        launched += outcome == "broken_or_launched"
    out["destroyed_count"] = destroyed
    out["broke_after_settling_count"] = sum(bool(out[f"p{sl['i']:02d}_broke_after_settling"]) for sl in slots)
    out["broken_or_launched_count"] = launched
    out["any_destroyed"] = destroyed > 0
    out["all_hit"] = bool(slots) and all(out[f"p{sl['i']:02d}_hit"] for sl in slots)
    _after_reload(s)
    return out


_SMASH_TOL = {
    "props_in_row": Tolerance("exact"),
    "broken_or_launched_count": Tolerance("exact"),
    "destroyed_count": Tolerance("info"),
    **{f"p{i:02d}_{m}": t for i in range(30) for m, t in (
        ("hit", Tolerance("bool")), ("outcome", Tolerance("exact")),
        ("contact_speed", Tolerance("abs", 2.0)), ("speed_loss", Tolerance("abs", 2.0)),
        ("destroyed", Tolerance("info")), ("knocked", Tolerance("info")), ("passed", Tolerance("info")),
        ("broke_after_settling", Tolerance("info")), ("retried", Tolerance("info")))},
    "broke_after_settling_count": Tolerance("info"),
    "any_destroyed": Tolerance("bool"),
}

_INV_TOL = {"records_seen": Tolerance("exact"), "gallery_count": Tolerance("exact"),
            "props": Tolerance("exact"), "max_floor_offset": Tolerance("abs", 0.3)}


def _register(trk: str, track_idx: int, rows: int) -> None:
    t = trk.lower()
    register_test(
        name=f"map_props_{t}_inventory",
        category="map_props",
        description=f"Load the arena on {trk}; verify the Zone F gallery: one live copy of each breakable {trk} prop "
                    "model, retail hit points / flags, standing on the arena floor.",
        tolerances=_INV_TOL,
        expect={"all_alive": True},
    )(lambda s, ctx: _inventory(s, ctx, track_idx))
    for row in range(rows):
        register_test(
            name=f"map_props_{t}_smash_row{row}",
            category="map_props",
            description=f"Drive through each {trk} prop of gallery row {row} (z={-104 + 18 * row}) with Nitro from 14 m: "
                        "hit, outcome (broken-or-launched / pushed / untouched), contact speed, speed lost; broke after "
                        "settling (info); screenshot of the debris per prop.",
            tolerances=_SMASH_TOL,
            requires_reload_after=True,
            expect={"all_hit": True},   # the harness reached every prop (unbreakable props are a valid outcome)
        )(lambda s, ctx, row=row: _smash_row(s, ctx, track_idx, row))


for _trk, _idx, _rows in GALLERIES:
    _register(_trk, _idx, _rows)
