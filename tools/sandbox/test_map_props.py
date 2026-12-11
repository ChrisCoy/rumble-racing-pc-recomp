"""Category: map_props — the retail tracks' own breakable props, driven into on the Sandbox Arena.

The arena variant "SANDBOX ARENA + SE1 PROPS" (debug_sandbox kTracks index 16, is_custom == 2) loads True Grits
(SE1.TRK) under the arena terrain. While the track loads, the mod captures every smashable-prop record (actor class
2, actor_prop_dispatch) that RR_HandleCact creates, keeps one per model set and respawns them unchanged (hit
points, flags, intact/broken models, orientation) in Zone F: a grid in the empty south-west quadrant,
x = -100 + 6.5 * col (10 columns), z = -104 / -86 / -68 by row (sandbox_map.h "Map Prop Gallery"). Same records
on both sides: PS2 = retail + the decomp mod (JAL hook in RR_HandleCact), native = rr_game (--wrap=actor_create_id).

Tests:
  - inventory: how many records the track spawned, how many distinct props reached the gallery, each prop's hit
    points / flags, all alive and standing on the arena floor;
  - smash, one test per gallery row: for every prop the car starts 14 m north with Nitro of it facing south, full throttle
    through it, then brakes. Per prop: hit, destroyed, car got past it (blocked by unbreakable ones), speed at
    contact, speed lost in the impact, distance the prop was knocked (when it survives), plus a screenshot of the
    debris / broken model.
"""
from __future__ import annotations

import math
from typing import Any

from tests.sandbox.harness import TestContext, Tolerance, register_test
from test_collisions import IMPACT_WINDOW, _actor_state, _decel_events, _save_trace, _Tracker, G_P1_CAR_PTR

GALLERY_TRACK = 16          # kTracks index of "SANDBOX ARENA + SE1 PROPS (Zone F)"
STRIDE = 224                # sizeof(GallerySlot): 96 bytes of fields + 16-aligned u8 tact[0x78], padded to 16
COLS = 10
TACT = 96                   # GallerySlot.tact offset (tact + 0x18 = hit points, + 0x14 = flags)
APPROACH = 14.0             # m north of the prop where each run starts (rows are 18 m apart)
RUN_TICKS = 3000            # 2.5 s of full throttle with Nitro (a standing start without it reaches only ~4.5 m/s
                            # at the prop: most props are then just pushed aside)
CONTACT = 2.5               # car centre within this of the prop = hit
THROWN = 12.0               # a surviving prop knocked further than this was launched: launched SE1 props land
                            # 14-19 m away, pushed ones 1-9.4 m (p15, 9999 hp: 7.5-9.4 m run to run on both sides)


def _ensure_gallery(s) -> None:
    if not getattr(s, "_in_gallery", False) or s.rs32(s.sym("g_custom_map_active")) != 2:
        s.reload_sandbox(track_idx=GALLERY_TRACK, num_cars=1, car_id=0, car_class=0)
        s._in_gallery = True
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


@register_test(
    name="map_props_se1_inventory",
    category="map_props",
    description="Load the arena on SE1 (True Grits); verify the Zone F gallery: one live copy of each breakable SE1 "
                "prop model, retail hit points / flags, standing on the arena floor.",
    tolerances={"records_seen": Tolerance("exact"), "gallery_count": Tolerance("exact"),
                "props": Tolerance("exact"), "max_floor_offset": Tolerance("abs", 0.3)},
    expect={"all_alive": True},
)
def test_map_props_se1_inventory(s, ctx: TestContext) -> dict[str, Any]:
    _ensure_gallery(s)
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


