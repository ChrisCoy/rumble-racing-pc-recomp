# MEMDIFF.md Settled entries archived 2026-12-13 (oldest, moved to keep MEMDIFF.md < 120 lines)

- Car physics ~400 words 1-3 ulp per tick vs retail: native ran SSE round-to-nearest; EE add/sub/mul round toward
  zero (no denormals) while div/sqrt/soft doubles round to nearest. Game thread now MXCSR RZ+FTZ+DAZ
  (`rr_ee_fpu_enter`, src/game/overrides/ee_fpu.c; `RR_EE_FPU=0` = old mode for A/B) and launcher
  tools/ee_fpu_cc.py brackets legacy_src divss/sqrtss/*sd ops with `ldmxcsr rr_mxcsr_div/game`; tick bit-exact vs
  ps2tr, sandbox_drive ulp 24k->15k, objects 223->189 (2026-12-10 #6).
- Car first-tick drift (2400 ulp frame 4) + PRNG diffs at d000: sandbox load runs the first car_update_physics_tick (draws g_rand_b_table)
  before STATE==4 -> PRNG pokes moved to FE==0 (fnoracle inputs + interp bisect); d000 exact 100.7k -> 90.9k (2026-12-10 #5).
- Sin/cos table index off by one (math_euler_to_matrix, fx_tube_sys_init, car_fx_spawn_attach_pair,
  car_mesh_update_anim, hud_dial_build_geometry): `(s32)(16384/(2pi) * angle)` - EE mul.s rounds toward zero, SSE
  to nearest, so pi/4 -> 2047.99997 became 2048.0 natively. Host shim `ps2_mul_s`/`ps2_cvt_w_s` (gen_host_shim.py)
  + prep rule `legacy_common.fix_ee_trig_index`; sandbox_drive exact words -0.2k..-7k per dump (2026-12-09 #3).
- Race step dt (D_001F22B4) 18 vs 20 on race frame 2: native gs_wait_vsync did not move the deterministic clock -> `rr_clock_wait_vsync()` (host_clock.c) (2026-12-09).
- Tool fixes: watchcmp PS2 values one write behind (`_stored_bytes`, 12-10 #5); fnoracle host fn pointers -> `normalize_host_ptrs` (12-09 #3); PCSX2 memcheck stops on unrelated stores dropped (`ps2_run.py` Watcher); heap layout identical via newlib malloc + PS2 sbrk (`ps2_heap_host.c`), run noise -> `RR_DETERMINISTIC=1` (12-09). oracle_lockstep a0..a3 sign-extended (#47: bgez of -1).
- Car x 1 ulp at frame 4 (carspawn2): PCSX2 masks the smaller add operand's low expdiff-1 bits (iFPU.cpp
  FPU_ADD_SUB, also ACC/madd forms); ps2tr `pcsx2_addsub_mask`, native `tools/ee_fpu_cc.py` IR rewrite of listed
  files/lines (`tools/ee_fpu_mask.txt`, `ee_fpu_mask_gen.py`); carspawn2 c006 0 game words, sandbox_drive d000 objects 189->174, d300 exact 123.0k->118.0k (2026-12-10 #7).
- fnoracle "retail far off" on car_update_drivetrain/car_engine_update (rpm reset to 1000): SLUS_201.74 has one
  exec section 0x100000-0x1EEF80 that holds .rodata/.data too, so make_machine overwrote the captured runtime
  .data with ELF initial values and compare skipped .data writes. fnoracle now restores captured pages above
  text_end and compares them (`fnoracle.text_end`, `ol.compare(skip=)`); both functions agree at --tol 0 (2026-12-12 #10).
