# Claude Code Instructions — Rumble Racing Native PC Port

Follow [`AGENTS.md`](../AGENTS.md) and [`.agents/plugins/ps2-recomp/rules/AGENTS.md`](../.agents/plugins/ps2-recomp/rules/AGENTS.md).

Key pointers:
- Verified PS2 C codebase & R5900/VU0/IPU oracle: `ps2-decomp/` (see `ps2-decomp/docs/TOOLS_OVERVIEW.md`).
- PC port runtime/HAL & CMake build: `CMakeLists.txt`, `include/rr/`, `src/`, `tests/`.
- Architecture & workflow docs: `docs/ARCHITECTURE.md`, `docs/WORKFLOW.md`, `docs/ps2-hardware-notes.md`.
- Strict BYOD: never commit anything from `ps2gamefiles/` or `local/`.
