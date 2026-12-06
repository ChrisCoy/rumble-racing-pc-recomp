#!/usr/bin/env python3
"""Shared per-step timing profiler for both Gemini (`run_gemini.py`) and Claude (`run.py`) agent loops.

Reads the session transcript recorded by `agy` (~/.gemini/antigravity-cli/brain/<sid>/.../transcript.jsonl)
or `claude` (~/.claude/projects/<slug>/<sid>.jsonl), attributes wall-clock seconds to:
  - gate (external cmake/ctest gate before the agent starts)
  - startup (CLI/MCP init before turn 1)
  - llm (model thinking + streaming output)
  - game (running rr_game / rumble_racing / rr_legacy, incl. async waits)
  - build (cmake --build / ctest inside the agent session)
  - python (python helper / oracle invocations)
  - other (file reads/edits, git, search, MCP, misc tools)

Can also be invoked directly to inspect historical ledgers:
  python tools/agent_loop/timing.py --profile gemini-port --last 5
  python tools/agent_loop/timing.py --profile port --last 5
  python tools/agent_loop/timing.py --profile gemini-port --iter 31
"""
from __future__ import annotations

import argparse
import datetime as dt
import json
import os
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]

_CREATED_RE = re.compile(r"Created At:\s*(\S+)")
_COMPLETED_RE = re.compile(r"Completed At:\s*(\S+)")
_TASK_ID_RE = re.compile(r"task-(\d+)")


def parse_ts(s: str) -> dt.datetime:
    return dt.datetime.fromisoformat(s.replace("Z", "+00:00"))


def unquote(v):
    if isinstance(v, str) and len(v) >= 2 and v[0] == '"' and v[-1] == '"':
        try:
            return json.loads(v)
        except Exception:
            return v[1:-1]
    return v


def clean_label(s: str, maxlen: int = 120) -> str:
    s = " ".join((s or "").split())
    return s[:maxlen]


def classify_tool(tool_name: str, cmd: str = "") -> tuple[str, str]:
    """Return (fine_cat, bucket) where bucket in {'game', 'build', 'python', 'other'}."""
    if tool_name in ("run_command", "Bash", "bash"):
        cl = (cmd or "").lower()
        has_game = any(x in cl for x in ("rr_game", "rumble_racing", "rr_legacy"))
        has_cmake = "cmake" in cl
        has_ctest = "ctest" in cl
        if has_cmake and has_game:
            return "build+game", "game"
        if has_cmake and has_ctest:
            return "build+ctest", "build"
        if has_game:
            return "rr_game", "game"
        if has_cmake:
            return "cmake_build", "build"
        if has_ctest:
            return "ctest", "build"
        if "python" in cl or ".py" in cl:
            return "python", "python"
        if re.search(r"\bgit\b", cl):
            return "git", "other"
        if any(x in cl for x in (
            "select-string", "get-content", "get-childitem", "findstr",
            "rg ", "grep ", "cat ", "head ", "tail ", "ls ",
        )):
            return "search_read", "other"
        return "shell", "other"
    if tool_name in ("read_file", "Read", "Glob", "Grep"):
        return "file_read", "other"
    if tool_name in ("edit_file", "write_file", "Edit", "Write", "NotebookEdit"):
        return "file_edit", "other"
    if tool_name.startswith("mcp_"):
        return "mcp", "other"
    return tool_name or "other", "other"


def find_agy_transcript(session_id: str | None) -> Path | None:
    if not session_id:
        return None
    base = Path(os.environ.get("AGY_HOME", str(Path.home() / ".gemini" / "antigravity-cli")))
    p = base / "brain" / session_id / ".system_generated" / "logs" / "transcript.jsonl"
    return p if p.exists() else None


def find_claude_transcript(session_id: str | None, repo: Path) -> Path | None:
    if not session_id:
        return None
    projects = Path.home() / ".claude" / "projects"
    if not projects.exists():
        return None
    slug = re.sub(r"[^A-Za-z0-9_-]", "-", str(repo.resolve()))
    p = projects / slug / f"{session_id}.jsonl"
    if p.exists():
        return p
    return next(projects.glob(f"*/{session_id}.jsonl"), None)


