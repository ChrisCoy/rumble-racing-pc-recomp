# Parity work queue (native vs PCSX2)

Driven by `python tools/agent_loop/run.py --profile parity` (prompt `tools/agent_loop/prompts/parity.md`).
Tools: `tools/parity/README.md`. One item per iteration; top of the Queue first. Keep this file < 120 lines:
fixed items move to Settled as one line.

## Scenarios
| scenario | passes | last result (date) |
|---|---|---|
| boot_menu | video audio | 2026-12-06: video 3/5 (after_memcard_060/260 = title, ssim 0.22); timing state 4 at native 746 vs PS2 780 (-34); audio boot SILENT/DROPOUT, after_memcard SHAPE/LEVEL/DROPOUT |
| menu_music | audio | 2026-12-06: menu SHAPE/LEVEL (native -25.7 dBFS vs PS2 -35.0, env_corr 0.20) |
| title_attract | video | (never run; refs record on first run) |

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
   - Next: dump D_001F2B1C and the TEX0/UV/XYZ of the title sprite on both sides (PCSX2: read RAM at a title frame
     while paused; native: temporary fprintf in the GS backend) and compare.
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
