# Parity work queue (native vs PCSX2)

Driven by `python tools/agent_loop/run.py --profile parity` (prompt `tools/agent_loop/prompts/parity.md`).
Tools: `tools/parity/README.md`. One item per iteration; top of the Queue first. Keep this file < 120 lines:
fixed items move to Settled as one line.

## Scenarios
| scenario | passes | last result (date) |
|---|---|---|
| boot_menu | video audio | 2026-12-07: video 5/5 ok (title ssim 0.9725); timing state 4 at native 746 vs PS2 780 (-34); audio boot SILENT/DROPOUT, after_memcard SHAPE/LEVEL/DROPOUT |
| menu_music | audio | 2026-12-06: menu SHAPE/LEVEL (native -25.7 dBFS vs PS2 -35.0, env_corr 0.20) |
| title_attract | video | 2026-12-07: 20/24 ok (t_002..t_013 title ssim 0.9725); bad = transition boundary frames t_000/001/014/015 from -34f timing offset |

## Queue (open mismatches, highest priority first)
1. **Title -> menu timing: native reaches state 4 34 frames earlier** (boot_menu: native 746 vs PS2 780; title_attract: native 745 vs PS2 779, causing the remaining 4 boundary mismatches `t_000/001/014/015` where native enters `SPLASH1.LSC` and Main Menu early). The frame counter is per `gs_swap_buffers` on both sides, so the cause is likely a wait/fade the native side shortens or skips (e.g., `src/game/overrides/frontend_play_intro_movies.c` omits `gfx_screen_fade_loop(0, 0)` and the 20-frame fade-in quad from decomp, CD/stream load wait, memcard wait, or FMV/audio sync).
2. **Audio: menu music brighter/louder than PS2** (menu_music, the calibration scenario; user reports "som mais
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
3. **Coverage: add scenarios** for menu -> 1P race (in-race video + engine/music audio), the intro FMV (audio
   sync), pause menu and results screen. One scenario per iteration, then file its mismatches.

## Settled (fixed or proven benign; one line each: what, cause, commit)
- `title_attract` / `boot_menu` title screen (`SPLASH1.LSC`) zoomed 2x & copyright missing: `mpeg_render_begin`/`mpeg_render_end` were stubbed in `legacy_stubs.c` and omitted from `mpeg_host.c`, leaving `prim_set_screen` in frame mode (`512x448`) after `EAGAMES.FLM` instead of restoring field mode (`512x224`); compiled both real + bracketed `mpeg_play_file` (`boot_menu` 5/5 ok, `title_attract` 20/24 ok, title ssim 0.22 -> 0.9725).
