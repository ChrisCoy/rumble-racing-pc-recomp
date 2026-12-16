# Lessons & Reusable Knowledge

Concrete gotchas only. Verbatim pre-compaction: `memory/archive/lessons-2026-12-16-iter083.md` (older: `-2026-12-13-iter045`, `-2026-12-12-iter022`, `-2026-12-09-*`, `-2026-12-08-iter002`, `-2026-12-06-full`); memdiff log `memory/MEMDIFF.md`.

## Process
- `raylib.h`/`rlgl.h` only in `src/platform/raylib/`. BYOD: never commit `ps2gamefiles/`, `local/`, assets, ELFs/IRXs, build output, `ps2-decomp/work/`, `mods/debug_sandbox/build/`. Steps must move the REAL game forward.
- Windows: Edit for `\n`/backslash strings; `D:/...` paths to Python; src CRLF (newline=''). Shared dirty files: stage own hunks (`git diff -U2` -> filter -> `git apply --cached --recount`).
- ps2-decomp / `tools/legacy_common.py` edits reach build-32 only after re-configure (`cmake -S . -B build-32`; legacy_src generated at configure).

## Build & Link (`build-32`)
- i686 llvm-mingw, `-static-libgcc -static-libstdc++` (else 0xc0000139); `-fno-strict-aliasing -ffp-contract=off -fwrapv -frounding-math` on `rr_game_legacy`. Arena `--image-base=0x100000`, 31 MB `.arena` first, sections merged (`MSYS_NO_PATHCONV=1`); MMIO + uncached mirrors (+0x20000000/+0x30000000) via `rr_compat`. ELF `.text` off = `vaddr-0x100000+0x100`.
- Override = `overrides/<f>.c` + `legacy_exclude.txt` + drop from `legacy_sources32.txt` + `RR_SYM_PREFIX=_ RR_NM=<CMAKE_NM from CMakeCache> python tools/gen_link_support.py ...` (also for new legacy data externs; keep only the absyms hunk if stubs gain unrelated entries). Its `LIBC` list must name every CRT/compiler helper (`_alloca`, `__chkstk`, `__divdi3`, `fwrite`, `puts`, math) or stubs shadow them. Host FS = Win32.
- Faults: `tools/resolve_addrs.py`. `rr_stub_hit` watchdog = spin on a stub (`*_is_idle/ready`=0). `build-32-trace`: only `--target rr_game` (full build fails linking tests on `__cyg_profile_*`, pre-existing); rebuild it after every port fix before fnoracle/`calls` captures (else stale inputs, #82). `RR_MXCSR_CHECK=1`.

## 32-bit Legacy ABI
- `$gp` = `GAME_GP=0x001F16F0`; `D_0000XXXX` (0x8000..0xFFFF) = negative gp offsets. div by 0: `fix_div_by_zero`.
- cdecl: `u64` ptr args shift stack; `s32` fn declared `extern s64` reads garbage edx; fn-ptr callbacks pass all arg regs the original sets (zeros too). Unprepped `overrides/*.c`: mixed f32+int params = floats first (fn-ptr vars/casts too); `(f32)bits` of `mtc1` = bug.
- Prep silently drops unparseable lqc2/sqc2 asm to `;` (hex offsets -> host stack garbage). Live hand-offs: grep legacy_src for `rr_vu0_vf`. VU0 hand-off `track_collide_obb_terrain` 0x163400 -> vf20..27 -> `phys_solve_wall_contacts`; check VU loads before unmodelled code (`render_obj_shadow_init` vf11=1.3f). Physics: `RR_ORACLE_DUMP` + `oracle_lockstep.py`.
- NULL low reads (EE 0..0x7FFFF readable): `fix_null_low_reads` + `strcpy/strcat --wrap`; expect more.
- COP0 `$9` -> `ps2_mfc0_count()` (`$12`->0) else camera culls cars; `gs_ot_kick` adds kick ticks to `D_001F4AD0.last_count`. PRNG seeded from Count in `game_mode_init` (0 = always Bad Gas): check RNG first when random things look stuck. LCG gp-0x7f88.
- Callbacks via `rr_fn_register_ps2`: `func_001CB780` plate TEX0, `func_0013F280` attachment mesh, `func_001817D0` Stunt bonus, `func_0014A580/A590` phys_obj, `func_001470F0/00147140` thrown power-ups. No-op stand-ins in `src/game/support/ps2_missing_functions.c` can leave big blocks zero (0x001C0440 mesh-grid vertex cb, #49).
- HAL overrides keep every GAME-RAM side effect (diff vs decomp body for D_/gp stores): heap allocs even if unused, `D_001EF384++` + field latch in `gs_swap_buffers` AND `gs_wait_vsync` (#61), stubbed fns' `gs_wait_vsync` calls. EE->IOP consumers still replay EE queue bookkeeping (cursors, job records, SifCmdHeader, IRX ring addrs) and `audio_cmd_alloc` the retail packets (func_001AC3F0 = cmd 0x0A).

## EE FPU exactness
- mul/add RZ, div/sqrt RN: MXCSR RZ+FTZ+DAZ (`ee_fpu.c`); `ee_fpu_cc.py` brackets div/sqrt/double to RN. `(s32)(k*angle)` index flips -> `ps2_mul_s`/`ps2_cvt_w_s`. EE div.s x/0 = +-MAX (no inf; 0*MAX=0 vs host NaN): `ps2_div_s` + `fix_ee_div_zero`; native 0xFFC00000 in a diff = this.
- PCSX2 add/sub masks smaller operand's low `expdiff-1` bits; unmasked `x -= dt` drifts 1 ulp/frame. `tools/ee_fpu_mask.txt`: whole files w/o COP2; mixed FPU/VU0 = line lists / `stem:~A-B` (COP1 op 0x11 fmt 0x10 funct 0/1/0x18/0x1c vs COP2 op 0x12; `local/fpuops.py`). Delete .obj after edits. ps2tr `PS2TR_MASK_ADD=0`/`MASK_ONLY`/`MASK_HITS`; C++ fast path is UNMASKED -> `PS2TR_PY_ONLY=1`.
- Plain `a.x += b.x` can be VU0 `vadd` (#46): check every masked line's pc (local/dis46.py). Census "mixed FPU+VU0" can be wrong: confirm COP2 via `ps2tr.binary.original_insns` before line-masking (#81, #82 bug was plain FPU adds in a "mixed" file). Census (`ee_fpu_mask_gen.py`) maps files without `@orig` header via function_map `path`; rerun after adding decomp files.
- Native mods are EE code (ee_fpu_cc + `debug_mod` mask; launcher matches ABSOLUTE `/src/mods/<x>/`, `/legacy_src/`).
- `-frounding-math` stops clang RN constant folding. Host libm ulps NOT benign: newlib float libm `src/sdk/libm` (`_EE_LIBM`), logf via newlib (#80); still host: asinf/acosf/fmodf/expf/sqrtf.

## GS / VIF1 / VU1
- DMA END qwc>0 carries data; VIF1 DIRECT not 16-B aligned. VU1: E-bit ends after delay slot; SQ base=IT, LQ/ISW/ILW base=IS; DMEM[69],[94] clipper GIFTAG, [122]=128.0f; Q delay + 4-cycle MAC latency matter.
- VU1 AOT `gen_vu1_rec.py` (uncommitted output); `RR_VU1_INTERP=1`; `RR_VU1_VERIFY=1` must be 0 mismatches. No `getenv()` in hot paths.
- Alpha test per-tri at 0x80=1.0; race = GEQUAL 0x80 + AFAIL FB_ONLY. Vertex colour doubled only TME=1; IIP=0/sprites flat. ALPHA 0x48 add, 0x89 fade (ping-pong RTs), 0x46 shadow, FIX via c=2, 0x62 = Subtract + CLAMP_1.
- Raylib: ctx via `eff_prim.CTXT`; tex key `(dbp,psm)`, PSMT8 often 16-bit CLUT + TEXA; `rlBegin` before `rlSetTexture`; flush before screenshot; offscreen 2D clears depth. Skip RGB-masked passes and FB self-blits (TBP0=0x0700).
- Scale: field Y 2x; y_scale needs XYOFFSET centre; X `640/(fbw*64)` if 0<FBW<10; SCISSOR +1. Dyn car shadow: y_scale 1, x_scale 640/512; RT quads keep Q.
- Present = `gs_swap_buffers()`; pump `rr_cd_poll()` there and in drain spins. `mpeg_play_movie((flags&0xff)|1)` before `mpeg_render_begin()`.

## IPU / FMV
- `ipum` CTRL/DTD at src[0x10]; compile real `ipu_image_free.c`. `.FLM` = MGAV/LLIF/2GPM -> libmpeg2 (`mpeg_host.c`); FMV audio outside `g_audio_paused`.
- Bit-exact vs PCSX2 (`ipu_decode_image.c`): integer IDCT needs PERMUTED scan `j=((s&0x36)>>1)|((s&0x09)<<2)` (rows 0 2 4 6 1 3 5 7); iq = SETIQ bytes (0x1DBEE0) by scan pos; IDEC qscale = command QSC raw; CSC 6-bit fixed point, alpha 0x80; no mismatch control. IPU/DMA output never trips PCSX2 memchecks: probe RAM at ELF entry (drive.launch start_paused). Iterate offline: dump src bitstream + PS2 buffer, #include override in a stub harness (local/memdiff/ipu/).

## Audio (`audio_iop_host.c`)
- Kinds 3/4/7 release chunks; reply status data[4..15] = IOP echo of last parsed cmd buffer's state block (buf+4) except 4=0x3B, 6=b5*3/4, 9=b8, 11=b10 (#64; byte 7 0x4B during fades unmodeled); XFER_IN_FLIGHT 1 until next poll; 0x1C emitters key-on next variant, never loop; pause ops set `g_world_paused`; `0x03`/`0x1A` gains GUESSES (x0.45/x0.20), IRX 0x9acc distance model.
- Engine `buf+0xA40+r*0x40`, listener `+0xC40`; cmd bufs 0x002400C0+i*0xCC0 (poll both). IOP state follows GAME time (`RR_DETERMINISTIC`). Replies follow EE consumer order in a frame; completion side effects after last drain.

## Memcard / Pad
- Buffers 64-B aligned; `RR_MC_DIR=local/memcard_empty`. Host vs PCSX2 (#62): mcman fds 0-based; GetDir in card order with real dates ('.' = dir's own root-entry dates) -> `mcd_extract.py` writes `.mcdir` manifests; re-extract parity card after pulling; `local/parity/memcard/cardP0/.mcinfo` must exist.
- GetInfo (#63): mc_host.c models PCSX2 from `cardP0/.mcinfo` (`mcd_extract.py --image1 Mcd002.ps2`): Mcd002 unformatted (-2, free 0), port0 -1 then 0, free = free FAT entries in [0, cpc*1000/1024+1). Latency counted in presented frames (`rr_clock_det_frame`; NOT g_det_counts/P, NOT polls — memcard_poll can run twice per frame). Formatted GetInfo takes 6 after GetDir or Open+Read, 4 after Close (#65). Poll-cycle phase shifts move every later memcard-screen word: watch UI state `D_0022B1CC`, diff with `RR_MC_TRACE=1` (prints det frames).
- Deterministic runs must not read live host input (`g_input` off under RR_DETERMINISTIC).
- Pad `libpad_host.c` (PCSX2 sequence, #60): digital ID 4 at frame 1 -> SetMainMode -> FindPad 18 polls -> ID 7 at frame 20 -> ActAlign busy 4 -> first Read frame 25 (no input before ~25); Read 0x00 0x79 + active-low + sticks + 12 pressure. `D_001EF600[port]+2` active-high byte-swapped (Cross 0x0040, Start 0x0800, Left 0x8000); headless boot needs `cross` at memcard.

## Mods, Sandbox, Parity
- Mods: JAL hooks -> `-Wl,--wrap` + `rr_mod_flags`/`__real_`; data fn addrs need `rr_fn`. `run_ab.py`: AI diverges in seconds; strip PS2 reload silence; stub change does NOT invalidate cached PS2 refs (key = scn text) -> `--refresh-ps2`.
- ai_driver swaps car+0x158 (player_info -> AI struct) around AI routines: callees reading `*(car+0x158)` as player_info (car_powerup_reset_all via respawn) need the human pointer back (wrap + PS2 AI_RESET_STUB, #58).
- 14-car award overflow: `cfg[8]=0x3FFF` overflows `ctx+0xAC4` -> fault in `ui_exit_to_main_menu_and_reenter`. Still CPU car: unlink `gp+0x1178`, car+0xEC=1, control byte car+0xEC+0x34.
- Parity: frame = one `gs_swap_buffers`; Win10 <20348 `rr_loopback --system`; all-zero WAV / `frame 25` exit = broken env; ssim ±0.03 -> `--native-only`; `gp+0xAF4 5` -> Race Selection; PRNG pokes before final track-preview cross. MXCSR doesn't explain race settle offset.

## Memdiff (`tools/memdiff/`)
- Native = PS2 minus 0x30000000/0x20000000: override dropped the uncached alias (keep in RAM, mask at deref). Host fn-ptr words: map with the nm of the exe that ran. `D_xxx` label = nearest symbol below. Dumps 0x100000-0x1F00000 only (camera stack 0x1F22xxx: explicit `dump`). `run.py --compare-only` re-diffs in seconds.
- Timing classes (poke, not bug): CDVD load timing (`#! field-phase 1`; PS2 load loops spin gs_wait_vsync ~150x/frame, native loads instant -> field phase flips per load; boot phase = BIOS timing); Count busy-wait dt 20/21 (`D_001F22C0`; first dt gp+0xBCC feeds all frame-step accumulators); clock-seeded state after `math_rand_sys_init` (poke at d000); host audio phase (`#! music-lag N`). Count seed consumed within one frame can't be poked -> `#! rand-seeds`; get PS2 seed from dumped LCG state (invert x16807 mod 2^31-1), NOT a `calls` breakpoint run (shifts Count, #74). car_select/track: physics-tick PRNG draws follow CD load length -> compare cd read args first (#68).
- Pad counters `D_001EF388`/`D_001EF640` after an FMV = mpeg_player_run_loop spin count (1493 in one PS2 frame). Movies run with no gs_swap_buffers (PS2 does 25 s in one 'frame'); `calls 0x123090` + watchcmp run-lengths find hidden loops (#66).
- Recorder: region dumps lag 2-3 frames, arms at frame 3; sqc2/memcpy `watch` unreliable; 0 writes = boot or DMA (PS2 memcheck misses DMA: compare native watch.csv vs PS2 dump; native watch pc in host memcpy + spr_vif_* caller = SPR->RAM DMA). PS2 `watch` can drop the watched store itself (#57 sq @0x13DD60, #60 PadState): trust watch.csv timing, not PS2 dumps after a watch — dump before, or watch in a scratch scn. sqc2 watch values may be the wrong lane.
- Disasm: capstone misdecodes R5900 lq/sq/lqc2/sqc2 (0x36/0x3E as bbit032/bbit132/.byte/MSA) -> decode raw words; `ps2tr.binary.disasm(image().read(addr,n),addr)`.
- fnoracle: ALWAYS `--tol 0`; can't replay host-stack ptr args (go to caller); never load retail ELF over RAM above `text_end()`. Then calldump + `inputs` (`fnoracle.py inputs NATIVE.lcr PS2_CALLDUMP.bin`, PS2 via `calls ADDR` + `RR_PS2_CALL_DUMP=N`), patch-bisect PS2 words; interp with/without mask; fast path ignores m.hooks/m.trace (`PS2TR_PY_ONLY=1`). 'agree' + equal inputs on a big fn: compare helper outputs one level down. Scenarios with `calls` run build-32-trace.
- Stale stack (copied): seed PS2 values (or 0x5EED000n sentinels) env-gated in `build-32/legacy_src`, `--native-only`; only seeded words move => accepted. Seed shared copiers by obj addr. Quick proof: watchcmp names copier (util_mem_copy src = caller's sp+N); scan retail fn for `sw/sq/swc1 rt,imm(sp)` + jal targets: no store to range + constant diff count = stale, not consumed (#50).
- Stale stack CONSUMED: word differing only between build-32 and build-32-trace (same seeds) = host stale stack; check retail reader (rig+0x130 int index, #56). Survey cached PS2 dumps (`local/memdiff/runs/*/ps2/dumps/*.bin`); if constant, seed via `legacy_common` rule (fix_missing_stores); diff C struct stores vs ELF `sw ..(sp)` (`padNN[]` can hide real stores). Native-only scratch: `local/memdiff/scn/native_only.py SCN OUT`.
- Stale heap (#54): words before a heap header / node data ptr are slack. `calls 0x123ED0 3` + `calls 0x120330 3` (lz/util_mem_copy dst,len) show data end; align stream copies, then `calls` heap_alloc 0x120E60 / heap_free 0x121230 / res_ready_enqueue 0x123BE0 to find the free whose timing differs (host IOP answers at once; AUDIO.IRX frees banks later).
- Sysheap blocks of sign-extended `0x8002xxxx/0xA002xxxx FFFFFFFF` pairs = SDK/kernel thread stack (`[D_001EEFA8]` sceCdInitEeCB): class hal via `[ptr]+0x0 N` in `tools/memdiff/sdk_words.txt` (#55).
- Packet buffers: compare to settled RS qwords (0x1F08F0..); REF tags differing only in address -> compare target bytes. DMA-filled blocks: owner via pointers in a dump. IOP words: constant across all cached refs = IRX constant. Frontend render-state: resolve gs_ctx (GP32(-0x7B50)=0x1F08F0); [0x88..0x9B] = render_build_draw_constants mat_b, partly stale stack (accepted).
