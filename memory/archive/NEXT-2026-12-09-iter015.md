# NEXT (keep < ~80 lines: overwrite State / Last Step each iter; history in memory/journal.md and memory/archive/)

**Phase:** N5 — Playable (N1–N4 complete). Archives: `memory/archive/NEXT-2026-12-08-iter002.md` (pre-compaction full text incl. 2026-12-07 b slice), `NEXT-2026-12-06-n1-n3-history.md`, `NEXT-2026-12-05-m3-scaffold.md`.
**Mode:** UNATTENDED via `tools/agent_loop/run.py` / `run_gemini.py`: one item from "Next" per iteration, re-run `rr_game.exe`, update State / Last Step + Next.

## Direction (decided 2026-12-05)
Run the REAL game (`game_main` -> `engine_init` -> `game_main_loop`) natively in `build-32` on the `rr_compat` identity arena, rendering via the high-level GS backend (`src/game/overrides/gs_ot_kick.c`, `vu1_exec.c`, `gs_load_image.c`, `ipu_decode_image.c` -> `src/platform/`).
Progress = how far the real game gets and what it draws/plays. Do NOT extend frozen scaffolding (`rr_legacy_exp --race/--view`, CSV replay, auto-steer, viewer feeds).

## Current State
- **Build (`build-32`, i686 llvm-mingw, `RelWithDebInfo` `-O2`, `-fwrapv` on `rr_game_legacy`, `-O3 -msse2 -mfpmath=sse` on 4 hot overrides):** 1,481 legacy sources, **463 stubs**, **13/13 ctest**.
  After changing `legacy_sources32.txt` / `legacy_exclude.txt`: `RR_NM=<CMAKE_NM> RR_SYM_PREFIX=_ python tools/gen_link_support.py build-32/librr_game_legacy.a src/game/generated32`.
- **Real game:** boot -> memcard -> EAGAMES/INTRO.FLM -> Main Menu -> Car Select -> Track Select -> 1P/2P race (HUD, audio, pause/quit, replay) -> finish -> results -> save/reload -> RACE SELECTION, **0 faults**; windowed 1P race ~60 FPS (VU1 AOT).
- **Headless recipes** (always `RR_MC_DIR=D:\projetos\rumble-racing-recomp\local\memcard_empty`; `RR_NO_AUDIO=1 RR_STUB_QUIET=1` for fast checks; `RR_DISC_DIR=D:\projetos\rumble-racing-recomp\ps2gamefiles\extracted`):
  - **1P SE1:** `RR_MAX_FRAMES=820` `RR_INPUT_SCRIPT="120:cross,260:cross,320:cross,380:cross,520:left,550:left,580:left,620:cross,680:cross,740:cross"`
  - **2P SE1:** `120:cross,260:cross,360:down,400:cross,460:cross` then P1/P2 (`p2:` prefix) `left` + `cross` at `540..660`.
  - Resolve fault addrs: `python tools/resolve_addrs.py build-32/rr_game.exe <log>` (needs `llvm-nm` on PATH).

## Last Step (2026-12-08 — sandbox/trainer + AI-driver mods ported, 56-test A/B suite with audio; all uncommitted)
- **Mods (`src/mods/`, `RR_MOD=sandbox,ai_driver`, inert by default):** decomp `debug_sandbox` (7 JAL hooks -> linker `--wrap`s, `CMakeLists.txt` `RR_MOD_WRAPS`) + `__wrap_ai_update_car_throttle_steer`. Control server `tests/rr_ctl_server.cpp` (`RR_CTL_PORT`: r/w/pad/sym/frame/shot/quit) = PCSX2 DebugServer stand-in.
- **A/B suite `tools/sandbox/run_ab.py`** (+ `sessions.py`, `test_ai_driver.py`, README): decomp's 54 tests + 2 ai_driver, PCSX2 (retail + `ps2-decomp/work/SLUS_201.74.modded`) vs native; telemetry + shots + per-test audio. First run `local/sandbox/runs/full1`: telemetry **46 PASS / 6 FAIL / 3 INVALID / 1 ERROR**; audio **39 ok / 16 mismatch** (levels within ±3 dB; rest SHAPE on reload/free-drive + 1 real DROPOUT).
- **Fixes:** GS untextured prims no longer doubled (TME=0) + PRIM.IIP=0 flat shading; NULL low-RAM reads (`gfx_plate_blit_string`, `frontend_screen_trophy_award`); `strcpy`/`strcat` `--wrap` (`ps2_low_ram_str.c`).
- 13/13 ctest, title_attract 24/24, wall_hit 40/40.

