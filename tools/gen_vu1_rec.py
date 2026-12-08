#!/usr/bin/env python3
"""Ahead-of-time translation of the game's VU1 microcode into C (included by src/game/overrides/vu1_exec.c).

The microcode is the VIF1 MPG chain at D_001D8730 in the user's ELF (BYOD: the output goes to the build tree, never
to the repo). Walks that chain exactly like rr_vif_walk/vif_parse_w, reproducing rr_vu1_micro, and emits one labelled
block per instruction pair:

    P_<pc>: n++; { Vu1Op o; vu1_decode_one(&o, LO, UP, pc); vu1_exec_pair(&o, pc, &br, &tgt, 1, n); }

vu1_decode_one/vu1_exec_pair are the interpreter's own always-inline functions; with literal instruction words clang
folds the decode and both opcode switches away, so the semantics are the interpreter's by construction (rec=1 only
switches the MAC pipeline / Q delay to their lazy, equivalent bookkeeping). The interpreter loop's control flow is
resolved statically: a branch is followed by an inline copy of its delay slot, an E-bit pair by an inline copy of the
next pair and the end of the run; microcode with a branch/E-bit inside a delay slot is not translated. At runtime
vu1_exec.c only uses the translation while rr_vu1_micro is identical to vu1_rec_words; RR_VU1_VERIFY=1 checks every
run against the interpreter.

usage: gen_vu1_rec.py ELF OUT.inc
"""
from __future__ import annotations

import struct
import sys
from pathlib import Path

MICRO_CHAIN = 0x001D8730   # D_001D8730: vu1_upload_microcode's VIF1 DMA chain


class Elf:
    def __init__(self, data: bytes):
        if data[:4] != b"\x7fELF" or data[4] != 1:
            raise SystemExit("not an ELF32 file")
        phoff, = struct.unpack_from("<I", data, 0x1C)
        phentsize, phnum = struct.unpack_from("<HH", data, 0x2A)
        self.segs = []
        for i in range(phnum):
            p_type, p_offset, p_vaddr, _pa, p_filesz, p_memsz = struct.unpack_from("<6I", data, phoff + i * phentsize)
            if p_type == 1:
                self.segs.append((p_vaddr, p_memsz, data[p_offset:p_offset + p_filesz]))

    def read(self, va: int, n: int) -> bytes:
        for base, memsz, blob in self.segs:
            if base <= va and va + n <= base + memsz:
                off = va - base
                chunk = blob[off:off + n]
                return chunk + bytes(n - len(chunk))   # .bss part reads as zero
        raise SystemExit(f"address {va:#x} not in any PT_LOAD segment")

    def words(self, va: int, n: int) -> list[int]:
        return list(struct.unpack_from(f"<{n}I", self.read(va, n * 4)))


def vif_parse(words: list[int], micro: list[int]) -> None:
    """Mirror of vif_parse_w (gs_ot_kick.c) for the commands that can appear; only MPG writes rr_vu1_micro."""
    i, end = 0, len(words)
    unpack_bits = [32, 16, 8, 4, 64, 32, 16, 16, 96, 48, 24, 16, 128, 64, 32, 16]
    while i < end:
        w = words[i]; i += 1
        cmd, num, imm = (w >> 24) & 0x7F, (w >> 16) & 0xFF, w & 0xFFFF
        if cmd in (0x50, 0x51):
            n = imm or 65536
            if i + n * 4 > end:
                return
            i += n * 4
        elif cmd >= 0x60:
            cnt = num or 256
            i += (cnt * unpack_bits[cmd & 15] + 31) // 32
        elif cmd == 0x4A:
            n, dst = (num or 256) * 2, imm * 2
            if i + n > end:
                return
            for k in range(n):
                micro[(dst + k) & 4095] = words[i + k]
            i += n
        elif cmd == 0x20:
            i += 1
        elif cmd in (0x30, 0x31):
            i += 4


def walk_chain(elf: Elf, tadr: int) -> list[int]:
    """Mirror of rr_vif_walk."""
    micro = [0] * 4096
    ret, guard = [], 0
    while True:
        guard += 1
        if tadr < 0x10000 or tadr & 0xF or guard > 2_000_000:
            break
        t0, addr = elf.words(tadr, 2)
        tag_id, qwc = (t0 >> 28) & 7, t0 & 0xFFFF
        def payload():
            vif_parse(elf.words(tadr + 8, 2 + qwc * 4), micro)
        if tag_id == 3:                                   # REF
            if addr >= 0x10000 and qwc:
                vif_parse(elf.words(addr, qwc * 4), micro)
            tadr += 16
        elif tag_id == 2:                                 # NEXT
            payload(); tadr = addr
        elif tag_id == 5:                                 # CALL
            if len(ret) < 8:
                ret.append(tadr + 16 + qwc * 16)
            payload(); tadr = addr
        elif tag_id == 6:                                 # RET
            if not ret:
                break
            tadr = ret.pop()
        elif tag_id == 7:                                 # END
            payload(); break
        else:                                             # CNT etc.
            payload(); tadr += 16 + qwc * 16
    return micro


