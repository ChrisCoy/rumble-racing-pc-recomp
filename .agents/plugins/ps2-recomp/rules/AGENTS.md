# Rumble Racing Native Port — Workspace & Three-MCP Rules

This repository builds a **portable native port** of *Rumble Racing* (PS2, NTSC-U `SLUS_201.74`) — targeting **PC first**, designed for future **Web (Emscripten/WASM)** and **Multiplayer** — by directly porting and modernizing the verified C code from the [`ps2-decomp/`](https://github.com/ChrisCoy/rumble-racing-ps2-decomp) Git submodule.

## Core Architecture & Source of Truth

- **Reference & Oracle (`ps2-decomp/` submodule — read-only unless fixing upstream PS2 decomp):**
  - `ps2-decomp/src/{sdk,engine,game}/` and `ps2-decomp/include/` hold the 2,172 bit-exact PS2 C functions.
  - `ps2-decomp/ps2tr/` holds the bit-exact R5900 / VU0 / IPU interpreter (Python + fast C++) used as an offline reference oracle.
  - Read `ps2-decomp/docs/TOOLS_OVERVIEW.md` before running any decomp/oracle/audit tool. Always invoke tools from `ps2-decomp/` using `ps2-decomp/.venv/Scripts/python`.
- **Direct Native Port (`src/game/`, `src/engine/`, `src/platform/`, `include/rr/platform/`, `CMakeLists.txt`):**
  - **Direction (revised 2026-12-05):** the real game runs natively: `game_main` -> `engine_init` -> `game_main_loop` from the decomp C (32-bit `build-32`) on the `rr_compat` identity-mapped arena (`include/rr/compat/rr_compat.h`: EE RAM reserved at its PS2 virtual addresses, so legacy pointers/`GP32`/`D_XXXXXXXX` stay valid). CPU and logic are native C, never R5900 emulation.
  - Rendering goes through a **high-level GS backend** (`src/engine/gs/`): the game's own DMA kicks are intercepted and GIF packets / VIF1 chains / VU1 microprograms (native VU1 interpreter, GLSL replacements later) are translated into GPU draws. No cycle-accurate DMAC/GS timing. IOP/SPU2/CDVD/memcard are replaced at the SDK call boundary, never emulated.
  - Progress = how far the real game gets (boot -> FMV -> menus -> race -> results). Refactor to clean native types module by module only after a subsystem runs in the real game and matches the oracle.
  - Keep simulation state (`src/game/`) cleanly decoupled from rendering/audio/input (`src/platform/`) to stay portable for Web/WASM and future multiplayer.
- **Strict BYOD policy:**
  - Never commit anything from `ps2gamefiles/`, `local/`, game assets, ISOs, ELFs, IRXs, BIOS, or build outputs.

## Three-MCP Server Responsibilities

1. **`ghydra` (`GhydraMCP` on `ghidra_11.4.2_PUBLIC` + `ghidra-emotionengine-reloaded`)**:
   - Static analyzer for `SLUS_201.74` (`r5900:LE:32:default`) when inspecting raw data tables, asset formats, VU1 microcode (`gVu1_code`), or IOP `.IRX` modules.
2. **`pcsx2` (`PCSX2-MCP`)**:
   - Live PS2 emulator ground-truth oracle for verifying ported physics/rendering/asset behavior and running `ps2-decomp/mods/debug_sandbox/` A/B scenarios.
   - Native-vs-PS2 video/audio/timing parity pipeline in `tools/parity/` (see `tools/parity/README.md`; never run two PCSX2-driving processes concurrently, and set breakpoints only while the EE is paused).
3. **`rea` (`rea-agents`)**:
   - **Frida runtime instrumentation** on `build/rumble_racing_pc.exe` (Windows x64) using `tools/rea/frida/`.
   - **Offline ELF / `.IRX` / PE inspection** (`inspect_pe_imports`, `inspect_binary_hardening`, `inspect_byte_entropy`, `inspect_with_objdump`). Do not call `inspect_binary_layout` on Windows x64 (`pwntools-elf` requires Linux x64).
   - **Ghidra 12.1.4 Windows P0 PE analysis** on `build/rumble_racing_pc.exe` (`GHIDRA_INSTALL_DIR=D:\programas\ghidra_12.1.4_PUBLIC`, `JAVA_HOME=D:\programas\jdk-21`). Do **not** pass `SLUS_201.74` (MIPS ELF) to REA's Ghidra provider on Windows.
   - **Evidence bundles & Unknown tracking** (`record_unknown`, `update_unknown`, `export_evidence_bundle` to `tools/rea/evidence/`, `verify_reconstruction`).

## Safety Rules

- Never run destructive Git commands (`reset --hard`, `clean -fd`, `checkout -- .`) without explicit user approval.
- Never modify `ps2gamefiles/` (read-only BYOD retail files).
- Any edits inside `ps2-decomp/src/` must respect `ps2-decomp` verification gates (`tools/difftest.py` for behavior, `tools/readable.py verify` for readability).
