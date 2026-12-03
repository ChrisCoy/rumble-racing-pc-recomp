# Architecture — Rumble Racing Native PC Port

## Core Shift: Verified Decompiled C Instead of Mechanical Recompilation

This repository builds a **native PC port** of *Rumble Racing* (PS2, NTSC-U `SLUS_201.74`) directly on top of the verified, human-readable C decompilation maintained in the [`ps2-decomp/`](../ps2-decomp/) Git submodule (`https://github.com/ChrisCoy/rumble-racing-ps2-decomp`).

Rather than mechanically lifting raw MIPS R5900 disassembly into giant C++ switch/register files, the port consumes clean, subsystem-organized C code:

- `ps2-decomp/src/sdk/` — Sony PS2 SDK / libc functions (candidates to replace directly with native PC HAL calls)
- `ps2-decomp/src/engine/` — Rendering, DMA/GS/VIF/IPU packet builders, audio/CDVD/pad wrappers, memory management
- `ps2-decomp/src/game/` — Core racing simulation, car physics, AI, stunts, powerups, tracks, UI
- `ps2-decomp/symbols/` — Canonical `function_map.csv`, `data_map.csv`, `opt_levels.json`, `readability_baseline.json`
- `ps2-decomp/ps2tr/` — Bit-exact R5900 / VU0 / IPU interpreter (Python + fast C++) used as an offline reference oracle

## Repository Layers

```text
+-------------------------------------------------------------------+
|  src/main.cpp — PC Entrypoint & Game Loop Bootstrap               |
+-------------------------------------------------------------------+
|  ps2-decomp/src/{game,engine}/  (2,172 verified C functions)      |
|  compiled via include/rr/compat/ (32-bit EE addr & VU0 compat)    |
+-------------------------------------------------------------------+
|  include/rr/hal/ + src/hal/ — Native PC Hardware Abstraction      |
|   - video.h  (GS / GIF / VU1 -> modern GPU backend)               |
|   - audio.h  (SPU2 / AUDIO.IRX / LIBSD -> native PC audio)        |
|   - input.h  (PADMAN / DualShock 2 -> keyboard / gamepad)         |
|   - fs.h     (CDVD / ISO-9660 -> local BYOD extracted disc files) |
|   - mem.h    (32 MiB EE RAM + 16 KiB Scratchpad + MMIO)           |
|   - dma.h    (DMAC channels: VIF0/1, GIF, IPU, SIF, SPR)          |
+-------------------------------------------------------------------+
```

## Strategy for Porting `ps2-decomp/src/` to x64 PC

1. **Keep `ps2-decomp/` bit-exact for PS2:** Any upstream fixes to game logic go through `ps2-decomp/` and are verified with `difftest.py` / `readable.py` / `tests/run_tests.py`.
2. **Replace SDK boundaries cleanly:** Instead of emulating IOP modules (`SIO2MAN`, `PADMAN`, `MCMAN`, `LIBSD`, `AUDIO.IRX`) at the MIPS instruction level, intercept the clean C SDK/engine entry points (e.g., `sceCd*`, `scePad*`, `sceGs*`, `sceMpeg*`, `sceIpu*`, audio RPC wrappers) and route them to `src/hal/`.
3. **32-bit Guest Address Compatibility:** Game structs and pointers in `ps2-decomp` assume 32-bit EE addresses (`0x00000000..0x01FFFFFF`). The compatibility layer (`include/rr/compat/`) manages guest memory layout, endianness (both EE and x64 are little-endian), and VU0 vector math.
4. **Oracle-Driven Validation:** Whenever PC port behavior diverges from PS2 retail, compare against:
   - `ps2-decomp/ps2tr/` (offline R5900/VU0/IPU interpreter + `difftest.py` recorded states)
   - Live `PCSX2-MCP` (ground-truth EE/VU1/GS state)
   - `ps2-decomp/mods/debug_sandbox/` (54 deterministic A/B physics/AI/powerup scenarios)
