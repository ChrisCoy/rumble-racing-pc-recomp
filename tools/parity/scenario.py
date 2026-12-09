"""Parity scenario DSL: parser + interpreter. Mirror of tests/rr_scenario.cpp (keep the two in sync).

One tick per gs_swap_buffers. Commands (one per line, '#' comments):
  define NAME ADDR          alias an address expression
  wait N                    N frames
  until TYPE ADDR OP VALUE [timeout N]   TYPE u8/s8/u16/s16/u32/s32, OP == != < > <= >=, default timeout 3600
  log TYPE ADDR             record hex value of memory in the timeline (event 'log', name ADDR=hex) for PS2/native state diffing
  dump NAME [ADDR LEN]      raw EE RAM snapshot of this frame (default 0x00100000 0x01F00000) -> dumps/NAME.bin, for
                            tools/memdiff (both sides dump at the same gs_swap_buffers tick)
  watch NAME ADDR [LEN]     log every write to [ADDR, ADDR+LEN) (LEN 1/2/4, default 4; ADDR resolved now) to watch.csv:
                            frame, writer pc + callers, value (tools/memdiff/watchcmp.py); max 4 on the native side
  unwatch                   drop all watches
  calls ADDR [NI [NF]]      log every call of the function at PS2 address ADDR: caller + NI int args (a0..) + NF
                            float args (f12..) -> calls.csv (native side needs build-32-trace); uncalls = stop
  poke TYPE ADDR VALUE      write VALUE (u8/u16/u32 little-endian) to memory this frame (non-blocking; e.g. force a race finish)
  press BUTTONS [N]         hold BUTTONS for N frames (default 6), then release them
  hold BUTTONS / release [p2]
  shot NAME                 screenshot of this frame
  burst NAME COUNT [STEP]   COUNT screenshots every STEP frames, alongside the following steps
  mark NAME                 timeline marker (audio segment boundary)
  end
ADDR: 0x1234 | gp+0x120C | [gp+0x120C]+0x10 (read u32 pointer, add offset). BUTTONS: cross+left, p2:start.
"""
from __future__ import annotations

from dataclasses import dataclass, field
from typing import Callable

GP = 0x001F16F0
DUMP_BASE, DUMP_SIZE = 0x00100000, 0x01F00000   # default `dump` range: all EE RAM above the kernel
BUTTONS = ("up", "right", "down", "left", "cross", "triangle", "circle", "square",
           "start", "select", "l1", "r1", "l2", "r2")
# native PadReadBuf mask (tests/rr_game.cpp) and drive.py BTN names
NATIVE_MASK = {"up": 0x1000, "right": 0x2000, "down": 0x4000, "left": 0x8000, "cross": 0x0040,
               "triangle": 0x0010, "circle": 0x0020, "square": 0x0080, "start": 0x0800, "select": 0x0100,
               "l1": 0x0004, "r1": 0x0008, "l2": 0x0001, "r2": 0x0002}


@dataclass
class Addr:
    base: int
    deref: bool = False
    off: int = 0


@dataclass
class Step:
    op: str
    line: int
    n: int = 0
    step: int = 1
    width: int = 4
    signed: bool = False
    addr: Addr | None = None
    cmp: str = "=="
    value: int = 0
    buttons: frozenset = frozenset()
    port: int = 0
    name: str = ""


class ScenarioError(Exception):
    pass


def _num(s: str) -> int:
    return int(s, 0)


def parse_addr(s: str, defs: dict[str, str]) -> Addr:
    s = defs.get(s, s)

    def simple(t: str) -> int:
        return GP + _num(t[3:]) if t.startswith("gp+") else _num(t)

    if s.startswith("["):
        close = s.index("]")
        off = 0
        rest = s[close + 1:]
        if rest:
            if not rest.startswith("+"):
                raise ScenarioError(f"bad address {s}")
            off = _num(rest[1:])
        return Addr(simple(s[1:close]), True, off)
    return Addr(simple(s))


def parse_buttons(s: str) -> tuple[frozenset, int]:
    port = 0
    if len(s) > 3 and s[0] in "pP" and s[1] in "12" and s[2] == ":":
        port = 1 if s[1] == "2" else 0
        s = s[3:]
    names = s.split("+")
    for n in names:
        if n not in NATIVE_MASK:
            raise ScenarioError(f"unknown button {n}")
    return frozenset(names), port


