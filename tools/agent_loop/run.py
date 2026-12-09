#!/usr/bin/env python3
"""Headless iteration runner: one fresh `claude -p` session per work increment.

Why: `/loop` re-fires the prompt inside the SAME conversation, so the context only grows
(every turn re-reads the whole history; compaction then pays for a summary on top). Here each
iteration starts with an empty context, boots from files on disk (memory/ NEXT/progress/journal/
lessons for the port, memory/READABILITY.md for the readability phase) and leaves its state on
disk again, so nothing carries over between iterations except files.

Per iteration:
  1. stop if the profile's stop file exists
  2. run the deterministic gate (port: build-32 + ctest) here, without the model
  3. start `claude -p` with the step prompt (gate green) or the fix prompt (gate red, failure tail inlined)
  4. read the JSON result: cost, turns, final `STATUS:` line; append to the ledger
  5. stop on done / blocked / need-user / error, budget, or no progress twice in a row
     (progress = new commit for `port`; any change in the work tree for `readable`, which never commits)

Profiles:
  port      this repo; gate build-32 + ctest; prompts/step.md + fix.md; commits each step; sonnet, effort low
  parity    this repo; native vs PCSX2 video/audio/timing parity (tools/parity/run.py); queue memory/PARITY.md;
            prompts/parity.md (+ fix.md when the gate is red); commits each fix; sonnet, effort medium;
            stop file local/agent_loop/PARITY_STOP. Needs PCSX2 + the disc image set up for tools/parity/ps2_run.py.
  memdiff   this repo; native vs PCSX2 RAM / writer / function-oracle diffs (tools/memdiff/); queue
            memory/MEMDIFF.md; prompts/memdiff.md; commits each fix; sonnet, effort medium; stop file
            local/agent_loop/MEMDIFF_STOP. Needs PCSX2 (+ build-32-trace for `calls` / fnoracle).
  readable  readability phase (`readable-c` skill, repo given by --repo, default ./ps2-code-recomp-translation);
            no external gate (each tick runs `readable.py guard begin/end`); prompts/readable.md;
            sonnet/low (mechanical renames); no commits; stop file memory/READABILITY_STOP

Logs/ledger: local/agent_loop/<profile>/ (git-ignored).

Usage (from this repo's root, Git Bash or PowerShell):
  python tools/agent_loop/run.py --iters 1                  # port, watch one iteration first
  python tools/agent_loop/run.py --total-budget 10          # port until done/blocked/budget
  python tools/agent_loop/run.py --profile readable --repo D:/path/to/ps2-code-recomp-translation
  python tools/agent_loop/run.py --profile parity --total-budget 10   # parity: compare + fix mismatches
  python tools/agent_loop/run.py --profile memdiff --total-budget 10  # memdiff: RAM/function divergences
  python tools/agent_loop/run.py --model sonnet --effort medium   # override per run
  python tools/agent_loop/run.py --dry-run                  # gate + prompt, no claude call
  python tools/agent_loop/run.py --report [--profile P]     # cost per iteration / per commit
  touch local/agent_loop/STOP                               # port: stop after the current iteration
"""
from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
PROMPTS = HERE / "prompts"
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))
import timing  # noqa: E402

# Rule lists are ";"-separated: a rule can contain spaces (`Bash(git reset --hard:*)`).
BASE_DENY = ("Bash(git push:*);Bash(git reset --hard:*);Bash(git clean:*);"
             "Bash(git add -A:*);Bash(git add --all:*);Bash(git add -u:*);Bash(git commit -a:*);Bash(git commit -am:*);"
             # killing by image name (`taskkill /IM python.exe`) also kills this runner and the MCP bridges
             "Bash(taskkill:*);Bash(pkill:*);Bash(killall:*);PowerShell(Stop-Process:*)")
