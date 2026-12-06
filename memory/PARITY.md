# Parity work queue (native vs PCSX2)

Driven by `python tools/agent_loop/run.py --profile parity` (prompt `tools/agent_loop/prompts/parity.md`).
Tools: `tools/parity/README.md`. One item per iteration; top of the Queue first. Keep this file < 120 lines:
fixed items move to Settled as one line.

## Scenarios
| scenario | passes | last result (date) |
|---|---|---|
| boot_menu | video audio | 2026-12-06: video 3/5 (after_memcard_060/260 = title, ssim 0.22); timing state 4 at native 746 vs PS2 780 (-34); audio boot SILENT/DROPOUT, after_memcard SHAPE/LEVEL/DROPOUT |
| menu_music | audio | 2026-12-06: menu SHAPE/LEVEL (native -25.7 dBFS vs PS2 -35.0, env_corr 0.20) |
| title_attract | video | 2026-12-06: 8/24 ok; bad = title frames t_000..t_015 (ssim ~0.2, frame-mode prim vs PS2 field); timing state4 -34 |

## Queue (open mismatches, highest priority first)
1. **title_attract / boot_menu: title screen logo zoomed, copyright line missing** (screen 100, state 1, ~frames
   430-740 native). Native shows the EA/Rumble logo ~1.2x wider and ~2x taller than PS2, and the
   "(c) 2001 Electronic Arts..." line is missing. The main menu (state 4) matches.
   Findings so far:
   - Title frames draw only 4 tris, all under the field draw env (y_scale=2, XYOFFSET ofy 0x7900, scissor y 0..223).
     The menu draws thousands of tris under the same y_scale=2 (ofy 0x7908, FRAME 0xFF00000001080000) and matches.
   - The background is drawn by `ui_draw_wave_background` (ps2-decomp/src/game/ui/ui_draw_wave_background.c).
     With no grid it uses `prim_draw(6, pos, NULL, uv, 2)`: a sprite with pos (0,0)-(1,1) and uv (0,0)-(u_scale,v_scale)
     from D_001F2B1C[7],[8]. TEX0 comes from the struct: [0]=TBP, [1]=PSM, [4]=TBW, [5]=log2w, [6]=log2h.
     Otherwise it uses `prim_draw(3, ..., 0x600)` on the grid.
   - The bimg is decoded by the override src/game/overrides/ipu_decode_image.c (IPU IDEC -> RGBA ->
     sceGsSetDefLoadImage/ExecLoadImage).
   - Suspects: the sprite path (`prim_draw` type 6 / prim_set_screen) under y_scale 2; bimg dims/UVs (u_scale/v_scale
     vs the decoded size); the copyright line is probably a separate text/sprite draw that the native run skips or
     clips (scissor y 0..223?).
   - ROOT-CAUSE LEAD (iter 2026-12-06 #1, title_attract ref now cached: 8/24 ok, only title frames bad):
     PS2 at title (probe at frame ~610, scratch probe.py reading RAM): prim ctx (g_prim_ctx 0x1EB0B0) screen_w/h = 512/224,
     aspect (1,0.5), vp 512x448, screen_mtx = diag(512,224) + offset (1792,1936) (field mode: sprite 512x224, ofy 0x7900).
     Native at title: sprite verts 1792..2304 x 1824..2272 (512x448), i.e. prim_set_screen(512,448,1,1) = FRAME state from
     gfx_init_frame_state/gfx_enter_frontend_display (kick 436, frontend_show_loadscreen at the end of game_mode_init) and
     NO later prim_set_screen(512,224,1,.5). Native log of prim_set_screen calls: kick 1 (prim_init), 436 (448); nothing after.
     With frame prim + field GS env (scissor 0..223, ofy 0x7900 from the db env replay in gs_swap_buffers) native shows
     the centre band of the image 2x zoomed = exactly the observed picture. The scissor 0x00DF000001FF0000 on PS2 is
     the same (ctx+0x290), so GS env is not the difference; the prim matrix is.
     The field restore on PS2 must come from: gfx_clear_frame_pass / gfx_enter_race_display (game_wait_load_and_enter_race
     line 44, runs when GP8(0xaf4)==4, so NOT during the title), mpeg_render_end:100, dyn_shadow_render_pass:228 or a
     second prim_init (frontend_gfx_init:45 / game_mode_init:96,151). PS2 PCSX2 breakpoints on those after launch only
     reported the first prim_set_screen (ra 0x16fccc, prim_init, "frame 0") -> bp hits after the first looked lost; trust RAM
     probes more than bp logs. Tried: calling mpeg_render_end() at the end of the mpeg_play_file override: no effect on
     title (loadscreen at 436 sets frame again), reverted. Ruled out: scissor/XYOFFSET (PS2 shows same ctx+0x290),
     native bimg dims (512x448 tex 512x512 TBW 8, uv 0..1 x 0..0.875 correct).
   - Next: find which function sets prim field state before the title on PS2: probe with a watchpoint on
     g_prim_ctx+0xA8 (screen_h) from game start (set while paused at boot), or read the ra chain; then make the native
     flow call it (candidate: native skips a call in game_mode_init/frontend_show_loadscreen path or the intro override
     ordering: native override frontend_play_intro_movies calls gfx_init_frame_state itself; compare with decomp which
     calls gfx_screen_fade_loop(0,0) and a long tail incl. fade).
2. **Title -> menu timing: native reaches state 4 34 frames earlier** (boot_menu timing check: native 746, PS2 780). The frame counter is per gs_swap_buffers on both sides, so
   the cause is likely a wait the native side shortens (CD/stream load, memcard, FMV/audio sync, a timer the
   port ticks per frame vs. PS2 per vblank).
3. **Audio: menu music brighter/louder than PS2** (menu_music, the calibration scenario; user reports "som mais
   agudo" and dropouts). Spectrogram (runs/menu_music/cmp_audio/spec_menu.png): native has broadband energy up to
   10 kHz on every note, PS2 is band-limited and ~9 dB quieter; PS2 music also seems to start ~5 s later after state
   4. Hypotheses: 22050 Hz voices upsampled to 48 kHz without interpolation/filter (imaging = extra highs), missing
   SPU2 gaussian interpolation, missing master/voice volume or ADSR scaling, a VAGM pitch register mis-scaled.
   Then the boot segment (PS2 has sound during boot/memcard check, native silent) and after_memcard (FMV audio).
   Tool caveats: PS2 audio on this Win10 19045 box is endpoint loopback (keep the desktop silent while recording);
   long segments mixing FMV and menu do not align with one lag: add `mark`s (`until` on STATE) to split them.
   Known suspects: VAGM sample rate handling (commit 04a9666 changed it), FLM audio at 22050 Hz stereo resampling,
   miniaudio device buffer underruns when the game loop stalls (look at `underruns` in audio.json: exact-zero runs
   are device starvation, not game data).
4. **Coverage: add scenarios** for menu -> 1P race (in-race video + engine/music audio), the intro FMV (audio
   sync), pause menu and results screen. One scenario per iteration, then file its mismatches.

## Settled (fixed or proven benign; one line each: what, cause, commit)
- (none yet)
