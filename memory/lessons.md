# Lessons & Reusable Knowledge

Concrete gotchas only. Full detail (audio op tables, FLM layout, pad bits, parity noise, memdiff cases, tool paths): verbatim `memory/archive/lessons-2026-12-13-iter045.md` (older: `-2026-12-12-iter022`, `-2026-12-09-*`, `-2026-12-08-iter002`, `-2026-12-06-full`); memdiff log `memory/MEMDIFF.md`.

## Process
- `raylib.h`/`rlgl.h` only in `src/platform/raylib/`. BYOD: never commit `ps2gamefiles/`, `local/`, assets, ELFs/IRXs, build output, `ps2-decomp/work/`, `mods/debug_sandbox/build/`. Steps must move the REAL game forward.
- Windows: Edit for `\n`/backslash strings; `D:/...` paths to Python; src CRLF (newline=''). Edited ps2-decomp sources / `tools/legacy_common.py` need `cmake -S . -B build-32`. Shared dirty files: stage own hunks (`git diff -U2` -> filter -> `git apply --cached --recount`).

## Build & Link (`build-32`)
- i686 llvm-mingw, `-static-libgcc -static-libstdc++` (else 0xc0000139); `-fno-strict-aliasing -ffp-contract=off -fwrapv -frounding-math` on `rr_game_legacy`. Arena `--image-base=0x100000`, 31 MB `.arena` first, sections merged (`MSYS_NO_PATHCONV=1`); MMIO + uncached mirrors (+0x20000000/+0x30000000) via `rr_compat`. ELF `.text` off = `vaddr-0x100000+0x100`.
- Override = `overrides/<f>.c` + `legacy_exclude.txt` + drop from `legacy_sources32.txt` + `gen_link_support.py` (`RR_SYM_PREFIX=_`); its `LIBC` list must name every CRT/compiler helper (`_alloca`, `__chkstk`, `__divdi3`, `fwrite`, `puts`, math) or stubs shadow them. Host FS = Win32.
- Faults: `tools/resolve_addrs.py`. `rr_stub_hit` watchdog = spin on a stub (`*_is_idle/ready`=0). `build-32-trace`: only `--target rr_game`; `RR_MXCSR_CHECK=1`.

## 32-bit Legacy ABI
- `$gp` = `GAME_GP=0x001F16F0`; `D_0000XXXX` (0x8000..0xFFFF) = negative gp offsets. div by 0: `fix_div_by_zero`.
- cdecl: `u64` ptr args shift stack; `s32` fn declared `extern s64` reads garbage edx; fn-ptr callbacks pass all arg regs the original sets (zeros too). Unprepped `overrides/*.c`: mixed f32+int params = floats first (fn-ptr vars/casts too); `(f32)bits` of `mtc1` = bug.
- Prep silently drops unparseable lqc2/sqc2 asm to `;` (hex offsets -> host stack garbage). Live hand-offs: grep legacy_src for `rr_vu0_vf`. VU0 hand-off `track_collide_obb_terrain` 0x163400 -> vf20..27 -> `phys_solve_wall_contacts`; check VU loads before unmodelled code (`render_obj_shadow_init` vf11=1.3f). Physics: `RR_ORACLE_DUMP` + `oracle_lockstep.py`.
- NULL low reads (EE 0..0x7FFFF readable): `fix_null_low_reads` + `strcpy/strcat --wrap`; expect more.
- COP0 `$9` -> `ps2_mfc0_count()` (`$12`->0) else camera culls cars; `gs_ot_kick` adds kick ticks to `D_001F4AD0.last_count`. PRNG seeded from Count in `game_mode_init` (0 = always Bad Gas): check RNG first when random things look stuck. LCG gp-0x7f88.
- Callbacks via `rr_fn_register_ps2`: `func_001CB780` plate TEX0, `func_0013F280` attachment mesh, `func_001817D0` Stunt bonus, `func_0014A580/A590` phys_obj, `func_001470F0/00147140` thrown power-ups.
- HAL overrides keep every GAME-RAM side effect (diff vs decomp body for D_/gp stores): heap allocs even if unused, `D_001EF384++` + field latch in `gs_swap_buffers`, stubbed fns' `gs_wait_vsync` calls. EE->IOP consumers still replay EE queue bookkeeping (cursors, job records, SifCmdHeader, IRX ring addrs) and `audio_cmd_alloc` the retail packets (func_001AC3F0 = cmd 0x0A).