def parse(text: str) -> list[Step]:
    steps: list[Step] = []
    defs: dict[str, str] = {}
    for ln, raw in enumerate(text.splitlines(), 1):
        t = raw.split("#", 1)[0].split()
        if not t:
            continue
        op = t[0]
        try:
            if op == "define" and len(t) == 3:
                defs[t[1]] = t[2]
                continue
            if op == "wait":
                st = Step("wait", ln, n=_num(t[1]))
            elif op == "until" and len(t) in (5, 7):
                ty = t[1]
                if ty not in ("u8", "s8", "u16", "s16", "u32", "s32") or t[3] not in ("==", "!=", "<", ">", "<=", ">="):
                    raise ScenarioError("bad until")
                st = Step("until", ln, n=3600, width={"8": 1, "16": 2, "32": 4}[ty[1:]], signed=ty[0] == "s",
                          addr=parse_addr(t[2], defs), cmp=t[3], value=_num(t[4]))
                if len(t) == 7:
                    if t[5] != "timeout":
                        raise ScenarioError("bad until timeout")
                    st.n = _num(t[6])
            elif op == "poke" and len(t) == 4:
                ty = t[1]
                if ty not in ("u8", "u16", "u32"):
                    raise ScenarioError("bad poke type")
                st = Step("poke", ln, width={"8": 1, "16": 2, "32": 4}[ty[1:]], addr=parse_addr(t[2], defs),
                          value=_num(t[3]))
            elif op == "log" and len(t) == 3:
                ty = t[1]
                if ty not in ("u8", "u16", "u32"):
                    raise ScenarioError("bad log type")
                st = Step("log", ln, width={"8": 1, "16": 2, "32": 4}[ty[1:]], addr=parse_addr(t[2], defs), name=t[2])
            elif op == "dump" and len(t) in (2, 4):
                base, size = (DUMP_BASE, DUMP_SIZE) if len(t) == 2 else (_num(t[2]), _num(t[3]))
                if not (0x00100000 <= base and size > 0 and base + size <= 0x02000000):
                    raise ScenarioError("bad dump range")
                st = Step("dump", ln, name=t[1], addr=Addr(base), n=size)
            elif op == "watch" and len(t) in (3, 4):
                w = _num(t[3]) if len(t) == 4 else 4
                if w not in (1, 2, 4):
                    raise ScenarioError("bad watch length")
                st = Step("watch", ln, name=t[1], addr=parse_addr(t[2], defs), width=w)
            elif op == "unwatch" and len(t) == 1:
                st = Step("unwatch", ln)
            elif op == "calls" and 2 <= len(t) <= 4:
                st = Step("calls", ln, addr=Addr(_num(t[1])), n=_num(t[2]) if len(t) > 2 else 4,
                          step=_num(t[3]) if len(t) > 3 else 0)
            elif op == "uncalls" and len(t) == 1:
                st = Step("uncalls", ln)
            elif op == "press" and len(t) in (2, 3):
                b, p = parse_buttons(t[1])
                st = Step("press", ln, n=_num(t[2]) if len(t) == 3 else 6, buttons=b, port=p)
            elif op == "hold" and len(t) == 2:
                b, p = parse_buttons(t[1])
                st = Step("hold", ln, buttons=b, port=p)
            elif op == "release":
                st = Step("release", ln, port=1 if len(t) > 1 and t[1] == "p2" else 0)
            elif op == "shot" and len(t) == 2:
                st = Step("shot", ln, name=t[1])
            elif op == "burst" and len(t) in (3, 4):
                st = Step("burst", ln, name=t[1], n=_num(t[2]), step=_num(t[3]) if len(t) == 4 else 1)
                if st.step <= 0:
                    raise ScenarioError("burst step must be > 0")
            elif op == "mark" and len(t) == 2:
                st = Step("mark", ln, name=t[1])
            elif op == "end":
                st = Step("end", ln)
            else:
                raise ScenarioError("bad command")
        except (ValueError, IndexError, ScenarioError) as e:
            raise ScenarioError(f"line {ln}: {e}: {raw.strip()}") from None
        steps.append(st)
    if not steps or steps[-1].op != "end":
        steps.append(Step("end", len(text.splitlines()) + 1))
    return steps


def _cmp(v: int, op: str, ref: int) -> bool:
    return {"==": v == ref, "!=": v != ref, "<": v < ref, ">": v > ref, "<=": v <= ref, ">=": v >= ref}[op]


Reader = Callable[[int, int], bytes]   # (addr, n) -> bytes
Writer = Callable[[int, bytes], None]  # (addr, data)


def write_value(read: Reader, write: Writer | None, a: Addr, width: int, value: int) -> bool:
    addr = a.base
    if a.deref:
        if not 0x00100000 <= addr < 0x02000000:
            return False
        addr = int.from_bytes(read(addr, 4), "little") + a.off
    if write is None or not (0x00100000 <= addr and addr + width <= 0x02000000):
        return False
    write(addr, (value & ((1 << (8 * width)) - 1)).to_bytes(width, "little"))
    return True


