---
name: pc-port-workflow
description: Build, develop, and debug the Rumble Racing native PC port using the verified C decompilation in ps2-decomp/ (submodule), the CMake PC HAL in src/ + include/rr/, the R5900/VU0/IPU oracle in ps2-decomp/ps2tr/, and the Three-MCP stack (ghydra, pcsx2, rea). Use for any native PC port implementation, HAL backend, x64 compatibility layer, or oracle-driven debugging task.
---

# Rumble Racing Native PC Port Workflow

## Architecture Summary
- **Decompiled C source (submodule):** `ps2-decomp/src/{sdk,engine,game}/` (2,172 verified functions) + `ps2-decomp/include/` + `ps2-decomp/symbols/`.
- **Native PC Runtime / HAL:** `CMakeLists.txt`, `include/rr/hal/`, `include/rr/compat/`, `src/hal/`, `src/main.cpp`, `tests/`.
- **Reference Docs:** `docs/ARCHITECTURE.md`, `docs/WORKFLOW.md`, `docs/ps2-hardware-notes.md`, and `ps2-decomp/docs/TOOLS_OVERVIEW.md`.

## Build & Test Loop (PC Port)
```powershell
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

## Oracle & Submodule Verification (`ps2-decomp/`)
Always run `ps2-decomp` tools from inside `ps2-decomp/` with `ps2-decomp/.venv/Scripts/python`:
- Offline interpreter & ABI suite: `tests/run_tests.py`
- Differential test against retail samples: `tools/difftest.py replay <ADDR>` / `vary <ADDR>` / `tree <CALLER> --bisect`
- Readability binary-neutral check: `tools/readable.py verify --changed`
- Full PS2 ELF / ISO build: `tools/build_full_elf.py`, `tools/build_iso.py`

## Porting Principles
1. **Replace SDK boundaries, don't emulate IOP instructions:** Intercept clean C SDK/engine entry points (`sceCd*`, `scePad*`, `sceGs*`, `sceMpeg*`, `sceIpu*`, audio RPCs) and route them to `src/hal/`.
2. **Preserve PS2 bit-exactness in `ps2-decomp/`:** Never break `ps2-decomp` PS2 compilation or `difftest.py` parity when adding PC compatibility hooks.
3. **Validate behavior against ground truth:** Compare PC port outputs against `ps2-decomp/ps2tr/` recorded states, live `PCSX2-MCP`, and `ps2-decomp/mods/debug_sandbox/`.
4. **Strict BYOD:** Never commit anything from `ps2gamefiles/` or `local/`.
