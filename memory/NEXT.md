# NEXT â€” Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M3 — Physics, track, drivable car (fast path)** — legacy code compiles (701 files) and the minimal race init + real `res_dispatch_chunks` run on SE1.TRK nodes natively; chasing host-pointer hazards one by one.

## Last step
- `rr_legacy_track` (ctest, = `rr_legacy_exp --test`): track descriptor loads via real handlers; 177/177 `track_query_ground` queries at polygon centroids of the loaded SE1 grid (259x261, min -101,-254 matches the viewer map) return heights within the polygon's vertex range with unit normals. First end-to-end proof that legacy gameplay code runs natively on real data.
- `rr_legacy_exp` now runs the WHOLE SE1.TRK resource set through the real `res_dispatch_chunks` and handlers to completion (`[exp] done; stubs hit: 23`), on an ARENA-RESIDENT GAME STACK (`rr::compat::run_on_arena_stack`, stack [0x01F00000,0x02000000), heap ends at 0x01F00000; fixes `(u32)&local` truncation), with Windows vectored fault handler (rip, address, stack scan) and scratchpad `cycle.sh` (gen headers+shim -> probe -> cmake -> build -> gen_link_support -> rebuild -> run -> resolve fault with `nm` + anchor).
- New prep transforms: `((T **)EXPR)[i]` -> RR_SLOT_RD/WR macros (defined in generated host ps2types.h), function-scoped `T **p` -> `u32 *p` slot pointers, address-taken pointer locals -> u32, `qmfc2` stale-lane reads -> 0, multi-star/qualifier/call-operand pointer loads.
- Overrides (src/game/overrides, excluded in src/game/legacy_exclude.txt): tex_bank_load (no GS upload), o3d_part_link_trees (u32 table, OOB guard), track_query_ground (readable native version, explicit 4-byte slots; real grid scan/below-above selection).
- Verified: track parser (`track_gmd_parse_chunks`) sets D_001F1EBC (track descriptor) correctly when run (RR_HandleGmd is now a real handler); `heap_reset_ranges` must run before arena-mode `heap_alloc` (the boot test now does it). 7/7 ctest.

## Next step
0. ABI gotcha (applies to every override): callers declare many pointer-ish params as `u32`/`s32` (e.g. phys code calls `track_query_ground(u32 slot_addr, Vec4*, Vec4*)`); on x64 only the low 32 bits of such an argument are defined, so overrides must take `u32` and cast, never `T *`.
1. Finish the SE1 slice, then USE it: (a) fn-pointer calls: struct members that were function pointers are now u32 -> `actor_create` etc. fail with "called object is not a function". Plan: record fn-pointer member names/types in `rewrite_struct_ptr_members`, rewrite calls `X->name(args)` / `((FnTypedef)v)(args)` to `((FnType)rr_fn_resolve(v))(args)`; `rr_fn_resolve(u32 v)`: host function addresses are < 4 GB (image base 0x40000000) so values stored by compiled code round-trip; values from PS2 .data tables (ps2 code addrs 0x100000..0x24b000) need an addr->host table generated from `ps2-decomp/symbols/function_map.csv` x defined symbols (extend gen_link_support to emit legacy_fntable.c). (b) hand-port or prep-fix: obf_load_current_table (weird `with` token error), RR_HandleCtos, track_sample_node_height (typed `->` on u32 members), track_tri_height_normal (qmfc2 rule added; re-probe).
2. DONE: ground query check (rr_legacy_track). NEXT: step a physics body over the track: `phys_sphere_test_ground` / `phys_collider_query_ground` (physics.h object layouts ObjectA/ObjectB at +0xd0 pos, +0xfc last-poly slot, +0x120 ...) with a sphere dropped onto an SE1 polygon; assert it settles at ground height; then car chassis (`car_update_chassis_physics` needs fn-pointer resolution + actor system).
3. Keep `src/game/legacy_sources.txt.skipped` shrinking (47 files fail on typed `->` access of rewritten members): consider an accessor-macro scheme (`RR_M(T, x->member)`) generated per member from the header rewrite.

## Open questions / blockers
- None.

## Decisions already taken (do not re-litigate without the user)
- Graphics/window/input: Raylib (only inside `src/platform/raylib/`). Audio: miniaudio. Video/FMV: FFmpeg (`libavcodec`+`libswscale`) behind `media.h`.
- `src/game/` may use the `rr_compat.h` arena transition layer (Strangler Fig; implemented as an identity-mapped arena, see 2026-12-05 refinement); `src/platform/` and `src/engine/` are 100% native.
- Fast path to playable: M0 -> M1 -> M3 (`--quick-race` into `SE1.TRK`) before M2.