def _empty_result(wall_secs: float, gate_info: dict | None, source: str = "none") -> dict:
    gi = gate_info or {"secs": 0.0, "steps": []}
    return {
        "source": source,
        "wall_secs": round(float(wall_secs or 0.0), 1),
        "gate_secs": round(float(gi.get("secs") or 0.0), 1),
        "gate_steps": list(gi.get("steps") or []),
        "startup_secs": 0.0,
        "llm_secs": 0.0,
        "game_secs": 0.0,
        "build_secs": 0.0,
        "python_secs": 0.0,
        "other_tool_secs": 0.0,
        "bg_wait_secs": 0.0,
        "llm_turns": 0,
        "max_ctx_tokens": 0,
        "steps": [],
    }


def _extract_agy_tool_raw(tname: str, targs: dict) -> str:
    if tname == "run_command":
        return str(unquote(targs.get("CommandLine", "")))
    for k in ("Path", "path", "TargetFile", "CommandLine", "query", "Prompt"):
        if k in targs and targs[k]:
            return str(unquote(targs[k]))
    return tname


def analyze_agy_session(
    session_id: str | None,
    wall_secs: float,
    gate_info: dict | None = None,
) -> dict:
    """Analyze an `agy` transcript.jsonl into per-bucket totals and chronological steps."""
    res = _empty_result(wall_secs, gate_info, source="none")
    tf = find_agy_transcript(session_id)
    if not tf:
        return res
    try:
        raw_lines = tf.read_text(encoding="utf-8", errors="replace").splitlines()
        raw_steps = [json.loads(l) for l in raw_lines if l.strip()]
    except Exception:
        return res
    if not raw_steps or "created_at" not in raw_steps[0]:
        return res

    res["source"] = "agy_transcript"
    t0 = parse_ts(raw_steps[0]["created_at"])
    last_end = t0
    task_map: dict[str, tuple[str, str, str]] = {}
    buckets = {"game": 0.0, "build": 0.0, "python": 0.0, "other": 0.0}
    llm_secs = 0.0
    bg_wait_secs = 0.0
    startup_secs = 0.0
    llm_turns = 0
    max_ctx = 0
    out_steps: list[dict] = []

    first_pr = True
    i = 1
    n_raw = len(raw_steps)
    while i < n_raw:
        st = raw_steps[i]
        typ = st.get("type")

        if typ == "SYSTEM_MESSAGE":
            t_sm = parse_ts(st["created_at"])
            gap = max(0.0, (t_sm - last_end).total_seconds())
            content = st.get("content") or ""
            m_tid = _TASK_ID_RE.search(content)
            tid = f"task-{m_tid.group(1)}" if m_tid else None
            label, fine_cat, bucket = task_map.get(tid, ("background task", "bg_wait", "other"))
            if gap > 0.0:
                buckets[bucket] += gap
                bg_wait_secs += gap
                out_steps.append({
                    "t_rel": round(max(0.0, (last_end - t0).total_seconds()), 1),
                    "kind": "bg_wait",
                    "cat": fine_cat,
                    "bucket": bucket,
                    "secs": round(gap, 1),
                    "label": clean_label(f"[bg] {label}"),
                })
            last_end = max(last_end, t_sm)
            i += 1
            continue

        if typ != "PLANNER_RESPONSE":
            i += 1
            continue

        t_pr = parse_ts(st["created_at"])
        llm_turns += 1
        in_tok = int(st.get("input_tokens") or 0) + int(st.get("cache_read_tokens") or 0)
        out_tok = int(st.get("output_tokens") or 0)
        if in_tok > max_ctx:
            max_ctx = in_tok

        if first_pr:
            startup_secs = max(0.0, (t_pr - t0).total_seconds())
            first_pr = False
            last_end = max(last_end, t_pr)

        tcs = st.get("tool_calls") or []
        j = i + 1
        generics = []
        while j < n_raw and raw_steps[j].get("type") == "GENERIC":
            generics.append(raw_steps[j])
            j += 1

        if generics:
            parsed_tools = []
            for idx, g in enumerate(generics):
                c = g.get("content") or ""
                mc = _CREATED_RE.search(c)
                md = _COMPLETED_RE.search(c)
                ts_start = parse_ts(mc.group(1)) if mc else parse_ts(g["created_at"])
                if md:
                    ts_end = parse_ts(md.group(1))
                elif "background task" in c.lower() and j < n_raw and "created_at" in raw_steps[j]:
                    ts_end = parse_ts(raw_steps[j]["created_at"])
                else:
                    ts_end = ts_start

                tc = tcs[idx] if idx < len(tcs) else {}
                tname = tc.get("name") or "unknown"
                targs = tc.get("args") or {}
                raw_arg = _extract_agy_tool_raw(tname, targs)
                label = clean_label(raw_arg)
                fine_cat, bucket = classify_tool(tname, raw_arg)

                if tname == "run_command":
                    m_tid = _TASK_ID_RE.search(c)
                    if m_tid:
                        task_map[f"task-{m_tid.group(1)}"] = (label, fine_cat, bucket)

                parsed_tools.append({
                    "name": tname,
                    "label": label,
                    "cat": fine_cat,
                    "bucket": bucket,
                    "start": ts_start,
                    "end": max(ts_start, ts_end),
                })

            # agy launches parallel tools as they stream and stamps every GENERIC with the
            # batch completion barrier. LLM streaming spans [t_pr, max(start_k)], and
            # post-streaming tool execution spans [max(start_k), max(end_k)].
            t_stream_end = max(t["start"] for t in parsed_tools)
            t_batch_end = max(t["end"] for t in parsed_tools)

            llm_dur = max(0.0, (t_stream_end - t_pr).total_seconds())
            llm_secs += llm_dur
            call_names = ",".join(t["name"] for t in parsed_tools[:4])
            if len(parsed_tools) > 4:
                call_names += f",+{len(parsed_tools) - 4}"
            out_steps.append({
                "t_rel": round(max(0.0, (t_pr - t0).total_seconds()), 1),
                "kind": "llm",
                "cat": "llm",
                "bucket": "llm",
                "secs": round(llm_dur, 1),
                "label": f"turn #{llm_turns} (ctx={in_tok // 1000}k out={out_tok}) -> {call_names}",
            })

            post_wall = max(0.0, (t_batch_end - t_stream_end).total_seconds())
            if post_wall > 0.0:
                at_end = [t for t in parsed_tools if t["end"] == t_batch_end]
                heavy = [t for t in at_end if t["name"] == "run_command" or t["name"].startswith("mcp_")]
                owners = heavy if heavy else ([at_end[-1]] if at_end else [parsed_tools[-1]])
                share = post_wall / len(owners)
                for ow in owners:
                    buckets[ow["bucket"]] += share
                    out_steps.append({
                        "t_rel": round(max(0.0, (t_stream_end - t0).total_seconds()), 1),
                        "kind": "tool",
                        "cat": ow["cat"],
                        "bucket": ow["bucket"],
                        "secs": round(share, 1),
                        "label": ow["label"],
                    })
            last_end = max(last_end, t_stream_end, t_batch_end)
        else:
            if j < n_raw and raw_steps[j].get("type") == "SYSTEM_MESSAGE":
                # Waiting for background task(s); wait time attributed on the SYSTEM_MESSAGE.
                last_end = max(last_end, t_pr)
            elif j >= n_raw:
                # Final turn at end of session: remaining wall time belongs to final LLM reply.
                elapsed = max(0.0, (t_pr - t0).total_seconds())
                rem = max(0.0, float(wall_secs or 0.0) - elapsed)
                llm_secs += rem
                out_steps.append({
                    "t_rel": round(elapsed, 1),
                    "kind": "llm",
                    "cat": "llm",
                    "bucket": "llm",
                    "secs": round(rem, 1),
                    "label": f"turn #{llm_turns} (ctx={in_tok // 1000}k out={out_tok}) [final]",
                })
                last_end = t_pr + dt.timedelta(seconds=rem)
            else:
                # Intermediate empty response before another step
                next_ts = parse_ts(raw_steps[j]["created_at"]) if "created_at" in raw_steps[j] else t_pr
                llm_dur = max(0.0, (next_ts - t_pr).total_seconds())
                llm_secs += llm_dur
                out_steps.append({
                    "t_rel": round(max(0.0, (t_pr - t0).total_seconds()), 1),
                    "kind": "llm",
                    "cat": "llm",
                    "bucket": "llm",
                    "secs": round(llm_dur, 1),
                    "label": f"turn #{llm_turns} (ctx={in_tok // 1000}k out={out_tok})",
                })
                last_end = max(last_end, next_ts)
        i = j

    res.update({
        "startup_secs": round(startup_secs, 1),
        "llm_secs": round(llm_secs, 1),
        "game_secs": round(buckets["game"], 1),
        "build_secs": round(buckets["build"], 1),
        "python_secs": round(buckets["python"], 1),
        "other_tool_secs": round(buckets["other"], 1),
        "bg_wait_secs": round(bg_wait_secs, 1),
        "llm_turns": llm_turns,
        "max_ctx_tokens": max_ctx,
        "steps": out_steps,
    })
    return res


