# Lessons & Reusable Knowledge

Short, concrete facts discovered while porting (struct layouts, format quirks, build gotchas, oracle tricks). Do not duplicate `docs/`.
Older frozen M1/M3 scaffold notes were archived verbatim in `memory/archive/lessons-2026-12-06-full.md`.

## Architecture & Process Rules
- Main loop: `game_main` -> `engine_init` -> `game_main_loop` (frontend/race alternate) -> `engine_shutdown`. Race frame: `res_dispatch_chunks` -> `race_select_frame_buffers` -> `race_update_timing_and_pause` -> `race_sim_update_frame` -> `race_render_frame` -> `race_present_and_profile_frame` -> `race_check_pause_and_finish`.
- Keep `raylib.h`/`rlgl.h` exclusively inside `src/platform/raylib/`. Never commit `ps2gamefiles/`, `local/`, assets, ELFs/IRXs, or build artifacts (BYOD).
- Every unattended step must move the REAL game forward (`game_main` gets further or draws/plays more); never drift into polishing frozen test scaffolding.
- **Tooling (Windows):** Use `edit_file`/`Edit` (not Python heredocs via Bash/PowerShell) when patching C/C++ strings containing `\n` or Windows backslashes — heredocs unescape `\n` into literal newlines and `\t` into tabs. Pass `D:/...` paths (not MSYS `/d/...`) to Python subprocesses.

