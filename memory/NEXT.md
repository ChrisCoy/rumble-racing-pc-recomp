# NEXT â€” Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M3 — Physics, track, drivable car (fast path)** — legacy code compiles (701 files) and the minimal race init + real `res_dispatch_chunks` run on SE1.TRK nodes natively; chasing host-pointer hazards one by one.

## Last step
- CORRECTION: the earlier "fault reading 0x02000000" was my own fault-handler scanning past the stack top (now bounded); the real fault was a NESTED pointer load inside a store address (`*(T **)(*(u8 **)(p + 4) + 8) = v`): `fix_ptr_loads_stores` now recurses into the address/rhs. The fault handler also dumps arg registers + arena words they point to and the kept-resource list.
- actor_pickup_init now runs to its `ps2_vmul_mat4x4_v4(obj+0x50, obj+0x10, *(obj+0x80)+0x50)` where obj+0x80 (the actor's target/owner pointer, normally set from the Cact descriptor by `actor_base_dispatch(2, obj, param2, ...)`) is still 0 -> reading 0x50. Next: check actor_base_dispatch/descriptor contents for the pickup (param2[1], param2[2]) and what writes obj+0x80.
- Typed access through rewritten pointer members: `fix_ptr_member_chains` (tools/legacy_common.py) wraps `recv->member->f` / `recv->member[i]` in a cast to the member's original pointee type when the member name has one unique pointee type across the headers + the file's structs (59 of 62 names unambiguous). Legacy set: 751 files (res_find, track_sample_node_height... now real). Remaining `->`-on-u32 failures: ambiguous member names (e.g. `next`) -> need receiver typing (local var types) or hand overrides.
- Still faulting: `rr_legacy_exp` (no --test) in actor_pickup_init+0x35 (reads 0x02000000) during the 'Cact' track-prop spawn path (res_load_track_prop -> prop_spawn -> actor_create -> actor_pickup_dispatch); `phys_prop_spawn` builds descriptors on the stack (now arena stack, OK). Suspect: `param2` descriptor contents/relocation for Cact data (RES_RELOC_BASE) or a `T **` shape not yet covered (e.g. `*(T **)(*(u8 **)(p + 4) + 8)` stores). Debug by dumping the descriptor (init_args) before the fault.
- Function-pointer calls solved: members that were fn pointers are u32 (4-byte layout); call sites `recv->member(args)` are rewritten to `((FnType)rr_fn_resolve(recv->member))(args)` (member types collected from headers + the file's own structs); `FnTypedef *p` params/locals -> u32 slot pointers with resolve on load; `rr_fn_resolve` passes host addresses (< 4 GB) through and maps PS2 code addresses via generated `legacy_fntable.c` (function_map.csv x compiled/stubbed functions, registered by a constructor). 715 legacy files compile.
- `actor_create` is real now: `RR_HandleCact` -> `res_load_track_prop` -> `prop_spawn` -> `actor_create` runs class functions through the resolver and reaches `actor_pickup_init`, where it faults (reading 0x02000000 = arena end) — likely bad pointer data in the Cact args (RES_RELOC_BASE / chunk reloc handling, or `res_find` stub returning 0). `rr_legacy_exp --test` (ctest rr_legacy_track) skips 'Cact' chunks until this is fixed; the plain `rr_legacy_exp` run shows the fault.
- Gotcha: python-in-heredoc turns `` into a literal BACKSPACE (0x08) inside regex strings; check `grep -c $''` style issues if a transform silently does nothing.
- 8/8 ctest green.

## Next step
-1. Debug the actor spawn path: `res_find` (skipped: typed ResNode* assignments) is a stub -> make it real (probe reason in .skipped), check Cact payload reloc handling (`RES_RELOC_BASE` gp+0xAE4 set by RR_HandleRPNS), then actor_pickup_init & friends; add actor-driven checks to the test.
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