def _extract_claude_tool_raw(name: str, inp: dict) -> str:
    if not isinstance(inp, dict):
        return name
    for k in ("command", "file_path", "pattern", "path", "query", "skill"):
        v = inp.get(k)
        if isinstance(v, str) and v.strip():
            return v
    return name


def analyze_claude_session(
    session_id: str | None,
    repo: Path,
    wall_secs: float,
    res: dict | None = None,
    gate_info: dict | None = None,
) -> dict:
    """Analyze a Claude Code session JSONL (with JSON-result fallback) into timing breakdown."""
    out = _empty_result(wall_secs, gate_info, source="none")
    tf = find_claude_transcript(session_id, repo)

    if not tf:
        if isinstance(res, dict) and res.get("duration_ms") is not None:
            dur_s = float(res.get("duration_ms") or 0.0) / 1000.0
            api_s = float(res.get("duration_api_ms") or 0.0) / 1000.0
            out.update({
                "source": "claude_json_fallback",
                "startup_secs": round(max(0.0, float(wall_secs or 0.0) - dur_s), 1),
                "llm_secs": round(api_s, 1),
                "other_tool_secs": round(max(0.0, dur_s - api_s), 1),
                "llm_turns": int(res.get("num_turns") or 0),
            })
        return out

    try:
        entries = []
        for l in tf.read_text(encoding="utf-8", errors="replace").splitlines():
            if not l.strip():
                continue
            d = json.loads(l)
            if d.get("type") in ("user", "assistant") and d.get("timestamp"):
                entries.append(d)
    except Exception:
        return out

    if not entries:
        return out

    out["source"] = "claude_transcript"
    first_user = next((e for e in entries if e.get("type") == "user"), entries[0])
    t0 = parse_ts(first_user["timestamp"])
    last_ts = parse_ts(entries[-1]["timestamp"])

    if isinstance(res, dict) and res.get("duration_ms") is not None:
        startup_secs = max(0.0, float(wall_secs or 0.0) - float(res["duration_ms"]) / 1000.0)
    else:
        startup_secs = max(0.0, float(wall_secs or 0.0) - max(0.0, (last_ts - t0).total_seconds()))

    buckets = {"game": 0.0, "build": 0.0, "python": 0.0, "other": 0.0}
    llm_secs = 0.0
    llm_turns = 0
    max_ctx = 0
    out_steps: list[dict] = []

    pending_tools: dict[str, dict] = {}
    last_user_ts = t0
    last_asst_ts = t0

    i = 0
    n_ent = len(entries)
    while i < n_ent:
        e = entries[i]
        etype = e.get("type")
        ts = parse_ts(e["timestamp"])

        if etype == "user":
            msg = e.get("message") or {}
            content = msg.get("content")
            result_ids = []
            if isinstance(content, list):
                for b in content:
                    if isinstance(b, dict) and b.get("type") == "tool_result":
                        tid = b.get("tool_use_id")
                        if tid:
                            result_ids.append(tid)
            if result_ids:
                matched = [pending_tools.pop(tid) for tid in result_ids if tid in pending_tools]
                tool_wall = max(0.0, (ts - last_asst_ts).total_seconds())
                if matched and tool_wall > 0.0:
                    heavy = [m for m in matched if m["name"] in ("Bash", "bash") or m["name"].startswith("mcp_")]
                    owners = heavy if heavy else matched
                    share = tool_wall / len(owners)
                    for ow in owners:
                        buckets[ow["bucket"]] += share
                        out_steps.append({
                            "t_rel": round(max(0.0, (last_asst_ts - t0).total_seconds()), 1),
                            "kind": "tool",
                            "cat": ow["cat"],
                            "bucket": ow["bucket"],
                            "secs": round(share, 1),
                            "label": ow["label"],
                        })
                elif tool_wall > 0.0:
                    buckets["other"] += tool_wall
                    out_steps.append({
                        "t_rel": round(max(0.0, (last_asst_ts - t0).total_seconds()), 1),
                        "kind": "tool",
                        "cat": "tool",
                        "bucket": "other",
                        "secs": round(tool_wall, 1),
                        "label": "tool_result",
                    })
            last_user_ts = ts
            i += 1
            continue

        # Group consecutive assistant messages (thinking / text / tool_use) into one LLM turn.
        turn_start = last_user_ts
        turn_end = ts
        turn_in_tok = 0
        turn_out_tok = 0
        turn_tools: list[str] = []

        while i < n_ent and entries[i].get("type") == "assistant":
            ae = entries[i]
            ats = parse_ts(ae["timestamp"])
            if ats > turn_end:
                turn_end = ats
            msg = ae.get("message") or {}
            usage = msg.get("usage")
            if isinstance(usage, dict):
                it = (
                    int(usage.get("input_tokens") or 0)
                    + int(usage.get("cache_read_input_tokens") or 0)
                    + int(usage.get("cache_creation_input_tokens") or 0)
                )
                if it > turn_in_tok:
                    turn_in_tok = it
                if it > max_ctx:
                    max_ctx = it
                ot = int(usage.get("output_tokens") or 0)
                if ot > turn_out_tok:
                    turn_out_tok = ot
            content = msg.get("content")
            if isinstance(content, list):
                for b in content:
                    if isinstance(b, dict) and b.get("type") == "tool_use":
                        tid = b.get("id")
                        tname = b.get("name") or "tool"
                        raw_arg = _extract_claude_tool_raw(tname, b.get("input") or {})
                        label = clean_label(raw_arg)
                        fine_cat, bucket = classify_tool(tname, raw_arg)
                        turn_tools.append(tname)
                        if tid:
                            pending_tools[tid] = {
                                "name": tname,
                                "label": label,
                                "cat": fine_cat,
                                "bucket": bucket,
                                "ts": ats,
                            }
            i += 1

        llm_turns += 1
        llm_dur = max(0.0, (turn_end - turn_start).total_seconds())
        llm_secs += llm_dur
        suffix = f" -> {','.join(turn_tools[:4])}" if turn_tools else " [text]"
        if len(turn_tools) > 4:
            suffix += f",+{len(turn_tools) - 4}"
        out_steps.append({
            "t_rel": round(max(0.0, (turn_start - t0).total_seconds()), 1),
            "kind": "llm",
            "cat": "llm",
            "bucket": "llm",
            "secs": round(llm_dur, 1),
            "label": f"turn #{llm_turns} (ctx={turn_in_tok // 1000}k out={turn_out_tok}){suffix}",
        })
        last_asst_ts = turn_end

    out.update({
        "startup_secs": round(startup_secs, 1),
        "llm_secs": round(llm_secs, 1),
        "game_secs": round(buckets["game"], 1),
        "build_secs": round(buckets["build"], 1),
        "python_secs": round(buckets["python"], 1),
        "other_tool_secs": round(buckets["other"], 1),
        "bg_wait_secs": 0.0,
        "llm_turns": llm_turns,
        "max_ctx_tokens": max_ctx,
        "steps": out_steps,
    })
    return out


