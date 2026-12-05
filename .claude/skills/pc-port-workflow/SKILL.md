---
name: pc-port-workflow
description: Build, develop, and debug the Rumble Racing portable native port (PC / Web / Multiplayer) by porting verified C from ps2-decomp/ into src/game/ and src/engine/ through an addressing adaptation layer (rr_compat: 32-bit PS2 pointers/globals -> native arena offsets) over a thin src/platform/ layer (Raylib/miniaudio/FFmpeg), to reach a playable build fast, validated against the R5900/VU0/IPU oracle in ps2-decomp/ps2tr/ and Three-MCP (ghydra, pcsx2, rea).
---

# Rumble Racing Native Port Workflow

Invoking this skill means: **start or resume the recomp**. Do not just summarize; follow the Boot protocol and then work.

## Boot (every session — mandatory)
1. Read `memory/NEXT.md` (current phase, last step, next step, blockers, decisions already taken).
2. Read `memory/progress.md` (phase checklist) and the tail of `memory/journal.md`.
3. Read `memory/lessons.md`, and `docs/MIGRATION_PLAN.md` (only the sections for the current phase + Sections 2–3 on first run).
4. Run `git status -s` and `git log --oneline -5` to confirm the repo matches the memory (if not, trust git, fix the memory).
5. Tell the user in 2–3 lines: current phase, what you will do now. Then execute the "Next step" from `NEXT.md` without asking, unless a blocker/open question exists.

## Loop
- Work in small verifiable increments: build (`cmake --build build`), `ctest`, validate against the oracle when touching physics/AI/asset parsing.
- After each meaningful milestone: tick the item in `memory/progress.md`, record reusable findings in `memory/lessons.md`, commit code + memory together.

## Unattended runs: `tools/agent_loop/run.py` (not `/loop`)
`/loop` re-fires the prompt inside one conversation, so context (and per-turn cost) only grows. For unattended
work run `python tools/agent_loop/run.py` from a terminal: each iteration is a fresh `claude -p` session that
boots from `memory/`, does ONE increment (`prompts/step.md`; `prompts/fix.md` when the script's build-32+ctest
gate is red), commits, and ends with a `STATUS:` line. It stops on done/blocked/need-user, 2 iterations without a
commit, `--total-budget`, or `local/agent_loop/STOP`. Ledger/logs: `local/agent_loop/<profile>/` (`--report`).
`--profile readable --repo <ps2-code-recomp-translation>` runs `readable-c` auto ticks the same way (sonnet/low,
no commits, progress = work-tree diff). So NEXT.md must always name one concrete, verifiable next step.

## End of session (mandatory, also when the user stops mid-task)
1. Rewrite `memory/NEXT.md`: phase, last step, next step (concrete, actionable), open questions.
2. Append one line to `memory/journal.md` (`date | phase | done | commit | next`).
3. Update `memory/progress.md` checkboxes. Commit the `memory/` changes with the work. Never delete `memory/`.

## Core Strategy: Addressing Adaptation Layer (`rr_compat`) — already implemented (see `memory/NEXT.md` for current state); all `src/game/` porting builds on it
The PS2 uses 32-bit EE addresses, `$gp`-relative globals (`GP32(off)`), fixed `D_XXXXXXXX` addresses and `u32` pointers inside structs; the PC (x64/WASM) does not. Instead of hand-rewriting ~60k lines of `src/game/` before anything runs, we built **one thin adaptation layer first** and port `src/game/` on top of it to get a playable result quickly (Strangler Fig). It is NOT hardware emulation: CPU, math and logic stay native; no EE RAM map, DMAC, GIF/VIF, VU1 or IOP.
- `include/rr/compat/rr_compat.h` (+ `src/compat/`): one contiguous native arena (32–64 MB); legacy `u32` pointers = offsets into it; `rr_read_u32/rr_write_f32/rr_ptr<T>(off)`; `GP32/GP8/GPF32(off)` and `D_XXXXXXXX` map to named regions of the arena; `rr_fn_id` table for callback fields (`Actor.class_fn`, `PhysBody.step_fn`, `ResNode.handler`); a native heap/allocator replacement for `heap_alloc`/`heap_sys_alloc` inside the arena.
- Port order: build the layer + tests (M0) -> port `src/game/` modules on top of it, copying decomp code with minimal edits -> later convert module by module to clean native structs and drop compat usage once validated against the oracle.
- Boundary: only `src/game/` (and legacy-layout asset parsing that needs it) may use `rr_compat`. `src/platform/` and the new `src/engine/` (video/audio/input/media, rendering, txf/obf/o3d conversion) are 100% native C++20.
- If a task seems to need hand-converting pointers/offsets in `src/game/`, STOP and use/extend `rr_compat` instead.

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

1. **No PS2 hardware emulation, but DO adapt addressing:** Replace high-level engine/SDK boundaries (modern rendering, audio, input, BYOD file loading) instead of emulating DMAC, GIF/VIF, VU1 or IOP, and bridge the 32-bit addressing difference with `rr_compat` (see Core Strategy above).
   - **Stack:** Raylib (graphics/window/input, only inside `src/platform/raylib/`), miniaudio (audio), FFmpeg (`.FLM`/`.LSC` video), all behind `include/rr/platform/` opaque-handle interfaces. Never include `raylib.h`/`rlgl.h` outside `src/platform/raylib/`.
   - **Transition layer (get playable fast):** `src/game/` code may initially be ported through a thin memory compat layer (`include/rr/compat/rr_compat.h`) instead of being rewritten by hand: legacy `u32` pointers become offsets into one contiguous native arena (`rr_read_u32`, `rr_write_f32`, `rr_ptr<T>(off)`), `GP32(off)`/`D_XXXXXXXX` resolve to named regions in that arena (no hardcoded PS2 addresses), and callback fields (`Actor.class_fn`, `PhysBody.step_fn`, `ResNode.handler`) store a `uint32_t` id into a native function-pointer table (`rr_fn_id`). This is NOT hardware emulation (CPU stays native).
   - **Boundary discipline:** the compat layer is a temporary bridge for `src/game/` only. `src/platform/` and the new `src/engine/` (video/audio/input/media, txf/obf/o3d, SceneMgr, TextManager) are written 100% native C++20 and never touch the arena. Once a subsystem runs and is validated against the oracle, convert it to clean native structs and drop its compat usage.
   - **Fast path:** M0 → M1 → M3 (`--quick-race` into `SE1.TRK`) before M2 (menus/FMV).
2. **Design for PC, Web (Emscripten/WASM), and Multiplayer:** Use portable C/C++ types, never hardcode PS2 addresses (go through `rr_compat` regions), keep simulation state (`src/game/`) decoupled from platform I/O (`src/platform/`), and keep player input abstract (`ControllerState`).
3. **Validate against ground truth:** When porting physics, AI, stunts, or asset parsers, cross-check against `ps2-decomp/ps2tr/` (`tools/difftest.py`), live `PCSX2-MCP`, and `ps2-decomp/mods/debug_sandbox/`.
4. **Strict BYOD:** Never commit anything from `ps2gamefiles/` or `local/`.
