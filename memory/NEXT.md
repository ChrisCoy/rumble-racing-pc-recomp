# NEXT (keep under ~80 lines: overwrite State / Last Step each iter; history lives in memory/journal.md and memory/archive/)

**Phase:** N5 — Playable (N1–N4 complete; see `memory/archive/NEXT-2026-12-06-n1-n3-history.md` for N1–N3 bring-up log, `memory/archive/NEXT-2026-12-05-m3-scaffold.md` for old M3 scaffold).
**Mode:** UNATTENDED via `tools/agent_loop/run.py` / `run_gemini.py`. Each iteration: one item from "Next", re-run `rr_game.exe`, update State / Last Step + Next here.

## Direction (decided 2026-12-05)
Run the REAL game (`game_main` -> `engine_init` -> `game_main_loop`) natively in `build-32` on the `rr_compat` identity arena, rendering through the high-level GS backend (`src/game/overrides/gs_ot_kick.c`, `vu1_exec.c`, `gs_load_image.c`, `ipu_decode_image.c` -> `src/platform/`).
Progress = how far the real game gets and what it draws/plays itself. Do NOT extend frozen test scaffolding (`rr_legacy_exp --race/--view`, CSV replay, auto-steer, viewer feeds).

## Current State
- **Build (`build-32`, i686 llvm-mingw, `RelWithDebInfo` `-O2` + `-fwrapv` on `rr_game_legacy` + `-O3 -msse2 -mfpmath=sse` on 4 hot overrides):** 1,478 legacy sources compile, **473 stubs**, **12/12 ctest**.
  - After changing `legacy_sources32.txt` or `legacy_exclude.txt`, regenerate link support: `RR_NM=<CMAKE_NM> RR_SYM_PREFIX=_ python tools/gen_link_support.py build-32/librr_game_legacy.a src/game/generated32`.
- **Real game status:** Full boot -> memcard screen -> Main Menu (IPU artwork + text + VU1 rings + UI SFX + `FE2.TRK` music) -> 1P/2P Car Select showroom -> Track Select (SE1 + urban canal verified) -> 1P & 2P Split-Screen 3D race (textured track/cars, HUD, minimap, tachometer, 8-car engine RPM + 3D SFX + `VAGM` music, Pause + Quit -> Main Menu) -> Race Finish (`race_on_car_finish` -> `D_001F21E4=13` -> in-race "Race Results for True Grits" overlay -> `Exit Race: YES` -> `race_finalize_standings` -> `frontend_screen_race_results` "PLAYER STATISTICS") with **0 faults**.
- **Headless `rr_game.exe` recipes** (always pass `RR_MC_DIR=D:\projetos\rumble-racing-recomp\local\memcard_empty` for unlocked cars; `RR_NO_AUDIO=1 RR_STUB_QUIET=1` for fast headless checks):
  - **1P SE1 race:** `RR_DISC_DIR=D:\projetos\rumble-racing-recomp\ps2gamefiles\extracted` `RR_MAX_FRAMES=820` `RR_INPUT_SCRIPT="120:cross,260:cross,320:cross,380:cross,520:left,550:left,580:left,620:cross,680:cross,740:cross"`
  - **2P Split-Screen SE1:** `120:cross,260:cross,360:down,400:cross,460:cross` then P1/P2 (`p2:` prefix) `left` + `cross` at `540..660`.
  - Address resolution: `python tools/resolve_addrs.py build-32/rr_game.exe <log>` (needs `llvm-nm` on PATH).

## Last Step (iter 114)
Added opt-in `RR_TEST_FINISH_FRAME=<N>` debug trigger in `tests/rr_game.cpp` (sets P1's lap counter `*(s16*)(car+0xf2) = race_laps` to invoke the real `race_on_car_finish(P1)` in `race_update_cars`) and verified the full post-race finish flow: `race_on_car_finish` -> `D_001F21E4=13` -> in-race **"Race Results for True Grits"** overlay (`00:00.42`, `Restart Race / Show Replay / Exit Race: NO/YES ?`) -> `Exit Race: YES` -> `race_finalize_standings` -> **`frontend_screen_race_results` ("PLAYER STATISTICS")**.
- **Measured result:** 1,350 frames, 9.57M tris (`8.51M` textured), **0 faults**, 12/12 ctest. Visual check (`rr_iter32_results.png`, `rr_iter32_exit_results.png`, `rr_iter32_post_exit.png`) caught a real rendering bug on `PLAYER STATISTICS`: the d-pad arrows glyph is drawn in place of some characters/digits/button icons (e.g. `[arrows]0.51`, `[arrows]dvance` instead of `00:00.51` / `Advance`).

## Next
0. Fix the glyph/font rendering bug on `frontend_screen_race_results` ("PLAYER STATISTICS", where d-pad arrows replace characters/icons like `00:` and `A` in `Advance`), and verify advancing past PLAYER STATISTICS back to the frontend / Championship save-game round-trip.
1. (cosmetic, large) MPEG-2 decoder for `.FLM` intro movies (see iter 86 demux notes in `memory/journal.md`).

## Open Notes
- Iter 87 finding: `FE.LSC` decodes fine (`896/896 mbs`), but `frontend_show_loadscreen` frame 10 only emitted 2 untextured tris (likely dropped textured-quad draw consuming `GP32(0x142c)` in `func_00183440` decomp).
- Revisit with the oracle (`ps2-decomp/ps2tr/` / PCSX2) once full race + results loop works: chase cam distance, mirror cam, and any physics/rendering parity diffs.
