# Parity work queue (native vs PCSX2)

Driven by `python tools/agent_loop/run.py --profile parity` (prompt `tools/agent_loop/prompts/parity.md`).
Tools: `tools/parity/README.md`. One item per iteration; top of the Queue first. Keep this file < 120 lines:
fixed items move to Settled as one line.

## Scenarios
| scenario | passes | last result (date) |
|---|---|---|
| boot_menu | video audio | 2026-12-07: video 5/5 ok (title ssim 0.9725); timing 0 off (state 4 at 780 vs 780); audio boot SILENT/DROPOUT, after_memcard SHAPE/LEVEL/DROPOUT |
| menu_music | audio | 2026-12-06: menu SHAPE/LEVEL (native -25.7 dBFS vs PS2 -35.0, env_corr 0.20) |
| title_attract | video | 2026-12-07: OK (video 24/24 ok, timing 0 off, state 4 at 779 vs 779) |

## Queue (open mismatches, highest priority first)
1. **Audio: menu music brighter/louder than PS2** (menu_music, the calibration scenario; user reports "som mais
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
2. **Coverage: add scenarios** for menu -> 1P race (in-race video + engine/music audio), the intro FMV (audio
   sync), pause menu and results screen. One scenario per iteration, then file its mismatches.

## Settled (fixed or proven benign; one line each: what, cause, commit)
- `title_attract` / `boot_menu` title screen (`SPLASH1.LSC`) zoomed 2x & copyright missing: `mpeg_render_begin`/`mpeg_render_end` were stubbed in `legacy_stubs.c` and omitted from `mpeg_host.c`, leaving `prim_set_screen` in frame mode (`512x448`) after `EAGAMES.FLM` instead of restoring field mode (`512x224`); compiled both real + bracketed `mpeg_play_file` (`boot_menu` 5/5 ok, `title_attract` 20/24 ok, title ssim 0.22 -> 0.9725, commit `66efec2`).
- `title_attract` / `boot_menu` -34f title->menu timing & fade boundary mismatches (`t_000`/`001`/`014`/`015`): `mpeg_play_movie` was stubbed and omitted from `mpeg_host.c` (missing 2 swaps in `EAGAMES.FLM` + 32 swaps in `INTRO.FLM` = 34f), and `gs_ot_kick.c` / `rr_game.cpp` lacked GS `ALPHA_1=0x89` (`Cd * C`) + double-buffered RT retention for iterative fade-outs/clears; compiled real `mpeg_play_movie`, handled `ALPHA` `Cd*C`, and added 2 ping-pong RTs in `rr_game.cpp` (`title_attract` OK 24/24 + 0f delta, `boot_menu` video 5/5 + 0f delta).
