# NEXT (keep under ~80 lines: overwrite State / Last Step each iter; history lives in memory/journal.md and memory/archive/)

**Phase:** N5 — Playable (N1–N4 complete; see `memory/archive/NEXT-2026-12-06-n1-n3-history.md` for N1–N3 bring-up log, `memory/archive/NEXT-2026-12-05-m3-scaffold.md` for old M3 scaffold).
**Mode:** UNATTENDED via `tools/agent_loop/run.py` / `run_gemini.py`. Each iteration: one item from "Next", re-run `rr_game.exe`, update State / Last Step + Next here.

## Direction (decided 2026-12-05)
Run the REAL game (`game_main` -> `engine_init` -> `game_main_loop`) natively in `build-32` on the `rr_compat` identity arena, rendering through the high-level GS backend (`src/game/overrides/gs_ot_kick.c`, `vu1_exec.c`, `gs_load_image.c`, `ipu_decode_image.c` -> `src/platform/`).
Progress = how far the real game gets and what it draws/plays itself. Do NOT extend frozen test scaffolding (`rr_legacy_exp --race/--view`, CSV replay, auto-steer, viewer feeds).

## Current State
- **Build (`build-32`, i686 llvm-mingw, `RelWithDebInfo` `-O2` + `-fwrapv` on `rr_game_legacy` + `-O3 -msse2 -mfpmath=sse` on 4 hot overrides):** 1,478 legacy sources compile, **469 stubs**, **12/12 ctest**.
  - After changing `legacy_sources32.txt` or `legacy_exclude.txt`, regenerate link support: `RR_NM=<CMAKE_NM> RR_SYM_PREFIX=_ python tools/gen_link_support.py build-32/librr_game_legacy.a src/game/generated32`.
- **Real game status:** Full boot -> memcard auto-load/create -> Main Menu (IPU artwork + text + VU1 rings + UI SFX + `FE2.TRK` music) -> 1P/2P Car Select showroom -> Track Select (SE1 + urban canal verified) -> 1P & 2P Split-Screen 3D race (textured track/cars, HUD, minimap, tachometer, 8-car engine RPM + 3D SFX + `VAGM` music, Pause + Quit -> Main Menu) -> Race Finish (`race_on_car_finish` -> `D_001F21E4=13` -> in-race "Race Results for True Grits" -> `Exit Race` -> `race_finalize_standings` -> `PLAYER STATISTICS` -> `TRACK RECORDS` -> "Would you like to save current game status?" -> `BASLUS-20174RUMRAC` save/reload round-trip -> `RACE SELECTION`) with **0 faults**.
- **Headless `rr_game.exe` recipes** (always pass `RR_MC_DIR=D:\projetos\rumble-racing-recomp\local\memcard_empty` for unlocked cars; `RR_NO_AUDIO=1 RR_STUB_QUIET=1` for fast headless checks):
  - **1P SE1 race:** `RR_DISC_DIR=D:\projetos\rumble-racing-recomp\ps2gamefiles\extracted` `RR_MAX_FRAMES=820` `RR_INPUT_SCRIPT="120:cross,260:cross,320:cross,380:cross,520:left,550:left,580:left,620:cross,680:cross,740:cross"`
  - **2P Split-Screen SE1:** `120:cross,260:cross,360:down,400:cross,460:cross` then P1/P2 (`p2:` prefix) `left` + `cross` at `540..660`.
  - Address resolution: `python tools/resolve_addrs.py build-32/rr_game.exe <log>` (needs `llvm-nm` on PATH).

## Last Step (iter 118)
Implemented portable `.FLM` MPEG-2 intro movie playback (`libmpeg2` via `FetchContent` -> `include/rr/platform/media.h` + `src/platform/libmpeg2/media_libmpeg2.cpp`, fixed `include/rr/engine/flm_demux.hpp` to walk all `2GPM` chunks across `MGAV`/`LLIF`, added `src/game/overrides/mpeg_host.c` overriding `mpeg_sys_init`/`mpeg_sys_shutdown`/`mpeg_play_file`, and wired `frontend_play_intro_movies.c` + `host_play_flm` in `tests/rr_game.cpp`):
- Stubs reduced **472 -> 469**, **12/12 ctest** pass (`rr_flm_demux` decodes all 145/145 frames of `EAGAMES.FLM`).
- Verified in the real game (`rr_game.exe` with `RR_PLAY_MOVIES=1`, `RR_MAX_FRAMES=300`, 0 faults): plays `EAGAMES.FLM` (616 chunks, 512x448, visually verified via `local/eagames_flm_iter36.png`) and `INTRO.FLM` (6,341 chunks, 512x448) before entering the Main Menu.

## Next
0. Oracle parity pass (`ps2-decomp/ps2tr/` / PCSX2) on race physics, chase/mirror camera, and any rendering parity diffs.
1. (optional) Wire `.FLM` `MGAV` stereo VAG audio chunks into `miniaudio` during `host_play_flm` playback and/or add GLSL shaders for hot VU1 microprograms.

## Open Notes
- Iter 87 finding: `FE.LSC` decodes fine (`896/896 mbs`), but `frontend_show_loadscreen` frame 10 only emitted 2 untextured tris (likely dropped textured-quad draw consuming `GP32(0x142c)` in `func_00183440` decomp).
- Revisit with the oracle (`ps2-decomp/ps2tr/` / PCSX2) once full race + results loop works: chase cam distance, mirror cam, and any physics/rendering parity diffs.
