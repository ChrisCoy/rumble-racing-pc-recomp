# NEXT (keep under ~80 lines: overwrite State / Last Step each iter; history lives in memory/journal.md and memory/archive/)

**Phase:** N5 — Playable (N1–N4 complete; see `memory/archive/NEXT-2026-12-06-n1-n3-history.md` for N1–N3 bring-up log, `memory/archive/NEXT-2026-12-05-m3-scaffold.md` for old M3 scaffold).
**Mode:** UNATTENDED via `tools/agent_loop/run.py` / `run_gemini.py`. Each iteration: one item from "Next", re-run `rr_game.exe`, update State / Last Step + Next here.

## Direction (decided 2026-12-05)
Run the REAL game (`game_main` -> `engine_init` -> `game_main_loop`) natively in `build-32` on the `rr_compat` identity arena, rendering through the high-level GS backend (`src/game/overrides/gs_ot_kick.c`, `vu1_exec.c`, `gs_load_image.c`, `ipu_decode_image.c` -> `src/platform/`).
Progress = how far the real game gets and what it draws/plays itself. Do NOT extend frozen test scaffolding (`rr_legacy_exp --race/--view`, CSV replay, auto-steer, viewer feeds).

## Current State
- **Build (`build-32`, i686 llvm-mingw, `RelWithDebInfo` `-O2` + `-fwrapv` on `rr_game_legacy` + `-O3 -msse2 -mfpmath=sse` on 4 hot overrides):** 1,478 legacy sources compile, **473 stubs**, **12/12 ctest**.
  - After changing `legacy_sources32.txt` or `legacy_exclude.txt`, regenerate link support: `RR_NM=<CMAKE_NM> RR_SYM_PREFIX=_ python tools/gen_link_support.py build-32/librr_game_legacy.a src/game/generated32`.
- **Real game status:** Full boot -> memcard screen -> Main Menu (IPU artwork + text + VU1 rings + UI SFX + `FE2.TRK` music) -> 1P/2P Car Select showroom -> Track Select (SE1 + urban canal verified) -> 1P & 2P Split-Screen 3D race (textured track/cars, HUD, minimap, tachometer, 8-car engine RPM + 3D SFX + `VAGM` music, Pause + Quit -> Main Menu) with **0 faults**.
- **Headless `rr_game.exe` recipes** (always pass `RR_MC_DIR=D:\projetos\rumble-racing-recomp\local\memcard_empty` for unlocked cars; `RR_NO_AUDIO=1 RR_STUB_QUIET=1` for fast headless checks):
  - **1P SE1 race:** `RR_DISC_DIR=D:\projetos\rumble-racing-recomp\ps2gamefiles\extracted` `RR_MAX_FRAMES=820` `RR_INPUT_SCRIPT="120:cross,260:cross,320:cross,380:cross,520:left,550:left,580:left,620:cross,680:cross,740:cross"`
  - **2P Split-Screen SE1:** `120:cross,260:cross,360:down,400:cross,460:cross` then P1/P2 (`p2:` prefix) `left` + `cross` at `540..660`.
  - Address resolution: `python tools/resolve_addrs.py build-32/rr_game.exe <log>` (needs `llvm-nm` on PATH).

## Last Step (iter 113)
Profiled `gs_ot_kick` vs legacy C (`RR_PROFILE=1`: `kick=12.9-14.3 ms/f`, legacy C = `0.5 ms/f` -> 97% of frame time is VU1/GS) and rewrote `src/game/overrides/vu1_exec.c` as a **pre-decoded SSE2 VU1 interpreter** (`Vu1Op[2048]` decoded on VIF `MPG`, 4-wide SSE2 vector ops with branchless `dest_mask[16]`, hardware SSE2 FTZ+DAZ, lazy `macf`/`stat` materialization since `SLUS_201.74` microcode has `reads_stat=0, reads_mac=3`) + optimized `src/game/overrides/gs_ot_kick.c` (cached GS draw state `gsc`, removed unused 64 MB `rr_gs_verts[]` copy, fast-path `V*-32` `vu1_unpack`, guarded trace stats) + `-O3 -msse2 -mfpmath=sse` on the 4 hot overrides.
- **Measured result:** **1P SE1 race reached 60+ FPS** (`27.6 -> 13.4-14.8 ms/f`, ~2.0x faster; Car Select `32.0 -> 12.1-14.0 ms/f`, ~2.4x faster; 2P Split-Screen SE1 `48.7 -> 28.7-30.1 ms/f`, 960-frame 2P run `20s -> 14s`), 0 faults, visually verified crisp (`rr_iter31_sse_1p.png` 860f / 6.70M tris; `rr_iter31_sse_2p.png` 960f / 10.60M tris), 12/12 ctest.

## Next
0. Push the real game to complete a full SE1 lap / cross the finish line (`race_on_car_finish` -> `D_001F21E4=13` -> `race_finalize_standings` -> `frontend_screen_race_results`) and reach the **post-race results screen**, fixing any fault, stub, or rendering gap along the way.
1. (cosmetic, large) MPEG-2 decoder for `.FLM` intro movies (see iter 86 demux notes in `memory/journal.md`).

## Open Notes
- Iter 87 finding: `FE.LSC` decodes fine (`896/896 mbs`), but `frontend_show_loadscreen` frame 10 only emitted 2 untextured tris (likely dropped textured-quad draw consuming `GP32(0x142c)` in `func_00183440` decomp).
- Revisit with the oracle (`ps2-decomp/ps2tr/` / PCSX2) once full race + results loop works: chase cam distance, mirror cam, and any physics/rendering parity diffs.