## EE FPU exactness
- mul/add RZ, div/sqrt RN: MXCSR RZ+FTZ+DAZ (`ee_fpu.c`); `ee_fpu_cc.py` brackets div/sqrt/double to RN. `(s32)(k*angle)` index flips -> `ps2_mul_s`/`ps2_cvt_w_s`. EE div.s x/0 = +-MAX (no inf; 0*MAX=0 vs host NaN): `ps2_div_s` + `fix_ee_div_zero` sites; native 0xFFC00000 in a diff = this.
- PCSX2 add/sub masks smaller operand's low `expdiff-1` bits. `tools/ee_fpu_mask.txt`: whole files w/o COP2; mixed FPU/VU0 = line lists / `stem:~A-B` (COP1 op 0x11 fmt 0x10 funct 0/1/0x18/0x1c vs COP2 op 0x12; `local/fpuops.py`). Delete .obj after edits. ps2tr `PS2TR_MASK_ADD=0`/`MASK_ONLY`/`MASK_HITS`; C++ fast path is UNMASKED -> `PS2TR_PY_ONLY=1`. `x -= dt` unmasked drifts 1 ulp/frame. Inline C helpers are not the only VU0 code: plain `a.x += b.x` statements can be VU0 `vadd` too (#46 fx_particle_sim_update drag 271-274) -> check every masked line's pc with local/dis46.py; PS2 watch values of sqc2 stores are unreliable (wrong lane). Census (`ee_fpu_mask_gen.py`) must see every file: many legacy files have no `@orig` header (231 in #48, e.g. camera_depth_of_point) -> it maps them through function_map `path`; rerun it after adding decomp files.
- Native mods are EE code (ee_fpu_cc + `debug_mod` mask; launcher matches ABSOLUTE `/src/mods/<x>/`, `/legacy_src/`).
- `-frounding-math` stops clang RN constant folding. Host libm ulps NOT benign: newlib float libm `src/sdk/libm` (`_EE_LIBM`); still host: asinf/acosf/logf/fmodf/expf/sqrtf.

## GS / VIF1 / VU1
- DMA END qwc>0 carries data; VIF1 DIRECT not 16-B aligned. VU1: E-bit ends after delay slot; SQ base=IT, LQ/ISW/ILW base=IS; DMEM[69],[94] clipper GIFTAG, [122]=128.0f; Q delay + 4-cycle MAC latency matter.
- VU1 AOT `gen_vu1_rec.py` (uncommitted output); `RR_VU1_INTERP=1`; `RR_VU1_VERIFY=1` must be 0 mismatches. No `getenv()` in hot paths.
- Alpha test per-tri at 0x80=1.0; race = GEQUAL 0x80 + AFAIL FB_ONLY. Vertex colour doubled only TME=1; IIP=0/sprites flat. ALPHA 0x48 add, 0x89 fade (ping-pong RTs), 0x46 shadow, FIX via c=2, 0x62 = Subtract + CLAMP_1.
- Raylib: ctx via `eff_prim.CTXT`; tex key `(dbp,psm)`, PSMT8 often 16-bit CLUT + TEXA; `rlBegin` before `rlSetTexture`; flush before screenshot; offscreen 2D clears depth. Skip RGB-masked passes and FB self-blits (TBP0=0x0700).
- Scale: field Y 2x; y_scale needs XYOFFSET centre; X `640/(fbw*64)` if 0<FBW<10; SCISSOR +1. Dyn car shadow: y_scale 1, x_scale 640/512; RT quads keep Q.
- Present = `gs_swap_buffers()`; pump `rr_cd_poll()` there and in drain spins. `mpeg_play_movie((flags&0xff)|1)` before `mpeg_render_begin()`.

## IPU, Audio, Memcard, Pad
- IPU: `ipum` CTRL/DTD at src[0x10]; compile real `ipu_image_free.c`. `.FLM` = MGAV/LLIF/2GPM -> libmpeg2 (`mpeg_host.c`); FMV audio outside `g_audio_paused`.
- Audio (`audio_iop_host.c`): kinds 3/4/7 release chunks; reply constants gp+0x1FD4/D6/D9/DB = 0x3B/0x2A/0x4B/0x40; XFER_IN_FLIGHT 1 until next poll; 0x1C emitters key-on next variant, never loop; pause ops set `g_world_paused`; `0x03`/`0x1A` gains GUESSES (x0.45/x0.20), IRX 0x9acc distance model. Engine `buf+0xA40+r*0x40`, listener `+0xC40`; cmd bufs 0x002400C0+i*0xCC0 (poll both). IOP state follows GAME time (`RR_DETERMINISTIC`). Replies follow EE consumer order in a frame; completion side effects after last drain.
- Memcard: buffers 64-B aligned; `RR_MC_DIR=local/memcard_empty`. Pad: `libpad_host.c` (GetState 6, InfoMode ID 7, Read 0x00 0x79 + active-low + sticks + 12 pressure); `D_001EF600[port]+2` active-high byte-swapped (Cross 0x0040, Start 0x0800, Left 0x8000); headless boot needs `cross` at memcard.

## Mods, Sandbox, Parity
- Mods: JAL hooks -> `-Wl,--wrap` + `rr_mod_flags`/`__real_`; data fn addrs need `rr_fn`. `run_ab.py`: AI diverges in seconds; strip PS2 reload silence.
- 14-car award overflow: `cfg[8]=0x3FFF` overflows `ctx+0xAC4` -> fault in `ui_exit_to_main_menu_and_reenter`. Still CPU car: unlink `gp+0x1178`, car+0xEC=1, control byte car+0xEC+0x34.
- Parity: frame = one `gs_swap_buffers`; Win10 <20348 `rr_loopback --system`; all-zero WAV / `frame 25` exit = broken env; ssim ±0.03 -> `--native-only`; `gp+0xAF4 5` -> Race Selection; PRNG pokes before final track-preview cross. MXCSR doesn't explain race settle offset.

## Memdiff (`tools/memdiff/`)
- Native = PS2 minus 0x30000000/0x20000000: override dropped the uncached alias (keep in RAM, mask at deref). Host fn-ptr words: map with the nm of the exe that ran.
- Timing classes (poke, not bug): CDVD load timing (`#! field-phase 1`); Count busy-wait dt 20/21 (`D_001F22C0`; first dt gp+0xBCC feeds all frame-step accumulators -> constant 1-step offset = first-dt phase); clock-seeded state after `math_rand_sys_init` (poke at d000); host audio phase (`#! music-lag N`, native-only).
- Recorder: region dumps lag 2-3 frames, arms at frame 3; sqc2/memcpy `watch` unreliable; 0 writes = boot or DMA. capstone misdecodes lq/sq as MSA.
- fnoracle: ALWAYS `--tol 0`; can't replay host-stack ptr args (go to caller); never load retail ELF over RAM above `text_end()`. Then calldump + `inputs`, patch-bisect PS2 words; interp with/without mask. Negative int args were zero-extended before #47 (bgez of -1 -> wrong branch); fast interp path ignores m.hooks/m.trace (use PS2TR_PY_ONLY=1). Capstone shows COP2 (lqc2/sqc2/v*) as bbit032/bbit132/.byte: mixed files need per-line masks for their FPU add.s/sub.s only.
- Stale stack: seed PS2 values (or 0x5EED000n sentinels) env-gated in `build-32/legacy_src`, `--native-only`; only seeded words move / changed words all sentinels => accepted (copied, not consumed). Seed shared copiers by obj addr.
- Stale-stack quick proof: watchcmp names the copier (util_mem_copy src = caller's sp+N); scan the retail function in the ELF for `sw/sq/swc1 rt,imm(sp)` + jal targets (python over SLUS program headers): no store to the copied range = stale; diff count constant over all dumps and confined to the copy = not consumed (memdiff #50).
- Stale stack that is CONSUMED (not just copied): a word that differs only between build-32 and build-32-trace (same seeds) = host stale stack; check the retail reader (e.g. rig+0x130 = int index, memdiff #56). Survey all cached PS2 dumps (`local/memdiff/runs/*/ps2/dumps/*.bin`) for the retail value; if constant, seed it via a `legacy_common` prep rule (fix_missing_stores) and diff the C struct stores against the ELF `sw ..(sp)` list (decomp `padNN[]` members can hide real stores). Scratch native-only runs without a PS2 ref: `local/memdiff/scn/native_only.py SCN OUT` (calls run.native).
- Packet buffers: compare differing qwords to settled RS qwords (0x1F08F0..); REF tags differing only in address -> compare target bytes. DMA-filled blocks: find owner via pointers in a dump. IOP words: check all cached refs (constant = IRX constant). `D_xxx` label = nearest symbol below. Dumps 0x100000-0x1F00000 only (camera on stack 0x1F22xxx: explicit `dump`).
- Sysheap blocks full of sign-extended `0x8002xxxx/0xA002xxxx FFFFFFFF` pairs = an SDK/kernel thread stack (e.g. `[D_001EEFA8]` sceCdInitEeCB stack): find the pointer owner in decomp, class it hal with a `[ptr]+0x0 N` line in tools/memdiff/sdk_words.txt; `run.py --compare-only` re-diffs in seconds (memdiff #55).
- memdiff: a large block that is all zero natively but filled on PS2 -> check `src/game/support/ps2_missing_functions.c` no-op stand-ins registered with `rr_fn_register_ps2` (0x001C0440 mesh-grid vertex callback was one, ~3.9k words, #49); disassemble with `ps2tr.binary.disasm(image().read(addr,n),addr)` (capstone misdecodes R5900 lqc2/sqc2 0x36/0x3E as bbit032/bbit132 -> decode raw words). Scenarios with `calls` run build-32-trace/rr_game.exe: rebuild it (`--target rr_game`) before `--native-only`.
- Stale heap quick proof (memdiff #54): words just before a heap header / before a node's data ptr are slack. `calls 0x123ED0 3` + `calls 0x120330 3` (lz/util_mem_copy dst,len) show the current owner's data end; aligning both sides' stream copy sequences shows where node addresses split, then `calls` heap_alloc 0x120E60 / heap_free 0x121230 / res_ready_enqueue 0x123BE0 names the free whose timing differs (host IOP answers at once, retail AUDIO.IRX frees banks later in sif handler).