def compact_dict(tm: dict) -> dict:
    """Compact JSON-serializable summary for ledger.jsonl."""
    steps = tm.get("steps") or []
    top3 = [
        [round(float(s.get("secs") or 0.0), 1), s.get("cat", "?"), (s.get("label") or "")[:70]]
        for s in sorted(steps, key=lambda x: -float(x.get("secs") or 0.0))[:3]
        if float(s.get("secs") or 0.0) > 0.0
    ]
    return {
        "gate_s": round(float(tm.get("gate_secs") or 0.0), 1),
        "start_s": round(float(tm.get("startup_secs") or 0.0), 1),
        "llm_s": round(float(tm.get("llm_secs") or 0.0), 1),
        "game_s": round(float(tm.get("game_secs") or 0.0), 1),
        "build_s": round(float(tm.get("build_secs") or 0.0), 1),
        "py_s": round(float(tm.get("python_secs") or 0.0), 1),
        "other_s": round(float(tm.get("other_tool_secs") or 0.0), 1),
        "bg_s": round(float(tm.get("bg_wait_secs") or 0.0), 1),
        "turns": int(tm.get("llm_turns") or 0),
        "max_ctx": int(tm.get("max_ctx_tokens") or 0),
        "top3": top3,
    }


def format_line(tm: dict) -> str:
    """One-line console breakdown."""
    c = compact_dict(tm) if "llm_secs" in tm else tm
    ctx_k = int(c.get("max_ctx") or 0) // 1000
    turns = int(c.get("turns") or 0)
    return (
        f"gate={c.get('gate_s', 0):.0f}s "
        f"start={c.get('start_s', 0):.0f}s "
        f"llm={c.get('llm_s', 0):.0f}s({turns}t,{ctx_k}k) "
        f"game={c.get('game_s', 0):.0f}s "
        f"build={c.get('build_s', 0):.0f}s "
        f"py={c.get('py_s', 0):.0f}s "
        f"other={c.get('other_s', 0):.0f}s"
    )


