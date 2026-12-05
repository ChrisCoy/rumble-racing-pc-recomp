# NEXT (updated 2026-12-05)

**Phase:** M3 (race sim on legacy decomp), 32-bit build (`build-32`, cmake/toolchain-i686-llvm-mingw.cmake).

## State
- 8/8 ctest in build-32. `RR_DISC_DIR=<abs win path via cygpath -m> build-32/rr_legacy_exp.exe --race` spawns the starting grid
  (one AI car, model 10000) through the game's own race_spawn_starting_grid -> actor_create -> car_actor_init -> car_create. PASSES.
- 32-bit prep (tools/legacy_common.py prep(mode32)): reg pins, empty-asm barriers, vf8 emu, file-scope `rr_frame_` for
  __builtin_stack_address (frame_parity replacement), float-args-first reordering (EABI f12 vs x86 stack order), malloc redirect.
- u128 is unaligned vector in 32-bit shim; link support stubs EVERY mapped PS2 function (data tables hold PS2 code addresses);
  missing-source callbacks go in src/game/support/ps2_missing_functions.c (0x1C0440 no-op).
- 794+ legacy files compile (fx dirs added, 987 total).

## Next
1. DONE: throttle works in --race (car moves ~1.3u vs 0.002 without; asserted). Causes: (a) car+0x158 input struct uninitialised (port byte garbage, analog flags) -> set port=0, [3]=0;
   (b) race_update_cars' AI pass (list gp+0x1178, next @+0x15c) rewrites subEC flags34 for listed cars -> test unlinks the human car (gp+0x1178=0).
   Next: run longer (600 frames) with steering input (buttons mask D_1F2808/2804) and check heading/speed sanity; then camera / oracle compare (difftest) / --quick-race.
2. Commit generated32 regen when sources change (gen_link_support with RR_NM/RR_SYM_PREFIX=_).
3. Remaining skipped: VU0 lqc2/sqc2 files (phys_solve_wall_contacts, math_euler_to_matrix, track_collide_obb_terrain, shadow collect) -> C equivalents.
4. Camera, oracle compare (difftest), --quick-race.
Notes: pass `RR_DISC_DIR` as `$(cygpath -m "$(pwd)")/...` when MSYS_NO_PATHCONV=1. Loop was paused by user request.
