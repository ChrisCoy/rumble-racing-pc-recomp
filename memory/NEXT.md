# NEXT (updated 2026-12-05, iter 32)

**Phase:** M3 (race sim on legacy decomp), 32-bit build (`build-32`, cmake/toolchain-i686-llvm-mingw.cmake).

## State
- 8/8 ctest in build-32. `RR_DISC_DIR=<abs win path via cygpath -m>/ps2gamefiles/extracted build-32/rr_legacy_exp.exe --race` spawns the starting grid
  (one AI car, model 10000) through the game's own race_spawn_starting_grid -> actor_create -> car_actor_init -> car_create. PASSES.
- 32-bit prep (tools/legacy_common.py prep(mode32)): reg pins, empty-asm barriers, vf8 emu, file-scope `rr_frame_` for
  __builtin_stack_address (frame_parity replacement), float-args-first reordering (EABI f12 vs x86 stack order), malloc redirect.
- u128 is unaligned vector in 32-bit shim; link support stubs EVERY mapped PS2 function (data tables hold PS2 code addresses);
  missing-source callbacks go in src/game/support/ps2_missing_functions.c (0x1C0440 no-op).
- 794+ legacy files compile (fx dirs added, 987 total).

## Next
1. DONE: VU0 lqc2/sqc2 asm hand-offs stripped in 32-bit prep (_VU_QW_ASM in tools/legacy_common.py); 7 files now compile (994 sources). Their stale-vf stores are NOT emulated (only matters for oracle-exactness).
2. DONE: regenerated stubs (gen_link_support.py; RR_NM=<llvm-nm> RR_SYM_PREFIX=_ ... build-32/librr_game_legacy.a src/game/generated32) so newly compiled fns replace stubs; --race runs real phys_solve_wall_contacts, no crash. RE-RUN gen_link_support after every legacy_sources32 change.
3. DEFERRED (needs live PCSX2 savestate at race start + a per-frame car-state dump; tools/campaign.py / ps2tr savestate lockstep are the entry points per TOOLS_OVERVIEW; not doable headless). Minimal part DONE: newly-enabled phys_solve_wall_contacts runs in --race, no crash (8/8 ctest). STILL OPEN: real oracle compare of --race car trajectory vs ps2tr (needs a 32-bit harness dumping car state per frame + ps2tr run of same spawn; first step: look at ps2-decomp/docs/TOOLS_OVERVIEW.md for a savestate/difftest entry point).
4. DONE: chase camera in --race (tests/exp_legacy_race.cpp): camera_create(0)@gp+0x4A8, cam_director_sys_init, cam_race_init_players, cam_director_init_players, set active slot 3 (D_001F1C40 entry: +0x28 count, +0x2C active; slots 0-2 hover AI rigs crash on null o+136, 3-4 chase), cam_rig_reset, cam_bind_target_car(0,car) (REQUIRED or camera stays put); per-frame cam_director_update_all; asserts finite + within 10 of car (~1.6 behind). RR_NO_CAM=1 disables.
5. DONE: `--quick-race` (alias of --race in tests/exp_legacy_race.cpp: boots straight into SE1.TRK with spawned car + chase camera; 8/8 ctest).
6. DONE: scripted rr::platform::ControllerState (Cross/Left/Right) mapped to the game's per-port button word via mask tables 0x1F2814/2804/2808 in --race (tests/exp_legacy_race.cpp); car accelerates, asserted; 8/8 ctest. Real pad->ControllerState live feed (Input::poll) NOT yet hooked.
7. PARTIAL: `RR_VIEW_DUMP=<file>` in --race writes per-frame CSV (frame, cam xyz, car xyz) = headless renderer feed; 600 rows verified, 8/8 ctest.
8. DONE: `RR_LIVE_INPUT=1` in --race polls rr::platform::Input (steer/throttle -> Cross/Left/Right -> button word); headless = neutral, throttle assert skipped; 8/8 ctest.
9. PARTIAL: `rumble_racing_pc --viewer DATA/LOCSE/SE1.TRK --replay <RR_VIEW_DUMP csv> [--hidden --demo-frames N --screenshot f.png]` replays recorded chase cam + box marker at car (headless verified; screenshot saved). Axis/handedness vs the PS2 world NOT visually checked.
10. DONE (human-checked 2026-12-05): replay axes/orientation CORRECT - car spawns exactly on the SE1 start line (checkered), camera faces travel dir, sky up. Car drifts onto the grass shoulder only because --race holds throttle with NO steering while the road curves (not an axis bug). Car box marker is axis-aligned (not rotated by heading).
11. DONE (iter 21): viewer --replay box marker now rotated by heading (atan2 of car XZ motion, mesh rebuilt per frame); 8/8 ctest. Not visually checked.
12. PARTIAL (iter 22): `RR_STEER_SCRIPT="from:to:L|R,..."` in --race holds steer buttons by frame range (verified: 100:500:L changes end pos 118,-140 -> 109,-156; 8/8 ctest). STILL OPEN: derive the script automatically (road centerline / AI waypoints from track data so the car stays on the road), then live-sim-in-viewer (32-bit link of exp into viewer).
13. DONE (iter 23): `RR_AUTO_STEER=1` in --race steers via track_ai_get_node_dir(car pos) (AI waypoint graph @D_001F2740, 32-byte nodes, pos at +4) vs motion heading; sign inverted (autoSign=-1, empirically right: cross>0 => press Right). 1500 frames: car advances along road (x 118->53, z -145->-207 over 2500f), stalls/wobbles ~f1000-1500 near (94,-192). 8/8 ctest.
14. DONE (iter 24): RR_AUTO_LOOK=<units> lookahead for RR_AUTO_STEER (default 6; 0=old, 12 turns back, 40 stalls at 101,-187). 2500f ends ~(52,-207) either way; no wobble stall at f1000-1500 with 6.
15. PARTIAL (iter 25): generated 2500f auto-steer dump + viewer screenshot at frame ~2400 (build-32/auto.png; viewer needs `--disc-dir ps2gamefiles/extracted --viewer DATA/LOCSE/SE1.TRK`). Shows camera on grass beside a curving road (road to the right, car marker fills view): car looks OFF the road at the end -> auto-steer not fully staying on road; needs human look / per-frame distance-to-node metric.
16. DONE (iter 26): with RR_AUTO_STEER, --race logs `[exp] roaddist f=N node=i dist=d` every 100f (XZ dist car -> track_ai_find_nearest_node). 2500f: dist 0.5-4.6 (never diverges), so the car stays near the AI line; the 'off-road' screenshot look is likely road-width/marker scale, not a drift. Road half-width unknown.
17. DONE (iter 27): --race with RR_AUTO_STEER asserts max roaddist <= RR_ROAD_MAX (default 10); RR_FRAMES=2500 max=4.60 passes; 8/8 ctest (ctest itself does not run auto-steer).
18. DONE (iter 29): ctest `rr_legacy_autosteer` (--race, RR_AUTO_STEER=1, RR_FRAMES=2500; registered only if ps2gamefiles/extracted/SLUS_201.74 exists at configure); 9/9 ctest.
19. PARTIAL (iter 30): viewer --replay now TAILS the CSV every frame (pump_replay in viewer.cpp), so `rr_legacy_exp --race` with RR_VIEW_DUMP can feed a viewer running concurrently (poor-man's live sim). Static replay re-verified (1500 rows); true concurrent run NOT verified (sim finished before the viewer loaded; try RR_FRAMES=20000 + non-hidden viewer, human look).
20. DONE (iter 31): concurrent run: --race RR_FRAMES=6000 in background (5500 rows after 3s, sim ~2000fps) + hidden viewer --replay of the growing CSV loaded 6000 frames, screenshot ok. Sim is too fast to truly overlap with a viewer; real live feed needs in-process link.
21. PARTIAL (iter 32): ViewerOptions::feed (std::function<bool(array<float,6>&)>) called once per viewer frame, row appended to replay -> hook for in-process sim. Not yet used.
NEXT: in exp_legacy_race.cpp refactor the race frame loop (line ~425) into a per-frame step lambda/function, add `--view` that calls rr::engine::run_viewer(fs,"DATA/LOCSE/SE1.TRK",opt) with opt.feed = one sim step returning cam+car xyz (exp already links rr_engine). Or oracle compare (item 3).
Notes: pass `RR_DISC_DIR` as `$(cygpath -m "$(pwd)")/...` when MSYS_NO_PATHCONV=1. Re-probe: RR_LEGACY_MODE32=1 RR_CC=<i686 clang> python tools/probe_legacy.py build-32/host_shim/inc build-32/p.txt <dirs> (relative out path; /tmp differs between msys and python).