def _smash_row(s, ctx: TestContext, row: int) -> dict[str, Any]:
    _ensure_gallery(s)
    slots = [sl for sl in _slots(s) if sl["i"] // COLS == row]
    out: dict[str, Any] = {"props_in_row": len(slots)}
    destroyed = launched = 0
    for sl in slots:
        k = f"p{sl['i']:02d}"
        # fresh props at the gallery spots before every run: a prop pushed / damaged by an earlier run (this test, a
        # neighbour's run, a previous test) would otherwise be missed or pre-damaged (SE1 p02: 1st run hit, 7 later
        # runs drove past the pushed prop, identically on PS2 and native)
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
        s.hold_for_ticks({"SQUARE"}, delta_ticks=1200)   # brake before the next row
        _save_trace(TestContext(out_dir=ctx.out_dir, take_shots=ctx.take_shots, tag=f"{ctx.tag}_{k}"), samples)
        d = [math.dist((smp["cars"][0]["pos"][0], smp["cars"][0]["pos"][2]), (px, pz)) for smp in samples]
        near = [smp for smp, dd in zip(samples, d) if dd < CONTACT]
        t_hit = near[0]["t"] if near else None
        ev = [e for e in _decel_events(samples, thr=0.8)
              if t_hit is not None and t_hit - IMPACT_WINDOW <= e["t"] <= t_hit + 4 * IMPACT_WINDOW]
        if t_hit is not None:
            tr.audio_event(f"impact_{k}", t_hit - 300, t_hit + 900)
        end_z = samples[-1]["cars"][0]["pos"][2] if samples else pz + APPROACH
        out[f"{k}_hit"] = bool(near)
        out[f"{k}_destroyed"] = not st["alive"]
        out[f"{k}_passed"] = end_z < pz - 2.0
        out[f"{k}_contact_speed"] = round(abs(near[0]["cars"][0]["speed"]), 2) if near else 0.0
        out[f"{k}_speed_loss"] = round(max([e["drop"] for e in ev] + [0.0]), 2)
        out[f"{k}_knocked"] = round(st["moved"], 2) if st["alive"] else 0.0
        # A launched prop breaks or not depending on how it lands: run to run, on BOTH sides (SE1 p11 / p14
        # flipped between "thrown 15-19 m" and "broken" in repeated PS2 and native runs). Compare the outcome with
        # broken and thrown merged; the exact distance / destroyed flag are information only.
        if not st["alive"] or st["moved"] > THROWN:
            outcome = "broken_or_thrown"
        elif st["moved"] > 0.3:
            outcome = "pushed"
        else:
            outcome = "untouched"
        out[f"{k}_outcome"] = outcome
        destroyed += not st["alive"]
        launched += outcome == "broken_or_thrown"
    out["destroyed_count"] = destroyed
    out["broken_or_thrown_count"] = launched
    out["any_destroyed"] = destroyed > 0
    _after_reload(s)
    return out


_SMASH_TOL = {
    "props_in_row": Tolerance("exact"),
    "broken_or_thrown_count": Tolerance("exact"),
    "destroyed_count": Tolerance("info"),
    **{f"p{i:02d}_{m}": t for i in range(30) for m, t in (
        ("hit", Tolerance("bool")), ("outcome", Tolerance("exact")),
        ("contact_speed", Tolerance("abs", 2.0)), ("speed_loss", Tolerance("abs", 2.0)),
        ("destroyed", Tolerance("info")), ("knocked", Tolerance("info")), ("passed", Tolerance("info")))},
}

for _row in range(2):   # SE1 has 19 distinct props: rows 0 (10) and 1 (9)
    def _make(row: int):
        def fn(s, ctx: TestContext) -> dict[str, Any]:
            return _smash_row(s, ctx, row)
        return fn
    register_test(
        name=f"map_props_se1_smash_row{_row}",
        category="map_props",
        description=f"Drive through each SE1 prop of gallery row {_row} (z={-104 + 18 * _row}) with Nitro from 14 m: hit, destroyed, "
                    "got past, contact speed, speed lost, knock distance; screenshot of the debris per prop.",
        tolerances=_SMASH_TOL,
        requires_reload_after=True,
        expect={"any_destroyed": True},
    )(_make(_row))
