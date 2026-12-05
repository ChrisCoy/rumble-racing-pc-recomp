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


# ---------------------------------------------------------------------------------------------------------------
# Pointers stored in memory are 4 bytes on the PS2 but 8 on the host. Raw loads/stores such as
#   *(u8 **)(base + 0x10)            -> ((u8 *)(uintptr_t)*(u32 *)(base + 0x10))
#   *(void **)(p) = value;           -> *(u32 *)(p) = (u32)(uintptr_t)(value);
# keep the 4-byte layout (all legacy addresses live in the identity-mapped arena below 4 GB).
# ---------------------------------------------------------------------------------------------------------------
_PTRPTR = re.compile(r"\*\s*\(\s*((?:const\s+|volatile\s+|struct\s+|union\s+|unsigned\s+|signed\s+)*[A-Za-z_]\w*)\s*\*\s*\*\s*\)\s*\(")


def _match_paren(s, i):
    """s[i] == '(' -> index of the matching ')' (or -1)."""
    depth = 0
    n = len(s)
    while i < n:
        c = s[i]
        if c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
            if depth == 0:
                return i
        elif c == '"' or c == "'":  # skip string/char literals
            q = c
            i += 1
            while i < n and s[i] != q:
                if s[i] == "\\":
                    i += 1
                i += 1
        i += 1
    return -1


def _stmt_end(s, i):
    """Index of the ';' ending the statement that starts scanning at i (paren/brace depth 0)."""
    depth = 0
    n = len(s)
    while i < n:
        c = s[i]
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
            if depth < 0:
                return -1
        elif c == ";" and depth == 0:
            return i
        i += 1
    return -1


def fix_ptr_loads_stores(text):
    out = []
    pos = 0
    while True:
        m = _PTRPTR.search(text, pos)
        if not m:
            out.append(text[pos:])
            break
        start = m.start()
        # a '*' preceded by an operand (identifier/')'/']') is a multiplication, not a dereference
        k = start - 1
        while k >= 0 and text[k] in " \t":
            k -= 1
        if k >= 0 and (text[k].isalnum() or text[k] in "_)]"):
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        lp = m.end() - 1
        rp = _match_paren(text, lp)
        if rp < 0:
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        addr = text[lp:rp + 1]            # "(expr)"
        ty = " ".join(m.group(1).split())
        j = rp + 1
        while j < len(text) and text[j] in " \t\n":
            j += 1
        is_assign = text[j:j + 1] == "=" and text[j + 1:j + 2] != "="
        out.append(text[pos:start])
        if is_assign:
            e = _stmt_end(text, j + 1)
            if e < 0:
                out.append(text[start:rp + 1])
                pos = rp + 1
                continue
            rhs = text[j + 1:e].strip()
            out.append("*(u32 *)%s = (u32)(uintptr_t)(%s)" % (addr, rhs))
            pos = e
        else:
            out.append("((%s *)(uintptr_t)*(u32 *)%s)" % (ty, addr))
            pos = rp + 1
    return "".join(out)


# ---------------------------------------------------------------------------------------------------------------
# Pointer-typed game globals: `extern Actor *D_001F25F8;` is a 4-byte slot on the PS2 (and in the identity
# arena), but an 8-byte host pointer would clobber its neighbours. Declare the slot as u32 and rewrite uses:
#   read     D_X / D_X[i]   -> ((T *)(uintptr_t)D_X) / ((T *)(uintptr_t)D_X[i])
#   assign   D_X = e;       -> D_X = (u32)(uintptr_t)(e);
#   compound D_X += n;      -> D_X = (u32)(uintptr_t)(((T *)(uintptr_t)D_X) + (n));      (pointer scaling kept)
#   inc/dec  D_X++ / --D_X  -> same as compound with 1
# ---------------------------------------------------------------------------------------------------------------
_EXTERN_PTR_GLOBAL = re.compile(
    r"^extern\s+((?:const\s+|volatile\s+|struct\s+|union\s+|unsigned\s+|signed\s+)*[A-Za-z_]\w*)\s*(\*+)\s*(D_[0-9A-Fa-f]{8})\s*(\[[^\]]*\])?\s*;",
    re.M)