PROFILES = {
    "port": {
        "repo": ".",
        "gate": ["cmake --build build-32", "ctest --test-dir build-32 --output-on-failure"],
        "step": "step.md", "fix": "fix.md", "compact": "compact.md",
        "stop_file": str(ROOT / "local" / "agent_loop" / "STOP"),
        "progress": "commit",
        "model": "sonnet", "effort": "low",
        "tools": "Bash;Read;Edit;Write;Glob;Grep;Skill;mcp__pcsx2;mcp__ghydra",
        "deny": BASE_DENY,
        "needs": "CMakeLists.txt",
    },
    "parity": {
        "repo": ".",
        "gate": ["cmake --build build-32", "ctest --test-dir build-32 --output-on-failure"],
        "step": "parity.md", "fix": "fix.md", "compact": "compact.md",
        "stop_file": str(ROOT / "local" / "agent_loop" / "PARITY_STOP"),
        "progress": "commit",
        "model": "sonnet", "effort": "medium",
        "tools": "Bash;Read;Edit;Write;Glob;Grep;Skill;mcp__pcsx2;mcp__ghydra",
        "deny": BASE_DENY,
        "needs": "tools/parity/run.py",
    },
    "memdiff": {
        "repo": ".",
        "gate": ["cmake --build build-32", "ctest --test-dir build-32 --output-on-failure"],
        "step": "memdiff.md", "fix": "fix.md", "compact": "compact.md",
        "stop_file": str(ROOT / "local" / "agent_loop" / "MEMDIFF_STOP"),
        "progress": "commit",
        "model": "sonnet", "effort": "medium",
        "tools": "Bash;Read;Edit;Write;Glob;Grep;Skill;mcp__pcsx2;mcp__ghydra",
        "deny": BASE_DENY,
        "needs": "tools/memdiff/run.py",
    },
    "readable": {
        "repo": "ps2-code-recomp-translation",
        "gate": [],
        "step": "readable.md", "fix": "readable.md",
        "stop_file": "memory/READABILITY_STOP",
        "progress": "change",
        "model": "sonnet", "effort": "low",
        "tools": "Bash;Read;Edit;Write;Glob;Grep;Skill;mcp__ghydra",
        "deny": BASE_DENY + ";Bash(git commit:*);Bash(git checkout:*);Bash(git restore:*);mcp__pcsx2",
        "needs": "tools/readable.py",
    },
}
STATUS_RE = re.compile(r"^\s*STATUS:\s*(progress|blocked|done|need-user)\b(.*)$", re.I | re.M)
MEMORY_BOOT_FILES = ("memory/NEXT.md", "memory/progress.md", "memory/lessons.md")
DEFAULT_COMPACT_KB = 25.0
DEFAULT_COMPACT_NEXT_KB = 8.0


def memory_boot_stats(repo: Path) -> tuple[int, dict[str, int]]:
    """Return (total_bytes, {rel_path: size_bytes}) for existing boot memory files."""
    sizes: dict[str, int] = {}
    total = 0
    for rel in MEMORY_BOOT_FILES:
        p = repo / rel
        if p.is_file():
            sz = p.stat().st_size
            sizes[rel] = sz
            total += sz
    return total, sizes


def format_memory_stats(total_b: int, sizes: dict[str, int], max_total_kb: float, max_next_kb: float) -> str:
    parts = [f"{Path(rel).name}={sz / 1024:.1f}KB" for rel, sz in sizes.items()]
    lim_parts = []
    if max_next_kb > 0:
        lim_parts.append(f"NEXT<={max_next_kb:g}KB")
    if max_total_kb > 0:
        lim_parts.append(f"total<={max_total_kb:g}KB")
    lim_str = ", ".join(lim_parts) if lim_parts else "off"
    return f"{', '.join(parts)} (total={total_b / 1024:.1f}KB; limits: {lim_str})"


def needs_compact(repo: Path, max_total_kb: float, max_next_kb: float) -> tuple[bool, str]:
    """Check whether boot memory files exceed size thresholds."""
    total_b, sizes = memory_boot_stats(repo)
    stats_str = format_memory_stats(total_b, sizes, max_total_kb, max_next_kb)
    if max_total_kb <= 0 and max_next_kb <= 0:
        return False, stats_str
    over_total = max_total_kb > 0 and total_b > max_total_kb * 1024
    over_next = max_next_kb > 0 and sizes.get("memory/NEXT.md", 0) > max_next_kb * 1024
    return (over_total or over_next), stats_str