## Next
-1. **PS2-reference checks for the 2026-12-08 power-up/shadow fixes (native side only verified so far):** record original-PS2 refs
   (retail in PCSX2 via `tools/parity/run.py`, and/or `SLUS_201.74.modded` via `tools/sandbox/run_ab.py`) and compare:
   (a) race-intro camera orbit (new scenario: burst every frame from `SCREEN_PTR==0` for ~240 frames) -> car/AI shadows must match
       after the dyn-shadow mask 1:1 y_scale fix (no flicker on 64/128/256-row LOD switches);
   (b) prop/breakable projected shadows close-up (sandbox: park next to Zone E pins / eggs) -> subtract blend 0x62 + CLAMP;
   (c) thrown power-up can visible in flight (Bad Gas/Freeze/Oil) + debuff smoke/ice particles on the hit car;
   (d) power-up roll distribution from cubes (RNG now seeded from COP0 Count, was constant 0 -> always Bad Gas).
0. **Sandbox A/B queue** (`local/sandbox/runs/full1/ab_report.md`; rerun `python tools/sandbox/run_ab.py --shots` ≈20 min with PCSX2 + quiet desktop, or `--side native --category X` + `--compare-only`):
   (a) Audio: engine near-silent natively while Trainer pauses sim (`ui_trainer_menu_nav_and_suppress`) -> `audio_iop_host.c` engine voices must hold when `buf+0xA40` stops updating;
   (b) Video: Trainer overlay at half height natively (x ok): 2D field/frame `y_scale` choice in `gs_ot_kick.c` for the mod's `prim_set_viewport`;
   (c) `prop_stunt_time_bonuses` / `prop_destructible_bowling_alley`: 51 actors PS2 vs 53 native;
   (d) ~~`ai_throw_bad_gas_and_freeze` ai_hit_or_slowed differs~~ FIXED 2026-12-08 (projectile callbacks func_001470F0/00147140 were no-op stubs);
   (e) `prop_golden_easter_eggs` / `ui_proximity_tooltip_render` screenshot MAD slightly over;
   (f) `ui_exit_to_main_menu_and_reenter` native fault (14-car award overflow, see lessons): pace test CROSS taps by frames, or host guard on car-name table index;
   (g) Collision audio (`--category collision`, run `coll_ab3`, telemetry 7/7 PASS, identical sfx requests): crashes 3-5 dB quieter natively, 250 Hz–4 kHz 4-13 dB weaker. Op 0x1A strength*16 -> `audio_iop_host.c` divides by 16, clamps 1.0, x0.20 (one flat level; raw 0 -> 0.5 not silent). Find AUDIO.IRX op-0x1A strength->volume map (Ghidra) + real 0x03/0x1C gains instead of 0.45/0.20/0.12 guesses. Walls send no sfx request on either side: diff is engine sound (mids weaker natively pre-hit).
   SHAPE-only rows: check spectrogram first (trajectory timing).
1. **Follow-ups (2026-12-07 b):** (a) ctest booting to a 3D scene with `RR_VU1_VERIFY=1` failing on any `[vu1-verify] MISMATCH` (needs disc); (b) rare 35-50 ms hitches in windowed race (suspect sync CD streaming) — `RR_SAMPLE_PROF`; (c) wall-contact dust/tire smoke lighter/shorter than PS2 (particle intensity); (d) PS2 speed blur (framebuffer feedback TBP0=0x0700) skipped by native present.
2. **Parity loop:** `python tools/agent_loop/run.py --profile parity --total-budget 10`; queue/findings `memory/PARITY.md` (title logo zoom + missing copyright; title->menu 34 frames early; menu music brighter/louder); tools `tools/parity/README.md`; needs PCSX2 + quiet desktop for PS2 audio passes.
3. (optional N5/M7) GLSL shaders for hot VU1 microprograms, or M7 (Emscripten/WASM, multiplayer, alt backends).

## Open Notes
- Revisit with the oracle (`ps2-decomp/ps2tr/` / PCSX2) for subtle camera/rendering parity diffs.
