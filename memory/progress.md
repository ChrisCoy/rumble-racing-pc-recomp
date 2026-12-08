# Progress Checklist (source of truth for phase status)

Mark `[x]` when done and validated; add the date/commit in parentheses. Details of each phase: `docs/MIGRATION_PLAN.md` Section 4.
Per-iteration history lives in `memory/journal.md` (archived checklist log: `memory/archive/progress-2026-12-06-log.md`).

## Revised roadmap (2026-12-05): real game + GS backend — see docs/MIGRATION_PLAN.md Section 4a
- [x] **N1 — Real boot:** `game_main` -> `engine_init` -> `game_main_loop` runs natively (`rr_game`, `build-32`, 1,478 legacy sources, 469 stubs, 12/12 ctest) (2026-12-05/06).
- [x] **N2 — SDK boundary:** Host CD streaming (`cdrom_host.c` + `gs_swap_buffers` poll), COP0 clock, pad input (`RR_INPUT_SCRIPT` + Raylib), memcard directory backend (`mc_host.c` + 37 real `memcard` files), IOP audio boundary (`audio_iop_host.c`) -> game runs full frontend & race loops (2026-12-06).
- [x] **N3 — GS backend v1:** DMA-kick walker (`gs_ot_kick.c`), GIF PACKED/REGLIST/IMAGE, dual GS contexts, 4 MB GS VRAM + `txf` / `PSMT4/4HL/4HH/8` CLUT decoding (`gs_load_image.c`), Z-buffer, alpha/FIX blending, `FBMSK`/`FBW`/`SCISSOR_1/2`, IPU IDEC (`ipu_decode_image.c` + `ipu_image_free.c`) -> 2D menus, fonts, IPU artwork, HUD, minimap, tachometer render cleanly (2026-12-06).
- [x] **N4 — VIF1 + native VU1 interpreter:** VIF1 `UNPACK`/`STMASK`/`STROW`/`STCOL`/`BASE`/`OFFSET`/`MPG`/`MSCAL`/`MSCNT` + pre-decoded SSE2 VU1 interpreter (`vu1_exec.c`) -> 3D Car Select showroom, SE1 + urban canal tracks, and 1P/2P Split-Screen races render at 60+ FPS (1P) / ~30 ms/f (2P) (2026-12-06).
- [x] **N5 — Playable:**
  - [x] Real pad driving + 3-2-1-GO countdown + Pause/Quit -> Main Menu lifecycle + 2P Split-Screen (2026-12-06)
  - [x] Audio: 77 real EE `engine/audio/*.c` + host VAG ADPCM SFX, 3D SFX/channels, 8-car engine RPM loops, streaming stereo `VAGM` music & `VAGB` speech via miniaudio (2026-12-06)
  - [x] Real-time performance: 1P SE1 60+ FPS (`13.4-14.8 ms/f`) via SSE2 VU1 + cached GS state + `-O3` hot overrides + `-O2` `RelWithDebInfo` build (2026-12-06)
  - [x] VU1 microcode AOT translation (`tools/gen_vu1_rec.py`, verified vs interpreter): after the clipper/culling fixes the kick had grown to 20-31 ms/f (30/20 FPS windowed); now VU1 ~2 ms/f, kick ~7 ms/f, windowed 1P race 60 FPS (2026-12-07)
  - [x] Wall contact physics matches PCSX2 (VU0 vf20..vf27 hand-off) + GS alpha test/AFAIL (2026-12-07)
  - [x] Full race finish -> post-race results screens (`race_on_car_finish` -> in-race Race Results -> `PLAYER STATISTICS` -> `TRACK RECORDS`, 0 faults, icon/glyph rendering fixed) (2026-12-06)
  - [x] Championship / save-game round-trip verification in real loop (`TRACK RECORDS` -> save `BASLUS-20174RUMRAC` 9,540 B + icons -> `RACE SELECTION` -> auto-reload verified) (2026-12-06)
  - [x] `.FLM` MPEG-2 intro movie video + stereo `MGAV` audio (`libmpeg2` behind `rr::platform::Mpeg2Decoder`, 22,050 Hz stereo VAG stream in `audio_iop_host.c`, `mpeg_host.c` + `frontend_play_intro_movies.c`, `EAGAMES.FLM` & `INTRO.FLM` verified in `rr_game.exe`) (2026-12-06)
  - [x] Oracle parity pass (`tools/oracle_parity.py` + `rr_oracle_parity` ctest vs `ps2tr/r5900.py` on retail `SLUS_201.74`: `phys_body_step_velocity` 2 ULP, `track_query_ground` 1 ULP, `cam_chase_eval_matrix` 1 ULP, `car_attach_mesh_update` 0 ULP) (2026-12-06)
  - [x] Parity pipeline native vs PCSX2 (`tools/parity/`: scenarios, video SSIM, audio pitch/dropout/level, timing; `agent_loop --profile parity`, queue `memory/PARITY.md`) (2026-12-06)
  - [x] Sandbox/trainer + AI-driver mods ported (`src/mods/`, `RR_MOD`) and the decomp's 54-test A/B suite run PCSX2 vs native with per-test audio (`tools/sandbox/run_ab.py`; first run 46 PASS / 6 FAIL / 3 INVALID / 1 ERROR) (2026-12-08)
  - [x] Sandbox collision tests (walls / car vs car / objects, impact audio windows, SFX request sniffing) — 7/7 telemetry PASS vs PCSX2
  - [ ] Sandbox A/B clean: `python tools/sandbox/run_ab.py --shots` all PASS + audio ok
  - [ ] Parity queue empty: `python tools/parity/run.py --all` clean

*(M-phases below: earlier native foundation / frozen M3 scaffold pieces.)*

## M0 — Platform Foundation
- [x] Raylib (`RR_VIDEO_BACKEND=RAYLIB`), miniaudio (`third_party/miniaudio/`), native FS/time, opaque `include/rr/platform/*.h`, base GLSL shader (2026-12-04/05).

## M1 — Asset pipeline & 3D viewer (native C++20)
- [x] 4CC chunk/LZ parser (`rr::engine::parse_chunk_file`), `txf` decoder, `obf` & `o3d`/`o3da` parsers, `--viewer` free-fly + `--screenshot` verified on `SE1.TRK` + car (2026-12-05).

## M3 — Identity arena & legacy bring-up
- [x] `rr_compat` identity arena (`0x00100000..0x02000000`), ELF loader, `rr_fn` table, `legacy_prep.py` + `gen_link_support.py`, `rr_legacy_boot` / `rr_legacy_track` / `rr_legacy_autosteer` ctests (2026-12-05; `--race/--view` frozen as debugging aids).

## M2 / M4 / M5 / M6 — Superseded by N2–N5 (real game path)
- Tracked under N2–N5 above; native C++ refactors follow Strangler Fig after N5 parity.

## M7 — Web/WASM, multiplayer, alt backends
- [ ] Emscripten build, netcode (lockstep/rollback), optional SDL3 backend.