def lower_branch(lo: int, up: int, pc: int) -> tuple[str, int | None] | None:
    """('const', target) for B/BAL/IBxx, ('reg', None) for JR/JALR (same arithmetic as vu1_decode_one), else None."""
    if (up >> 31) & 1 or lo == 0x8000033C:                # I-bit: lower is an immediate, not an instruction
        return None
    op = lo >> 25
    if op in (0x20, 0x21, 0x28, 0x29, 0x2C, 0x2D, 0x2E, 0x2F):
        imm11 = lo & 0x7FF
        if imm11 & 0x400:
            imm11 -= 0x800
        return ("const", (pc + 1 + imm11) & 0x7FF)
    if op in (0x24, 0x25):
        return ("reg", None)
    return None


def unsupported(micro: list[int]) -> str | None:
    """Patterns the static control flow below does not model (the interpreter handles them)."""
    def br(p):
        return lower_branch(micro[p * 2], micro[p * 2 + 1], p)
    def e(p):
        return (micro[p * 2 + 1] >> 30) & 1
    for p in range(2048):
        d = (p + 1) & 0x7FF
        if br(p) and (br(d) or e(d)):
            return f"branch/E-bit in the delay slot of {p:#x}"
    return None


def generate(micro: list[int]) -> str:
    head = ["/* Generated by tools/gen_vu1_rec.py from the user's ELF (VIF1 MPG chain at D_001D8730). Do not edit. */"]
    why = unsupported(micro)
    if why:
        return "\n".join(head + [f"/* not translated: {why} */", "#define VU1_REC_AVAILABLE 0",
                                 "static const uint32_t vu1_rec_words[4096];",
                                 "static void vu1_rec_run(uint32_t pc, uint32_t start_pc, int cont) { (void)pc; (void)start_pc; (void)cont; }", ""])
    out = head + ["#define VU1_REC_AVAILABLE 1", "static const uint32_t vu1_rec_words[4096] = {"]
    for k in range(0, 4096, 8):
        out.append("    " + ", ".join(f"0x{w:08X}u" for w in micro[k:k + 8]) + ",")

    def pair(p: int, ind: str = "    ") -> str:
        lo, up = micro[p * 2], micro[p * 2 + 1]
        return (f"{ind}n++; {{ Vu1Op o; vu1_decode_one(&o, 0x{lo:08X}u, 0x{up:08X}u, 0x{p:03X}u); "
                f"vu1_exec_pair(&o, 0x{p:03X}u, &br, &tgt, 1, n); }}")

    out += ["};", "",
            "/* Translated microcode. Control flow = rr_vu1_run's interpreter loop resolved statically: a branch is",
            " * followed by an inline copy of its delay slot, an E-bit pair by an inline copy of the pair after it (then the",
            " * run ends); any other pair falls through to the next label. */",
            "static void vu1_rec_run(uint32_t pc, uint32_t start_pc, int cont) {",
            "    int br; uint32_t tgt, npc; unsigned n = 0;",
            "    mw_done = mw_i;   /* lazy MAC ring: nothing in flight at run start (previous run drained) */",
            "    npc = pc;",
            "    goto jump;"]
    for p in range(2048):
        lo, up = micro[p * 2], micro[p * 2 + 1]
        d, d2 = (p + 1) & 0x7FF, (p + 2) & 0x7FF
        b = lower_branch(lo, up, p)
        e_bit = (up >> 30) & 1
        out.append(f"P_{p:03X}:")
        out.append(pair(p))
        if b or e_bit:
            out.append("    { const int tk = br; const uint32_t tt = tgt; (void)tk; (void)tt;")
            out.append(pair(d, "      "))
            if e_bit:      # run ends after the next pair; saved PC = branch target if this pair branched
                out.append(f"      npc = tk ? tt : 0x{d2:03X}u; goto done; }}" if b else f"      npc = 0x{d2:03X}u; goto done; }}")
            elif b[0] == "const":
                out.append(f"      if (tk) {{ if (n >= 200000u) goto runaway; goto P_{b[1]:03X}; }}")
                out.append(f"      goto P_{d2:03X}; }}")
            else:
                out.append(f"      if (tk) {{ npc = tt; goto jump; }}")
                out.append(f"      goto P_{d2:03X}; }}")
        elif p == 2047:
            out.append("    goto P_000;")
    out += ["jump:",
            "    if (n >= 200000u) goto runaway;",
            "    switch (npc & 0x7FFu) {"]
    for p in range(2048):
        out.append(f"    case 0x{p:03X}: goto P_{p:03X};")
    out += ["    }",
            "done:",
            "    if (q_delay > 0) { qreg = q_pending; q_delay = 0; }",
            "    rec_mac_commit(n, 1);",
            "    rr_vu1_insns += n;",
            "    saved_pc = npc & 0x7FFu;",
            "    if (__builtin_expect(dbg_runs < 8, 0)) { dbg_runs++; fprintf(stderr, \"[vu1x] run pc=%x cont=%d insns=%u (rec)\\n\", start_pc, cont, n); }",
            "    return;",
            "runaway:",
            "    rr_vu1_insns += n;",
            "    rr_vu1_runaway++;",
            "}", ""]
    return "\n".join(out)


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    elf = Elf(Path(sys.argv[1]).read_bytes())
    micro = walk_chain(elf, MICRO_CHAIN)
    nz = sum(1 for w in micro if w)
    if nz == 0:
        raise SystemExit("no microcode found in the MPG chain")
    out = Path(sys.argv[2])
    out.parent.mkdir(parents=True, exist_ok=True)
    text = generate(micro)
    if not out.exists() or out.read_text() != text:
        out.write_text(text)
    print(f"gen_vu1_rec: {nz} nonzero microcode words -> {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
