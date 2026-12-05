# NEXT â€” Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M1 — Asset pipeline & 3D viewer** — chunk container parser done; texture decoder next.

## Last step
- `txf` decoder done: `include/rr/engine/graphics/txf.h`, `src/engine/graphics/texture/txf.cpp`, PNG writer `src/engine/util/png_writer.cpp`, `--dump-txf <game path> --out <dir>`, `tests/test_txf.cpp`. Verified visually (signs/text crisp). Facts: 8-bit CLUT needs bit3/bit4 index swap; CT16 alpha via TEXA (TA0=0x80, TA1=0x40, AEM=1); CT32 alpha x2; clut index = u8 @ record+0x44.

## Next step
1. `obf` / `o3d` / `o3da` parsers: read `ps2-decomp/src/engine/graphics/{obf,o3d}/` (obf_parse_node, o3d_expf_build_packets, RR_HandleObf/O3d) and `include/engine/graphics/{obf,o3d}.h`; define native mesh structs (positions, UVs, colours, texture id -> `tex_bank_find_by_id`, strips/tris); explore real `obf ` chunks of SE1.TRK (7.4 MB, 1.3 MB, `gmd ` 1.2 MB) with a throwaway python script first.
2. Raylib mesh upload + `--viewer <file>` free-fly camera using the txf textures.
3. Later: `txf2`, chunk load-condition scripts (`has_condition`).

## Open questions / blockers
- None.

## Decisions already taken (do not re-litigate without the user)
- Graphics/window/input: Raylib (only inside `src/platform/raylib/`). Audio: miniaudio. Video/FMV: FFmpeg (`libavcodec`+`libswscale`) behind `media.h`.
- `src/game/` may use the `rr_compat.h` arena transition layer (Strangler Fig); `src/platform/` and `src/engine/` are 100% native.
- Fast path to playable: M0 -> M1 -> M3 (`--quick-race` into `SE1.TRK`) before M2.