def preview_archive_paths(repo: Path, n: int) -> list[str]:
    today = dt.date.today().isoformat()
    return [f"memory/archive/{Path(rel).stem}-{today}-iter{n:03d}.md"
            for rel in MEMORY_BOOT_FILES if (repo / rel).is_file()]


def archive_memory_snapshot(repo: Path, n: int) -> list[str]:
    """Copy existing boot memory files verbatim into memory/archive/ before compaction."""
    arch_dir = repo / "memory" / "archive"
    arch_dir.mkdir(parents=True, exist_ok=True)
    today = dt.date.today().isoformat()
    created: list[str] = []
    for rel in MEMORY_BOOT_FILES:
        src = repo / rel
        if not src.is_file():
            continue
        stem = src.stem
        dst = arch_dir / f"{stem}-{today}-iter{n:03d}.md"
        suffix = 2
        while dst.exists():
            dst = arch_dir / f"{stem}-{today}-iter{n:03d}-{suffix}.md"
            suffix += 1
        shutil.copy2(src, dst)
        created.append(dst.relative_to(repo).as_posix())
    return created


def sh(cmd: str, timeout: int, cwd: Path) -> tuple[int, str]:
    try:
        p = subprocess.run(cmd, shell=True, cwd=cwd, capture_output=True, text=True,
                           encoding="utf-8", errors="replace", timeout=timeout)
        return p.returncode, (p.stdout or "") + (p.stderr or "")
    except subprocess.TimeoutExpired as e:
        out = e.stdout.decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
        return 124, out + f"\n[timeout after {timeout}s]"


def rules(s: str) -> list[str]:
    return [r.strip() for r in s.split(";") if r.strip()]


def head_sha(repo: Path) -> str:
    return sh("git rev-parse HEAD", 30, repo)[1].strip()


def tree_fingerprint(repo: Path) -> str:
    """HEAD + uncommitted diff + untracked list: changes whenever the iteration edited anything."""
    h = hashlib.sha1(head_sha(repo).encode())
    for cmd in ("git diff HEAD", "git status --porcelain"):
        h.update(sh(cmd, 300, repo)[1].encode(errors="replace"))
    return h.hexdigest()[:12]


def orphan_sessions() -> list[str]:
    """Headless `claude -p` sessions still running (e.g. left behind when a previous runner died)."""
    if sys.platform != "win32":
        rc, out = sh("pgrep -af 'claude.*-p --output-format json'", 30, ROOT)
        return [l for l in out.splitlines() if l.strip()] if rc == 0 else []
    ps = ("Get-CimInstance Win32_Process -Filter \"Name='claude.exe'\" | "
          "? { $_.CommandLine -match ' -p --output-format json' } | % { \"$($_.ProcessId) started $($_.CreationDate)\" }")
    rc, out = sh(f'powershell -NoProfile -Command "{ps.replace(chr(34), chr(92) + chr(34))}"', 60, ROOT)
    return [l for l in out.splitlines() if l.strip()]


def run_gate(cmds: list[str], n: int, repo: Path, log_dir: Path) -> tuple[bool, str, dict]:
    """Run gate commands in order; return (ok, short summary for the prompt, timing info)."""
    log = log_dir / f"gate-{n:03d}.log"
    full = []
    steps = []
    t_total = time.perf_counter()
    for c in cmds:
        t0 = time.perf_counter()
        rc, out = sh(c, 1800, repo)
        dt_s = round(time.perf_counter() - t0, 2)
        steps.append({"cmd": c, "secs": dt_s, "rc": rc})
        full.append(f"$ {c}\n{out}\n[rc={rc}, {dt_s:.1f}s]\n")
        if rc != 0:
            log.write_text("".join(full), encoding="utf-8")
            tail = "\n".join(out.splitlines()[-80:])
            gate_info = {"secs": round(time.perf_counter() - t_total, 1), "steps": steps}
            return False, f"FAILED: `{c}` (rc={rc}). Full log: {log}\nLast lines:\n```\n{tail}\n```", gate_info
    gate_info = {"secs": round(time.perf_counter() - t_total, 1), "steps": steps}
    full.append(f"[gate total: {gate_info['secs']:.1f}s]\n")
    log.write_text("".join(full), encoding="utf-8")
    return True, "PASSED (" + "; ".join(f"`{c}`" for c in cmds) + ")", gate_info


