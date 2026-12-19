# Lessons & Reusable Knowledge

Concrete gotchas only. Verbatim pre-compaction: `memory/archive/lessons-2026-12-19-iter156.md` (older `-iter136`...); memdiff log `memory/MEMDIFF.md`.

## Process / Build (`build-32`)
- `raylib.h`/`rlgl.h` only in `src/platform/raylib/`. BYOD: never commit `ps2gamefiles/`, `local/`, assets, ELFs/IRXs, build output, `ps2-decomp/work/`, `mods/debug_sandbox/build/`. Steps move the REAL game forward.
- Windows: Edit for `\n`/backslash strings; `D:/...` paths to Python; src CRLF (newline=''). Shared dirty files: stage own hunks (`git diff -U2` -> filter -> `git apply --cached --recount`).
- ps2-decomp / `legacy_common.py` edits: RE-CONFIGURE `build-32` AND `build-32-trace` (`legacy_prep.py` copies at configure; ninja alone = no work, #151). `build-32-trace`: only `--target rr_game` (`__cyg_profile_*`), rebuild before fnoracle/`calls`.
- i686 llvm-mingw, `-static-libgcc -static-libstdc++` (else 0xc0000139); `-fno-strict-aliasing -ffp-contract=off -fwrapv -frounding-math`. `--image-base=0x100000`, 31 MB `.arena` first, merged sections (`MSYS_NO_PATHCONV=1`); MMIO + uncached mirrors (+0x20000000/+0x30000000) via `rr_compat`. ELF `.text` off = `vaddr-0x100000+0x100`. Host FS = Win32.
- Override = `overrides/<f>.c` + `legacy_exclude.txt` + drop from `legacy_sources32.txt` + `gen_link_support.py` (also new data externs; keep only absyms hunk if stubs gain unrelated entries); its `LIBC` list must name every CRT/compiler helper (`_alloca`, `__chkstk`, `__divdi3`, `fwrite`, `puts`, math) or stubs shadow them.
- `rr_stub_hit` watchdog = spin on a stub (`*_is_idle/ready`=0). `RR_MXCSR_CHECK=1`.

## 32-bit Legacy ABI
- `$gp`=0x001F16F0; `D_0000XXXX` (0x8000..0xFFFF) = negative gp offsets. `fix_div_by_zero`; NULL low reads (EE 0..0x7FFFF readable): `fix_null_low_reads` + `strcpy/strcat --wrap`.
- cdecl: `u64` ptr args shift stack; `s32` fn declared `extern s64` reads garbage edx; fn-ptr callbacks pass all arg regs the original sets. Unprepped overrides: mixed f32+int params = floats first (fn-ptr casts too); `(f32)bits` of `mtc1` = bug.
- Prep silently drops unparseable lqc2/sqc2 to `;`. VU0 hand-offs: grep `rr_vu0_vf` (0x163400 `track_collide_obb_terrain` vf20..27 -> `phys_solve_wall_contacts`; `render_obj_shadow_init` vf11=1.3f). Physics: `RR_ORACLE_DUMP` + `oracle_lockstep.py`.
- COP0 `$9` -> `ps2_mfc0_count()` (`$12`->0) else camera culls cars; `gs_ot_kick` adds ticks to `D_001F4AD0.last_count`. PRNG seeded from Count in `game_mode_init` (0 = always Bad Gas); LCG gp-0x7f88.
- Data-table callbacks need `rr_fn_register_ps2` (missing broke plate TEX0, meshes, Stunt bonus, phys_obj, thrown power-ups). No-op stand-ins (`ps2_missing_functions.c`) can leave blocks zero (0x001C0440, #49).
- HAL overrides keep every GAME-RAM side effect (diff vs decomp D_/gp stores): unused heap allocs, `D_001EF384++` + field latch in `gs_swap_buffers` AND `gs_wait_vsync` (#61), stubbed fns' vsync calls; EE->IOP consumers replay queue bookkeeping + `audio_cmd_alloc` packets.

## EE FPU / VU0 exactness
- mul/add RZ, div/sqrt RN: MXCSR RZ+FTZ+DAZ (`ee_fpu.c`); `ee_fpu_cc.py` brackets div/sqrt/double to RN. `(s32)(k*angle)` -> `ps2_mul_s`/`ps2_cvt_w_s`. div.s x/0 = +-MAX (`ps2_div_s` + `fix_ee_div_zero`; 0xFFC00000). `-frounding-math` stops RN folding.
- VU0 CHOPS: `vrsqrt`/`vdiv` (`1.0f/sqrtf` -> `ps2_rsqrtf_rz`, #128), `vmul`/`vmulbc` (C `a*b` RN = 1 ulp high in ~half the lanes -> `vu0_mul_rz`, #150); VU0 vadd/vsub chop too (car_update_physics_tick vu0_add_rz, #168). Adding helpers to a decomp file SHIFTS generated lines: reconfigure (`cmake -S . -B build-32`) then re-read line numbers of ee_fpu_mask.txt entries in build-32/legacy_src. Test: exact double product chop vs RN vs PS2 (`local/memdiff/scratch/chop.py`). ps2tr models chop (vu0.py, r5900.py add_rz, #154).
- PCSX2 add/sub masks smaller operand's low `expdiff-1` bits (`x -= dt` drifts 1 ulp/frame). `tools/ee_fpu_mask.txt`: whole files w/o COP2; mixed (VU0) files UNMASKED except listed lines / `stem:~A-B` = usual 1-ulp cause (#127/#130/#140/#141/#147): simulate writer with mask model first. COP2 = word `w>>26==0x12` (`local/fpuops.py`); `a.x += b.x` may be VU0 `vadd`, census can be wrong: confirm via `ps2tr.binary.original_insns` (#46/#81/#130). Rerun `ee_fpu_mask_gen.py` after new decomp files; mask edit rebuilds ~1500 objs (~3 min/dir).
- Native mods are EE code (ee_fpu_cc + `debug_mod` mask; launcher matches ABSOLUTE `/src/mods/<x>/`, `/legacy_src/`).
- Host libm ulps NOT benign: newlib float `src/sdk/libm` (`_EE_LIBM`, logf #80); still host: asinf/acosf/fmodf/expf/sqrtf.

## GS / VIF1 / VU1 / IPU
- DMA END qwc>0 carries data; VIF1 DIRECT not 16-B aligned. VU1: E-bit ends after delay slot; SQ base=IT, LQ/ISW/ILW base=IS; DMEM[69],[94] clipper GIFTAG, [122]=128.0f; Q delay + 4-cycle MAC latency matter.
- VU1 AOT `gen_vu1_rec.py` (output uncommitted); `RR_VU1_INTERP=1`; `RR_VU1_VERIFY=1` must be 0 mismatches. No `getenv()` in hot paths.
- Alpha test per-tri 0x80=1.0; race = GEQUAL 0x80 + AFAIL FB_ONLY. Vertex colour doubled only TME=1; IIP=0/sprites flat. ALPHA 0x48 add, 0x89 fade (ping-pong RTs), 0x46 shadow, FIX via c=2, 0x62 Subtract + CLAMP_1.
- Raylib: ctx via `eff_prim.CTXT`; tex key `(dbp,psm)`, PSMT8 often 16-bit CLUT + TEXA; `rlBegin` before `rlSetTexture`; flush before screenshot. Skip RGB-masked passes + FB self-blits (TBP0=0x0700). Scale: field Y 2x; y_scale needs XYOFFSET centre; X `640/(fbw*64)` if 0<FBW<10; SCISSOR +1.
- Present = `gs_swap_buffers()`; pump `rr_cd_poll()` there + drain spins. `mpeg_play_movie((flags&0xff)|1)` before `mpeg_render_begin()`.
- `ipum` CTRL/DTD at src[0x10]; real `ipu_image_free.c`. `.FLM` = MGAV/LLIF/2GPM -> libmpeg2 (`mpeg_host.c`); FMV audio outside `g_audio_paused`. `ipu_decode_image.c` bit-exact (integer IDCT, PERMUTED scan, SETIQ 0x1DBEE0, QSC raw, 6-bit CSC, no mismatch control). IPU/DMA never trips PCSX2 memchecks: probe RAM at ELF entry; iterate offline in local/memdiff/ipu/.

## Audio / Memcard / Pad
- `audio_iop_host.c`: kinds 3/4/7 release chunks; reply status = echo of last cmd buffer state block (#64, exceptions in code; byte 7 0x4B in fades unmodeled); XFER_IN_FLIGHT 1 until next poll; 0x1C emitters key-on next variant, never loop; pause ops set `g_world_paused`; `0x03`/`0x1A` gains GUESSES (x0.45/x0.20), IRX 0x9acc distance model. Engine `buf+0xA40+r*0x40`, listener `+0xC40`; cmd bufs 0x002400C0+i*0xCC0 (poll both). IOP state follows GAME time (`RR_DETERMINISTIC`); replies in EE consumer order; completion side effects after last drain.
- Memcard buffers 64-B aligned. PCSX2 model (#62/#63/#65, `mc_host.c`): fds 0-based; GetDir order + real dates from `mcd_extract.py` `.mcdir`/`.mcinfo` (re-extract parity card after pulling; `cardP0/.mcinfo` must exist); GetInfo latency in presented frames (`rr_clock_det_frame`). Phase shifts: watch `D_0022B1CC`, `RR_MC_TRACE=1`.
- Deterministic runs never read live host input. Pad timeline `libpad_host.c` (#60; first Read frame 25). `D_001EF600[port]+2` active-high byte-swapped (Cross 0x0040, Start 0x0800, Left 0x8000); headless boot needs `cross` at memcard.

## Mods, Sandbox, Parity
- JAL hooks -> `-Wl,--wrap` + `rr_mod_flags`/`__real_`; data fn addrs need `rr_fn`. `run_ab.py`: AI diverges in seconds; strip PS2 reload silence; PS2 refs cached by scn text -> `--refresh-ps2` after stub changes.
- ai_driver swaps car+0x158 (player_info -> AI struct): player_info readers (car_powerup_reset_all via respawn) need the human pointer back (#58).
- 14-car award: `cfg[8]=0x3FFF` overflows `ctx+0xAC4` -> fault in `ui_exit_to_main_menu_and_reenter`. Still CPU car: unlink `gp+0x1178`, car+0xEC=1, control byte car+0xEC+0x34.
- Parity: frame = one `gs_swap_buffers`; Win10 <20348 `rr_loopback --system`; all-zero WAV / `frame 25` exit = broken env; ssim ±0.03 -> `--native-only`; `gp+0xAF4 5` -> Race Selection; PRNG pokes before final track-preview cross.

## Memdiff (`tools/memdiff/`)
- Read `memdiff.md` "Behaviour" first (first moved heap block = cause, diffs inside = consequences). `--compare-only` re-diffs in seconds; native dumps tied to exe -> `--native-only` after rebuild. Native = PS2 minus 0x30000000/0x20000000; `D_xxx` = nearest symbol below.
- Full dumps 0x100000-0x1F00000 (0x1F22xxx camera stack needs explicit `dump`). Region dumps (`dump NAME 0x00900000 0x00700000`, ~4x cheaper) put heap words in `free` class (grep `| NAME | free |` minus `(stale)`, #137). "Exact at F" = diff raw ps2/ vs native/ .bin (base from .json), 1-16-ulp filter, not memdiff.md rows (#137/#145).
- Timing pokes (not bugs): `#! field-phase 1` (CDVD load); Count busy-wait dt 20/21 (`D_001F22C0`, gp+0xBCC); clock-seeded state after `math_rand_sys_init`; `#! music-lag N`; car-physics clock `gp-0x700`=0 (#102); car_select PRNG follows CD load (#68).
- Seeds: `#! rand-seeds`; race seed at replay header 0x24B394 of a PS2 race dump (not a `calls` run, #74); header change -> re-stamp `ps2/ok.json` (#101); scratch scns copy menu_extras' seeds (#92/#98).
- FMV: `D_001EF388`/`D_001EF640` = mpeg_player_run_loop spins; `calls 0x123090` + watchcmp run-lengths find hidden loops (#66).
- PS2 recorder: dumps lag 2-3 frames, arm at frame 3; memcheck misses DMA; `watch` drops stores, logs stale/SQC2 garbage, `sq` = one word, watched qword's PS2 dump can stay stale (#95/#127/#129/#143) -> trust native watch.csv (max 4/run), PS2 values from unwatched dumps. rc=1 only from recorder_stop -> write ps2/ok.json by hand. Load-frame 'writer sequence differs' = noise (#98).
- Native watch of a 128-bit-store/memset word: arm right after an earlier `dump`, native-only (~30 s), then fnoracle the writer. Address -> C store via objdump of legacy .obj (`movss %xmm,OFF(%reg)`); rounding sims compare FULL 32-bit result (#146/#147). Writer histogram `awk -F, 'NR>1{split($6,c," ");print $1,$5"<"c[1]}' watch.csv | sort | uniq -c` = branch divergences; only "PS2 has more writes" is proof (#152).
- Native-only scratch scn: `run.native()`, or `runs/<scn>/ps2/ok.json` = `{"scn": sha1(scn)[:12]}` (copy a ps2/ dir for native-side A/B; race ~20 s).
- capstone misdecodes lq/sq/lqc2/sqc2 -> `ps2tr.binary.disasm`. CRT printf vs Python % round differently: compare raw words (#114).
- Drift chase (#122): scn of full dumps (`wait N; dump bF`, ~3 min) -> last bit-exact dump -> fnoracle per-car fn. First check the object MOVES across PS2 dumps: frozen PS2 vs moving native = PS2 captures diverged (#155).
- Call dumps: `calls ADDR [1 0]` + `RR_PS2_CALL_DUMP=N` = first N calls after the line (per-car 8x/frame: N=16 = 2 frames; ~4 min/3800 frames); first k whose entry RAM shows a word = writer tick (#150). rrec.py snapshots no substitute (#145). Unchanged `calls` scn text reuses cached ref, DROPS calldumps: add a comment.
- Pair by FRAME: PS2 `<fn>_<k>.bin` k from the `calls` line; PS2 calls.csv F+1 = native `<fn>_<F>_<idx>.lcr`, idx over whole run (f3800 = _00.._07). Check counters D_00245C98 / 0x24A11C / D_001F22B8 match; other scratch runs can be 40 vsyncs off (#148/#149/#154).

## fnoracle
- fnoracle "0 call dump(s)" for a late frame: check `[scenario] finished at frame=` in local/memdiff/oracle/<scn>/stderr.log - scratch scenarios end at their last dump; extend with `wait N` (#162). A call-seq DIFFER that only changes the dot depth of the same callee (track_tri_height_normal) with 0 words differ is an inlining artifact.
- ALWAYS `--tol 0`. Compares RAM words + call trees, NOT float returns (#90); no-arg/heap-ptr fns compare few words (#119). Runs on NATIVE inputs: 'agree' doesn't clear a dump diff -> watch earliest differing word (#134); big fn agrees -> check helpers.
- `inputs` valid only if its native run = the memdiff run (check one word vs `runs/<scn>/native/dumps`); applies `#!` headers (#139). `run` OVERWRITES `local/memdiff/oracle/<scn>/`. `inputs NATIVE.lcr PS2_CALLDUMP.bin` -> patch-bisect PS2 words; `read_lcr` pages vs calldump (offset addr-BASE). Surviving 1-ulp: diff (b-a)/t rate fields (#91).
- Host-stack ptr args fail ("unmapped 0x0245xxxx", #131); LCR3 = 4 int args (#132). Never load retail ELF above `text_end()`. `--max` (default 4) caps TOTAL calls: per-car `--max 8 --frames F:F` (~30 s); no F+1 dumps if scn ends at F (#118).
- DIFFER gone under `PS2TR_MASK_ADD=0` -> bisect `PS2TR_MASK_ONLY=lo-hi` (#84/#132); else complement `0-A,B-2000000` (#133). C++ fast path UNMASKED -> `PS2TR_PY_ONLY=1`; `PS2TR_MASK_HITS`.
- `#! mod ai_driver` scns: callers of 0x17B0D8 throttle_steer jal (race_update_cars) differ on human car by construction; judge CPU cars (#135).

- PCSX2 recorder `watch` on a body word (VU0 sqc2 target) FREEZES it in the PS2 capture (#157: r08_af/ag car-7 body vel + actor constant for 20 f, unwatched r08_ad moves) -> never trust PS2 state of watched qwords; capture values with `calls` dumps in a scn WITHOUT watches.

## Stale stack / heap
- COPIED: seed PS2 values / 0x5EED000n env-gated in `build-32/legacy_src` + `--native-only`; only seeded words move => accept (#50/#95). CONSUMED: differs only build-32 vs -trace = host stale stack (#56); constant across PS2 dumps -> `fix_missing_stores` (`padNN[]` hides stores); changing = garbage, settle (#96); behaviour-changing -> `stale_rules.txt`.
- Heap (#54): words before header / node data ptr = slack; heap_alloc 0x120E60 / heap_free 0x121230 / res_ready_enqueue 0x123BE0 find the differing free. Sysheap `FFFFFFFF` pairs = SDK thread stack (`sdk_words.txt`, #55); constant IOP words = IRX constant.
- Packets: compare settled RS qwords (0x1F08F0..); REF tags differing only in address -> compare targets. render_build_draw_constants stale rows accepted (#97).
- memdiff fnoracle `inputs` does NOT list 1-ulp float words even with `--ulp 0` (#159: E99BC8 C5EDB16C vs C5EDB16B missing) -> for a suspected input word read it directly: `fnoracle.read_lcr(lcr)` before/after + PS2 calldump .bin (both start at 0x100000). Also: retail phys_body_step_velocity drag/vel update = VU0 vmulx/vadd (chop), native legacy C under MXCSR RZ already matches.
- fnoracle on a callee whose vector args point into the caller's stack (host 07F7Fxxx) is an ARTIFACT (args zeroed, 'differ' = whole output); test the CALLER with --tol 0 and split by reading retail insns (ps2tr.binary.original_insns(functions()[ADDR]), Insn.addr/.mnemonic/.ops; R5900 COP1 funct 0x18 adda 0x1A mula 0x1C madd show as .byte) (#160).
- FPU mula/madd/adda chains (dot products written as plain C sums) need ee_fpu_mask.txt lines too: PCSX2 recMADDtemp -> FPU_ADD masks guard bits on the ACC add, so an unmasked C sum lands 1 ulp off retail (car_collide_resolve d2, #161). When a function DIFFERs by 1 ulp, first check whether its FPU adds/madds are in the mask list.
- Call-dump frame labels are NOT native frame numbers (#163 r08_al: PS2 00143150 'f4264' k0..7 == native lcr 04266_*): before reading a calldump-vs-lcr diff, cross-match one car object against all k (min diff count) to find the offset; and compare per car the object of the car being called (whole 0x2A000 stride), not one address range for all calls. A car-trace 'split' of an AI car can be rubber-banding (ai_update_car_throttle_steer speedLimit via race_dist_to_nearest_player) = consequence of another car's older divergence.
- memdiff (#164): to bracket when an object first diverges, grep its blk@ADDR in memdiff.md "game: objects in first-divergence order" — the row's dump is the first dump where it differs, the previous dump is exact; costs no run.
- fnoracle `run` dumps only 4 calls by default (`--max`): per-car functions called 8x/frame need `--max 16` or cars 4-7 are never checked - #164 "0 differ" on physics_tick missed car 7 this way (#165).
- EE FPU guard bits: the particle random-range idiom `(base + spread*2*rnd) - spread` (fx_emitter_spawn_particles:381, fx_obj_emit_particle:168) needs an ee_fpu_mask line wherever it appears; when a caller's fnoracle DIFFERs on freshly emitted particle words, fnoracle the emitter (fx_obj_emit_particle) before masking the caller (#167).
- fnoracle dumps only pointer-arg targets: a void(void) function (e.g. phys_pairs_solve_all) yields "0 words agree, 0 differ" — not evidence of agreement; watch its globals instead. --max N caps dumps from the start of --frames, so per-car functions (x8/frame) cover only N/8 frames.
