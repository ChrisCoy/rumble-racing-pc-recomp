# Memdiff work queue (native vs PCSX2: RAM, writers, function oracle)

Driven by `python tools/agent_loop/run.py --profile memdiff` (prompt `tools/agent_loop/prompts/memdiff.md`).
Tools: `tools/memdiff/README.md`. One item per iteration; top of the Queue first. Keep this file < 120 lines:
fixed items move to Settled as one line.

## Scenarios
| scenario | what | last result (date) |
|---|---|---|
| sandbox_drive | Debug Sandbox arena, PRNG pokes, 9 dumps d000..d300 while driving | 2026-12-13 #38 (fresh PS2 ref; script VM seed pokes): d000 exact 4.44k / ulp 902 in 72 objects, d030 4.46k in 72, d300 4.43k in 78; 2026-12-13 #37 (reply music entries at the poll): d000 exact 4.48k / ulp 902 in 74 objects, d030 4.50k in 74, d300 4.46k in 80; 2026-12-13 #36 (music-lag 8.15 + deferred chunk release + host-ptr fp): d000 exact 4.48k / ulp 902 in 74 objects, d030 4.50k in 75, d300 4.46k in 80; 2026-12-13 #35 (IOP queue model): d000 exact 4.48k / ulp 902 in 76 objects, d300 4.47k in 82; 2026-12-13 #34 (no port change, stale-stack A/B): d000 exact 4.54k / ulp 902 in 76 objects; #33 (cam_hover_update add mask): d000 exact 4.54k / ulp 902 in 76 objects, d300 4.52k in 82; 2026-12-13 #32 (shadow vf24..27 stale lanes): d000 exact 4.67k / ulp 1.17k in 98 objects, d300 4.53k in 85; 2026-12-12 #31 (channel-volume 0x0A packets): d000 exact 4.67k / ulp 1.17k in 98 objects, d300 4.53k in 86; 2026-12-12 #30 (IOP reply packet/buffer/ack model): d000 exact 4.68k / ulp 1.17k in 99 objects, d300 4.54k in 87; 2026-12-12 #29 (audio status bytes, 2 hal regions): d000 exact 4.70k / ulp 1.17k in 101 objects, d300 4.65k in 90; 2026-12-12 #27 (fresh PS2 ref; load-screen path poke): d000 exact 4.81k / ulp 1.17k in 106 objects, d030 10.9k, d300 4.66k / 1.45k in 93; 2026-12-12 #26 (uncached payload alias + host-ptr mapping): d000 exact 4.81k / ulp 1.17k in 107 objects, d300 4.67k / 1.45k in 94; 2026-12-12 #25 (particle timer add mask): d000 exact 4.81k / ulp 1.17k in 110 objects, d300 4.67k / 1.45k in 99; payload offset = PS2; 2026-12-12 #24 (fresh PS2 ref; tick accumulator + HUD pulse pokes): d000 exact 20.35k / ulp 821 in 108 objects, d300 12.84k / 1.0k in 95; 2026-12-12 #23 (fresh PS2 ref; field-phase + pad counter pokes): d000 exact 20.35k / ulp 821 in 110 objects (pad tick/frame/field gone; new D_001F22C0 +1, Queue 1), d300 12.84k / 1.0k in 97; 2026-12-12 #21 (decomp pad layer + libpad host, reset vsyncs): d000 exact 20.34k / ulp 821 in 110 objects (pad 85 words gone; field latch + ~11 derived words new, see Queue 1), d300 12.8k / 1.0k in 98; 2026-12-12 #20 (no port change, stale stack settled): d000 exact 20.4k / ulp 821 in 108 objects, d300 12.9k / 1.0k in 96; 2026-12-12 #19 (screen mtx mask): d000 exact 20.4k / ulp 821 in 108 objects, d300 12.9k / 1.0k in 96; 2026-12-12 #18 (frame counter): d000 exact 20.4k / ulp 1.05k in 111 objects, d300 12.9k / 1.2k in 99; 2026-12-12 #16 (clock class): d000 exact 56.9k in 111 objects + 41 clock words, d300 67.0k in 99; 2026-12-12 #15 (det. audio clock): d000 exact 56.9k / ulp 802 in 117 objects, d300 67.0k / 1.1k in 105; #14 (boot heap allocs): d000 exact 87.55k / ulp 802 in 126 objects, d300 116.0k / 1.1k in 114; 2026-12-12 #12 (-frounding-math): car struct no longer diverges in any dump; d000 exact 87.6k / ulp 802 in 128 objects, d300 116.0k / 1.1k in 116; 2026-12-12 #11 (EE newlib sinf/atanf): d000 exact 87.6k / ulp 818 in 130 objects (car struct no longer at d000, first at d030), d300 116.6k / 4.3k in 140; 2026-12-10 #8 (mixed-file ~ranges): d000 exact 88.1k / ulp 14.3k in 169 objects, d300 117.3k / 18.1k; #7 (add masking): d000 exact 88.5k / ulp 14.7k in 174 objects, d300 118.0k / 18.4k; #6 (EE FPU mode): d000 exact 89.3k / ulp 15.2k in 189 objects, d300 123.0k / 17.4k; #5 (pokes at FE==0): d000 exact 90.9k / ulp 24.0k in 223 objects, d300 128.0k; 2026-12-09 #3: d000 exact 100.7k / ulp 21.9k (d120 120.3k, d300 135.2k); #2: d000 100.9k in 237 objects, dumps now same frame (273/273); hal 287 words; noise 0 (native deterministic clock), PS2 noise 0 |
| sandbox_heap | sandbox load with `calls heap_alloc`, then `watch` car x/z | 2026-12-13 #37: calls/watches identical, s000 exact 4.48k in 79 objects; 2026-12-13 #36: calls/watches identical, s000 exact 4.48k in 79 objects; 2026-12-13 #35: calls/watches identical, s000 exact 4.48k in 79 objects; 2026-12-13 #33: calls/watches identical, s000 exact 4.54k in 81 objects; 2026-12-13 #32: calls/watches identical, s000 exact 4.67k in 100 objects; 2026-12-12 #31: calls/watches identical, s000 exact 4.67k in 102 objects; 2026-12-12 #30: calls/watches identical, s000 exact 4.68k in 106 objects; 2026-12-12 #29: calls/watches identical, s000 exact 4.80k in 107 objects (before hal regions); 2026-12-12 #26: s000 exact 4.8k in 110 objects (was 172: trace-exe host ptrs unmapped); 2026-12-12 #25: calls/watches identical, s000 exact 4.9k; 2026-12-12 #21: calls/watches identical; 2026-12-12 #19: calls/watches identical, s000 ulp 821; 2026-12-12 #18: calls/watches identical; 2026-12-12 #15: calls/watches identical, s000 exact 57.1k; #12: 484/484 heap_alloc + car x/z 61/61 identical, s000 ulp 802; 2026-12-12 #11: car x AND z identical (61/61 writes, frames 274..334), s000 ulp 14.3k -> 818; 2026-12-10 #8: car x equal through frame 309 (first 1 ulp at 310), car z equal 274..334; #6 re-recorded (pokes at FE==0): 484/484 heap_alloc identical, car x/z 1-3 ulp at frame 274; 2026-12-09: 484/484 heap_alloc calls identical (size/mode/align/caller/frame); car x first differs at the first watched write (frame 274) |
| boot_menu | retail boot to main menu, 6 dumps | not run through run.py yet (heap_probe scratch run: heap layout identical) |