def build_prompt(template: Path, **kw) -> str:
    text = template.read_text(encoding="utf-8")
    for k, v in kw.items():
        text = text.replace("{" + k + "}", str(v))
    return text


def call_claude(prompt: str, a: argparse.Namespace, n: int, repo: Path, log_dir: Path) -> dict:
    cmd = [a.claude, "-p", "--output-format", "json",
           "--permission-mode", a.permission_mode,
           "--allowedTools", *rules(a.tools),
           "--disallowedTools", *rules(a.deny)]
    if a.model:
        cmd += ["--model", a.model]
    if a.effort:
        cmd += ["--effort", a.effort]
    if a.iter_budget:
        cmd += ["--max-budget-usd", str(a.iter_budget)]
    t0 = time.time()
    try:
        p = subprocess.run(cmd, input=prompt, cwd=repo, capture_output=True, text=True,
                           encoding="utf-8", errors="replace", timeout=a.iter_timeout * 60)
        raw, err, rc = p.stdout, p.stderr, p.returncode
    except subprocess.TimeoutExpired as e:
        raw = e.stdout.decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
        err, rc = f"timeout after {a.iter_timeout} min", 124
    (log_dir / f"iter-{n:03d}.json").write_text(raw or "", encoding="utf-8")
    if err.strip():
        (log_dir / f"iter-{n:03d}.stderr.txt").write_text(err, encoding="utf-8")
    try:
        res = json.loads(raw)
    except Exception:
        res = {"is_error": True, "result": (raw or "")[-2000:] + "\n" + err[-2000:]}
    res["_rc"] = rc
    res["_secs"] = round(time.time() - t0)
    return res


def parse_status(text: str) -> tuple[str, str]:
    m = None
    for m in STATUS_RE.finditer(text or ""):
        pass
    if not m:
        return "unknown", ""
    return m.group(1).lower(), m.group(2).strip()


