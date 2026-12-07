#!/usr/bin/env python3
"""Gemini variant of run.py: same pipeline, one fresh Antigravity CLI (`agy -p`) session per iteration.

Reuses run.py (`run.PROFILES`) for repo/needs/gate/prompts (step/fix/compact)/stop_file/progress, STATUS
parsing, progress detection, ledger and stop rules; only the agent call differs. Default models (effort is
encoded in the model id, see `agy models`):
  - `port` / `readable`: gemini-4-neon-low (Gemini 4 Neon, low effort)
  - `parity`: gemini-4-neon-medium recommended and default (root-cause parity investigation against PCSX2,
    decomp, GS, and audio needs more reasoning effort than `port` steps).

Cost / stopping: `agy` does not report dollar cost (`cost_usd` is always 0 and there is no `--total-budget`
flag). Bound unattended `parity` (and other) runs with `--iters` (e.g. `--iters 5`) and/or the profile stop
file (`local/agent_loop/PARITY_STOP` for `parity`, `local/agent_loop/STOP` for `port`).

Verified against agy 1.5.25 on Windows 10 (2026-12-06):
  - `agy -p --output-format json` prints one object: {conversation_id, status: "SUCCESS", response,
    duration_seconds, num_turns, usage: {input_tokens, output_tokens, thinking_tokens, cache_read_tokens,
    total_tokens}, denied_actions?: [{action, display_name}]}. No cost and no model field.
  - permissions: `--mode auto` needs the Win11 24H2 sandbox; on Win10 agy silently falls back to the default
    mode (request-review), where headless runs soft-deny EVERY shell command and cancel the whole turn
    (rc=0, empty response, denied_actions set). `permissions.allow` rules passed via --settings are ignored
    in that case, and `permissions.deny` is ignored under always-proceed. Because `agy` also has no
    `--allowedTools`/`--disallowedTools` flags, the runner uses --settings {"toolPermission": "always-proceed"}
    and enforces/mirrors profile `tools`/`deny` itself:
      * `git push` is blocked via GIT_CONFIG_* env (origin pushurl -> invalid URL; agy's shell inherits it);
      * before each call the working tree is snapshotted (`git stash create`, pinned under
        refs/agent-loop/gemini-<n>) so a stray `reset --hard` of tracked files can be undone;
      * profile `deny` rules and workspace MCP server hints from `tools` are mirrored in the appended runner
        safety note (`build_safety_note(prof)`), since `git clean` / deletes outside the repo are not CLI-enforced.

Usage (from this repo's root):
  python tools/agent_loop/run_gemini.py --iters 1
  python tools/agent_loop/run_gemini.py --model gemini-4-neon-medium
  python tools/agent_loop/run_gemini.py --profile parity --model gemini-4-neon-medium --iters 5
  python tools/agent_loop/run_gemini.py --profile parity --dry-run --iters 1
  python tools/agent_loop/run_gemini.py --profile parity --report
  python tools/agent_loop/run_gemini.py --profile readable --repo D:/path/to/ps2-code-recomp-translation
  python tools/agent_loop/run_gemini.py --report
  # stop parity after the current iteration: create local/agent_loop/PARITY_STOP
"""
from __future__ import annotations

import argparse
import datetime as dt
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import run  # noqa: E402  (shared gate/prompt/status/ledger helpers)
import timing  # noqa: E402

DEFAULT_MODEL = "gemini-4-neon-low"
PROFILE_MODELS = {"parity": "gemini-4-neon-medium"}


def build_safety_note(prof: dict) -> str:
    """Mirror profile deny/tools hints into the prompt (agy ignores permissions.deny under always-proceed)."""
    lines = [
        "Runner safety rules (not enforced by the CLI, follow them): never run `git push`, "
        "`git reset --hard`, `git clean`, `git add -A`/`-u`, `git commit -a`, "
        "`taskkill`/`pkill`/`Stop-Process`, or delete files outside this repo."
    ]
    base_deny = set(run.rules(run.BASE_DENY))
    extra_deny = [r for r in run.rules(prof.get("deny", "")) if r not in base_deny]
    if extra_deny:
        lines.append("Profile disallowed actions/tools (do not use): " + ", ".join(extra_deny) + ".")
    allowed = set(run.rules(prof.get("tools", "")))
    mcp_map = [("mcp__pcsx2", "ps2-recomp_pcsx2"), ("mcp__ghydra", "ps2-recomp_ghydra")]
    mcp_hints = [f"{cl} -> {ag}" for cl, ag in mcp_map if cl in allowed]
    if mcp_hints:
        lines.append("Antigravity MCP server names for this workspace: " + ", ".join(mcp_hints) + ".")
    return "\n\n" + "\n".join(lines) + "\n"