## Queue (open divergences, highest priority first)
1. **`D_001F08DC`+0x244 (0x1F0B20, PS2 0x00959520 / native 0) + `D_00243840` 0x2452D0 (40 w, PS2 small floats / native 0), d000 first** (first game-side bss divergences). next: memdiff the earliest dump, `watch` 0x1F0B20 from frame 3 (sandbox race init runs in the boot frames, so writes before frame 3 need `calls` on the init fn instead), watchcmp.
   Also open: `D_00243840` 0x2452D0 (40 w), `*(D_FFFFEB70+0x630)` / `*(D_001F08DC+0x584)` ulp words, VU0 1-ulp particle velocities (+0x44), `*D_001EFB90`+0x12E1C, `*(D_001F08DC+0x58C)` 0x8512E0 (40 w), `*D_001F3AEC` 0x9A3DEC (= +1 tick/48 accumulator, settled-timing candidate), sandbox_heap `*(D_001F1BE0+0x4)` 0 vs -1.0f.

## Settled
- #38 script VM seeds `*D_001F21C0`+0x10..1C (SCRIPT_VARS[4..7]) + `*D_001F21C4` (32 SCRIPT_RAND words, read by script_eval op 11): script_vm_init draws math_rand_next_b() % 1000 in game_mode_init right after the Count-seeded math_rand_sys_init (sandbox: boot frames, watches from frame 3 see no writes on either side) -> clock-seeded like #27, PS2 values poked at d000 in sandbox_drive.scn; d000 objects 74 -> 72 (exact 4480 -> 4444, only those 36 words), all 9 dumps. | #37 IOP reply music-entry count 0x1F27D40 (d030): PS2 frame 304 = poll dispatches audio_iop_music_ring_dec (0x1B68E0 from 0x1AB968) then the kind-3 refill, so its own kind-5 reply carries 0 entries; host ring drains at the vsync (det_audio_advance) -> entries computed in audio_poll_iop_reply into the reply being read, kind-5 reply only counts drops since. d030 objects 75 -> 74, sandbox_heap identical.
- #36 tx-table music-chunk slot (0x1F4810.., d030/d090) + stream pool/release ring d030 (6120 w): two causes. (a) phase: PS2 starts the boot music stream at frame 11 (native 5; IOP module loads take vsyncs) + ~2 frames SPU2 start, so every race music chunk is submitted 8 frames later (calls 0x1B6290: 304/363 vs 296/354; period 58.15 = 21392 smp @22.05 kHz) -> load-timing phase like the field phase: `#! music-lag 8.15` (RR_DET_MUSIC_LAG, native holds the first music stream N vsyncs; fitted window 8.12..8.2 on both refs). (b) host released kind 3/4/7 chunks synchronously, PS2 from audio_iop_sif_handler after the frame's last stream_chunk_release_drain -> `rr_aiq_defer_release` until gs_swap_buffers / next poll. Plus tool false positive: memdiff mapped native words that equal the PS2 word (music data 0x02101F00 = a host fn addr) to a PS2 fn addr -> normalize_native skips equal words. d000 objects 76->74, d030 86->75, d300 82->80. | #35 AUDIO.IRX queue words 0x1F4010..58 + tx table 0x1F4800 (60 w, d000): host audio_iop_submit/send_ctrl skipped the EE-side bookkeeping -> `rr_aiq_job` models audio_iop_enqueue + pump_queue (D_001ED110 types, IOP heap 0x96E00/0x100000 from init, alloc_stream_rings, SifCmdHeader) + synchronous release; queue_reset/reset_stream_ptrs/ring resets as decomp; ring in-flight counts follow the host ring counts down at each reply (= PS2 dec entries 6/8/12). Words = PS2 in 7/9 dumps (d030/d090 music slot -> Queue 1); d000 exact 4541 -> 4484.
- #34 collider template stale stack (`blk@00D34AC0`/`blk@00D35840` +0x44 = 0x4E800000 = cam_hover_rig_create's stack_buf sp+0x84 never written; `blk@00C3E880`+0x6C = 4 = car_create template sp+0xAC): ACCEPTED stale stack. A/B env-gated seed of the 3 PS2 words after phys_collider_base_init's memcpy (build-32/legacy_src): exactly those 3 words leave the diff in all 9 dumps, ulp and every other word unchanged => never read. Corrects #13's 'obj+0x6C recorder artifact': it is 4 on PS2 in the dumps.
- #33 `D_001F3AEC` 0x1F3FE8 shadow fade + camera block 0x01F22FC0 drift: chain shadow_cull_sphere <- camera view <- cam_hover_update rig 0xD33AC0 (+0x30, body 0xD34080 force x/z) 1 ulp from its 2nd call (frame 4). fnoracle said "agree" only because of its default `--tol 1e-5`; `--tol 0` DIFFER, gone under PS2TR_MASK_ADD=0 -> missing PCSX2 add mask in the mixed FPU/VU0 file -> `cam_hover_update:~41-151` (VU0 helper bodies excluded); oracle exact frames 4..19, camera block = PS2 in all 8 dumps, d000 objects 98 -> 76.
- #32 shadow quad buffer `*(D_001F3AEC+0x488)` (ctx+0x484 dst, 0x8E5FE4.. = dst+0x44/54/64/74 `.y/.w`): dyn_shadow_collect_quads stores the stale .y/.w lanes of vf24..vf27 (left by math_euler_to_matrix's rows, already in host `rr_vu0_vf`); prep dropped its `sqc2 $vf24, 0x00(%0)` because `_VU_QW_LINE` took decimal offsets only -> uninitialized host stack. legacy_common accepts hex offsets and emulates sqc2-only blocks; object gone in 9 dumps, d000 objects 99 -> 98.
- #31 audio cmd buf 0 slots 1..4 (0x240140..0x240200, opcode 0x0A ch2..5 = 0x38/0x40/0x4B/0x40, sent once at boot before frame 1, so no recorder write): override of func_001AC3F0 (audio_set_channel_volume) only fed the host mixer; retail does `pkt = audio_cmd_alloc(0xA); pkt[1]=ch; pkt[2]=vol` -> override builds the packet too. d000 objects 99 -> 98.
- #30 IOP reply packet `D_001F3680` (named `D_001F3641`) + reply data 0x1F27D40 + ACK/tx tables 0x1F4080/4800: host kind-5 submit never built AUDIO.IRX's answer -> audio_iop_host.c models it (status data[4..15], opcode-6 entry per consumed music chunk, SIF packet dsize 0x2C0 / IOP src 0x924C0|0x92780 by slot parity / slot = reply#&7, state 3; decomp-like poll + ACK; queue_reset slot ids); PS2 one reply ahead from boot (scn ack30 `calls 0x1B66E0`, 272/272 acks) -> counter starts at 1. d000 objects 101 -> 99.
- #29 audio status bytes gp+0x1FD4/D6/D9/DB (`D_001F36C4`, copied to cmd buf `D_002400C8`) + XFER_IN_FLIGHT 0x1F31D8: AUDIO.IRX reply reports 0x3B/0x2A/0x4B/0x40 in every PS2 dump (boot f30, menus, races); host faked 1/ring-active/0 -> constants; IN_FLIGHT stays 1 after submit until the next poll (decomp protocol). SIF cmd table 0x1F30E0 and crt0 args 0x1F5C00 (argc/argv/ELF path, game_main ignores them) -> hal (sdk_words.txt). d000 objects 106->101.
- Load-screen path `D_001F2980` (PS2 LOCDA\DA1.LSC, native FEND\HELPX1.LSC): game_mode_init seeds the PRNG from Count and draws
  rand_a%101 for it in the same frame (no poke point) -> clock-seeded, poked to PS2 at d000; objects 107 -> 106 (#27).
- `D_001F1B80` quad-batch base lacked |0x30000000: host gs_payload_cursor override stripped the EE uncached alias -> returns
  it; deref sites mask 0xCFFFFFFF (legacy_common.fix_uncached_payload, 5 sites); gone in 9 dumps (2026-12-12 #26).
- Host-ptr words (`*(D_001F1BE0+0x4/0x18/0x1C)`, `D_FFFFEB70+0x42C`, heap 0016A030 x36): memdiff false positive - nm of build-32
  used for trace-exe runs (now native/exe.txt) + `func_XXXXXXXX` host names unmapped; sandbox_heap 172 -> 110 objs (#26).
- GS payload offset `g_gs_ot->payload_offset` 0x1F08B0 (`D_FFFFEB70`+0x650 = gp-0xE40; mgr 0x1F0890) +9..21 qw: native particles died 1 frame early (one billboard batch less from frame 225): fx_particle_sim_update `timer -= dt` (+0x38) needs PCSX2 add guard-bit masking, file is mixed FPU/VU0 -> `ee_fpu_mask.txt` fx_particle_sim_update:~24-48,154-156 (VU0 helpers + COP2 diff vector, from disasm); life bit-exact (sim 1.5-12dt: masked 3FA66668 = PS2), payload offset = PS2 in 9 dumps, d000 exact 20.3k -> 4.8k (2026-12-12 #25).
- Race tick accumulator `D_001F22C0` +1 (+ HUD pulse `D_001ECF90/94`, hud_render_player_overlay): first race dt =
  Count from timer_start to the end of race_wait_frame_budget's busy-wait (1 NTSC field, ends at the VSync irq) ->
  PCSX2 rounds 20 (#21) or 21 (#23) by cycle phase; later dts equal (scn/tick23). Aligned by d000 pokes (#24).
- Load-wait length (190 vs 176 vsyncs) -> pad tick `D_001EF388`, pad frame `D_001EF640`, field latch `D_001EF380`: PCSX2
  CDVD seek/readahead timing (scn/cdread.scn: same 174 reads); aligned by d000 pokes + `#! field-phase 1` (#23).
- Pad state `D_001EF390` PadState[2] + read bufs `D_001EF600` + `D_001EF38C..E` (85 words): the host pad override
  replaced pad_init/pad_poll_all/pad_poll_port with a fake that never ran the mode state machine (mode 99, type 4/4,
  IDs 7/7, actuator map, has_act, unk1 0x79, pressure bytes) and vibration was stubbed. The whole decomp pad layer
  (15 engine/platform/pad files) is now compiled; the host boundary is libpad (src/game/overrides/libpad_host.c: a
  DualShock 2 like PCSX2's). PadState/read bufs = PS2 in all 9 dumps. libpad DMA areas 0x1EF400..0x1EF5FF (padman/SIF,
  only passed to scePadPortOpen) are classed hal via new tools/memdiff/sdk_words.txt. gs_reset_display_field/frame
  were stubs (3 PS2 vsync waits missing) -> now compiled (2026-12-12 #21).
- Render state +0x230 slot 0x1F0B20 (PS2 00959520/0) + ~45 packet copies (0x590d50.., `*(D_001F08DC+0x58C)` 0x8512E0
  001FF1E8/0): ACCEPTED stale stack. render_build_draw_constants never writes out_consts+0x00..+0x08 (only +0x0C=2.0,
  +0x10 if part, +0x20, +0x30); callers pass stack slots (render_obj_draw mat_b sp+400 = final writer of 0x1F0B20,
  scene_vis_submit_sector stack_mat2 sp+192 = the 0x8512E0 copies, track_render_env_passes sp+0xC0 = 0 on PS2 too).
  A/B seed in build-32/legacy_src: only those words change (45 -> = PS2), no other game word in 9 dumps (2026-12-12 #20).
- Render matrix m[3][2] 1 ulp (0x1F0928 = camera base matrix cam+0x178, stack camera 0x01F22FC0): math_build_screen_mtx denom `-f19 + 2048` (f19 ~0.005, huge exponent gap) needs PCSX2 add guard-bit masking; the file is mixed FPU/VU0 so it was unmasked. `ee_fpu_mask.txt` math_build_screen_mtx:28-30; proved by fnoracle camera_build_view_matrix DIFFER that vanishes with PS2TR_MASK_ADD=0. 296/296 rs38 writes identical; d000 objects 111 -> 108, ulp 1054 -> 821 (2026-12-12 #19).
- Frame counter `D_001EF384` (gp-0x236C) 0 natively + field parity `D_001EF380`: the host gs_swap_buffers override
  (gs_ot_kick.c) dropped the original's `D_001EF384++` and `D_001EF380 = (sceGsSyncV()==0)`, so gfx_begin_frame double-
  buffer parity, track_render_env_passes spin angle (9 identical pass matrices), fx_tube/debris phases ran at frame 0.
  Override now increments + latches field from `rr_clock_field()` (vsync index parity; phase = PS2 in all dumps);
  found from the 0x1F0928 watch (PS2 9 distinct env-pass values, native 1). d000 exact 56.9k -> 20.4k (2026-12-12 #18).
- Render/OT/timer words (`g_gs_ot_dmac_handler`..`D_001F08DC`, `D_001F1F10`+0x10.., `D_001F2090`.., `D_001F4AD0`,
  `*D_001F4D30`+4; 41 words/dump): all raw COP0 Count readings or hardware timing, not bugs. TimerMgr base/last ticks +
  5 TimerSlot start/stop (0x1F1F20, timer.h), timer_elapsed u64 snapshots, perf tracker samples/total/average (EE load
  %, PS2 19..42), race_present elapsed/last/delta, gs_ot_kick + VIF1 DMAC-handler times (C0/C4/C8; native override has
  no DMA), replay header seed = mfc0 Count, AddDmacHandler id (3 vs HAL stub 0, only fed to RemoveDmacHandler). PS2
  epoch includes BIOS boot + per-instruction cycles, so they can never match the deterministic clock. Derived state
  stays compared and equal: dt D_001F22B4, load factor D_001F08CC (0 both), slot running flags, tracker index.
  memdiff now classes them **clock** (`tools/memdiff/clock_words.txt`); d000 game objects 117 -> 111. Caveat: the
  load-adaptive paths (particles at D_001F4B1C >= 0x47, LOD/cull when D_001F08CC > 0) can never trigger natively;
  not reached in sandbox_drive (2026-12-12 #16).
- Stream system (`*D_001EFB90` buffer pool 30k words, music ring D_001EF780/880/884, D_001EF76C, D_001EF990/994,
  D_001EF9E0 slot offsets, D_001EFBA8): music ring read index 0x13 vs PS2 0x18 at d000 = native consumed 5 fewer
  chunks. audio_update refills from audio_iop_music_ring_free_slots, which the host model drains in the miniaudio
  callback at WALL-CLOCK speed while the RR_DETERMINISTIC game runs unpaced. Deterministic mode now opens no device
  and host_clock.c mixes the game-clock's 48 kHz frames at each virtual vsync (det_audio_advance); ring indices equal
  PS2 in all 9 dumps (d030 one refill 1 index early: synchronous CD read, gone by d060); d000 exact 87.6k -> 56.9k,
  objects 126 -> 117 (2026-12-12 #15).
- Extra PS2 0x48A0 heap bytes before frame 1 (`g_heap_sys_bytes_used`, top chunk `D_001DC370`): the host overrides
  cdrom_init (cdrom_host.c) and audio_iop_init (audio_iop_host.c) skipped the game's heap_sys_alloc(0x2000,0x10)
  (sceCdInitEeCB buffer, D_001EEFA8) and heap_sys_alloc(buf_size+0x40,0x40) (IOP transfer buffer, D_001F4020/405C).
  Found by PCSX2 bps on _malloc_r/malloc from boot + get_backtrace (local/memdiff/scratch/boot_malloc.py). Overrides
  now allocate; heap words gone, sandbox_drive -2 objects per dump, sandbox_heap calls/watches identical (2026-12-12 #14).
- Collider `blk@00C3E880`+0x44..0x4C (3 words, d000..): ACCEPTED stale stack, not a port bug. car_create builds the box
  record at sp+0x40 and never writes sp+132..140 (4th lane of the half extents + 2 words); phys_collider_base_init
  memcpys src+0x10..0x70, so PS2 copies earlier callers' stack garbage, native copies the zeroed host `rr_frame_`.
  Proof (A/B, env-gated seed of the PS2 values in build-32/legacy_src car_create): the block matches and no other game
  word changes in all 9 dumps => never read. Irreducible on host (bytes come from other files' frames). obj+0x6C is
  0 on both sides (the PS2 watch "4", pc 00119624 = a jr ra, was a recorder artifact) (2026-12-12 #13).
- Car struct diverging d000..d030 (car+0x9E4/0x9E8 a few ulp from spawn, then the car matrices): clang
  constant-folded `car->unk114 * 93.8666f * 0.0008f + 0.056319956f` in actor_player_car_init for the 140/160/180
  branches in round-to-nearest (EE: RZ at run time). Legacy code now compiles with `-frounding-math` (CMakeLists;
  ee_fpu_cc.py masks the constrained fadd/fsub intrinsics too); found with watch (writer) + objdump (phi of folded
  constants); sandbox_drive car struct equal in all 9 dumps, d300 ulp 4.3k -> 1.1k, objects 140 -> 116 (2026-12-12 #12).
- Car physics drift from frame 5 (115 car words) + trig/atan tables `*D_001F2044`.. (8.5k ulp, "host libm"):
  math_init_trig_tables fills sin/atan LUTs with sinf/atanf and the port used the host libm. Now newlib's float libm
  from ps2-decomp/src/sdk/libm is in legacy_sources32.txt (sinf cosf tanf atanf floorf + kernels/rem_pio2f/scalbnf/
  copysignf) and prep renames calls to `ee_*` (`legacy_common._EE_LIBM`), masked as whole files; tables bit-exact,
  sandbox_drive d000 ulp 14.3k -> 818, objects 167 -> 130, car x/z = PS2 through 334 (2026-12-12 #11).
- fnoracle "retail far off" on car_update_drivetrain/car_engine_update (rpm reset to 1000): SLUS_201.74 has one
  exec section 0x100000-0x1EEF80 that holds .rodata/.data too, so make_machine overwrote the captured runtime
  .data with ELF initial values and compare skipped .data writes. fnoracle now restores captured pages above
  text_end and compares them (`fnoracle.text_end`, `ol.compare(skip=)`); both functions agree at --tol 0 (2026-12-12 #10).
- Car x 1 ulp at frame 4 (carspawn2): PCSX2 masks the smaller add operand's low expdiff-1 bits (iFPU.cpp
  FPU_ADD_SUB, also ACC/madd forms); ps2tr `pcsx2_addsub_mask`, native `tools/ee_fpu_cc.py` IR rewrite of listed
  files/lines (`tools/ee_fpu_mask.txt`, `ee_fpu_mask_gen.py`); carspawn2 c006 0 game words, sandbox_drive d000
  objects 189->174, d300 exact 123.0k->118.0k (2026-12-10 #7).
- Car physics ~400 words 1-3 ulp per tick vs retail: native ran SSE round-to-nearest; EE add/sub/mul round toward
  zero (no denormals) while div/sqrt/soft doubles round to nearest. Game thread now MXCSR RZ+FTZ+DAZ
  (`rr_ee_fpu_enter`, src/game/overrides/ee_fpu.c; `RR_EE_FPU=0` = old mode for A/B) and launcher
  tools/ee_fpu_cc.py brackets legacy_src divss/sqrtss/*sd ops with `ldmxcsr rr_mxcsr_div/game`; tick bit-exact vs
  ps2tr, sandbox_drive ulp 24k->15k, objects 223->189 (2026-12-10 #6).
- Car first-tick drift (2400 ulp at frame 4) and PRNG indices/tables differing at d000: scenario poked the PRNG at
  STATE==4, but the sandbox load already runs the first car_update_physics_tick, which draws g_rand_b_table
  (proved: fnoracle `inputs` + interpreter bisect, only g_rand_b_table flips car x to PS2's). Pokes moved to FE==0
  in sandbox_drive/sandbox_heap; d000 exact 100.7k -> 90.9k, PRNG equal (2026-12-10 #5).
- Sin/cos table index off by one (math_euler_to_matrix, fx_tube_sys_init, car_fx_spawn_attach_pair,
  car_mesh_update_anim, hud_dial_build_geometry): `(s32)(16384/(2pi) * angle)` - EE mul.s rounds toward zero, SSE
  to nearest, so pi/4 -> 2047.99997 became 2048.0 natively. Host shim `ps2_mul_s`/`ps2_cvt_w_s` (gen_host_shim.py)
  + prep rule `legacy_common.fix_ee_trig_index`; sandbox_drive exact words -0.2k..-7k per dump (2026-12-09 #3).
- Race step dt (D_001F22B4) 18 vs 20 on the 2nd race frame -> timers/ticks/dump frames off by one frame: native
  `gs_wait_vsync` did not move the deterministic clock to the vsync (PS2 blocks there; game_run_race_mode does
  gs_wait_vsync -> timer_start). `rr_clock_wait_vsync()` in host_clock.c, deterministic mode only (2026-12-09).
- Tool fixes: watchcmp PS2 values one write behind (`_stored_bytes`, 12-10 #5); fnoracle host fn pointers -> `normalize_host_ptrs` (12-09 #3); PCSX2 memcheck stops on unrelated stores dropped (`ps2_run.py` Watcher); heap layout identical via newlib malloc + PS2 sbrk (`ps2_heap_host.c`), run noise -> `RR_DETERMINISTIC=1` (12-09).
