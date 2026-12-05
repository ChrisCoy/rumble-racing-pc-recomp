# NEXT (updated 2026-12-05, direction change)

**Phase:** N1 — Real boot (see docs/MIGRATION_PLAN.md Section 4a, docs/ARCHITECTURE.md).
**Mode:** SUPERVISED with the user for the first N1/N2 steps; resume tools/agent_loop/run.py only once the
next steps are mechanical (stub -> SDK replacement, fault -> fix).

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

## Next
1. N1 slice 1: add a 32-bit `rr_game` executable (tests/ or src/ entry, reuse the arena/ELF-load sequence from
   tests/test_legacy_boot.cpp) that mounts RR_DISC_DIR and calls the real `game_main(0,0)`; make the stub logger
   count hits per name and dump a ranked list at exit/fault (+ a frame/loop counter if reachable). Run it, record:
   last function reached / first fault or hang / top stub hits. Done = that measurement is written here.
2. N1 slice 2: triage the first blocker (likely CD/file I/O, sceSif/IOP RPC, vsync/thread waits) -> plan N2.
3. N3 prep: find the game's DMA kick functions (sceDmaSend / dma chain kick in ps2-decomp/src/sdk) = GS backend hook.

Notes: pass `RR_DISC_DIR` as `$(cygpath -m "$(pwd)")/...` when MSYS_NO_PATHCONV=1. Re-probe: RR_LEGACY_MODE32=1
RR_CC=<i686 clang> python tools/probe_legacy.py build-32/host_shim/inc build-32/p.txt <dirs>.
