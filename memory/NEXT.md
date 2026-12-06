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

## Last Step (iter 120)
Wired `.FLM` `MGAV` stereo PS2 SPU2 ADPCM audio into `miniaudio` during `host_play_flm` playback and fixed `VAGM` stream rate against `MODULES/AUDIO.IRX` ground truth (`0x7e7c`, `0x81ec` -> 22,050 Hz stereo `2 * 0x2fc0` B):
- Added `MGAV` chunk span tracking + stereo VAG decoder in `include/rr/engine/flm_demux.hpp` (`rr_flm_demux` verifies `EAGAMES.FLM`: `5` chunks, `106,960` stereo frames = `4.85s` @ `22,050 Hz`, `peak_l=32480`, `peak_r=32371`, `stereo_diff=106099`), `g_flm_ring` + 22,050 Hz `g_music_ring` / stereo `VAGM-A` in `src/game/overrides/audio_iop_host.c`, and progressive `MGAV` streaming + 29.97 fps pacing in `tests/rr_game.cpp`.
- **13/13 ctest** pass, **469 stubs**; verified in `rr_game.exe` (`RR_PLAY_MOVIES=1`, `RR_MAX_FRAMES=320`, 0 faults): `EAGAMES.FLM` (`145`f, `mgav=5/5`, `106,960`f, `pcm_out=16,800`) + `INTRO.FLM` (`1,492`f, `mgav=52/52`, `1,112,384`f, `pcm_out=150,720`) -> Main Menu (`FE2.TRK` `music=10/213920f`, `271,754` tris).

## Next
0. Fix dropped IPU loadscreen quad draw in `frontend_show_loadscreen` (`func_00183440`) and restore `SPLASH1.LSC` in `frontend_play_intro_movies` so the real game reaches Main Menu and SE1 race displaying full `SPLASH1.LSC` / `FE.LSC` / `SE1.LSC` artwork.
1. (optional N5/M7) Add GLSL shaders for hot VU1 microprograms or begin M7 (Emscripten/WASM build, multiplayer, alt backends).

## Open Notes
- Iter 87 finding: `FE.LSC` decodes fine (`896/896 mbs`), but `frontend_show_loadscreen` frame 10 only emitted 2 untextured tris (likely dropped textured-quad draw consuming `GP32(0x142c)` in `func_00183440` decomp).
- Revisit with the oracle (`ps2-decomp/ps2tr/` / PCSX2) if any subtle race camera or rendering parity diffs appear in playtesting.
