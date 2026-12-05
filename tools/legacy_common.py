"""Shared source transforms for the legacy (decompiled PS2) C code compiled on the host."""
import re

# `register f32 __res_f24 __asm__("$f24");`  /  `register u32 r_s0 __asm__("$16") = x;`
# Register pinning only exists to reproduce PS2 codegen byte for byte; meaningless on the host.
_PIN = re.compile(r'\s*__asm__\(\s*"\$\w+"\s*\)')


# File-scope `register T name;` (callee-saved FPR/GPR "leak" reservations) become plain statics once unpinned.
_GLOBAL_REG = re.compile(r"^register\s+([\w\s\*]+?)\s+(\w+)\s*(__asm__\(\s*\"\$\w+\"\s*\))?\s*;", re.M)


# Local pinned variables: `register T name __asm__("$16") = x;` -> `T name = x;` (a register-qualified var with
# no register cannot be used as an asm operand).
_LOCAL_PIN = re.compile(r'\bregister\s+([\w\s\*]+?)\s+(\w+)\s*__asm__\(\s*"\$\w+"\s*\)')
# R5900 interrupt/sync/cop0 instructions: no host equivalent (single-threaded game loop, no interrupts here).
_RAW_WORD = re.compile(r'__asm__\s+volatile\s*\(\s*"\.word\s+0x[0-9A-Fa-f]+"\s*(?::\s*:\s*:\s*"memory")?\s*\)\s*;')
_MFC0 = re.compile(r'__asm__\s+volatile\s*\(\s*"mfc0\s+%0,\s*\$\d+"\s*:\s*"=r"\(\s*(\w+)\s*\)\s*\)\s*;')


def prep(text):
    """Return the host-compilable version of one decomp source file."""
    text = text.replace("\r\n", "\n")
    text = _GLOBAL_REG.sub(lambda m: "static %s %s;" % (m.group(1), m.group(2)), text)
    text = _LOCAL_PIN.sub(lambda m: "%s %s" % (m.group(1), m.group(2)), text)
    text = _RAW_WORD.sub(";", text)
    text = _MFC0.sub(lambda m: "%s = 0;" % m.group(1), text)
    return _PIN.sub("", text)
