# Rumble Racing Native PC Port — Workspace & Three-MCP Rules

This repository builds a **native PC port** of *Rumble Racing* (PS2, NTSC-U `SLUS_201.74`) directly from the verified, human-readable C decompilation of all 2,172 functions in the [`ps2-decomp/`](ps2-decomp/) Git submodule (`https://github.com/ChrisCoy/rumble-racing-ps2-decomp`), instead of the legacy mechanical disassembly/PS2Recomp pipeline.

## Core Architecture & Source of Truth

- **Game logic & verified C (`ps2-decomp/`):**
  - `ps2-decomp/src/{sdk,engine,game}/` and `ps2-decomp/include/` hold the 2,172 bit-exact C functions.
  - `ps2-decomp/symbols/` holds `function_map.csv`, `data_map.csv`, `opt_levels.json`, `readability_baseline.json`.
  - `ps2-decomp/ps2tr/` holds the bit-exact R5900 / VU0 / IPU interpreter (Python + fast C++) used as an offline reference oracle.
  - Read `ps2-decomp/docs/TOOLS_OVERVIEW.md` before running any decomp/oracle/audit tool. Always invoke tools from `ps2-decomp/` using `ps2-decomp/.venv/Scripts/python`.
- **PC Native Runtime / HAL (`include/rr/`, `src/`, `CMakeLists.txt`):**
  - Implements Video (GS/GIF/VU1), Audio (SPU2/AUDIO.IRX), Input (PADMAN/DualShock 2), Filesystem (CDVD/BYOD disc), Memory (32 MiB EE RAM + 16 KiB Scratchpad), DMA, and R5900/VU0 x64 compatibility (`include/rr/compat/`).
- **Strict BYOD policy:**
  - Never commit anything from `ps2gamefiles/`, `local/`, game assets, ISOs, ELFs, IRXs, BIOS, or build outputs.

## Three-MCP Server Responsibilities

1. **`ghydra` (`GhydraMCP` on `ghidra_11.4.2_PUBLIC` + `ghidra-emotionengine-reloaded`)**:
   - Static analyzer and decompiler for `SLUS_201.74` (`MIPS R5900`, `r5900:LE:32:default`) when inspecting raw data tables, VU1 microcode (`gVu1_code`), or IOP `.IRX` modules not yet in C.
2. **`pcsx2` (`PCSX2-MCP`)**:
   - Live PS2 emulator ground-truth oracle for EE/FPR/VU1/GS state, RAM reads/diffs, MIPS breakpoints, and running `ps2-decomp/mods/debug_sandbox/` A/B scenarios.
3. **`rea` (`rea-agents`)**:
   - **Frida runtime instrumentation** on `build/rumble_racing_pc.exe` (Windows x64) using `tools/rea/frida/`.
   - **Offline ELF / `.IRX` / PE inspection** (`inspect_pe_imports`, `inspect_binary_hardening`, `inspect_native_initializers`, `inspect_native_exports`, `inspect_byte_entropy`, `inspect_with_objdump`). Do not call `inspect_binary_layout` on Windows x64 (`pwntools-elf` requires Linux x64).
   - **Ghidra 12.1.4 Windows P0 PE analysis** on `build/rumble_racing_pc.exe` (`GHIDRA_INSTALL_DIR=D:\programas\ghidra_12.1.4_PUBLIC`, `JAVA_HOME=D:\programas\jdk-21`). Do **not** pass `SLUS_201.74` (MIPS ELF) or `REA_GHIDRA_PROJECT_PATH` to REA's Ghidra provider on Windows.
   - **Evidence bundles & Unknown tracking** (`record_unknown`, `update_unknown`, `export_evidence_bundle` to `tools/rea/evidence/`, `verify_reconstruction`).

## Safety Rules

- Never run destructive Git commands (`reset --hard`, `clean -fd`, `checkout -- .`) without explicit user approval.
- Never modify `ps2gamefiles/` (read-only BYOD retail files).
- Any edits inside `ps2-decomp/src/` must respect `ps2-decomp` verification gates (`tools/difftest.py` for behavior, `tools/readable.py verify` for readability).
