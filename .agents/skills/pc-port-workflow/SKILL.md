---
name: pc-port-workflow
description: Build, develop, and debug the Rumble Racing portable native port (PC / Web / Multiplayer) by directly porting verified C from ps2-decomp/ into src/game/ and src/engine/ over a thin src/platform/ layer, validated against the R5900/VU0/IPU oracle in ps2-decomp/ps2tr/ and Three-MCP (ghydra, pcsx2, rea).
---

# Rumble Racing Native Port Workflow

## Architecture Summary
- **Reference & Oracle (submodule):** `ps2-decomp/src/{sdk,engine,game}/` (2,172 verified PS2 functions) + `ps2-decomp/ps2tr/` + `ps2-decomp/symbols/`.
- **Native Port Codebase:** `src/game/`, `src/engine/`, `src/platform/`, `include/rr/platform/`, `src/main.cpp`, `tests/`.
- **Docs:** `docs/ARCHITECTURE.md`, `docs/WORKFLOW.md`, `docs/ps2-hardware-notes.md`, and `ps2-decomp/docs/TOOLS_OVERVIEW.md`.

## Build & Test Loop
```powershell
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

## Porting Principles (Option A — Direct Source Port, Strangler Fig)
Full plan: `docs/MIGRATION_PLAN.md` (read it before starting any phase M0–M7).

1. **No PS2 hardware emulation:** Replace high-level engine/SDK boundaries directly (modern rendering, audio, input, BYOD file loading) instead of emulating EE RAM, DMAC, GIF/VIF, VU1, or IOP.
   - **Stack:** Raylib (graphics/window/input, only inside `src/platform/raylib/`), miniaudio (audio), FFmpeg (`.FLM`/`.LSC` video), all behind `include/rr/platform/` opaque-handle interfaces. Never include `raylib.h`/`rlgl.h` outside `src/platform/raylib/`.
   - **Transition layer (get playable fast):** `src/game/` code may initially be ported through a thin memory compat layer (`include/rr/compat/rr_compat.h`) instead of being rewritten by hand: legacy `u32` pointers become offsets into one contiguous native arena (`rr_read_u32`, `rr_write_f32`, `rr_ptr<T>(off)`), `GP32(off)`/`D_XXXXXXXX` resolve to named regions in that arena (no hardcoded PS2 addresses), and callback fields (`Actor.class_fn`, `PhysBody.step_fn`, `ResNode.handler`) store a `uint32_t` id into a native function-pointer table (`rr_fn_id`). This is NOT hardware emulation (CPU stays native).
   - **Boundary discipline:** the compat layer is a temporary bridge for `src/game/` only. `src/platform/` and the new `src/engine/` (video/audio/input/media, txf/obf/o3d, SceneMgr, TextManager) are written 100% native C++20 and never touch the arena. Once a subsystem runs and is validated against the oracle, convert it to clean native structs and drop its compat usage.
   - **Fast path:** M0 → M1 → M3 (`--quick-race` into `SE1.TRK`) before M2 (menus/FMV).
2. **Design for PC, Web (Emscripten/WASM), and Multiplayer:** Use portable C/C++ types, avoid hardcoded 32-bit addresses, keep simulation state (`src/game/`) decoupled from platform I/O (`src/platform/`), and keep player input abstract (`ControllerState`).
3. **Validate against ground truth:** When porting physics, AI, stunts, or asset parsers, cross-check against `ps2-decomp/ps2tr/` (`tools/difftest.py`), live `PCSX2-MCP`, and `ps2-decomp/mods/debug_sandbox/`.
4. **Strict BYOD:** Never commit anything from `ps2gamefiles/` or `local/`.
