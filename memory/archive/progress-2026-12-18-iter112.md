# Progress Checklist (source of truth for phase status)

Mark `[x]` when done and validated (date). Phase details: `docs/MIGRATION_PLAN.md` Section 4. Per-iteration history: `memory/journal.md`; archives in `memory/archive/` (verbatim pre-compaction: `progress-2026-12-16-iter083.md`, `progress-2026-12-13-iter045.md`, `progress-2026-12-12-iter022.md`, `progress-2026-12-09-iter001.md`, `progress-2026-12-09-iter015.md`, `progress-2026-12-08-iter002.md`, `progress-2026-12-06-log.md`).

## Roadmap (2026-12-05): real game + GS backend
- [x] **N1 — Real boot:** `game_main` -> `engine_init` -> `game_main_loop` native (`rr_game`, `build-32`) (2026-12-05/06).
- [x] **N2 — SDK boundary:** host CD streaming, COP0 clock, pad, memcard dir backend (`mc_host.c`), IOP audio boundary (`audio_iop_host.c`) (2026-12-06).
- [x] **N3 — GS backend v1:** DMA-kick walker, GIF PACKED/REGLIST/IMAGE, dual contexts, 4 MB VRAM + CLUT, Z, alpha/FIX, FBMSK/FBW/SCISSOR, IPU IDEC (2026-12-06).
- [x] **N4 — VIF1 + VU1:** UNPACK/STMASK/STROW/STCOL/BASE/OFFSET/MPG/MSCAL/MSCNT + SSE2 VU1 interpreter -> showroom, tracks, 1P/2P races (2026-12-06).
- [x] **N5 — Playable:**
  - [x] Pad driving, countdown, Pause/Quit, 2P split-screen (2026-12-06)
  - [x] Audio: 77 real EE audio C files + host VAG SFX, 3D, 8-car engines, `VAGM` music, `VAGB` speech (2026-12-06)
  - [x] 1P 60+ FPS (SSE2 VU1, cached GS state, `-O3` hot overrides) (2026-12-06)
  - [x] VU1 AOT translation (`tools/gen_vu1_rec.py`), windowed race 60 FPS (2026-12-07)
  - [x] Wall contact physics = PCSX2 (VU0 vf20..27 hand-off) + GS alpha test/AFAIL (2026-12-07)
  - [x] Race finish -> results -> save/reload round-trip, 0 faults (2026-12-06)
  - [x] `.FLM` MPEG-2 intro + `MGAV` audio (2026-12-06)
  - [x] Oracle parity pass (`tools/oracle_parity.py`, `rr_oracle_parity` ctest) (2026-12-06)
  - [x] Parity pipeline native vs PCSX2 (`tools/parity/`, queue `memory/PARITY.md`) (2026-12-06)
  - [x] Sandbox/trainer + AI-driver mods ported, 54-test A/B suite vs PCSX2 with audio (first run 46 PASS / 6 FAIL / 3 INVALID / 1 ERROR) (2026-12-08)
  - [x] Sandbox collision tests, 7/7 telemetry PASS vs PCSX2 (2026-12-08)
  - [x] Power-up/shadow/PRNG fixes (thrown power-ups, prop shadows, dyn-shadow mask, pause menu height) native-verified (2026-12-08/09)
  - [ ] Sandbox A/B clean: `python tools/sandbox/run_ab.py --shots` all PASS + audio ok
  - [ ] Parity queue empty: `python tools/parity/run.py --all` clean

## Earlier foundation (M-phases)
- [x] **M0** Platform foundation: Raylib, miniaudio, native FS/time, `include/rr/platform/*.h` (2026-12-04/05).
- [x] **M1** Asset pipeline & 3D viewer: chunk/LZ parser, `txf`, `obf`/`o3d`, `--viewer`/`--screenshot` (2026-12-05).
- M2: superseded by N2.
- [x] **M3** Identity arena & legacy bring-up: `rr_compat` arena, ELF loader, `rr_fn`, `legacy_prep.py`, `gen_link_support.py`, legacy ctests (2026-12-05; `--race/--view` frozen).
- M4 / M5 / M6: superseded by N3–N5 (native C++ refactors follow Strangler Fig after N5 parity).
- [ ] **M7** Web/WASM, multiplayer (lockstep/rollback), optional SDL3 backend.
