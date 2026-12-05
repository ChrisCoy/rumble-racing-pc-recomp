# NEXT â€” Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M3 — Physics, track, drivable car (fast path)** — legacy code compiles (701 files) and the minimal race init + real `res_dispatch_chunks` run on SE1.TRK nodes natively; chasing host-pointer hazards one by one.

## Last step
- ASLR REALITY CHECK: the legacy exe MUST keep ASLR (DYNAMIC_BASE+HEVA) or the low-address arena cannot be mapped (clearing DYNAMIC_BASE -> 'cannot map the arena'); so host function addresses are NOT < 4 GB and `(u32)fn` truncation is wrong. New scheme: `rr_fn_encode(void *fn)` (host fn -> PS2 address from the generated table, else synthetic id 0x7E000000+) for every store of a function pointer into legacy memory, `rr_fn_resolve(u32)` for every load/call. Prep transforms: `recv->fn_member = e` (fix_fn_stores), `*(FnTypedef *)(addr)` loads/stores (fix_fn_slot_derefs), slot assignments for function typedef slots, raw stores whose rhs is a bare known function name (function_map.csv readable names).
- The real ACTOR UPDATE LOOP runs: after dispatch, `actor_process_inboxes(); actor_dispatch_all(6, 20, 0)` x120 frames over 121 actors, no faults, stable across ASLR runs; ground queries still 177/177. 8/8 ctest.

## Next step
-1. (partly done: actor updates run) Now: run the actor/physics update loop for a few frames (`actor_update_all`-style entry: see game/race `race_sim_update_frame` and game/actor update functions) and watch faults/stubs; then spawn a player car (`car_create`) at the SE1 start grid and step it (car_update_chassis_physics needs more stubs real: see .skipped).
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
