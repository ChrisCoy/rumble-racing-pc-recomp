# PS2 Hardware & Game-Specific Notes (`SLUS_201.74`)

Technical findings preserved from earlier reverse-engineering and boot bring-up of *Rumble Racing* (NTSC-U `SLUS_201.74`, Metrowerks `MW MIPS C Compiler 2.4.1.01`, entry `0x00100008`, CRC32 `0x5720D8D8`).

## Disc & Binary Layout
- **Disc format:** `Rumble Racing (USA).bin` uses 2352-byte `MODE2/2352` Form 1 sectors (24-byte header + 2048-byte payload). All 71 disc files extract cleanly.
- **Single EE ELF:** `SLUS_201.74` (`979,560` bytes) is the sole EE executable on disc. It packs `.text`, `.vutext` (`gVu1_code`), `.rodata`, and `.data` into a single `RWX` section (`0x00100000..0x001EEF80`); executable code ends cleanly at `0x001D7BB8`.
- **Video mode:** `SYSTEM.CNF` specifies `VMODE = NTSC` (`512x448` / `512x224` interlaced/field rendering in opening/menus).

## Key Boot & Subsystem Sequences Observed
1. **IOP / IRX & Audio (`AUDIO.IRX`):**
   - Loads `SIO2MAN`, `MCMAN`, `MCSERV`, `PADMAN`, `LIBSD`, and the game's custom `AUDIO.IRX`.
   - `AUDIO.IRX` synchronizes with EE via `sifcmd` (`sreg[30]`/`sreg[31]`, `cid=0x80000001` SREG sync, and `cid=0` handler dispatch) before audio RPCs proceed.
2. **Opening / Splash / FMV Sequence:**
   - `\DATA\OPENING\MC_STATE.LSC;1` — Memory Card check screen (decodes via EE IPU + DMAC Ch3/Ch4 `fromIPU`/`toIPU`, uploads `512x448` GS texture).
   - `\DATA\OPENING\EAGAMES.FLM;1` — EA Games intro FMV.
   - `\DATA\OPENING\SPLASH1.LSC;1` — Title splash screen.
   - `\DATA\OPENING\INTRO.FLM;1` — Game intro FMV.
   - `\DATA\FEND\FE.LSC;1`, `\GLBLDATA.PS2;1`, `\DATA\FEND\FE2.TRK;1`, `\DATA\FEND\HELP1.LSC;1` — Frontend menus.
   - `\DATA\LOCSE\SE1.TRK;1`, `\DATA\LOCSE\SE.AV;1` — First track geometry/assets.
3. **IPU Tables (`sceIpuInit` @ `0x00108CD8`):**
   - Retail `SLUS_201.74` intra/non-intra IQ tables live at `0x1DBEE0` / `0x1DBF20` and VQ table at `0x1DBF30`.
4. **EA `2GPM` `.FLM` FMV Bitstream Quirks (`sceMpegAddBs` @ `0x00107458`):**
   - EA `.FLM` files wrap MPEG-2 video in `2GPM` chunks (`0x40`-byte header, `4032`-byte payload when `f18 == 0`).
   - Game code (`0x001B7D10`) passes `len - 0x10` (`4016`) relying on Sony `libmpeg`'s `sceMpegAddBs` rounding DMA size up to `((len + 19) >> 4) << 4` (`4032`), except on final sequence-end chunks (`00 00 01 B7` with up to 4 trailing zero bytes).
5. **`sceGsSyncPath` Zero-Arg Wrapper (`0x0012C460`):**
   - Not a direct `sceGsSyncPath` thunk: it zeroes `$a0` and `$a1` (`paddub`) before jumping to `sceGsSyncPath`.
6. **CDVD Completion Callbacks (`sceCdCallback`):**
   - Opening/menu transitions wait on asynchronous CDVD completion callbacks (`0x001AB880` / `0x001220E0`).