def report(ledger: Path) -> None:
    if not ledger.exists():
        print(f"no ledger yet ({ledger})")
        return
    rows = [json.loads(l) for l in ledger.read_text(encoding="utf-8").splitlines() if l.strip()]
    cost = sum(r.get("cost_usd") or 0 for r in rows)
    prog = sum(1 for r in rows if r.get("progressed"))
    print(f"{len(rows)} iterations, {prog} with progress, ${cost:.2f} total, "
          f"${cost / max(prog, 1):.2f} per productive iteration")
    for r in rows[-15:]:
        t_tag = (" " + timing.format_report_tag(r["timing"])) if isinstance(r.get("timing"), dict) else ""
        print(f"  {r['ts'][:16]} #{r['n']:<3} {r['mode']:<7} {r['status']:<9} ${r.get('cost_usd') or 0:>6.2f} "
              f"{r.get('turns') or 0:>3}t {r.get('in_tokens') or 0:>9}in {r['secs']:>5}s "
              f"{'yes' if r.get('progressed') else '-':<3} {r.get('model') or 'default':<7}{t_tag} {r.get('detail', '')[:50]}")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--profile", choices=sorted(PROFILES), default="port")
    ap.add_argument("--repo", help="work tree the iterations run in (default: from the profile)")
    ap.add_argument("--iters", type=int, default=20, help="max iterations (default 20)")
    ap.add_argument("--total-budget", type=float, default=0, help="stop when summed cost_usd >= this (0 = off)")
    ap.add_argument("--iter-budget", type=float, default=0, help="--max-budget-usd per claude call (0 = off)")
    ap.add_argument("--iter-timeout", type=int, default=60, help="minutes per claude call (default 60)")
    ap.add_argument("--model", help="model alias for the iterations (default: from the profile)")
    ap.add_argument("--effort", help="effort level for the iterations (default: from the profile)")
    ap.add_argument("--step-prompt")
    ap.add_argument("--fix-prompt")
    ap.add_argument("--compact-prompt")
    ap.add_argument("--compact-kb", type=float, default=DEFAULT_COMPACT_KB,
                    help="auto-compact memory/ when NEXT+progress+lessons exceeds this KB (0 = off; default 25)")
    ap.add_argument("--compact-next-kb", type=float, default=DEFAULT_COMPACT_NEXT_KB,
                    help="auto-compact when memory/NEXT.md exceeds this KB (0 = off; default 8)")
    ap.add_argument("--compact-now", action="store_true",
                    help="force a compact iteration on the first green iteration")
    ap.add_argument("--gate", action="append", help="gate command (repeatable; default: from the profile)")
    ap.add_argument("--no-gate", action="store_true")
    ap.add_argument("--stop-file", help="relative to --repo, or absolute")
    ap.add_argument("--permission-mode", default="dontAsk",
                    help="dontAsk = anything not in --tools is denied instead of waiting for a prompt")
    ap.add_argument("--tools", help="';'-separated --allowedTools rules")
    ap.add_argument("--deny", help="';'-separated --disallowedTools rules")
    ap.add_argument("--claude", default=shutil.which("claude") or "claude")
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--report", action="store_true")
    a = ap.parse_args()

    prof = PROFILES[a.profile]
    for k in ("model", "effort", "tools", "deny"):
        if getattr(a, k) is None:
            setattr(a, k, prof[k])
    log_dir = ROOT / "local" / "agent_loop" / a.profile
    log_dir.mkdir(parents=True, exist_ok=True)
    ledger = log_dir / "ledger.jsonl"
    if a.report:
        report(ledger)
        return 0

    repo = Path(a.repo or prof["repo"])
    repo = (repo if repo.is_absolute() else ROOT / repo).resolve()
    if not (repo / prof["needs"]).exists():
        print(f"[loop] {repo} has no {prof['needs']}: wrong --repo for profile '{a.profile}'")
        return 2
    gate = [] if a.no_gate else (a.gate or prof["gate"])
    step_t = Path(a.step_prompt or PROMPTS / prof["step"])
    fix_t = Path(a.fix_prompt or PROMPTS / prof["fix"])
    compact_t = Path(a.compact_prompt or PROMPTS / prof["compact"]) if (a.compact_prompt or prof.get("compact")) else None
    stop_file = Path(a.stop_file or prof["stop_file"])
    stop_file = stop_file if stop_file.is_absolute() else repo / stop_file
    fingerprint = head_sha if prof["progress"] == "commit" else tree_fingerprint

    compact_cfg = (f"NEXT>{a.compact_next_kb:g}KB|total>{a.compact_kb:g}KB"
                   if (compact_t and (a.compact_kb > 0 or a.compact_next_kb > 0)) else "off")
    print(f"[loop] profile={a.profile}  MODEL={a.model or 'default (settings.json)'}  EFFORT={a.effort or 'default'}  "
          f"iters<={a.iters}  budget={'$%.2f' % a.total_budget if a.total_budget else 'off'}  compact={compact_cfg}")
    print(f"[loop] repo={repo}  gate={'; '.join(gate) or 'none'}  stop-file={stop_file}")

    if not a.dry_run:
        orphans = orphan_sessions()
        if orphans:
            print("[loop] headless claude sessions are still running (orphans from a runner that died?):")
            for o in orphans:
                print(f"[loop]   pid {o}")
            print("[loop] they edit the same tree: stop them first (taskkill /PID <pid> /T /F), then rerun")
            return 3

    spent, stale, red = 0.0, 0, 0
    compacted_prev = False
    start_n = 1 + (sum(1 for _ in ledger.open(encoding="utf-8")) if ledger.exists() else 0)
    for n in range(start_n, start_n + a.iters):
        if stop_file.exists():
            print(f"[loop] {stop_file} present: stopping (delete it to resume)")
            break
        ok, gate_summary, gate_info = (
            run_gate(gate, n, repo, log_dir) if gate
            else (True, "none (profile has no external gate)", {"secs": 0.0, "steps": []})
        )
        red = 0 if ok else red + 1
        if red > 2:
            print("[loop] gate still red after 2 fix iterations: stopping for a human")
            break
        mem_stats = ""
        if not ok:
            mode = "fix"
            prompt = build_prompt(fix_t, n=n, gate=gate_summary, stop_file=stop_file)
        else:
            need_c, mem_stats = (needs_compact(repo, a.compact_kb, a.compact_next_kb)
                                 if compact_t else (False, ""))
            force_c = bool(compact_t and a.compact_now and n == start_n)
            if compact_t and (force_c or (need_c and not compacted_prev)):
                mode = "compact"
                archived = preview_archive_paths(repo, n) if a.dry_run else archive_memory_snapshot(repo, n)
                prompt = build_prompt(
                    compact_t, n=n, memory_stats=mem_stats, archive_paths=", ".join(archived),
                    stop_file=stop_file, next_limit_kb=f"{a.compact_next_kb:g}", total_limit_kb=f"{a.compact_kb:g}",
                )
            else:
                mode = "step"
                prompt = build_prompt(step_t, n=n, gate=gate_summary, stop_file=stop_file)
        extra = f" ({mem_stats})" if mode == "compact" else ""
        print(f"[loop] {a.profile} #{n} {dt.datetime.now():%H:%M} gate={'ok' if ok else 'RED'}({gate_info['secs']:.1f}s) -> {mode}{extra} "
              f"(model={a.model or 'default'} effort={a.effort or 'default'})")
        if a.dry_run:
            print(prompt)
            break

        before = fingerprint(repo)
        res = call_claude(prompt, a, n, repo, log_dir)
        after = fingerprint(repo)
        status, detail = parse_status(res.get("result", ""))
        if res.get("is_error") and status == "unknown":
            status, detail = "error", (res.get("subtype") or str(res.get("result", ""))[-200:])
        usage = res.get("usage") or {}
        cost = res.get("total_cost_usd") or 0.0
        spent += cost
        # models the session actually billed (main model first; helpers like haiku may appear too)
        mu = res.get("modelUsage") or {}
        used = sorted(mu, key=lambda m: -(mu[m].get("costUSD") or 0))
        tm = timing.analyze_claude_session(res.get("session_id"), repo, res["_secs"], res=res, gate_info=gate_info)
        timing_log = log_dir / f"iter-{n:03d}.timing.txt"
        timing.write_timing_log(timing_log, n, tm)
        row = {
            "ts": dt.datetime.now().isoformat(timespec="seconds"), "n": n, "profile": a.profile, "mode": mode,
            "status": status, "detail": detail, "model": a.model, "effort": a.effort, "models_used": used,
            "cost_usd": round(cost, 4), "turns": res.get("num_turns"), "secs": res["_secs"],
            "gate_secs": gate_info["secs"], "timing": timing.compact_dict(tm),
            "in_tokens": (usage.get("input_tokens") or 0) + (usage.get("cache_read_input_tokens") or 0)
                         + (usage.get("cache_creation_input_tokens") or 0),
            "out_tokens": usage.get("output_tokens"), "session": res.get("session_id"),
            "before": before[:12], "after": after[:12], "progressed": before != after,
        }
        with ledger.open("a", encoding="utf-8") as f:
            f.write(json.dumps(row) + "\n")
        print(f"[loop] #{n} {status} {detail[:80]} | ${cost:.2f} (total ${spent:.2f}) "
              f"{row['turns']} turns {row['secs']}s {'progress' if row['progressed'] else 'NO change'}")
        print(f"[loop] #{n} timing: {timing.format_line(tm)} | {timing_log.name}")
        print(f"[loop] #{n} ran on: {', '.join(used) or 'unknown'} (effort={a.effort or 'default'})")
        if mode == "compact":
            compacted_prev = True
            post_b, post_sizes = memory_boot_stats(repo)
            print(f"[loop] #{n} memory after compact: total={post_b / 1024:.1f}KB "
                  f"(NEXT={post_sizes.get('memory/NEXT.md', 0) / 1024:.1f}KB)")
        elif mode == "step":
            compacted_prev = False

        if status in ("done", "blocked", "need-user", "error"):
            print(f"[loop] stopping: {status} {detail}")
            break
        stale = 0 if row["progressed"] else stale + 1
        if stale >= 2:
            print("[loop] two iterations without progress: stopping")
            break
        if a.total_budget and spent >= a.total_budget:
            print(f"[loop] budget reached (${spent:.2f})")
            break
    report(ledger)
    return 0


if __name__ == "__main__":
    sys.exit(main())
