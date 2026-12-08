# NEXT (keep under ~80 lines: overwrite State / Last Step each iter; history lives in memory/journal.md and memory/archive/)

**Phase:** N5 — Playable (N1–N4 complete; see `memory/archive/NEXT-2026-12-06-n1-n3-history.md` for N1–N3 bring-up log, `memory/archive/NEXT-2026-12-05-m3-scaffold.md` for old M3 scaffold).
**Mode:** UNATTENDED via `tools/agent_loop/run.py` / `run_gemini.py`. Each iteration: one item from "Next", re-run `rr_game.exe`, update State / Last Step + Next here.

## Direction (decided 2026-12-05)
Run the REAL game (`game_main` -> `engine_init` -> `game_main_loop`) natively in `build-32` on the `rr_compat` identity arena, rendering through the high-level GS backend (`src/game/overrides/gs_ot_kick.c`, `vu1_exec.c`, `gs_load_image.c`, `ipu_decode_image.c` -> `src/platform/`).
Progress = how far the real game gets and what it draws/plays itself. Do NOT extend frozen test scaffolding (`rr_legacy_exp --race/--view`, CSV replay, auto-steer, viewer feeds).

## Current State
- **Build (`build-32`, i686 llvm-mingw, `RelWithDebInfo` `-O2` + `-fwrapv` on `rr_game_legacy` + `-O3 -msse2 -mfpmath=sse` on 4 hot overrides):** 1,481 legacy sources compile, **463 stubs**, **13/13 ctest**.
  - After changing `legacy_sources32.txt` or `legacy_exclude.txt`, regenerate link support: `RR_NM=<CMAKE_NM> RR_SYM_PREFIX=_ python tools/gen_link_support.py build-32/librr_game_legacy.a src/game/generated32`.
- **Real game status:** Full boot -> memcard auto-load/create -> `EAGAMES.FLM` + `INTRO.FLM` (MPEG-2 video + 22,050 Hz stereo `MGAV` audio via `miniaudio`) -> Main Menu (IPU artwork + text + VU1 rings + UI SFX + 22,050 Hz `FE2.TRK` music) -> 1P/2P Car Select showroom -> Track Select (SE1 + urban canal verified) -> 1P & 2P Split-Screen 3D race (textured track/cars, HUD, minimap, tachometer, 8-car engine RPM + 3D SFX + `VAGM` music, Pause + Quit -> Main Menu, Show Replay) -> Race Finish (`race_on_car_finish` -> `D_001F21E4=13` -> in-race "Race Results for True Grits" -> `Exit Race` -> `race_finalize_standings` -> `PLAYER STATISTICS` -> `TRACK RECORDS` -> "Would you like to save current game status?" -> `BASLUS-20174RUMRAC` save/reload round-trip -> `RACE SELECTION`) with **0 faults**.
- **Headless `rr_game.exe` recipes** (always pass `RR_MC_DIR=D:\projetos\rumble-racing-recomp\local\memcard_empty` for unlocked cars; `RR_NO_AUDIO=1 RR_STUB_QUIET=1` for fast headless checks):
  - **1P SE1 race:** `RR_DISC_DIR=D:\projetos\rumble-racing-recomp\ps2gamefiles\extracted` `RR_MAX_FRAMES=820` `RR_INPUT_SCRIPT="120:cross,260:cross,320:cross,380:cross,520:left,550:left,580:left,620:cross,680:cross,740:cross"`
  - **2P Split-Screen SE1:** `120:cross,260:cross,360:down,400:cross,460:cross` then P1/P2 (`p2:` prefix) `left` + `cross` at `540..660`.
  - Address resolution: `python tools/resolve_addrs.py build-32/rr_game.exe <log>` (needs `llvm-nm` on PATH).

