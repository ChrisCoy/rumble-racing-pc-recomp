# Memdiff work queue (native vs PCSX2: RAM, writers, function oracle)

Driven by `python tools/agent_loop/run.py --profile memdiff` (prompt `tools/agent_loop/prompts/memdiff.md`).
Tools: `tools/memdiff/README.md`. One item per iteration; top of the Queue first. Keep this file < 120 lines:
fixed items move to Settled as one line.

## Scenarios
| scenario | what | last result (date) |
|---|---|---|
| sandbox_drive | Debug Sandbox arena, PRNG pokes, 9 dumps d000..d300 while driving | 2026-12-10 #6 (EE FPU mode): d000 exact 89.3k / ulp 15.2k in 189 objects, d300 123.0k / 17.4k; #5 (pokes at FE==0): d000 exact 90.9k / ulp 24.0k in 223 objects, d300 128.0k; 2026-12-09 #3: d000 exact 100.7k / ulp 21.9k (d120 120.3k, d300 135.2k); #2: d000 100.9k in 237 objects, dumps now same frame (273/273); hal 287 words; noise 0 (native deterministic clock), PS2 noise 0 |
| sandbox_heap | sandbox load with `calls heap_alloc`, then `watch` car x/z | 2026-12-10 #6 re-recorded (pokes at FE==0): 484/484 heap_alloc identical, car x/z 1-3 ulp at frame 274; 2026-12-09: 484/484 heap_alloc calls identical (size/mode/align/caller/frame); car x first differs at the first watched write (frame 274) |
| boot_menu | retail boot to main menu, 6 dumps | not run through run.py yet (heap_probe scratch run: heap layout identical) |

## Queue (open divergences, highest priority first)
1. **Player car position: 1-3 ulp left after the EE FPU mode fix = PCSX2 add.s/sub.s guard-bit masking**
   (sandbox_drive/sandbox_heap/carspawn2). #6 made car_update_physics_tick bit-exact vs the ps2tr interpreter
   (frames 3-6, 395-413 words agree, 0 differ) and car y equal at frame 3, z until frame 10; car x still BF1FFBCA vs
   PS2 BF1FFBCB at frame 4. Proof of the cause: interpreter on ALL PS2 entry inputs (calldump) still gives BF1FFBCA;
   with PCSX2's `FPU_ADD_SUB` (x86/iFPU.cpp: before the chop add, clear the low `expdiff-1` mantissa bits of the
   operand with the smaller exponent; diff >= 25 -> sign only) applied to add.s/sub.s ONLY (fn 0/1, not ACC/madd)
   the interpreter gives BF1FFBCB = PS2, from native inputs too (applying it to adda/madd overshoots: BF1FFBCC).
   Next: (a) put the masking into ps2tr `r5900.py` fn 0/1 (scratch patch was: `A(*pcsx2_addsub_mask(F(fs), F(ft)))`;
   the madd path keeps plain add_rz); (b) native: rewrite scalar `fadd/fsub float` of legacy_src into an
   always-inline masked helper. Plan: in tools/ee_fpu_cc.py emit IR (`-S -emit-llvm -fno-vectorize
   -fno-slp-vectorize`), replace `fadd/fsub float` (keep `, !dbg` suffix, drop fast-math flags) with
   `call float @rr_ee_add_s`, append the helper's IR (compile a C helper once), then `-O2 -c x.ll`. Check first that
   VU0 C emulation (vadd/vsub lanes) does not go through scalar fadd, or exclude those files (PCSX2 VU has no mask).
   Also seen: native `actor_align_to_ground` stores car y=0 once more than PS2 at spawn (same value); fnoracle
   call-tree "DIFFER ....track_tri_height_normal" depth is an interpreter artifact (frameless caller / tail call:
   sp-based depth), and one stale word `a0+0x180` (0x00C3DEC0) differs from frame 4 on (stale stack class).
2. **PS2 makes one extra 0x48A0-byte newlib allocation before the first frame**: `g_heap_sys_bytes_used`
   01CDF4F4 vs 01CDAC54, top chunk `D_001DC370` 01F2A588 vs 01F25CD8. Happens before the first `gs_swap_buffers`,
   so `calls` cannot see it: break on `malloc` (0x00118A28) in PCSX2 from boot (MCP), log size/ra, compare with a
   native fprintf in `ps2_heap_host.c` sbrk. Likely SDK/stdio (then classify hal), maybe a skipped game init.
3. **`*D_001EFB90` block, 20k words from 0x009B1000** (both d000 and later): pointers 0196E000 vs 0193E000 and
   byte data -> looks like a CD/stream buffer filled at different progress (native CD reads are synchronous).
   Confirm what the buffer is (writer via `watch`), then either fix the stream timing or list it as settled HAL.
4. **Render/OT state** `g_gs_ot_dmac_handler`, `D_001F08D4`, `D_001F08DC` (+78 words), `D_001F1F10`, `D_001F2090`:
   PS2 floats vs native 505Axxxx patterns (look like host-written packet words). Probably GS/OT HAL (gs_ot_kick
   override) -> verify which fields the game reads back; settle as hal or fix.
5. **Float tables from host libm**: chunk `*D_001F2044` 8.5k words within 1 ulp + 656 exact (trig/sqrt table built
   at boot). Exact ones = >16 ulp or sign/zero differences: check the builder against EE math (lessons: EE div/sqrt
   round to nearest, see rac1-native oracle lessons) before settling.

## Settled
- Car physics ~400 words 1-3 ulp per tick vs retail: native ran SSE round-to-nearest; EE add/sub/mul round toward
  zero (no denormals) while div/sqrt/soft doubles round to nearest. Game thread now MXCSR RZ+FTZ+DAZ
  (`rr_ee_fpu_enter`, src/game/overrides/ee_fpu.c; `RR_EE_FPU=0` = old mode for A/B) and launcher
  tools/ee_fpu_cc.py brackets legacy_src divss/sqrtss/*sd ops with `ldmxcsr rr_mxcsr_div/game`; tick bit-exact vs
  ps2tr, sandbox_drive ulp 24k->15k, objects 223->189 (2026-12-10 #6).
- Car first-tick drift (2400 ulp at frame 4) and PRNG indices/tables differing at d000: scenario poked the PRNG at
  STATE==4, but the sandbox load already runs the first car_update_physics_tick, which draws g_rand_b_table
  (proved: fnoracle `inputs` + interpreter bisect, only g_rand_b_table flips car x to PS2's). Pokes moved to FE==0
  in sandbox_drive/sandbox_heap; d000 exact 100.7k -> 90.9k, PRNG equal (2026-12-10 #5).
- watchcmp PS2 values one write behind: PCSX2 memchecks stop before the store; `Watcher._stored_bytes` logs the
  source register (2026-12-10 #5).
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