def parse_agy_result(raw: str) -> dict:
    """Normalize agy's JSON to {text, cost, turns, tokens, out_tokens, session, models, is_error, denied}."""
    out = {"text": raw or "", "cost": 0.0, "turns": None, "tokens": 0, "out_tokens": 0, "session": None,
           "models": [], "is_error": False, "denied": []}
    try:
        data = json.loads(raw)
    except Exception:
        # stream of JSON lines, or plain text: keep the raw text (STATUS is parsed from it)
        return out
    if isinstance(data, list):  # list of events/messages: use the last one that carries text
        data = next((d for d in reversed(data) if isinstance(d, dict) and any(
            k in d for k in ("result", "response", "text", "output"))), data[-1] if data else {})
    if not isinstance(data, dict):
        return out
    for k in ("result", "response", "text", "output", "content", "message"):
        v = data.get(k)
        if isinstance(v, str) and v.strip():
            out["text"] = v
            break
    status = data.get("status")
    out["is_error"] = bool(data.get("is_error") or data.get("error")) or (
        isinstance(status, str) and status.upper() != "SUCCESS")
    out["cost"] = data.get("total_cost_usd") or data.get("cost_usd") or data.get("cost") or 0.0
    out["turns"] = data.get("num_turns") or data.get("turns")
    out["session"] = data.get("session_id") or data.get("conversation_id") or data.get("conversationId")
    usage = data.get("usage") or data.get("stats") or {}
    if isinstance(usage, dict):
        out["tokens"] = int(usage.get("input_tokens") or 0) + int(usage.get("cache_read_tokens") or 0)
        out["out_tokens"] = int(usage.get("output_tokens") or 0) + int(usage.get("thinking_tokens") or 0)
    denied = data.get("denied_actions") or []
    if denied:  # a headless soft-deny cancels the whole turn: treat as error, not as "no progress"
        out["denied"] = [d.get("display_name") or d.get("action") for d in denied if isinstance(d, dict)]
        out["is_error"] = True
        out["text"] += f"\nagy denied tool(s): {', '.join(map(str, out['denied']))}"
    model = data.get("model")
    out["models"] = [model] if isinstance(model, str) else list((data.get("modelUsage") or {}).keys())
    return out


def guarded_env(repo: Path) -> dict:
    """Environment for the agy child: every remote's push URL points at an invalid scheme, so `git push` fails."""
    env = dict(os.environ)
    remotes = subprocess.run(["git", "remote"], cwd=repo, capture_output=True, text=True).stdout.split()
    base = int(env.get("GIT_CONFIG_COUNT", "0") or 0)
    for i, r in enumerate(remotes or ["origin"]):
        env[f"GIT_CONFIG_KEY_{base + i}"] = f"remote.{r}.pushurl"
        env[f"GIT_CONFIG_VALUE_{base + i}"] = "no-push://blocked-by-agent-loop"
    env["GIT_CONFIG_COUNT"] = str(base + len(remotes or ["origin"]))
    return env


def snapshot(repo: Path, n: int) -> str:
    """Pin the current tracked working tree (incl. uncommitted edits) so a stray reset --hard is recoverable."""
    sha = subprocess.run(["git", "stash", "create", f"agent-loop gemini #{n}"], cwd=repo,
                         capture_output=True, text=True).stdout.strip()
    sha = sha or subprocess.run(["git", "rev-parse", "HEAD"], cwd=repo, capture_output=True, text=True).stdout.strip()
    if sha:
        subprocess.run(["git", "update-ref", f"refs/agent-loop/gemini-{n:03d}", sha], cwd=repo)
    return sha


