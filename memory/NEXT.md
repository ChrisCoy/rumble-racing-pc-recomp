# NEXT â€” Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M1 — Asset pipeline & 3D viewer** — chunk container parser done; texture decoder next.

## Last step
- Fixed viewer artifact: `obf ` table param 2 is the SKY/backdrop (62 nodes, ~1000 units, untextured gradient domes + clouds). Viewer now draws it first, camera-following in XZ, no depth test/write (`RenderState::depth_test/depth_write`, `draw_mesh(..., offset)`). Screenshot of SE1 looks right (roads, farm field, terrain, orange horizon).
- Viewer: `--viewer DATA/LOCSE/SE1.TRK [--hidden --demo-frames N --screenshot x.png]`.

## Next step
1. `o3d`/`o3da` container walker (Gmd/Obf/Part/ExpF; 'Obf ' sub-chunk body at chunk+0x10 has 'OBF ' magic; o3da has leading 'o3da' header chunk) so props/cars show in the viewer; check whether o3d nodes carry transforms (header fields before +0x48?), where cars live (separate car files? find via `ps2-decomp` car loader / DATA dirs).
2. Viewer niceties: `--cam x y z yaw pitch`; check sign text not mirrored; resolve the 2 unresolved textures (obf2 refs slot 0/1?).
3. Then M1 done criteria (car + SE1.TRK textured, transparency) -> M3 fast path (rr_compat arena + physics). Later: `txf2`, chunk load-condition scripts, `gmd ` track data.

## Open questions / blockers
- None.

## Decisions already taken (do not re-litigate without the user)
- Graphics/window/input: Raylib (only inside `src/platform/raylib/`). Audio: miniaudio. Video/FMV: FFmpeg (`libavcodec`+`libswscale`) behind `media.h`.
- `src/game/` may use the `rr_compat.h` arena transition layer (Strangler Fig); `src/platform/` and `src/engine/` are 100% native.
- Fast path to playable: M0 -> M1 -> M3 (`--quick-race` into `SE1.TRK`) before M2.
