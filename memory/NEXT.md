# NEXT â€” Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M1 — Asset pipeline & 3D viewer** — chunk container parser done; texture decoder next.

## Last step
- Viewer works: `build-ninjaumble_racing_pc.exe --disc-dir ps2gamefiles\extracted --viewer DATA/LOCSE/SE1.TRK` (add `--hidden --demo-frames 10 --screenshot out.png` for a headless capture I can read). New platform API: `Video::create_mesh/draw_mesh/begin_3d/end_3d/save_screenshot`, `Input::poll_debug_fly`. `src/engine/graphics/viewer.cpp` groups obf items by (texture slot, key, ABE), strips -> tri lists, colours x2.
- Screenshot shows textured track (roads/fields/terrain). Artifacts: a big translucent grey band across the view + brown haze at the top.

## Next step
1. Investigate the grey band / haze: dump which material group / node it is (likely sky dome / horizon / fog sheets; maybe needs alpha blend ordering, depth-write off, or its texture key is unresolved: 2 of 83 textures unresolved). Add a `--cam x y z yaw pitch` flag to the viewer for reproducible shots; check sign text is not mirrored (x-flip?).
2. `o3d`/`o3da` container walker (Gmd/Obf/Part/ExpF) so props/cars show in the viewer (o3d nodes may carry transforms).
3. Then M1 done criteria (car + SE1.TRK textured, transparency) -> M3 (rr_compat arena + physics) per fast path. Later: `txf2`, chunk load-condition scripts, `gmd ` track data.

## Open questions / blockers
- None.

## Decisions already taken (do not re-litigate without the user)
- Graphics/window/input: Raylib (only inside `src/platform/raylib/`). Audio: miniaudio. Video/FMV: FFmpeg (`libavcodec`+`libswscale`) behind `media.h`.
- `src/game/` may use the `rr_compat.h` arena transition layer (Strangler Fig); `src/platform/` and `src/engine/` are 100% native.
- Fast path to playable: M0 -> M1 -> M3 (`--quick-race` into `SE1.TRK`) before M2.
