Headless readability tick #{n} (tools/agent_loop/run.py --profile readable). Fresh context, nobody watching:
work only from the files, never from memory.

Run exactly ONE tick of the Autonomous mode in `.claude/skills/readable-c/SKILL.md` (read that section and the Hard
rules first; then memory/READABILITY.md "Next step"). All its rules apply, with these runner differences:
- Step 7 is replaced: do NOT call ScheduleWakeup and do not start a second unit. The runner starts the next tick
  in a new session.
- Keep the context small: use `readable.py brief` for windows, pipe long output through `tail -n 60` / grep,
  ranged Read on big files.
- No commits (the runner tracks progress by the work-tree diff).

The LAST line of your reply must be exactly one of:
STATUS: progress                       (guard end printed `guard: OK`)
STATUS: done                           (queue exhausted; you created {stop_file})
STATUS: blocked <one line>             (guard begin said STOP, guard end exit 2, or FIX FIRST you could not fix)
