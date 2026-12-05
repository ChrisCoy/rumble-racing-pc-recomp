# NEXT â€” Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M1 — Asset pipeline & 3D viewer** — chunk container parser done; texture decoder next.

## Last step
- `obf` parser done: `include/rr/engine/graphics/obf.h`, `src/engine/graphics/scene/obf.cpp`, `tests/test_obf.cpp` (SE1 obf param 1 = 738 nodes, 249,025 verts). Geometry = VIF stream in each node's item block: per batch STMASK+UNPACK V3-32 (xyz), STMASK+UNPACK V2-32 (st), UNPACK V4-8 (rgba, 0x80=1.0); each batch = ONE TRIANGLE STRIP. Items = 0x40-byte material (key@0, texture_ref@0x10 (slot offset), prmode@0x20 0x10 TME/0x40 ABE) followed by its geometry up to the next item.
- Prototype scripts live in the session scratchpad (rr_ex.py, obf_try.py) — not in repo.

## Next step
1. Viewer: extend `rr::platform::Video` with a mesh API (create/destroy mesh from interleaved verts + per-strip index ranges, draw with TextureHandle + RenderState, camera set) in `video.h` + raylib/null backends; write `src/engine/graphics/model_view.cpp` mapping ObfItem(texture_ref, key) -> txf texture (slot: `txf ` chunk `param` + base; bank texture id == key) and a free-fly camera; CLI `--viewer <game path>` (TRK: load txf + obf param 1/2 + o3d). Colours x2 (0x80 == 1.0). Alpha blend from prmode&0x40; alpha test likely needed for foliage.
2. `o3d`/`o3da` container walker (Gmd/Obf/Part/ExpF; tree at chunk+0x10 'OBF ' magic).
3. Later: `txf2`, chunk load-condition scripts (`has_condition`), `gmd ` track data (M3).

## Open questions / blockers
- None.

## Decisions already taken (do not re-litigate without the user)
- Graphics/window/input: Raylib (only inside `src/platform/raylib/`). Audio: miniaudio. Video/FMV: FFmpeg (`libavcodec`+`libswscale`) behind `media.h`.
- `src/game/` may use the `rr_compat.h` arena transition layer (Strangler Fig); `src/platform/` and `src/engine/` are 100% native.
- Fast path to playable: M0 -> M1 -> M3 (`--quick-race` into `SE1.TRK`) before M2.
