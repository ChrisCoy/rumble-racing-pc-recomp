"""Category: ai_driver — the game's CPU driver drives player 1 (AI driver mod).

PS2: tools/campaign.py --ai-driver v2 RAM stub (installed on demand by Ps2Session.set_ai_driver).
Native: src/mods/ai_driver (Native/Ps2Session.set_ai_driver toggles it at run time).
Registered into the decomp's test REGISTRY, so tools/sandbox/run_ab.py runs it like the 54 decomp tests.
Trajectories of a closed-loop driver diverge after a few seconds, so the metrics are coarse (distance, speed,
upright, progress) with generous tolerances; the audio of these tests (engine under AI throttle, gear changes,
wall scrapes) is compared like every other test.
"""
from __future__ import annotations

import math
from typing import Any

from tests.sandbox.harness import TestContext, Tolerance, register_test


def _drive(s, ticks: int, sample_every: int = 600) -> dict[str, Any]:
    runs0 = s.ai_driver_runs()
    t0 = s.read_car_telemetry()
    s.set_ai_driver(True)
    try:
        samples = s.hold_for_ticks((), delta_ticks=ticks, sample_every=sample_every)
    finally:
        s.set_ai_driver(False)
    t1 = s.read_car_telemetry()
    runs = s.ai_driver_runs() - runs0
    pts = [t0["pos"]] + [x["pos"] for x in samples if x.get("valid")] + [t1["pos"]] if t0.get("valid") else []
    path = sum(math.dist(a, b) for a, b in zip(pts, pts[1:])) if len(pts) > 1 else 0.0
    speeds = [abs(x["speed"]) for x in samples if x.get("valid")]
    return {
        "ai_driver_ran": runs > ticks // 40,             # ~1 run per frame (20 ticks), allow half
        "ai_drove": path > 40.0,
        "path_len": round(path, 1),
        "net_dist": round(math.dist(t0["pos"], t1["pos"]), 1) if t0.get("valid") and t1.get("valid") else 0.0,
        "max_speed": round(max(speeds), 2) if speeds else 0.0,
        "mean_speed": round(sum(speeds) / len(speeds), 2) if speeds else 0.0,
        "p1_upright": t1.get("up_y", 0) > 0.4,
    }


@register_test(
    name="ai_driver_sandbox_spline",
    category="ai_driver",
    description="AI driver takes over P1 on the Sandbox Arena for 10 s and follows the custom spline loop.",
    tolerances={
        "ai_driver_ran": Tolerance("bool"),
        "ai_drove": Tolerance("bool"),
        "p1_upright": Tolerance("bool"),
        "path_len": Tolerance("rel", 0.25),
        "net_dist": Tolerance("info"),
        "max_speed": Tolerance("rel", 0.20),
        "mean_speed": Tolerance("rel", 0.25),
    },
    expect={"ai_driver_ran": True, "ai_drove": True},
)
def test_ai_driver_sandbox_spline(s, ctx: TestContext) -> dict[str, Any]:
    s.reset_to_clean_sandbox(x=0.0, y=0.2, z=-60.0, yaw_deg=0.0)
    m = _drive(s, ticks=12000)
    s.capture_shot(ctx, "ai_driver_sandbox")
    return m


@register_test(
    name="ai_driver_retail_se1",
    category="ai_driver",
    description="Load SE1.TRK (True Grits) with 4 cars; AI driver races P1 for 20 s against 3 CPU cars.",
    tolerances={
        "ai_driver_ran": Tolerance("bool"),
        "ai_drove": Tolerance("bool"),
        "p1_upright": Tolerance("bool"),
        "path_len": Tolerance("rel", 0.30),
        "net_dist": Tolerance("info"),
        "max_speed": Tolerance("rel", 0.20),
        "mean_speed": Tolerance("rel", 0.30),
        "track": Tolerance("exact"),
    },
    requires_reload_after=True,
    expect={"ai_driver_ran": True, "ai_drove": True},
)
def test_ai_driver_retail_se1(s, ctx: TestContext) -> dict[str, Any]:
    s.reload_sandbox(track_idx=11, num_cars=4, car_id=0, car_class=0)   # kTracks[11] = SE1.TRK True Grits
    m = _drive(s, ticks=24000)
    s.capture_shot(ctx, "ai_driver_se1")
    m["track"] = s.rstr(0x001F29B0, 16)
    return m
