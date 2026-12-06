Headless maintenance iteration #{n} (`mode=compact`) of the Rumble Racing port pipeline. Fresh context, nobody
watching. This iteration was triggered automatically because the boot memory files grew past the size threshold:

  {memory_stats}

Verbatim backups of all current boot memory files have ALREADY been saved by the runner at:
  {archive_paths}

1. Read `memory/NEXT.md`, `memory/progress.md`, and `memory/lessons.md`.
   - Do **NOT** edit source code (`src/`, `include/`, `tests/`, `CMakeLists.txt`, `tools/`, `ps2-decomp/`).
   - Do **NOT** run `cmake`, `ctest`, or `rr_game.exe` (the build/test gate is already green and no code changes).
2. Compact the three files while preserving **100% of currently active technical facts** (zero info is lost because
   verbatim backups already exist in `{archive_paths}`):
   - `memory/NEXT.md` (target **<= 4-5 KB, < 80 lines**): keep only Phase, Direction (2-3 lines), Current State
     (build flags, stub/test counts, `rr_game.exe` recipes), Last Step summary, the exact `## Next` queue, and brief
     Open Notes. Remove older historical slice sections (they live in `memory/journal.md` and `{archive_paths}`).
   - `memory/progress.md` (target **<= 4 KB**): keep concise phase checkboxes (`N1`-`N5`, `M0`-`M7`); remove any
     duplicated per-iteration changelog lines and point to `memory/journal.md` + the archive.
   - `memory/lessons.md` (target **<= 10 KB**): deduplicate repeated bullets, merge related gotchas concisely, drop
     obsolete/superseded scaffold notes, and preserve every active 32-bit build/ABI/GS/VIF1/VU1/IPU/audio/memcard/
     pad/override lesson.
   - Combined size of `NEXT.md + progress.md + lessons.md` must end well below **{total_limit_kb} KB** (ideally
     <= 16 KB) and `NEXT.md` **<= {next_limit_kb} KB**.
3. Check the final file sizes (`Get-Item memory\NEXT.md, memory\progress.md, memory\lessons.md` or `ls -l`), then
   stage ONLY the modified `memory/NEXT.md`, `memory/progress.md`, `memory/lessons.md` AND the newly created backup
   files (`{archive_paths}`) — never `git add -A`, `.`, or `-u` — and commit with:
   `chore(memory): compact boot memory files (iter #{n})` (no push).
4. The LAST line of your reply must be exactly one of:
   STATUS: progress
   STATUS: blocked <reason, one line>
