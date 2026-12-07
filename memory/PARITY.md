# Parity work queue (native vs PCSX2)

Driven by `python tools/agent_loop/run.py --profile parity` (prompt `tools/agent_loop/prompts/parity.md`).
Tools: `tools/parity/README.md`. One item per iteration; top of the Queue first. Keep this file < 120 lines:
fixed items move to Settled as one line.

## Scenarios
| scenario | passes | last result (date) |
|---|---|---|
| boot_menu | video audio | 2026-12-07: audio OK (0/5 bad: `ea_logo` -0.26 dB/corr 0.998/0.0c, `intro_fmv` +0.49 dB/corr 0.927/0.0c, `menu` +0.28 dB/corr 0.972/0.0c); timing 0 off (state 4 at 780 vs 780); video ref cleared (`PrintWindow lit=0` while display asleep; re-record with display awake) |
| menu_music | audio | 2026-12-07: OK (audio 0 bad: `menu` +0.49 dB / 0.0 cents / 0 ms dropout, `end_menu` +0.27 dB / corr 0.851) |
| title_attract | video | 2026-12-07: OK (video 24/24 ok, timing 0 off, state 4 at 779 vs 779) |

## Queue (open mismatches, highest priority first)
1. **Coverage: add scenarios** for menu -> 1P race (in-race video + engine/music audio), pause menu, and results screen (and re-record `boot_menu --only video` once display is awake so `boot_menu` video ref isn't `PrintWindow lit=0`). One scenario per iteration, then file its mismatches.

## Settled (fixed or proven benign; one line each: what, cause, commit)
- `title_attract` / `boot_menu` title screen (`SPLASH1.LSC`) zoomed 2x & copyright missing: `mpeg_render_begin`/`mpeg_render_end` were stubbed in `legacy_stubs.c` and omitted from `mpeg_host.c`, leaving `prim_set_screen` in frame mode (`512x448`) after `EAGAMES.FLM` instead of restoring field mode (`512x224`); compiled both real + bracketed `mpeg_play_file` (`boot_menu` 5/5 ok, `title_attract` 20/24 ok, title ssim 0.22 -> 0.9725, commit `66efec2`).
- `title_attract` / `boot_menu` -34f title->menu timing & fade boundary mismatches (`t_000`/`001`/`014`/`015`): `mpeg_play_movie` was stubbed and omitted from `mpeg_host.c` (missing 2 swaps in `EAGAMES.FLM` + 32 swaps in `INTRO.FLM` = 34f), and `gs_ot_kick.c` / `rr_game.cpp` lacked GS `ALPHA_1=0x89` (`Cd * C`) + double-buffered RT retention for iterative fade-outs/clears; compiled real `mpeg_play_movie`, handled `ALPHA` `Cd*C`, and added 2 ping-pong RTs in `rr_game.cpp` (`title_attract` OK 24/24 + 0f delta, `boot_menu` video 5/5 + 0f delta, commit `3b66ee5`).
- `menu_music` audio brighter & +7.15 dB louder than PS2 (+ `end_menu:SHAPE` / `boot:LEVEL` tool false positives): `audio_iop_host.c` used ZOH resampling (`+14..+36 dB` 8-24 kHz imaging) and `func_001AC3F0` was a no-op ignoring `ch2=0x38` music volume; implemented 4-point SPU2 Gaussian interpolation (`sigma=0.58`), wired `func_001AC3F0` channel volumes (`g_music_ring.gain=0.38f` -> `menu` +0.49 dB, 0..16 kHz within 0.9 dB, 0.0 cents), and fixed `compare_audio.py` overlap-normalized `xcorr_lag` (`end_menu` lag 100->300ms, corr 0.367->0.851) + both-silent `LEVEL` guard (`menu_music` OK, commit `0a3ced9`).
- `boot_menu` `after_memcard:SHAPE` (+5.37 dB FMV level & 66.3s vs 73.2s segment drift): `g_flm_ring` was uncalibrated (`0.45f * 1.0f` instead of `0.50f * g_ch_vol[3]` for `VAGM-A` ch3 `0x40`, making `EAGAMES.FLM` +4.75 dB / `INTRO.FLM` +5.45 dB too loud), `boot_menu.scn` lumped `EAGAMES.FLM` + `SPLASH1.LSC` + `INTRO.FLM` + 6.35 s PS2 DVD `FE2.TRK` load + `Main Menu` into one segment, and `compare_audio.py` `xcorr_lag` (`min_ov=20` unnormalized) picked silence-edge lags while 10 ms `env_corr` tripped on +70 ms PCSX2 SPU2 timestretcher drift (proven vs ground-truth `INTRO.FLM` VAG: native 0 ms drift, PCSX2 +70 ms); calibrated `g_flm_ring` (`0.50f * g_ch_vol[3]`), split `boot_menu.scn` into `ea_logo`/`title`/`intro_fmv`/`menu`, and fixed `compare_audio.py` Pearson `xcorr_lag` (`min_ov >= 50%`) + 100 ms `env_corr` (`boot_menu` audio 0/5 bad: `ea_logo` -0.26 dB/0.998, `intro_fmv` +0.49 dB/0.927/0.0c, `menu` +0.28 dB/0.972).
