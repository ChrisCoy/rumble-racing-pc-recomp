# NEXT â€” Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M1 — Asset pipeline & viewer: done criteria met** (car + SE1.TRK textured, verified by headless screenshots). Next: M3 fast path (rr_compat arena + physics/track/car) per the plan; small M1 leftovers listed below.

## Last step
- o3d/o3da walker (`include/rr/engine/graphics/o3d.h`), obf geometry format B (lit: normals|pos|ST, V4-32 leads each batch), viewer gallery/`--select N`/`--tree N`/`--cam x y z yaw pitch`. `GLBLDATA.PS2` = cars/props (141 o3d, 112 txf banks; car o3d params 10000+, trees = LOD/part variants, tree 3 = 18-node car body with livery). `--viewer GLBLDATA.PS2 --select 10000 --tree 3 --hidden --demo-frames 10 --screenshot x.png`.
- Layouts: o3d param 5001.. props, 6001.. , 10000+ cars; txf bank = nearest preceding txf with same slot.

## Next step
1. M1 leftovers (short): check geometry coverage (items with no strips = other VIF layouts; the 4th signature V3,V4,V3,V4...), show all car trees together (wheels = separate trees; Gmd ids give part->tree mapping), texture wrap/clamp flags, alpha blend ordering.
2. Start M3: build `rr_compat` (arena + `rr_fn_id` table + GP/D_ region mapping + heap) with tests per `docs/MIGRATION_PLAN.md` Section 3.1, then port `engine/math` + `game/physics`, `game/track` (gmd Trck/Grid* collision data), `game/car`, validate against the oracle (`ps2-decomp/ps2tr`, `tools/difftest.py`).
3. Later: `txf2`, chunk load-condition scripts (`has_condition`), M2 (FFmpeg media, menus).

## Open questions / blockers
- None.

## Decisions already taken (do not re-litigate without the user)
- Graphics/window/input: Raylib (only inside `src/platform/raylib/`). Audio: miniaudio. Video/FMV: FFmpeg (`libavcodec`+`libswscale`) behind `media.h`.
- `src/game/` may use the `rr_compat.h` arena transition layer (Strangler Fig); `src/platform/` and `src/engine/` are 100% native.
- Fast path to playable: M0 -> M1 -> M3 (`--quick-race` into `SE1.TRK`) before M2.
