Headless iteration #{n} of the Rumble Racing port pipeline (tools/agent_loop/run.py). Fresh context, nobody
watching. The build/test gate is RED, so this iteration only repairs it; it does not advance NEXT.md.

{gate}

1. Read memory/NEXT.md and `git log --oneline -5` / `git status -s` to see what changed last.
2. Find the cause with the smallest reads possible (the log path above has the full output; grep it, do not
   read it whole). Fix it, or revert the offending change if a real fix does not fit in this iteration.
   Never kill processes (`taskkill`, `pkill`, `killall` are denied): `taskkill /IM python.exe` once killed the
   runner driving you and left this session orphaned. Bound long commands with `timeout 120 <cmd>` instead.
3. `cmake --build build-32 && ctest --test-dir build-32` must pass. Note the cause in memory/lessons.md if it is
   reusable, add a line to memory/journal.md, commit code + memory (no push).
   Stage ONLY the files you changed in this iteration (`git add <path> ...`; never `git add -A`, `.` or `-u`):
   the user may be editing other files while the runner works. Leave unrelated changes unstaged.
4. The LAST line of your reply must be exactly one of:
   STATUS: progress
   STATUS: blocked <reason, one line>
   STATUS: need-user <question, one line>