## Build, Toolchain & Link Support (`build-32`)
- `build-32` uses 32-bit i686 `llvm-mingw` (`cmake/toolchain-i686-llvm-mingw.cmake`), Ninja, `-static-libgcc -static-libstdc++` (prevents Git's `libstdc++-6.dll` from shadowing toolchain -> `0xc0000139`), default `CMAKE_BUILD_TYPE=RelWithDebInfo` (`-O2 -g`), `-fno-strict-aliasing -ffp-contract=off -fwrapv` on `rr_game_legacy`, and `-O3 -msse2 -mfpmath=sse` on hot overrides (`vu1_exec.c`, `gs_ot_kick.c`, `gs_load_image.c`, `ipu_decode_image.c`).
- 32-bit identity arena: executables link at `--image-base=0x100000` with a 31 MB `.arena` section first and merge `.text`/`.rdata`/`.data` into `.arena` (`MSYS_NO_PATHCONV=1` under Git Bash); MMIO windows (`0x10000000`/`0x11000000`/`0x12000000`/`0x70000000`) and uncached mirrors (`+0x20000000`/`+0x30000000`) are backed by `rr_compat`.
- **Adding legacy sources or overrides:**
  - Before writing an override, check `src/game/legacy_sources32.txt` — if the directory was never probed, probe it first with `RR_LEGACY_MODE32=1 RR_CC=<clang> python tools/probe_legacy.py build-32/host_shim/inc build-32/p.txt <dirs>`.
  - To override a legacy function: add `src/game/overrides/<file>.c`, add the legacy path to `src/game/legacy_exclude.txt`, AND remove it from `src/game/legacy_sources32.txt` (otherwise the archive shadows the override).
  - Re-run `tools/gen_link_support.py` after any change to `legacy_sources32.txt` or `legacy_exclude.txt` (`RR_NM=<CMAKE_NM from build-32/CMakeCache.txt> RR_SYM_PREFIX=_ python tools/gen_link_support.py build-32/librr_game_legacy.a src/game/generated32`). Never `find /` for `llvm-nm`; read `CMAKE_NM` from `build-32/CMakeCache.txt`.
  - **`LIBC` exclusions in `tools/gen_link_support.py`:** generated stubs shadow CRT/compiler helpers if omitted (`_alloca`, `__chkstk`, `__divdi3` family, `fflush`, `fwrite`, `floor`/`ceil`/`cos`/`sin`, `acosf`/`asinf`, `atoi`, `strchr`/`strrchr`, etc.). Note `-O2` folds `fprintf(f, "const")` -> `fwrite`, `printf("const\n")` -> `puts`, etc. — always add newly-used CRT calls to `LIBC` before regenerating. Host overrides doing filesystem queries use Win32 API (`GetFileAttributesA`, `FindFirstFileA`) since CRT `stat`/`opendir`/`readdir` are stubbed for legacy.
- Prepped legacy sources (`tools/legacy_common.py`) are regenerated at CMake **configure** time: re-run `cmake build-32` after editing `legacy_common.py`.
- Resolving faults: vectored fault handler prints `eip`/stack; resolve via `python tools/resolve_addrs.py build-32/rr_game.exe <log>` (or `llvm-nm -n`). Watchdog inside `rr_stub_hit` = spin loop calling a stub (usually a `*_is_idle`/`ready` predicate returning 0).

## 32-bit Legacy ABI & `$gp` Hazards
- R5900 `div`/`divu` by 0 does not trap (x86 `#DE`): handled by `fix_div_by_zero` in `tools/legacy_common.py`.
- File-scope `register ... __asm__("$28")` pins must initialize to `GAME_GP = 0x001F16F0` (not 0); `D_0000XXXX` with `0x8000 <= XXXX < 0x10000` (e.g. `g_scene_mgr_gp` = `D_000099B8`) are negative signed 16-bit `$gp` offsets (`GAME_GP + (a - 0x10000)`).
- On i686 cdecl, a decomp prototype with `u64` for a pointer arg (e.g. `strcpy(u64 dst, u32 src)`) pushes 8 bytes and shifts subsequent args -> NULL deref; likewise, declaring an `s32`-returning function as `extern s64` (e.g. `text_locate_char` in `ui_text_draw.c`) reads garbage `edx` in `edx:eax` so `status != -1` is always true. Patch both via `tools/legacy_common.py`.
- `src/game/overrides/*.c` are NOT prepped by `legacy_common.py`: when calling or overriding a prepped legacy function that mixes `f32` and integer params (e.g. `hud_anim_mgr_set_origin`, `func_0013F280`), match `fix_float_arg_order` (floats first).
- `SLUS_201.74` ELF `.text` has `p_vaddr=0x100000`, `p_off=0x100` -> file offset = `vaddr - 0x100000 + 0x100` (not `+0x1000`).
- `func_001CB780` (`gfx_plate_o3d_hook.c`) = O3D license plate `TEX0` hook at `*D_001E9AB8` (`a1==0 && a2==0x1420`, table `*(u8**)0x001EDAA0 + slot*0x30`). `func_0013F280` (`car_attach_mesh_update.c`) = rotating car attachment mesh updater (`0.125s` 4-state 90-deg step + VU0 `mat4x4 * vec4`).

## GS Backend, VIF1 & VU1
- DMA END tags with `qwc > 0` still carry inline data (microcode upload is a single END tag); VIF1 `DIRECT` (`0x50`/`0x51`) is NOT 16-byte aligned in the VIF stream.
- VU1: `E`-bit terminates after the delay slot (`MSCNT` resumes at the next PC / branch target); `SQ` uses base=`IT` while `LQ`/`ISW`/`ILW` use base=`IS`; `vu1_init_double_buffer` must set scratchpad VIF `BASE`/`OFFSET` or batches clobber constants; `render_flush_dirty_state` is pure C and must be compiled so VU1 constants and GS A+D state flow.
- Performance: never call `getenv()` in per-vert/per-tri/per-VU1 paths (Windows linear scan). Legacy C logic is only `~0.5 ms/f`; 97% of frame time was VU1/GS. `SLUS_201.74` microcode (1,440 pairs) has `reads_stat=0, reads_mac=3`, so pre-decoded `Vu1Op[2048]` + SSE2 4-wide ops + lazy `macf`/`stat` + `-O3 -msse2 -mfpmath=sse` achieves 60+ FPS in 1P SE1 (`13.4-14.8 ms/f`) and `28.7-30.1 ms/f` in 2P.
- GS state & Raylib (`gs_ot_kick.c`, `gs_load_image.c`, `video_raylib.cpp`):
  - Game uses BOTH GS contexts (`TEX0_1/2`, `ALPHA_1/2`, `TEST_1/2`, `ZBUF_1/2`, `XYOFFSET_1/2`, `FRAME_1/2`, `SCISSOR_1/2` selected by `eff_prim.CTXT`), `PRMODE`/`PRMODECONT`, GIF `REGLIST` (`flg==1`, 64-bit regs for text), and VIF1 `STMASK`/`STROW`/`STCOL`.
  - Key GS VRAM texture cache by `(dbp, psm)` (`PSMT4HL`/`4HH` share `dbp`); `PSMT8` often uses 16-bit `PSMCT16` CLUTs (`cpsm==2`) with `TEXA` (`TA0=0x80, TA1=0x40, AEM=1`) and `TCC`.
  - Always call `rlBegin(RL_TRIANGLES)` **before** `rlSetTexture(id)` (`rlDrawRenderBatchActive()` resets `draws[0].mode` to `RL_QUADS`), and flush `rlDrawRenderBatchActive()` before `save_screenshot()`.
  - Raylib 2D `BeginDrawing()` uses `rlOrtho(0,w,h,0,0,1)` -> valid `z_eye` is `[-1.0, 0.0]`; map PS2 24-bit reverse-Z to `[-0.995, -0.005]` via `((z & 0xFFFFFFu) / 16777215.0f) * 0.99f - 0.995f`.
  - Skip RGB-masked passes (`FBMSK & 0x00FFFFFF == 0x00FFFFFF`), skip un-uploaded framebuffer self-blits (`t0 != 0 && th.id == 0`, e.g. motion-blur `TBP0=0x0700`), and handle `ALPHA` `C==2` (`FIX` alpha in bits 32..39).
  - Field mode Y is 2x (`640x224` -> `640x448`); scale X by `640.0f / (fbw * 64u)` when `0 < FBW < 10` (`FBW=8` 512px race FB -> `1.25x`, 640px frontend -> `1.0x`); `SCISSOR` inclusive 11-bit coords need `+1` on `SCAX1`/`SCAY1` before `BeginScissorMode`.
- `gs_swap_buffers()` (not `gs_wait_vsync()`) is the per-frame present boundary in frontend/race loops — pump `rr_cd_poll()` there (and inside `stream_sys_shutdown`/`stream_drain_reads` spin loops) so CD streaming never stalls at `D_001EF9D5 == 1`.

## IPU, Audio, Memcard & Input
- **IPU (`ipu_decode_image.c` + real `ipu_image_free.c`):** `ipum` images (`.LSC`, `bimg`, `cari`, etc.) have 1-byte `IPU_CTRL`/DTD at `src[0x10]`; `mb == 0` has no `MBAI`; reuses `ps2-decomp/ps2tr/ipu_tables.h`. Must compile real `ipu_image_free.c` or unfreed 1 MB IPU VRAM blocks corrupt SE1 `txf` uploads.
- **`.FLM` movies:** EA `2GPM` chunks (`size=0x1000`, `payload_len@+0x14`, `payload@+0x40`, ends at `LLIF`) wrapping MPEG-2 ES (`00 00 01 B3`, 512x448, with B-frames — `pl_mpeg` is MPEG-1 only).
- **Audio (`audio_iop_host.c` + 77 real `engine/audio/*.c`):** `audio_iop_submit(kind, node_addr, size, a3)` handles `0`=`Cvkh` (desc offsets@+0x10 -> 24B desc, VAG off@+20), `1`=`Cvkb`, `2`=`Cshd`, `5`=`0xCC0` cmd buf (`0x03` 3D SFX, `0x1B` listener, `0x1C` 3D loop, `0x21`/`0x13`/`0x14` 2D/UI SFX, `buf+0xA40 + r*0x40` 8-car engine RPM banks `0x2..0x7`), `3`=stereo `VAGM` music (`0x5fc0` = `0x40` hdr + two `0x2fc0` L/R VAG streams, persistent ADPCM `s1/s2`), `4`/`7`=`VAGB`/`VAGM-A` speech; must call `stream_chunk_release_enqueue(chunk)` for kinds `3`/`4`/`7`.
- **Memcard (`mc_host.c` + 37 real `memcard` files):** `sceMc` buffers must be 64-byte aligned (`_aligned_malloc`, else err `0x15`); icon buffers come from `ico ` chunks in `FE2.TRK` (`RR_HandleIco`). A stale/zeroed save in `local/memcard0` locks Rookie cars -> use `RR_MC_DIR=local/memcard_empty` for fresh unlocks.
- **Pad (`PadReadBuf.buttons` at `D_001EF600[port]+0x02`):** active-high byte-swapped (`0x1000` Up, `0x2000` Right, `0x4000` Down, `0x8000` Left, `0x0040` Cross, `0x0010` Tri, `0x0020` Circle, `0x0080` Square, `0x0800` Start, `0x0100` Select, `0x0004` L1, `0x0008` R1). `scePadGetState` must return `6` (`scePadStateStable`) or `race_check_pause_and_finish` auto-pauses. Headless boot stalls on memcard screen until `cross` via `RR_INPUT_SCRIPT`.
