# NEXT (keep under ~80 lines: overwrite State / Last Step each iter; history lives in memory/journal.md and memory/archive/)

**Phase:** N5 — Playable (N1–N4 complete; see `memory/archive/NEXT-2026-12-06-n1-n3-history.md` for N1–N3 bring-up log, `memory/archive/NEXT-2026-12-05-m3-scaffold.md` for old M3 scaffold).
**Mode:** UNATTENDED via `tools/agent_loop/run.py` / `run_gemini.py`. Each iteration: one item from "Next", re-run `rr_game.exe`, update State / Last Step + Next here.

## Direction (decided 2026-12-05)
Run the REAL game (`game_main` -> `engine_init` -> `game_main_loop`) natively in `build-32` on the `rr_compat` identity arena, rendering through the high-level GS backend (`src/game/overrides/gs_ot_kick.c`, `vu1_exec.c`, `gs_load_image.c`, `ipu_decode_image.c` -> `src/platform/`).
Progress = how far the real game gets and what it draws/plays itself. Do NOT extend frozen test scaffolding (`rr_legacy_exp --race/--view`, CSV replay, auto-steer, viewer feeds).

## Current State
- **Build (`build-32`, i686 llvm-mingw, `RelWithDebInfo` `-O2` + `-fwrapv` on `rr_game_legacy` + `-O3 -msse2 -mfpmath=sse` on 4 hot overrides):** 1,478 legacy sources compile, **469 stubs**, **13/13 ctest**.
  - After changing `legacy_sources32.txt` or `legacy_exclude.txt`, regenerate link support: `RR_NM=<CMAKE_NM> RR_SYM_PREFIX=_ python tools/gen_link_support.py build-32/librr_game_legacy.a src/game/generated32`.
- **Real game status:** Full boot -> memcard auto-load/create -> `EAGAMES.FLM` + `INTRO.FLM` (MPEG-2 video + 22,050 Hz stereo `MGAV` audio via `miniaudio`) -> Main Menu (IPU artwork + text + VU1 rings + UI SFX + 22,050 Hz `FE2.TRK` music) -> 1P/2P Car Select showroom -> Track Select (SE1 + urban canal verified) -> 1P & 2P Split-Screen 3D race (textured track/cars, HUD, minimap, tachometer, 8-car engine RPM + 3D SFX + `VAGM` music, Pause + Quit -> Main Menu, Show Replay) -> Race Finish (`race_on_car_finish` -> `D_001F21E4=13` -> in-race "Race Results for True Grits" -> `Exit Race` -> `race_finalize_standings` -> `PLAYER STATISTICS` -> `TRACK RECORDS` -> "Would you like to save current game status?" -> `BASLUS-20174RUMRAC` save/reload round-trip -> `RACE SELECTION`) with **0 faults**.
- **Headless `rr_game.exe` recipes** (always pass `RR_MC_DIR=D:\projetos\rumble-racing-recomp\local\memcard_empty` for unlocked cars; `RR_NO_AUDIO=1 RR_STUB_QUIET=1` for fast headless checks):
  - **1P SE1 race:** `RR_DISC_DIR=D:\projetos\rumble-racing-recomp\ps2gamefiles\extracted` `RR_MAX_FRAMES=820` `RR_INPUT_SCRIPT="120:cross,260:cross,320:cross,380:cross,520:left,550:left,580:left,620:cross,680:cross,740:cross"`
  - **2P Split-Screen SE1:** `120:cross,260:cross,360:down,400:cross,460:cross` then P1/P2 (`p2:` prefix) `left` + `cross` at `540..660`.
  - Address resolution: `python tools/resolve_addrs.py build-32/rr_game.exe <log>` (needs `llvm-nm` on PATH).

## Last Step (iter 121)
Restored `SPLASH1.LSC` IPU splash playback in `src/game/overrides/frontend_play_intro_movies.c` and added frame-mode `y_scale` (`scay1 > 224` -> `1.0f`, else `2.0f`) in `src/game/overrides/gs_ot_kick.c`:
- Verified `frontend_show_loadscreen` (`func_00183440`) already draws `FE.LSC` via `ui_clear_state_flag_800` -> `ui_draw_wave_background(0x800)` + `frontend_draw_load_progress` (plus VRAM scanout during `gfx_screen_fade_loop`); screenshot-verified full `FE.LSC` artwork + loading bar.
- Restored `EAGAMES.FLM` -> `SPLASH1.LSC` (`\DATA\OPENING\SPLASH1.LSC`, `512x448`, `896/896 mbs`, `err=0`, `RR_MAX_SPLASH_FRAMES` cap for headless runs) -> `INTRO.FLM` -> `FE.LSC` -> Main Menu in `rr_game.exe` (`RR_PLAY_MOVIES=1`, `380`f, `398,484` tris, 0 faults) and verified 1P SE1 race (`820`f, `6.34M` tris, 0 faults). **13/13 ctest**, **469 stubs**.

## Next
1. **Parity loop (2026-12-06):** native vs PCSX2 video/audio/timing parity, unattended:
   `python tools/agent_loop/run.py --profile parity --total-budget 10`. Work queue + findings: `memory/PARITY.md`
   (top: title logo zoom + missing copyright; title->menu 34 frames early; menu music brighter/louder).
   Tools: `tools/parity/README.md` (`run.py <scn>` / `--all` / `--native-only`). Needs PCSX2 set up for ps2_run.py
   and a quiet desktop during PS2 audio passes (endpoint loopback on Win10 19045).
2. (optional N5/M7) Add GLSL shaders for hot VU1 microprograms or begin M7 (Emscripten/WASM build, multiplayer, alt backends).

## Open Notes
- Revisit with the oracle (`ps2-decomp/ps2tr/` / PCSX2) if any subtle race camera or rendering parity diffs appear in playtesting.