def format_report_tag(c: dict) -> str:
    """Compact bracketed tag for `run.report()` rows."""
    ctx_k = int(c.get("max_ctx") or 0) // 1000
    return (
        f"[g:{c.get('gate_s', 0):>2.0f} "
        f"l:{c.get('llm_s', 0):>3.0f} "
        f"gm:{c.get('game_s', 0):>3.0f} "
        f"b:{c.get('build_s', 0):>2.0f} "
        f"o:{c.get('other_s', 0):>2.0f} "
        f"{ctx_k:>3}k]"
    )


def write_timing_log(path: Path, n: int, tm: dict) -> None:
    """Write human-readable per-iteration timing report (summary + top 10 + full timeline)."""
    lines: list[str] = []
    wall = float(tm.get("wall_secs") or 0.0)
    gate = float(tm.get("gate_secs") or 0.0)
    lines.append(f"Iteration #{n} timing breakdown (source={tm.get('source', 'none')})")
    lines.append(f"  Total (gate + agent): {gate + wall:6.1f}s  (gate={gate:.1f}s, agent_wall={wall:.1f}s)")
    lines.append(f"  Summary: {format_line(tm)}")
    lines.append(f"  LLM turns: {tm.get('llm_turns', 0)}  |  Peak context: {int(tm.get('max_ctx_tokens', 0)) // 1000}k tokens")
    if float(tm.get("bg_wait_secs") or 0.0) > 0:
        lines.append(f"  Async background wait (included in buckets above): {tm['bg_wait_secs']:.1f}s")

    gate_steps = tm.get("gate_steps") or []
    if gate_steps:
        lines.append("")
        lines.append("Gate commands:")
        for gs in gate_steps:
            lines.append(f"  [{gs.get('secs', 0):5.1f}s] (rc={gs.get('rc', 0)}) {gs.get('cmd', '')}")

    steps = tm.get("steps") or []
    if steps:
        lines.append("")
        lines.append("Top 10 slowest steps:")
        for s in sorted(steps, key=lambda x: -float(x.get("secs") or 0.0))[:10]:
            lines.append(
                f"  [+{float(s.get('t_rel', 0)):6.1f}s] {float(s.get('secs', 0)):6.1f}s  "
                f"{str(s.get('cat', '?')):12s}  {s.get('label', '')}"
            )
        lines.append("")
        lines.append(f"Chronological timeline ({len(steps)} steps):")
        for s in steps:
            lines.append(
                f"  [+{float(s.get('t_rel', 0)):6.1f}s] {float(s.get('secs', 0)):6.1f}s  "
                f"{str(s.get('cat', '?')):12s}  {s.get('label', '')}"
            )

    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--profile", default="gemini-port", help="subdir under local/agent_loop/ (e.g. port, gemini-port)")
    ap.add_argument("--repo", default=str(ROOT), help="repo path (used to locate Claude project transcripts)")
    ap.add_argument("--last", type=int, default=10, help="show last N iterations (default 10)")
    ap.add_argument("--iter", type=int, dest="iter_n", help="inspect one specific iteration in detail")
    a = ap.parse_args()

    log_dir = ROOT / "local" / "agent_loop" / a.profile
    ledger = log_dir / "ledger.jsonl"
    if not ledger.exists():
        print(f"no ledger at {ledger}")
        return 1
    rows = [json.loads(l) for l in ledger.read_text(encoding="utf-8").splitlines() if l.strip()]
    if a.iter_n is not None:
        rows = [r for r in rows if r.get("n") == a.iter_n]
    else:
        rows = rows[-a.last:]
    if not rows:
        print("no matching iterations")
        return 1

    repo = Path(a.repo).resolve()
    for r in rows:
        n = r["n"]
        wall = float(r.get("secs") or 0.0)
        is_agy = r.get("agent") == "agy" or a.profile.startswith("gemini-")
        gate_info = {"secs": float(r.get("gate_secs") or 0.0), "steps": []}
        if is_agy:
            tm = analyze_agy_session(r.get("session"), wall, gate_info=gate_info)
        else:
            res_json = None
            jf = log_dir / f"iter-{n:03d}.json"
            if jf.exists():
                try:
                    res_json = json.loads(jf.read_text(encoding="utf-8", errors="replace"))
                except Exception:
                    res_json = None
            tm = analyze_claude_session(r.get("session"), repo, wall, res=res_json, gate_info=gate_info)

        accounted = (
            tm["startup_secs"] + tm["llm_secs"] + tm["game_secs"]
            + tm["build_secs"] + tm["python_secs"] + tm["other_tool_secs"]
        )
        print(
            f"#{n:<3} wall={wall:5.0f}s (acct={accounted:5.0f}s, {tm['source']}) | "
            f"{format_line(tm)} | {r.get('model', '')}"
        )
        if a.iter_n is not None:
            top = sorted(tm["steps"], key=lambda x: -float(x.get("secs") or 0.0))[:10]
            print("  Top 10 slowest steps:")
            for s in top:
                print(f"    [+{s['t_rel']:6.1f}s] {s['secs']:6.1f}s  {s['cat']:12s}  {s['label']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
