Headless iteration #{n} of the Rumble Racing port pipeline (tools/agent_loop/run.py). You start with a fresh
context and nobody is watching: everything you need is on disk, and everything the next iteration needs must
be on disk when you finish.

Gate before you started (build-32 + ctest, run by the script): {gate}

1. Boot: follow steps 1-4 of the Boot protocol in `.agents/skills/pc-port-workflow/SKILL.md` (or
   `.claude/skills/pc-port-workflow/SKILL.md`): read memory/NEXT.md, progress.md, the last ~10 lines of
   journal.md, lessons.md, and check git status/log. Read docs/MIGRATION_PLAN.md only if the step needs it.
2. Do exactly ONE increment: the first item under "Next" in memory/NEXT.md. Done = it works and is verified
   (build + ctest, or the oracle when physics/AI/parsers change). Do not start the next item.
   If it is bigger than one sitting, do a meaningful verified slice and write the rest into NEXT.md.
   Direction (since 2026-12-05): the increment must make the REAL game (`game_main` run, see NEXT.md) get further
   or draw more of itself through the GS backend: a later first fault, a stub replaced by real code or an SDK-boundary
   implementation, a new GS feature the game exercises. Do NOT extend test scaffolding (`rr_legacy_exp --race/--view`,
   CSV replay, auto-steer, viewer feeds). Record the measurable result (frames reached / last function / stub-hit
   count) in NEXT.md so the next iteration can see the delta. When you write the next step into NEXT.md, phrase it as
   "the real game reaches X".
3. Keep the context small and iterations fast:
   - Pipe long output through `tail -n 60` / `grep` (`Select-Object -Last 60` / `Select-String`); use ranged Read on
     big files; do not re-read files you already have; send deterministic chores to scripts.
   - Prefer targeted edits (`edit_file` / `Edit`) over rewriting whole files with `write_file` / `Write`.
   - Minimize `rr_game.exe` runs per iteration (1 baseline if needed + 1 verification run, with the smallest
     `RR_MAX_FRAMES` that reaches the target state, and `RR_NO_AUDIO=1 RR_STUB_QUIET=1` unless testing audio/stubs).
   - Never kill processes (`taskkill`, `pkill`, `killall` are denied): `taskkill /IM python.exe` once killed the
     runner driving you and left this session orphaned. Bound long commands with `timeout 120 <cmd>` instead.
4. Finish (mandatory):
   - `cmake --build build-32 && ctest --test-dir build-32` must pass. If your change cannot be made green,
     revert it (`git checkout -- <files>`, never a hard reset) and record what you learned.
   - End-of-session protocol from the skill: keep `memory/NEXT.md` concise (< 80 lines) — **replace** `Last Step` /
     `State` and update `Next` rather than appending historical slice sections (`memory/journal.md` holds history).
     Append one line to `memory/journal.md`, update `memory/progress.md` checkboxes, add reusable findings to
     `memory/lessons.md`.
   - One commit with code + memory (conventional message, no push). Never commit ps2gamefiles/ or local/.
   Stage ONLY the files you changed in this iteration (`git add <path> ...`; never `git add -A`, `.` or `-u`):
   the user may be editing other files while the runner works. Leave unrelated changes unstaged.
5. The LAST line of your reply must be exactly one of:
   STATUS: progress
   STATUS: done            (the current milestone's done criteria are met; a human should look)
   STATUS: blocked <reason, one line>
   STATUS: need-user <question, one line>   (visual check, design decision, missing file)
