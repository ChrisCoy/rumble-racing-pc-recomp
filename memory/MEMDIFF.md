# Memdiff work queue (native vs PCSX2: RAM, writers, function oracle)

Driven by `python tools/agent_loop/run.py --profile memdiff` (prompt `tools/agent_loop/prompts/memdiff.md`).
Tools: `tools/memdiff/README.md`. One item per iteration; top of the Queue first. Keep this file < 120 lines:
fixed items move to Settled as one line.

## Scenarios
| scenario | what | last result (date) |
|---|---|---|
| sandbox_drive | Debug Sandbox arena, PRNG pokes, 9 dumps d000..d300 while driving | 2026-12-09 #2: d000 game exact 100.9k / ulp 21.9k in 237 objects, dumps now same frame (273/273); hal 287 words; noise 0 (native deterministic clock), PS2 noise 0 |
| sandbox_heap | sandbox load with `calls heap_alloc`, then `watch` car x/z | 2026-12-09: 484/484 heap_alloc calls identical (size/mode/align/caller/frame); car x first differs at the first watched write (frame 274) |
| boot_menu | retail boot to main menu, 6 dumps | not run through run.py yet (heap_probe scratch run: heap layout identical) |

## Queue (open divergences, highest priority first)
1. **Player car position drifts at float level from the first race step** (sandbox_heap/sandbox_drive): after the
   clock fix (Settled) step dt/timers match PS2 on every frame (scratch probe `local/memdiff/scn/dt_probe.scn`: per-frame
   `log` of D_001F22B4/D_001F22B8/car x). Car x: first sample (scn frame 4) -0.624971 (PS2) vs -0.624826, then frames
   6..14 within 1-2 ulp, then slow drift (1e-5 by frame 40). watchcmp: first carx write frame 274 BF200097 vs
   BF1FFF03, same writer chain. `D_001F0F50` 4.51749 vs 4.5175 (was 4.5325). Next: log car x/y/z + velocity from the
   race's first frame (frames 1..4) to see if frame 4's big gap is spawn settle or a one-off; then `fnoracle.py run
   SCN --fn car_update_physics_tick --frames A:B` on those frames.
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
- Race step dt (D_001F22B4) 18 vs 20 on the 2nd race frame -> timers/ticks/dump frames off by one frame: native
  `gs_wait_vsync` did not move the deterministic clock to the vsync (PS2 blocks there; game_run_race_mode does
  gs_wait_vsync -> timer_start). `rr_clock_wait_vsync()` in host_clock.c, deterministic mode only (2026-12-09).
- Heap layout: native newlib malloc + PS2 sbrk/EndOfHeap (`ps2_heap_host.c`) -> arena base/size, range table and
  every heap_alloc identical (2026-12-09).
- Native run-to-run noise (22-35k words per dump): host clock -> `RR_DETERMINISTIC=1` fixed-step COP0 Count (0 words).
- PCSX2 memcheck stops on unrelated stores (`scePadRead`): dropped by store decoding in `ps2_run.py` Watcher.
