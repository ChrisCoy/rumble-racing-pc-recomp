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
1. --race now prints rot rows (car+0..0x30) start/end. Findings: masks 0x1F2804 (+steer -1.0 -> out+4) / 0x1F2808 (steer +1.0) ARE the steer slots per car_process_player_input (the "brake" guess was wrong). Held steer => f38=+-1, car moves only ~1.2u and row0 flips heading; but throttle-only ALSO flips row0 (-0.36,-0.93)->(0.30,0.94) while moving 23u: the car turns ~180deg with no steer. Investigate: is row0 the forward axis? why does it yaw w/o steering (AI-list unlink, slope, missing wheel contact)? Compare against ps2tr oracle (difftest) for same frames.
2. Commit generated32 regen when sources change (gen_link_support with RR_NM/RR_SYM_PREFIX=_).
3. Remaining skipped: VU0 lqc2/sqc2 files (phys_solve_wall_contacts, math_euler_to_matrix, track_collide_obb_terrain, shadow collect) -> C equivalents.
4. Camera, oracle compare (difftest), --quick-race.
Notes: pass `RR_DISC_DIR` as `$(cygpath -m "$(pwd)")/...` when MSYS_NO_PATHCONV=1. Loop was paused by user request.
