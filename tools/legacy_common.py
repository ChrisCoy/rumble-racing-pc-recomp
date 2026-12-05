"""Shared source transforms for the legacy (decompiled PS2) C code compiled on the host."""
import re

# `register f32 __res_f24 __asm__("$f24");`  /  `register u32 r_s0 __asm__("$16") = x;`
# Register pinning only exists to reproduce PS2 codegen byte for byte; meaningless on the host.
_PIN = re.compile(r'\s*__asm__\(\s*"\$\w+"\s*\)')


# File-scope `register T name;` (callee-saved FPR/GPR "leak" reservations) become plain statics once unpinned.
_GLOBAL_REG = re.compile(r"^register\s+([\w\s\*]+?)\s+(\w+)\s*(__asm__\(\s*\"\$\w+\"\s*\))?\s*;", re.M)


def prep(text):
    """Return the host-compilable version of one decomp source file."""
    text = text.replace("\r\n", "\n")
    text = _GLOBAL_REG.sub(lambda m: "static %s %s;" % (m.group(1), m.group(2)), text)
    return _PIN.sub("", text)