def _skip_subscript(s, i):
    """If s[i:] (after spaces) starts with '[...]', return the index after it, else i."""
    j = i
    while j < len(s) and s[j] in " \t":
        j += 1
    if j < len(s) and s[j] == "[":
        depth = 0
        while j < len(s):
            if s[j] == "[":
                depth += 1
            elif s[j] == "]":
                depth -= 1
                if depth == 0:
                    return j + 1
            j += 1
    return i


def fix_ptr_globals(text):
    decls = {}

    def decl_sub(m):
        base = " ".join(m.group(1).split())
        decls[m.group(3)] = (base + " " + m.group(2), m.group(4) is not None)
        return "extern u32 %s%s;" % (m.group(3), m.group(4) or "")

    text = _EXTERN_PTR_GLOBAL.sub(decl_sub, text)
    for name, (ty, is_array) in decls.items():
        pat = re.compile(r"(?<![\w.>&])((?:\+\+|--)\s*)?" + re.escape(name) + r"\b")
        out = []
        pos = 0
        for m in pat.finditer(text):
            if m.start() < pos:
                continue
            # declaration lines are already rewritten to `extern u32 NAME` -> leave them alone
            line_start = text.rfind("\n", 0, m.start()) + 1
            if text[line_start:m.start()].lstrip().startswith("extern u32"):
                continue
            sub_end = _skip_subscript(text, m.end()) if is_array else m.end()  # scalar ptr: [i] indexes the pointee
            ref = text[m.end():sub_end]
            lhs = name + ref.strip()
            j = sub_end
            while j < len(text) and text[j] in " \t":
                j += 1
            nxt2 = text[j:j + 2]
            rd = "((%s)(uintptr_t)%s)" % (ty, lhs)
            if m.group(1):  # pre-increment/decrement as a statement
                op = "+" if m.group(1).strip() == "++" else "-"
                out.append(text[pos:m.start()])
                out.append("%s = (u32)(uintptr_t)(%s %s 1)" % (lhs, rd, op))
                pos = sub_end
            elif nxt2 in ("++", "--"):
                op = "+" if nxt2 == "++" else "-"
                out.append(text[pos:m.start()])
                out.append("%s = (u32)(uintptr_t)(%s %s 1)" % (lhs, rd, op))
                pos = j + 2
            elif nxt2 in ("+=", "-=") :
                e = _stmt_end(text, j + 2)
                if e < 0:
                    continue
                out.append(text[pos:m.start()])
                out.append("%s = (u32)(uintptr_t)(%s %s (%s))" % (lhs, rd, nxt2[0], text[j + 2:e].strip()))
                pos = e
            elif text[j:j + 1] == "=" and nxt2 != "==":
                e = _stmt_end(text, j + 1)
                if e < 0:
                    continue
                out.append(text[pos:m.start()])
                out.append("%s = (u32)(uintptr_t)(%s)" % (lhs, text[j + 1:e].strip()))
                pos = e
            else:
                out.append(text[pos:m.start()])
                out.append(rd)
                pos = sub_end
        out.append(text[pos:])
        text = "".join(out)
    return text


# libc heap -> arena-backed allocator (rr_compat): newlib's malloc/free would hand out 64-bit host pointers.
_MALLOC = re.compile(r"\bmalloc\s*\(")
_FREE = re.compile(r"\b(?:libc_free|free)\s*\(")


def prep(text):
    """Return the host-compilable version of one decomp source file."""
    text = text.replace("\r\n", "\n")
    text = fix_ptr_loads_stores(text)
    text = fix_ptr_globals(text)
    text = _MALLOC.sub("rr_arena_malloc(", text)
    text = _FREE.sub("rr_arena_free(", text)
    text = _GLOBAL_REG.sub(lambda m: "static %s %s;" % (m.group(1), m.group(2)), text)
    text = _LOCAL_PIN.sub(lambda m: "%s %s" % (m.group(1), m.group(2)), text)
    text = _RAW_WORD.sub(";", text)
    text = _MFC0.sub(lambda m: "%s = 0;" % m.group(1), text)
    return _PIN.sub("", text)
