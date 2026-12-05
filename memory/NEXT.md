# NEXT (updated 2026-12-05)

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
1. DONE: --race runs 600 frames (RR_FRAMES to override), throttle only: stable, car moves dx=8.3 dz=22 (speed ~0.04u/frame at end, finite).
   RR_STEER=<mask table addr> holds a button (seeded 0x1F2804=0x8000, 0x1F2808=0x2000): car nearly stops (moved ~1.2u) -> those table slots are probably NOT steer (maybe brake/reverse).
   Next: find which mask slots mean steer (read car_process_player_input / table users) and check heading change; then camera / oracle compare (difftest) / --quick-race.
2. Commit generated32 regen when sources change (gen_link_support with RR_NM/RR_SYM_PREFIX=_).
3. Remaining skipped: VU0 lqc2/sqc2 files (phys_solve_wall_contacts, math_euler_to_matrix, track_collide_obb_terrain, shadow collect) -> C equivalents.
4. Camera, oracle compare (difftest), --quick-race.
Notes: pass `RR_DISC_DIR` as `$(cygpath -m "$(pwd)")/...` when MSYS_NO_PATHCONV=1. Loop was paused by user request.