## Last Step (2026-12-08 — sandbox/trainer mod + AI-driver mod ported, 56-test A/B suite with audio)
- **Mods (`src/mods/`, `RR_MOD=sandbox,ai_driver`, inert by default):** decomp `debug_sandbox` (7 JAL hooks -> linker
  `--wrap`s in `CMakeLists.txt` `RR_MOD_WRAPS`) and the campaign.py `--ai-driver` stub as `__wrap_ai_update_car_throttle_steer`.
  Control server `tests/rr_ctl_server.cpp` (`RR_CTL_PORT`: r/w/pad/sym/frame/shot/quit) = PCSX2 DebugServer stand-in.
- **A/B suite `tools/sandbox/run_ab.py` (+ `sessions.py`, `test_ai_driver.py`, README):** the decomp's 54 tests unchanged +
  2 ai_driver tests, PCSX2 (retail + mod, `ps2-decomp/work/SLUS_201.74.modded`) vs native, telemetry + shots + per-test
  audio (rr_loopback vs RR_AUDIO_DUMP, PS2 CD-load silence stripped, reload gaps paired).
  First run `local/sandbox/runs/full1`: telemetry **46 PASS / 6 FAIL / 3 INVALID / 1 ERROR**; audio **39 ok / 16 mismatch**
  (all levels within +-3 dB; remaining flags are SHAPE on reload/free-driving tests + 1 real DROPOUT).
- **Fixes found by it:** GS untextured prims no longer doubled (TME=0 RGB as-is) + PRIM.IIP=0 flat shading (`gs_ot_kick.c`);
  NULL low-RAM reads/writes: `gfx_plate_blit_string` glyph, `frontend_screen_trophy_award` msg ptr (`legacy_common.fix_null_low_reads`),
  `strcpy`/`strcat` `--wrap` (`src/game/overrides/ps2_low_ram_str.c`, src/dst < 64 KB = EE low RAM).
- 13/13 ctest, title_attract 24/24, wall_hit 40/40. All uncommitted.

## Last Step (2026-12-07 b — wall bounce, alpha test, 60 FPS via VU1 AOT translation)
User report: car bounces wildly on wall contact, FPS unstable (~20-30), alpha props opaque / erase what's behind, trees wrong.
- **Wall bounce (fixed, PCSX2-verified):** hidden VU0 contract — `track_collide_obb_terrain` leaves the 8 box corners in
  vf20..vf27 (`lqc2`) for `phys_solve_wall_contacts` (`sqc2` into its frame +208). `_vu_qw_filter` in
  `tools/legacy_common.py` stripped both -> garbage corners -> huge impulses. Now emulated via `rr_vu0_vf[32][4]`
  (`rr_compat.cpp`). Found with `tools/oracle_lockstep.py` (+ `RR_ORACLE_DUMP`/`RR_ORACLE_REPLAY` in `tests/rr_game.cpp`).
  `wall_hit` scenario: native vs PS2 car pos within 0.02 for 400 frames, max speed 7 (was 15.8).
- **Alpha (fixed):** GS TEST (ATE/ATST/AREF/AFAIL) now honoured: `rr_gs_tri_atest` in `gs_ot_kick.c`, shader
  `alphaMode/alphaRef/alphaInvert` + colour mask in `video_raylib.cpp`, pass + AFAIL pass in `tests/rr_game.cpp`.
  Race uses GEQUAL 0x80 FB_ONLY on ~9k tris/frame (translucent texels no longer write Z). Trees/fences/banners match PS2.