def call_agy(prompt: str, a: argparse.Namespace, n: int, repo: Path, log_dir: Path) -> dict:
    settings = json.dumps({"toolPermission": a.permission})
    cmd = [a.agy, "-p", prompt, "--model", a.model, "--output-format", "json",
           "--settings", settings, "--print-timeout", f"{a.iter_timeout * 60}s"]
    if a.mode:
        cmd += ["--mode", a.mode]
    if a.effort:
        cmd += ["--effort", a.effort]
    t0 = time.time()
    try:
        p = subprocess.run(cmd, cwd=repo, capture_output=True, text=True, encoding="utf-8", env=guarded_env(repo),
                           errors="replace", timeout=a.iter_timeout * 60 + 120)
        raw, err, rc = p.stdout, p.stderr, p.returncode
    except subprocess.TimeoutExpired as e:
        raw = e.stdout.decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
        err, rc = f"timeout after {a.iter_timeout} min", 124
    (log_dir / f"iter-{n:03d}.json").write_text(raw or "", encoding="utf-8")
    if err.strip():
        (log_dir / f"iter-{n:03d}.stderr.txt").write_text(err, encoding="utf-8")
    res = parse_agy_result(raw)
    if rc != 0 or res["denied"] or not res["text"].strip():
        res["is_error"] = True
        res["text"] += "\n" + err[-2000:]
    res["secs"] = round(time.time() - t0)
    return res


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--profile", choices=sorted(run.PROFILES), default="port")
    ap.add_argument("--repo")
    ap.add_argument("--iters", type=int, default=20)
    ap.add_argument("--iter-timeout", type=int, default=60, help="minutes per agy call (default 60)")
    ap.add_argument("--model", default=None,
                    help=f"agy model id (default: {DEFAULT_MODEL}; parity: {PROFILE_MODELS['parity']}; see `agy models`)")
    ap.add_argument("--effort", default="", help="extra --effort for agy (normally encoded in the model id)")
    ap.add_argument("--permission", default="always-proceed", choices=["always-proceed", "request-review", "strict"],
                    help="agy toolPermission (headless: anything but always-proceed denies all shell commands)")
    ap.add_argument("--mode", default="", choices=["", "auto", "accept-edits", "plan"],
                    help="agy --mode (default: none; `auto` needs the Win11 24H2 sandbox)")
    ap.add_argument("--gate", action="append")
    ap.add_argument("--no-gate", action="store_true")
    ap.add_argument("--compact-kb", type=float, default=run.DEFAULT_COMPACT_KB,
                    help="auto-compact memory/ when NEXT+progress+lessons exceeds this KB (0 = off; default 25)")
    ap.add_argument("--compact-next-kb", type=float, default=run.DEFAULT_COMPACT_NEXT_KB,
                    help="auto-compact when memory/NEXT.md exceeds this KB (0 = off; default 8)")
    ap.add_argument("--compact-now", action="store_true",
                    help="force a compact iteration on the first green iteration")
    ap.add_argument("--stop-file")
    ap.add_argument("--agy", default=shutil.which("agy") or "agy")
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--report", action="store_true")
    a = ap.parse_args()

    prof = run.PROFILES[a.profile]
    a.model = a.model or PROFILE_MODELS.get(a.profile, DEFAULT_MODEL)
    safety_note = build_safety_note(prof)
    log_dir = run.ROOT / "local" / "agent_loop" / f"gemini-{a.profile}"
    log_dir.mkdir(parents=True, exist_ok=True)
    ledger = log_dir / "ledger.jsonl"
    if a.report:
        run.report(ledger)
        return 0

    repo = Path(a.repo or prof["repo"])
    repo = (repo if repo.is_absolute() else run.ROOT / repo).resolve()
    if not (repo / prof["needs"]).exists():
        print(f"[gemini] {repo} has no {prof['needs']}: wrong --repo for profile '{a.profile}'")
        return 2
    gate = [] if a.no_gate else (a.gate or prof["gate"])
    stop_file = Path(a.stop_file or prof["stop_file"])
    stop_file = stop_file if stop_file.is_absolute() else repo / stop_file
    fingerprint = run.head_sha if prof["progress"] == "commit" else run.tree_fingerprint

    compact_t = run.PROMPTS / prof["compact"] if prof.get("compact") else None
    compact_cfg = (f"NEXT>{a.compact_next_kb:g}KB|total>{a.compact_kb:g}KB"
                   if (compact_t and (a.compact_kb > 0 or a.compact_next_kb > 0)) else "off")
    print(f"[gemini] profile={a.profile}  MODEL={a.model}  EFFORT={a.effort or 'from model id'}  "
          f"permission={a.permission}  mode={a.mode or 'default'}  iters<={a.iters}  compact={compact_cfg}")
    print(f"[gemini] repo={repo}  gate={'; '.join(gate) or 'none'}  stop-file={stop_file}")

    stale, red = 0, 0
    compacted_prev = False
    start_n = 1 + (sum(1 for _ in ledger.open(encoding="utf-8")) if ledger.exists() else 0)
    for n in range(start_n, start_n + a.iters):
        if stop_file.exists():
            print(f"[gemini] {stop_file} present: stopping (delete it to resume)")
            break
        ok, gate_summary, gate_info = (
            run.run_gate(gate, n, repo, log_dir) if gate
            else (True, "none (profile has no external gate)", {"secs": 0.0, "steps": []})
        )
        red = 0 if ok else red + 1
        if red > 2:
            print("[gemini] gate still red after 2 fix iterations: stopping for a human")
            break
        mem_stats = ""
        if not ok:
            mode = "fix"
            prompt = run.build_prompt(run.PROMPTS / prof["fix"], n=n, gate=gate_summary, stop_file=stop_file) + safety_note
        else:
            need_c, mem_stats = (run.needs_compact(repo, a.compact_kb, a.compact_next_kb)
                                 if compact_t else (False, ""))
            force_c = bool(compact_t and a.compact_now and n == start_n)
            if compact_t and (force_c or (need_c and not compacted_prev)):
                mode = "compact"
                archived = run.preview_archive_paths(repo, n) if a.dry_run else run.archive_memory_snapshot(repo, n)
                prompt = run.build_prompt(
                    compact_t, n=n, memory_stats=mem_stats, archive_paths=", ".join(archived),
                    stop_file=stop_file, next_limit_kb=f"{a.compact_next_kb:g}", total_limit_kb=f"{a.compact_kb:g}",
                ) + safety_note
            else:
                mode = "step"
                prompt = run.build_prompt(run.PROMPTS / prof["step"], n=n, gate=gate_summary, stop_file=stop_file) + safety_note
        extra = f" ({mem_stats})" if mode == "compact" else ""
        print(f"[gemini] {a.profile} #{n} {dt.datetime.now():%H:%M} gate={'ok' if ok else 'RED'}({gate_info['secs']:.1f}s) -> {mode}{extra} "
              f"(model={a.model})")
        if a.dry_run:
            print(prompt)
            break

        before = fingerprint(repo)
        snap = snapshot(repo, n)
        res = call_agy(prompt, a, n, repo, log_dir)
        after = fingerprint(repo)
        status, detail = run.parse_status(res["text"])
        if res["is_error"] and status == "unknown":
            status, detail = "error", res["text"].strip()[-200:]
        tm = timing.analyze_agy_session(res["session"], res["secs"], gate_info=gate_info)
        timing_log = log_dir / f"iter-{n:03d}.timing.txt"
        timing.write_timing_log(timing_log, n, tm)
        row = {
            "ts": dt.datetime.now().isoformat(timespec="seconds"), "n": n, "profile": a.profile, "mode": mode,
            "status": status, "detail": detail, "model": a.model, "effort": a.effort or "model-id",
            "models_used": res["models"], "cost_usd": round(res["cost"] or 0, 4),
            "turns": tm["llm_turns"] or res["turns"],
            "secs": res["secs"], "gate_secs": gate_info["secs"], "timing": timing.compact_dict(tm),
            "in_tokens": res["tokens"], "out_tokens": res["out_tokens"],
            "session": res["session"], "snapshot": snap[:12], "denied": res["denied"],
            "before": before[:12], "after": after[:12], "progressed": before != after, "agent": "agy",
        }
        with ledger.open("a", encoding="utf-8") as f:
            f.write(json.dumps(row) + "\n")
        print(f"[gemini] #{n} {status} {detail[:80]} | {row['secs']}s "
              f"{'progress' if row['progressed'] else 'NO change'} | ran on: {', '.join(res['models']) or a.model}")
        print(f"[gemini] #{n} timing: {timing.format_line(tm)} | {timing_log.name}")
        if mode == "compact":
            compacted_prev = True
            post_b, post_sizes = run.memory_boot_stats(repo)
            print(f"[gemini] #{n} memory after compact: total={post_b / 1024:.1f}KB "
                  f"(NEXT={post_sizes.get('memory/NEXT.md', 0) / 1024:.1f}KB)")
        elif mode == "step":
            compacted_prev = False

        if status in ("done", "blocked", "need-user", "error"):
            print(f"[gemini] stopping: {status} {detail}")
            break
        stale = 0 if row["progressed"] else stale + 1
        if stale >= 2:
            print("[gemini] two iterations without progress: stopping")
            break
    run.report(ledger)
    return 0


if __name__ == "__main__":
    sys.exit(main())
