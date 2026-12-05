# NEXT (updated 2026-12-05, direction change)

**Phase:** N1 — Real boot (see docs/MIGRATION_PLAN.md Section 4a, docs/ARCHITECTURE.md).
**Mode:** UNATTENDED via tools/agent_loop/run.py (N1 measurement done; supervised start finished 2026-12-05).
Each iteration: one item from "Next", re-run rr_game, record the new stopping point + stub delta here.

## Direction (decided with the user 2026-12-05)
Stop building test scaffolding (rr_legacy_exp --race/--view, CSV replay, auto-steer, viewer feed: frozen as
debugging aids). Run the REAL game: `game_main` -> `engine_init` -> `game_main_loop` natively in build-32, and
render through a high-level GS backend (src/engine/gs/: DMA kick -> GIF/VIF1 + native VU1 interpreter -> GPU).
Progress = how far the real game gets. Old M3 item list: memory/archive/NEXT-2026-12-05-m3-scaffold.md.

## State (carried over)
- build-32 (i686 llvm-mingw, cmake/toolchain-i686-llvm-mingw.cmake): 994 legacy sources compile, incl.
  game/main/game_main.c and game_main_loop.c; 9/9 ctest. Link stubs log `[rr] stub called: <name>`; regenerate
  with tools/gen_link_support.py after every legacy_sources32.txt change (never stub CRT helpers like _alloca).
- `rr_legacy_boot` already runs the real engine_init on the identity arena (tests/test_legacy_boot.cpp shows the
  arena + ELF data load sequence to reuse). --race shows the decomp sim (spawn, physics, camera) works natively.
- Open sim issues from the scaffold era (revisit with the oracle once the race runs in the real loop): chase cam
  only 1-2 units from car, auto-steer z oscillation, diagonal bar at SE1 start gate (native viewer only).

## N1 measurement (2026-12-05, `build-32/rr_game.exe`, slice 1 done)
Run: `RR_DISC_DIR=<abs>/ps2gamefiles/extracted RR_GAME_SECONDS=15 RR_STUB_QUIET=1 build-32/rr_game.exe 2> log`, then
`python tools/resolve_addrs.py build-32/rr_game.exe log` (needs llvm-nm on PATH) -> eip/frames as function names.
- Real path reached: game_main -> engine_init (ok) -> game_main_loop -> game_wait_load_and_enter_race, then
  SPINS there forever (~170k iter/s): no fault. Loop exits when GP8(0xaf4)==4 (set by res_dispatch_chunks once
  streamed data arrives) and audio_iop_is_idle.
- Why: the CD layer is stubbed: cdrom_init / cdrom_open / cdrom_read_async / cdrom_set_callback (callback ptr at
  gp-0x26AC) never deliver data, so the stream never finishes. Also stubbed on the way: iop_reboot_and_load_modules,
  frontend_play_intro_movies, frontend_show_loadscreen, frontend_run_screen, ipu_img_init, memcard_init, pad_init.
- 50 distinct stubs; per-frame ones: RR_GsSyncPathZero, gs_wait_vsync, gs_ot_reset_frame, gs_ot_kick,
  pad_poll_all, frontend_draw_load_progress (gs_ot_kick = the GS backend hook candidate for N3).

## Next
1. N2 slice 1 (CD boundary): replace ps2-decomp/src/engine/platform/cdrom/* (cdrom_init/open/file_size/
   read_async/load_file/ee_callback + set_callback) with a host implementation over rr::platform::FileSystem:
   open-by-name -> slot (D_001EEFB0, 0x24 stride), read_async = synchronous host read into the arena + invoke the
   registered callback (or set the done flag D_001EEFA4=0 the way cdrom_ee_callback does). Done = the real game
   leaves game_wait_load_and_enter_race (GP8(0xaf4)==4) -> next blocker recorded here.
2. Then: vsync/timing (gs_wait_vsync -> 60 Hz host pacing), pad_init/pad_poll_all -> rr::platform input.
3. N3 prep: gs_ot_kick / RR_GsSyncPathZero are the per-frame GS submit points -> read their decomp to define the
   GS backend hook.
