# Memdiff work queue (native vs PCSX2: RAM, writers, function oracle)

Driven by `python tools/agent_loop/run.py --profile memdiff` (prompt `tools/agent_loop/prompts/memdiff.md`).
Tools: `tools/memdiff/README.md`. One item per iteration; top of the Queue first. Keep this file < 120 lines:
fixed items move to Settled as one line.

## Scenarios
| scenario | what | last result (date) |
|---|---|---|
| sandbox_drive | Debug Sandbox arena, PRNG pokes, 9 dumps d000..d300 while driving | 2026-12-09 #3: d000 exact 100.7k / ulp 21.9k (d120 120.3k, d300 135.2k); #2: d000 100.9k in 237 objects, dumps now same frame (273/273); hal 287 words; noise 0 (native deterministic clock), PS2 noise 0 |
| sandbox_heap | sandbox load with `calls heap_alloc`, then `watch` car x/z | 2026-12-09: 484/484 heap_alloc calls identical (size/mode/align/caller/frame); car x first differs at the first watched write (frame 274) |
| boot_menu | retail boot to main menu, 6 dumps | not run through run.py yet (heap_probe scratch run: heap layout identical) |

## Queue (open divergences, highest priority first)
1. **Player car position drifts at float level from the first race step** (sandbox_heap/sandbox_drive): dt/timers
   match PS2 every frame. Car x (dt_probe `log`): frame 4 -0.624971 (PS2 bf1ffe18) vs native bf1ff4a1 (2400 ulp),
   frames 6..28 within 2-25 ulp, then ~124 ulp steady. #3: fnoracle (`--tol 0`) on car_update_physics_tick frame 3
   shows the native "before" car x is ALREADY bf1ff49f at the first tick -> the frame-4 gap is set before/at race
   start (spawn placement, or PS2 ran one tick more/less before the first log): next, `log` car x/y/z every frame
   from the `until STATE == 4` frame (or `watch carx` from race load) on both sides to find the first write that
   differs, then fnoracle its writer. Remaining per-tick oracle diffs after the trig fix (Settled) are 1-ulp EE RZ vs
   SSE RN products amplified by cancellation (e.g. 00C3DB70 -4.81866e-06 vs -4.82053e-06), plus 00C3ECE0 868.14 vs
   867.87 / 00C3ED40 0.43430 vs 0.43417 (frame 3, 4.4k ulp): check which callee writes those (fnoracle on
   car_update_chassis_physics / car_calc_tire_grip_limits, `--tol 0`) before settling them as rounding.
2. **PRNG state differs at d000 despite the pokes** (sandbox_drive): `g_rand_a_index` 5 vs 12, `g_rand_b_index`
   13 vs 10, tables differ -> a different number of `math_rand*` calls between the poke frame and d000. `calls` on
   the rand functions (address from function_map via symbols.ps2_functions()) over those frames, compare callers.
3. **PS2 makes one extra 0x48A0-byte newlib allocation before the first frame**: `g_heap_sys_bytes_used`
   01CDF4F4 vs 01CDAC54, top chunk `D_001DC370` 01F2A588 vs 01F25CD8. Happens before the first `gs_swap_buffers`,
   so `calls` cannot see it: break on `malloc` (0x00118A28) in PCSX2 from boot (MCP), log size/ra, compare with a
   native fprintf in `ps2_heap_host.c` sbrk. Likely SDK/stdio (then classify hal), maybe a skipped game init.
4. **`*D_001EFB90` block, 20k words from 0x009B1000** (both d000 and later): pointers 0196E000 vs 0193E000 and
   byte data -> looks like a CD/stream buffer filled at different progress (native CD reads are synchronous).
   Confirm what the buffer is (writer via `watch`), then either fix the stream timing or list it as settled HAL.
5. **Render/OT state** `g_gs_ot_dmac_handler`, `D_001F08D4`, `D_001F08DC` (+78 words), `D_001F1F10`, `D_001F2090`:
   PS2 floats vs native 505Axxxx patterns (look like host-written packet words). Probably GS/OT HAL (gs_ot_kick
   override) -> verify which fields the game reads back; settle as hal or fix.
6. **Float tables from host libm**: chunk `*D_001F2044` 8.5k words within 1 ulp + 656 exact (trig/sqrt table built
   at boot). Exact ones = >16 ulp or sign/zero differences: check the builder against EE math (lessons: EE div/sqrt
   round to nearest, see rac1-native oracle lessons) before settling.

## Settled
- Sin/cos table index off by one (math_euler_to_matrix, fx_tube_sys_init, car_fx_spawn_attach_pair,
  car_mesh_update_anim, hud_dial_build_geometry): `(s32)(16384/(2pi) * angle)` - EE mul.s rounds toward zero, SSE
  to nearest, so pi/4 -> 2047.99997 became 2048.0 natively. Host shim `ps2_mul_s`/`ps2_cvt_w_s` (gen_host_shim.py)
  + prep rule `legacy_common.fix_ee_trig_index`; sandbox_drive exact words -0.2k..-7k per dump (2026-12-09 #3).
- fnoracle jumped into host x86 function pointers stored in RAM ("read of unmapped address 02137B70"): dumps now
  map them to PS2 addresses (`normalize_host_ptrs`, trace-build llvm-nm) (2026-12-09 #3).
- Race step dt (D_001F22B4) 18 vs 20 on the 2nd race frame -> timers/ticks/dump frames off by one frame: native
  `gs_wait_vsync` did not move the deterministic clock to the vsync (PS2 blocks there; game_run_race_mode does
  gs_wait_vsync -> timer_start). `rr_clock_wait_vsync()` in host_clock.c, deterministic mode only (2026-12-09).
- Heap layout: native newlib malloc + PS2 sbrk/EndOfHeap (`ps2_heap_host.c`) -> arena base/size, range table and
  every heap_alloc identical (2026-12-09).
- Native run-to-run noise (22-35k words per dump): host clock -> `RR_DETERMINISTIC=1` fixed-step COP0 Count (0 words).
- PCSX2 memcheck stops on unrelated stores (`scePadRead`): dropped by store decoding in `ps2_run.py` Watcher.
