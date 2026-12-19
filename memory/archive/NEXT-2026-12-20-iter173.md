# NEXT (keep < ~80 lines: overwrite State / Last Step each iter; history in memory/journal.md and memory/archive/)

**Phase:** N5 — Playable (N1–N4 complete). Verbatim pre-compaction: `memory/archive/NEXT-2026-12-19-iter156.md` (older `NEXT-*` in same dir).
**Mode:** UNATTENDED via `tools/agent_loop/run.py` / `run_gemini.py`: one "Next" item per iteration, re-run `rr_game.exe`, update State / Last Step + Next. Queues: `memory/MEMDIFF.md` (memdiff), `memory/PARITY.md` (parity).

## Direction (2026-12-05)
Run the REAL game (`game_main` -> `engine_init` -> `game_main_loop`) natively in `build-32` on the `rr_compat` identity arena, rendering via the GS backend (`gs_ot_kick.c`, `vu1_exec.c`, `gs_load_image.c`, `ipu_decode_image.c` -> `src/platform/`). Do NOT extend frozen scaffolding (`rr_legacy_exp --race/--view`, CSV replay, auto-steer, viewer feeds).

## Current State
- **Build (`build-32`, i686 llvm-mingw, `RelWithDebInfo -O2`, `-fwrapv -frounding-math` on `rr_game_legacy`, `-O3 -msse2 -mfpmath=sse` on 4 hot overrides):** 1,481 legacy sources, **463 stubs**, **13/13 ctest**. After changing `legacy_sources32.txt`/`legacy_exclude.txt`: `RR_NM=<CMAKE_NM> RR_SYM_PREFIX=_ python tools/gen_link_support.py build-32/librr_game_legacy.a src/game/generated32`.
- **Real game:** boot -> memcard -> EAGAMES/INTRO.FLM -> Main Menu -> Car/Track Select -> 1P/2P race (HUD, audio, pause/quit, replay) -> finish -> results -> save/reload -> RACE SELECTION, **0 faults**; windowed 1P ~60 FPS (VU1 AOT).
- **Headless recipes** (always `RR_MC_DIR=D:\projetos\rumble-racing-recomp\local\memcard_empty`, `RR_DISC_DIR=D:\projetos\rumble-racing-recomp\ps2gamefiles\extracted`; fast: `RR_NO_AUDIO=1 RR_STUB_QUIET=1`):
  - **1P SE1:** `RR_SCENARIO=tools/parity/scenarios/race_1p.scn RR_PARITY_OUT=<dir> RR_MC_DIR=...\local\parity\memcard` (the old 820-frame `RR_INPUT_SCRIPT` with 3x `left` now stops on a LOCKED car at Car Select, 2026-12-19).
  - **2P SE1:** `120:cross,260:cross,360:down,400:cross,460:cross` then P1/P2 (`p2:` prefix) `left` + `cross` at `540..660`.
  - Fault addrs: `python tools/resolve_addrs.py build-32/rr_game.exe <log>` (`llvm-nm` on PATH).

## Last Step (2026-12-17..19, memdiff #112–#155)
- race_ai_08 drift chase: add/sub mask fixes (fx_emitter, car_collide_resolve, actor_traffic_update, ai_update_car_steering, phys_ray_intersect_box, phys_body_integrate_forces, fx_ribbon #140, ai_vehicle_follow_path #141, ai_path_init_segment #147), vrsqrt chop (#128), race_update_cars vmulx chop (#150).
- #151–#155: car-7 vel z 0xE99C28 / actor 0x953760 lead; native == ps2tr for f3799 car update (#154); PS2 r08_af/ag hold car-7 frozen while native + PS2 r08_ad move (#155) -> PS2 captures disagree, not a native bug. See `memory/MEMDIFF.md`.
- Open (#10–#111 era): counters + field latch off by 14-vsync shorter native load; menu_extras ulp drift from demo car spawn f3963 (#79).

## Next
-1. **PS2-reference checks for power-up/shadow fixes (native-only verified):** record PS2 refs (retail `tools/parity/run.py` and/or `SLUS_201.74.modded` via `tools/sandbox/run_ab.py`) and compare:
   (a) race-intro camera orbit (new scn: burst every frame from `SCREEN_PTR==0` ~240 frames) -> car/AI shadows, no flicker on 64/128/256-row LOD switches;
   (b) prop/breakable shadows close-up (sandbox Zone E pins / eggs) -> subtract 0x62 + CLAMP;
   (c) thrown power-up can in flight (Bad Gas/Freeze/Oil) + debuff smoke/ice on hit car;
   (d) power-up roll distribution from cubes (RNG seeded from COP0 Count, was 0 -> always Bad Gas).
0. **Sandbox A/B queue** (`local/sandbox/runs/full1/ab_report.md`; `python tools/sandbox/run_ab.py --shots` ≈20 min with PCSX2 + quiet desktop, or `--side native --category X` + `--compare-only`):
   (a) Audio: engine near-silent natively while Trainer pauses sim (`ui_trainer_menu_nav_and_suppress`) -> engine voices must hold when `buf+0xA40` stops updating;
   (b) Video: Trainer overlay half height natively (x ok): field/frame `y_scale` for mod's `prim_set_viewport` (pause menu fixed via XYOFFSET; recheck);
   (c) `prop_stunt_time_bonuses` / `prop_destructible_bowling_alley`: 51 actors PS2 vs 53 native;
   (e) `prop_golden_easter_eggs` / `ui_proximity_tooltip_render` screenshot MAD slightly over;
   (f) `ui_exit_to_main_menu_and_reenter` native fault (14-car award overflow, lessons): pace CROSS taps, or host guard on car-name index;
   (g) Collision audio (`coll_ab3`, telemetry 7/7): crashes 3-5 dB quieter natively, 250 Hz–4 kHz 4-13 dB weaker -> AUDIO.IRX op-0x1A strength->volume map (Ghidra) + real 0x03/0x1C gains (not 0.45/0.20/0.12 guesses).
   SHAPE-only rows: check spectrogram first (trajectory timing). ((d) ai_throw_bad_gas_and_freeze fixed.)
1. **Follow-ups:** (a) ctest booting to a 3D scene with `RR_VU1_VERIFY=1` failing on any `[vu1-verify] MISMATCH` (needs disc); (b) rare 35-50 ms hitches in windowed race (suspect sync CD streaming) — `RR_SAMPLE_PROF`; (c) wall-contact dust/tire smoke lighter/shorter than PS2; (d) PS2 speed blur (FB feedback TBP0=0x0700) skipped by native present.
2. **Parity loop:** `python tools/agent_loop/run.py --profile parity --total-budget 10`; queue `memory/PARITY.md` (title logo zoom + missing copyright; title->menu 34 frames early; menu music brighter/louder); `tools/parity/README.md`; needs PCSX2 + quiet desktop for audio.
3. (optional N5/M7) GLSL shaders for hot VU1 microprograms, or M7 (Emscripten/WASM, multiplayer, alt backends).

## Open Notes
- Revisit with the oracle (`ps2-decomp/ps2tr/`, PCSX2, `tools/memdiff`) for subtle camera/rendering/physics parity diffs (race_1p car settle offset still open; MXCSR ruled out). race_ai_08 drift queue continues in `memory/MEMDIFF.md`.
