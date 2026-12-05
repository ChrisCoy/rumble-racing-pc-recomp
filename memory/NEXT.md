# NEXT â€” Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M1 — Asset pipeline & 3D viewer** — chunk container parser done; texture decoder next.

## Last step
- `include/rr/engine/resource/chunk_file.h` + `src/engine/resource/chunk_file.cpp` (lib `rr_engine`): EA stream container (0x6000 blocks, SHOC SHDR/SDAT/Rdat, LZ port), `rumble_racing_pc --disc-dir ps2gamefiles/extracted --dump-chunks DATA/LOCSE/SE1.TRK`. Test `tests/test_chunk_file.cpp` (set `RR_DISC_DIR` for the real-file check). All 16 TRK complete, 0 warnings.
- Disc is already extracted at `ps2gamefiles/extracted` (use as `--disc-dir`).

## Next step
1. `txf` decoder: read `ps2-decomp/src/engine/graphics/texture/{RR_HandleTxf.c,tex_bank_load.c}` for the bank layout in the 1.2 MB `txf ` chunk of SE1.TRK; implement PSMT4/8/4HL/4HH/CT32 deswizzle + CLUT -> RGBA8 + mips in `src/engine/graphics/texture/`; dump to PNG to eyeball.
2. Then `obf`/`o3d`/`o3da` parsers, `--viewer`.
3. Later: evaluate chunk load-condition scripts (`has_condition`, ~25 per track) via native `script_eval`.

## Open questions / blockers
- None.

## Decisions already taken (do not re-litigate without the user)
- Graphics/window/input: Raylib (only inside `src/platform/raylib/`). Audio: miniaudio. Video/FMV: FFmpeg (`libavcodec`+`libswscale`) behind `media.h`.
- `src/game/` may use the `rr_compat.h` arena transition layer (Strangler Fig); `src/platform/` and `src/engine/` are 100% native.
- Fast path to playable: M0 -> M1 -> M3 (`--quick-race` into `SE1.TRK`) before M2.