- **FPS (fixed):** VU1 interpreter was 18-21 ms of a ~25 ms frame (~1M instr pairs/frame, flat dispatch profile).
  `tools/gen_vu1_rec.py` translates the microcode (from the user's ELF, BYOD, into `build-32/generated_vu1/`) into C that
  reuses the interpreter's always-inline `vu1_decode_one`/`vu1_exec_pair` with literal words (switches fold away), static
  delay-slot/E-bit control flow, lazy MAC pipeline/Q delay. VU1 17 -> ~2 ms/f, kick 25 -> 7 ms; windowed race 59.8-60 FPS.
  `RR_VU1_VERIFY=1` checks every run vs the interpreter (655k runs, 0 mismatches; mutation test detects a MAC-latency bug).
- 13/13 ctest. All uncommitted.

## Next
0. **Sandbox A/B queue (2026-12-08, `local/sandbox/runs/full1/ab_report.md`):** re-run with
   `python tools/sandbox/run_ab.py --shots` (≈20 min, PCSX2 + quiet desktop) or `--side native --category X` + `--compare-only`.
   (a) **Audio:** engine sound goes near-silent natively while the Trainer pauses the race sim (`ui_trainer_menu_nav_and_suppress`,
   PS2 keeps the voices at their last state) -> `audio_iop_host.c` engine voices must hold when `buf+0xA40` stops updating;
   (b) **Video:** Trainer overlay drawn at half height natively (box x 32..608 ok, y halved): 2D field/frame `y_scale`
   choice in `gs_ot_kick.c` for the mod's `prim_set_viewport`; (c) `prop_stunt_time_bonuses` / `prop_destructible_bowling_alley`:
   51 actors on PS2 vs 53 native at arena spawn; (d) `ai_throw_bad_gas_and_freeze` ai_hit_or_slowed differs;
   (e) `prop_golden_easter_eggs` / `ui_proximity_tooltip_render` screenshot MAD slightly over; (f) `ui_exit_to_main_menu_and_reenter`
   native fault: the sandbox's unlock mask 0x3FFF + an empty profile awards all 14 bonus cars, overflowing the ORIGINAL 14-slot
   award list (ctx+0xAC4) into the trophy screen's msg ptr/car id (ctx+0xAEC..0xAF8); the PS2 survives by reaching the save
   popup first (timing). Options: pace the test's CROSS taps by frames, or a host guard on the car-name table index.
   SHAPE-only rows: check the spectrogram first (trajectory timing).
   (g) **Collision audio** (`--category collision`, run `local/sandbox/runs/coll_ab3`: telemetry 7/7 PASS, the game queues
   IDENTICAL sound requests on both sides, `sfx_requests`): crash windows are 3-5 dB quieter natively and 250 Hz-4 kHz is
   4-13 dB weaker. Op 0x1A impact sounds carry strength*16 (`audio_cmd_update_3d_pos`: (scale*4096)>>8, seen 30..194);
   `audio_iop_host.c` divides by 16, clamps to 1.0 and x0.20, so every car crash plays at one quiet level, and raw 0
   (eggs' 0xE) becomes 0.5 instead of silent. Find AUDIO.IRX's op-0x1A strength->volume mapping (Ghidra) and the real
   0x03/0x1C gains instead of the 0.45/0.20/0.12 guesses. Walls send NO sfx request on either side: their difference is
   the engine sound (mids weaker natively before the hit too).
1. **Follow-ups from 2026-12-07 b:** (a) ctest that boots to a 3D scene with `RR_VU1_VERIFY=1` and fails on any
   `[vu1-verify] MISMATCH` (needs the disc, like the other disc tests); (b) rare 35-50 ms single-frame hitches in the
   windowed race (no texture uploads; suspect synchronous CD streaming) — profile with `RR_SAMPLE_PROF`;
   (c) wall-contact dust/tire smoke is lighter and shorter than on PS2 (particle intensity, not the alpha test);
   (d) PS2 has a speed blur (framebuffer feedback TBP0=0x0700) the native present skips.
2. **Parity loop (2026-12-06):** native vs PCSX2 video/audio/timing parity, unattended:
   `python tools/agent_loop/run.py --profile parity --total-budget 10`. Work queue + findings: `memory/PARITY.md`
   (top: title logo zoom + missing copyright; title->menu 34 frames early; menu music brighter/louder).
   Tools: `tools/parity/README.md` (`run.py <scn>` / `--all` / `--native-only`). Needs PCSX2 set up for ps2_run.py
   and a quiet desktop during PS2 audio passes (endpoint loopback on Win10 19045).
3. (optional N5/M7) Add GLSL shaders for hot VU1 microprograms or begin M7 (Emscripten/WASM build, multiplayer, alt backends).

## Open Notes
- Revisit with the oracle (`ps2-decomp/ps2tr/` / PCSX2) if any subtle race camera or rendering parity diffs appear in playtesting.