def read_value(read: Reader, a: Addr, width: int, signed: bool) -> int | None:
    addr = a.base
    if a.deref:
        if not 0x00100000 <= addr < 0x02000000:
            return None
        addr = int.from_bytes(read(addr, 4), "little") + a.off
    if not (0x00100000 <= addr and addr + width <= 0x02000000):
        return None
    return int.from_bytes(read(addr, width), "little", signed=signed)


@dataclass
class Event:
    frame: int
    line: int
    kind: str      # shot / until / timeout / mark / burst / end
    name: str = ""


@dataclass
class Interp:
    """Same state machine as rr_scn::tick. tick() returns the events of this frame; buttons() the held set."""
    steps: list[Step]
    pc: int = 0
    started: bool = False
    step_start: int = 0
    hold: list = field(default_factory=lambda: [frozenset(), frozenset()])
    press: list = field(default_factory=lambda: [frozenset(), frozenset()])
    burst_left: int = 0
    burst_next: int = 0
    burst_idx: int = 0
    burst_step: int = 1
    burst_name: str = ""
    burst_line: int = 0
    finished: bool = False
    failed: str = ""

    def buttons(self, port: int = 0) -> frozenset:
        return self.hold[port] | self.press[port]

    def current_line(self) -> int:
        return self.steps[self.pc].line if self.pc < len(self.steps) else -1

    def tick(self, frame: int, read: Reader, write: Writer | None = None) -> list[Event]:
        ev: list[Event] = []
        if self.finished:
            return ev
        for _ in range(256):
            if self.pc >= len(self.steps):
                break
            st = self.steps[self.pc]
            if not self.started:
                self.step_start, self.started = frame, True
            done = True
            if st.op == "wait":
                done = frame - self.step_start >= st.n
            elif st.op == "until":
                v = read_value(read, st.addr, st.width, st.signed)
                done = v is not None and _cmp(v, st.cmp, st.value)
                if done:
                    ev.append(Event(frame, st.line, "until"))
                elif frame - self.step_start >= st.n:
                    ev.append(Event(frame, st.line, "timeout"))
                    self.failed = f"line {st.line}: until timed out"
                    self.finished = True
                    return ev
            elif st.op == "press":
                self.press[st.port] = st.buttons
                done = frame - self.step_start >= st.n
                if done:
                    self.press[st.port] = frozenset()
            elif st.op == "hold":
                self.hold[st.port] = st.buttons
            elif st.op == "release":
                self.hold[st.port] = frozenset()
            elif st.op == "poke":
                ok = write_value(read, write, st.addr, st.width, st.value)
                ev.append(Event(frame, st.line, "poke" if ok else "poke_failed"))
            elif st.op == "log":
                v = read_value(read, st.addr, st.width, False)
                ev.append(Event(frame, st.line, "log", f"{st.name}=" + ("NA" if v is None else f"{v:0{st.width * 2}x}")))
            elif st.op == "shot":
                ev.append(Event(frame, st.line, "shot", st.name))
            elif st.op == "watch":
                addr = st.addr.base
                if st.addr.deref:
                    raw = read(addr, 4)
                    addr = (int.from_bytes(raw, "little") + st.addr.off) if raw and len(raw) == 4 else 0
                ev.append(Event(frame, st.line, "watch", f"{st.name}:{addr:08x}:{st.width}"))
            elif st.op == "unwatch":
                ev.append(Event(frame, st.line, "unwatch"))
            elif st.op == "calls":
                ev.append(Event(frame, st.line, "calls", f"{st.addr.base:08x}:{st.n}:{st.step}"))
            elif st.op == "uncalls":
                ev.append(Event(frame, st.line, "uncalls"))
            elif st.op == "dump":
                ev.append(Event(frame, st.line, "dump", f"{st.name}:{st.addr.base:08x}:{st.n:x}"))
            elif st.op == "burst":
                self.burst_left, self.burst_idx, self.burst_next = st.n, 0, frame
                self.burst_step, self.burst_name, self.burst_line = st.step, st.name, st.line
                ev.append(Event(frame, st.line, "burst", st.name))
            elif st.op == "mark":
                ev.append(Event(frame, st.line, "mark", st.name))
            elif st.op == "end":
                if self.burst_left:
                    done = False
                else:
                    ev.append(Event(frame, st.line, "end"))
                    self.finished = True
            if not done or self.finished:
                break
            self.pc += 1
            self.started = False
            if st.op in ("wait", "until", "press"):
                break
        if self.burst_left and frame >= self.burst_next:
            ev.append(Event(frame, self.burst_line, "shot", f"{self.burst_name}_{self.burst_idx:03d}"))
            self.burst_idx += 1
            self.burst_left -= 1
            self.burst_next = frame + self.burst_step
        return ev


def load(path) -> list[Step]:
    with open(path, encoding="utf-8") as f:
        return parse(f.read())
