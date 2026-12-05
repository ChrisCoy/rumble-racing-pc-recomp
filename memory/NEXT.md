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
1. Throttle still no effect. Found: gp+0xAE0 (human count) / gp+0xBB0 (human list) were 0 so race_update_player_car never ran; test now sets AE0=1, BB0=car,
   but motion is unchanged (dx=-1.297 dz=-3.305) and flags34 stays 0x09 (f3C grows 5->13.6, so something else writes subEC; likely the AI/car update in actor op 6 overwrites it).
   Next: trace writes to subEC+0x34 (log in race_update_player_car / car_process_player_input after the call: is out&4 set? does race_update_cars even reach the loop - D_AE0 type s32?),
   then find the consumer of flags34 bit 4 in car_update_* and whether the actor is flagged AI (car+0x10c, sub158 port). Assert |pos| change > drift.
2. Commit generated32 regen when sources change (gen_link_support with RR_NM/RR_SYM_PREFIX=_).
3. Remaining skipped: VU0 lqc2/sqc2 files (phys_solve_wall_contacts, math_euler_to_matrix, track_collide_obb_terrain, shadow collect) -> C equivalents.
4. Camera, oracle compare (difftest), --quick-race.
Notes: pass `RR_DISC_DIR` as `$(cygpath -m "$(pwd)")/...` when MSYS_NO_PATHCONV=1. Loop was paused by user request.
