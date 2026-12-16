"""Shared source transforms for the legacy (decompiled PS2) C code compiled on the host."""
import re

# `register f32 __res_f24 __asm__("$f24");`  /  `register u32 r_s0 __asm__("$16") = x;`
# Register pinning only exists to reproduce PS2 codegen byte for byte; meaningless on the host.
_PIN = re.compile(r'\s*__asm__\(\s*"\$\w+"\s*\)')


# File-scope `register T name;` (callee-saved FPR/GPR "leak" reservations) become plain statics once unpinned.
_GLOBAL_REG = re.compile(r"^register\s+([\w\s]+?\s*\**)\s*(\w+)\s*(__asm__\(\s*\"\$\w+\"\s*\))?\s*;", re.M)


# Local pinned variables: `register T name __asm__("$16") = x;` -> `T name = x;` (a register-qualified var with
# no register cannot be used as an asm operand).
_LOCAL_PIN = re.compile(r'\bregister\s+([\w\s]+?\s*\**)\s*(\w+)\s*__asm__\(\s*"\$\w+"\s*\)')
# R5900 interrupt/sync/cop0 instructions: no host equivalent (single-threaded game loop, no interrupts here).
_RAW_WORD = re.compile(r'__asm__\s+volatile\s*\(\s*"\.word\s+0x[0-9A-Fa-f]+"\s*(?::\s*:\s*:\s*"memory")?\s*\)\s*;')
# VU0 register-lane reads of never-written (stale) lanes: no host equivalent, deterministic 0 instead.
_FP_BARRIER = re.compile(r'__asm__\s*(?:volatile)?\s*\(\s*""\s*:\s*"[+=]f"\(\s*\w+\s*\)\s*\)\s*;')
_QMFC2 = re.compile(r'__asm__\s+volatile\s*\(\s*"qmfc2[^"]*"\s*:\s*"=r"\(\s*(\w+)\s*\)\s*\)\s*;')
_MFC0 = re.compile(r'__asm__\s+volatile\s*\(\s*"mfc0\s+%0,\s*\$(\d+)"\s*:\s*"=r"\(\s*(\w+)\s*\)\s*\)\s*;')


# ---------------------------------------------------------------------------------------------------------------
# Pointers stored in memory are 4 bytes on the PS2 but 8 on the host. Raw loads/stores such as
#   *(u8 **)(base + 0x10)            -> ((u8 *)(uintptr_t)*(u32 *)(base + 0x10))
#   *(void **)(p) = value;           -> *(u32 *)(p) = (u32)(uintptr_t)(value);
# keep the 4-byte layout (all legacy addresses live in the identity-mapped arena below 4 GB).
# ---------------------------------------------------------------------------------------------------------------
_PTRPTR = re.compile(r"\*\s*\(\s*((?:const\s+|volatile\s+|struct\s+|union\s+|unsigned\s+|signed\s+)*[A-Za-z_]\w*)\s*((?:\*\s*(?:(?:volatile|const)\s*)*)*\*)\s*\)")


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
        k2 = m.end()
        while k2 < len(text) and text[k2] in " 	":
            k2 += 1
        rp = -1
        if k2 < len(text) and text[k2] == "(":
            rp = _match_paren(text, k2)
        else:
            mi = re.compile(r"[A-Za-z_]\w*|0[xX][0-9A-Fa-f]+").match(text, k2)
            if mi:
                rp = mi.end() - 1
                if re.compile(r"[A-Za-z_]").match(text[k2]):  # call-like operand: GP32(-0x6aec)
                    k3 = mi.end()
                    while k3 < len(text) and text[k3] in " 	":
                        k3 += 1
                    if k3 < len(text) and text[k3] == "(":
                        rp = _match_paren(text, k3)
        if rp < 0:
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        addr = text[k2:rp + 1]            # "(expr)" / "GP32(x)" / "ident"
        if not addr.startswith("("):
            addr = "(" + addr + ")"
        ty = " ".join(m.group(1).split())
        nstars = m.group(2).count("*")  # the loaded value has nstars-1 levels of pointer
        if nstars < 2:
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        ptrty = ty + " " + "*" * (nstars - 1)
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
            enc = "rr_fn_encode((void *)(%s))" if _is_bare_function(rhs) else "(u32)(uintptr_t)(%s)"
            out.append(("*(u32 *)%s = " + enc) % (fix_ptr_loads_stores(addr), fix_ptr_loads_stores(rhs)))
            pos = e
        else:
            out.append("((%s)(uintptr_t)*(u32 *)%s)" % (ptrty, fix_ptr_loads_stores(addr)))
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
    r"^extern\s+((?:const\s+|volatile\s+|struct\s+|union\s+|unsigned\s+|signed\s+)*[A-Za-z_]\w*)\s*(\*+)\s*([A-Za-z_]\w*)\s*(\[[^\]]*\])?\s*;",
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


_PTR_MACRO = re.compile(
    r"^#define\s+(\w+)\s+\(?\s*\*\s*\(\s*((?:const\s+|volatile\s+|struct\s+|union\s+|unsigned\s+|signed\s+)*[A-Za-z_]\w*)"
    r"\s*((?:\*\s*(?:(?:volatile|const)\s*)*)*\*)\s*\)\s*(\((?:[^()]|\([^()]*\))*\))\s*\)?\s*$", re.M)


def ptr_slot_macros(text):
    """`#define NAME (*(T **)(addr))` -> `#define NAME (*(u32 *)(addr))`; returns (text, {NAME: (T *, False)})."""
    decls = {}

    def sub(m):
        nstars = m.group(3).count("*")
        if nstars < 2:
            return m.group(0)
        ty = " ".join(m.group(2).split()) + " " + "*" * (nstars - 1)
        decls[m.group(1)] = (ty, False)
        return "#define %s (*(u32 *)%s)" % (m.group(1), m.group(4))

    return _PTR_MACRO.sub(sub, text), decls


def _is_unary_prefix(text, idx):
    """text[idx] is '*' or '&'; True if it is a unary operator (previous significant char is not an operand)."""
    k = idx - 1
    while k >= 0 and text[k] in " \t":
        k -= 1
    return not (k >= 0 and (text[k].isalnum() or text[k] in "_)]"))


def fix_ptr_globals(text, extra_decls=None):
    decls = dict(extra_decls or {})

    def decl_sub(m):
        base = " ".join(m.group(1).split())
        decls[m.group(3)] = (base + " " + m.group(2), m.group(4) is not None)
        return "extern u32 %s%s;" % (m.group(3), m.group(4) or "")

    text = _EXTERN_PTR_GLOBAL.sub(decl_sub, text)
    for name, (ty, is_array) in decls.items():
        pat = re.compile(r"(?<![\w.>])((?:\+\+|--)\s*)?" + re.escape(name) + r"\b")
        out = []
        pos = 0
        for m in pat.finditer(text):
            if m.start() < pos:
                continue
            line_start = text.rfind("\n", 0, m.start()) + 1
            prefix = text[line_start:m.start()].lstrip()
            if prefix.startswith("extern u32") or prefix.startswith("#define"):
                continue  # declaration / macro definition lines are already rewritten
            # unary '*' / '&' directly in front of the name
            k = m.start() - 1
            while k >= 0 and text[k] in " \t":
                k -= 1
            lead = text[k] if k >= 0 else ""
            deref_before = lead == "*" and _is_unary_prefix(text, k)
            addr_before = lead == "&" and _is_unary_prefix(text, k)
            sub_end = _skip_subscript(text, m.end()) if is_array else m.end()  # scalar ptr: [i] indexes the pointee
            if addr_before and (is_array or text[m.end():m.end() + 1] != "["):
                continue  # &NAME / &NAME[i] (slot array): address of the u32 slot, keep as is
            ref = text[m.end():sub_end]
            lhs = name + ref.strip()
            j = sub_end
            while j < len(text) and text[j] in " \t":
                j += 1
            nxt2 = text[j:j + 2]
            rd = "((%s)(uintptr_t)%s)" % (ty, lhs)
            if deref_before and ty.count("*") >= 2:
                # `*NAME` where NAME is a pointer-to-pointer: the loaded value is itself a 4-byte slot
                inner_ty = ty[:ty.rindex("*")].rstrip()
                out.append(text[pos:k])
                out.append("((%s)(uintptr_t)*(u32 *)(%s))" % (inner_ty, rd))
                pos = sub_end
            elif deref_before or addr_before:
                out.append(text[pos:m.start()])
                out.append(rd)
                pos = sub_end
            elif m.group(1):  # pre-increment/decrement as a statement
                op = "+" if m.group(1).strip() == "++" else "-"
                out.append(text[pos:m.start()])
                out.append("%s = (u32)(uintptr_t)(%s %s 1)" % (lhs, rd, op))
                pos = sub_end
            elif nxt2 in ("++", "--"):
                op = "+" if nxt2 == "++" else "-"
                out.append(text[pos:m.start()])
                out.append("%s = (u32)(uintptr_t)(%s %s 1)" % (lhs, rd, op))
                pos = j + 2
            elif nxt2 in ("+=", "-="):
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



# ---------------------------------------------------------------------------------------------------------------
# Pointer-typed STRUCT/UNION MEMBERS -> u32 (keeps the 4-byte PS2 layout). Used for the PS2 headers and for the
# struct typedefs declared inside .c files. Only touches members of struct/union bodies (never locals).
#     T *name;  /  T *name[N];  /  R (*name)(args);  /  FnPtrTypedef name;   ->   u32 name; ...
# ---------------------------------------------------------------------------------------------------------------
import os as _os

_PTR_FIELD = re.compile(r"^(\s*)(?:const\s+|volatile\s+|struct\s+|union\s+|enum\s+|unsigned\s+|signed\s+)*[\w]+\s*(?:\*\s*)+(?:const\s+)?(\w+)((?:\[[^\]]*\])*)\s*;(.*)$")
_FNPTR_FIELD = re.compile(r"^(\s*)[^;{}()]*?\(\s*\*\s*(\w+)\s*\)\s*\([^;]*\)\s*;(.*)$")
_FN_TYPEDEF_DECL = re.compile(r"typedef\s+[^;{}]*?\(\s*\*\s*(\w+)\s*\)\s*\([^;]*\)\s*;")
_STRUCT_OPEN = re.compile(r"\b(?:struct|union)\b[^;{}()]*$")
_fn_typedef_cache = None


def fn_typedef_names(include_dir=None):
    """Names of function-pointer typedefs declared in the PS2 headers (cached)."""
    global _fn_typedef_cache
    if _fn_typedef_cache is None:
        names = set()
        inc = include_dir or _os.path.join(_os.path.dirname(_os.path.abspath(__file__)), "..", "ps2-decomp", "include")
        for dp, _, fs in _os.walk(inc):
            for f in fs:
                if f.endswith(".h"):
                    try:
                        t = open(_os.path.join(dp, f), newline="").read()
                    except OSError:
                        continue
                    names.update(m.group(1) for m in _FN_TYPEDEF_DECL.finditer(t))
        _fn_typedef_cache = names
    return _fn_typedef_cache


def rewrite_struct_ptr_members(text, extra_fn_typedefs=()):
    """Rewrite pointer members of struct/union bodies to u32. Returns (new_text, count)."""
    fn_typedefs = set(fn_typedef_names()) | set(extra_fn_typedefs)
    fn_typedefs.update(m.group(1) for m in _FN_TYPEDEF_DECL.finditer(text))
    fn_td_field = re.compile(r"^(\s*)(%s)\s+(\w+)((?:\[[^\]]*\])*)\s*;(.*)$" % "|".join(sorted(fn_typedefs))) if fn_typedefs else None
    stack = []  # 'S' (struct/union body) or 'O' (anything else: function body, initializer, enum ...)
    out = []
    count = 0
    prefix = ""  # text of the current statement before the next '{' (may span lines)
    for ln in text.split("\n"):
        stripped = ln.strip()
        new = ln
        in_struct = bool(stack) and stack[-1] == "S"
        if in_struct and not stripped.startswith(("typedef", "extern", "static", "#", "//", "/*", "*")):
            m = _FNPTR_FIELD.match(ln)
            if m:
                new = "%su32 %s;%s" % (m.group(1), m.group(2), m.group(3))
                count += 1
            else:
                m = _PTR_FIELD.match(ln)
                if m:
                    new = "%su32 %s%s;%s" % (m.group(1), m.group(2), m.group(3), m.group(4))
                    count += 1
                elif fn_td_field is not None:
                    m = fn_td_field.match(ln)
                    if m:
                        new = "%su32 %s%s;%s" % (m.group(1), m.group(3), m.group(4), m.group(5))
                        count += 1
        out.append(new)
        # update the brace stack from the ORIGINAL line, ignoring comments
        code = re.sub(r"/\*.*?\*/", "", ln)
        code = re.sub(r"//.*", "", code)
        for ch in code:
            if ch == "{":
                stack.append("S" if _STRUCT_OPEN.search(prefix) else "O")
                prefix = ""
            elif ch == "}":
                if stack:
                    stack.pop()
                prefix = ""
            elif ch == ";":
                prefix = ""
            else:
                prefix += ch
        prefix += " "
    return "\n".join(out), count




# ---------------------------------------------------------------------------------------------------------------
# Function-scoped pointer-to-pointer variables.
#   `T **p` (param or local): p points at an array/slot of 4-byte PS2 pointers. Declared `u32 *p`; the slot accesses
#       p[i] / *p are rewritten as 4-byte loads/stores (bare `p`, p++, p + n keep the 4-byte stride).
#   `T *q` local whose address is taken (&q: out-parameter): declared `u32 q`, uses go through a cast.
# ---------------------------------------------------------------------------------------------------------------
_TYPE_PREFIX = r"(?:const\s+|volatile\s+|struct\s+|union\s+|unsigned\s+|signed\s+)*[A-Za-z_]\w*"


def split_functions(text):
    """[(start, end)] of every top-level function definition (header through closing brace)."""
    res = []
    depth = 0
    seg_start = 0
    i = 0
    n = len(text)
    in_str = None
    while i < n:
        c = text[i]
        if in_str:
            if c == "\\":
                i += 1
            elif c == in_str:
                in_str = None
        elif c in "\"'":
            in_str = c
        elif c == "/" and text[i:i + 2] == "/*":
            j = text.find("*/", i + 2)
            i = n if j < 0 else j + 1
        elif c == "/" and text[i:i + 2] == "//":
            j = text.find("\n", i)
            i = n if j < 0 else j
        elif c == "{":
            if depth == 0:
                k = i - 1
                while k >= 0 and text[k] in " \t\n":
                    k -= 1
                if k >= 0 and text[k] == ")":
                    body_start = i
                    j = _match_brace(text, i)
                    if j > 0:
                        # header starts after the previous top-level ';' or '}' (or file start)
                        hs = max(text.rfind(";", 0, body_start), text.rfind("}", 0, body_start)) + 1
                        res.append((hs, j + 1))
                        i = j
                        seg_start = j + 1
                        depth = 0
                        i += 1
                        continue
            depth += 1
        elif c == "}":
            depth = max(0, depth - 1)
        i += 1
    return res


def _match_brace(s, i):
    depth = 0
    n = len(s)
    in_str = None
    while i < n:
        c = s[i]
        if in_str:
            if c == "\\":
                i += 1
            elif c == in_str:
                in_str = None
        elif c in "\"'":
            in_str = c
        elif c == "/" and s[i:i + 2] == "/*":
            j = s.find("*/", i + 2)
            i = n if j < 0 else j + 1
        elif c == "/" and s[i:i + 2] == "//":
            j = s.find("\n", i)
            i = n if j < 0 else j
        elif c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return -1


def _rewrite_slot_accesses(text, name, pointee, is_fn=False):
    """text uses `name` as a pointer to 4-byte slots: rewrite name[i] and *name accesses."""
    pat = re.compile(r"(?<![\w.>])" + re.escape(name) + r"\s*\[|(?<![\w.>])\*\s*" + re.escape(name) + r"\b(?!\s*\[)|(?<![\w.>])\*\s*" + re.escape(name) + r"\s*(?=\[)")
    out = []
    pos = 0
    for m in pat.finditer(text):
        if m.start() < pos:
            continue
        s0 = m.start()
        is_deref = text[s0] == "*"
        if is_deref:
            if not _is_unary_prefix(text, s0):
                continue  # multiplication
            idx_expr = "0"
            acc_end = m.end()
        else:
            # find the matching ']' of this subscript
            lb = m.end() - 1
            depth = 0
            j = lb
            while j < len(text):
                if text[j] == "[":
                    depth += 1
                elif text[j] == "]":
                    depth -= 1
                    if depth == 0:
                        break
                j += 1
            if j >= len(text):
                continue
            idx_expr = text[lb + 1:j]
            acc_end = j + 1
        # &name[i] / &*name: address of a slot -> leave
        k = s0 - 1
        while k >= 0 and text[k] in " \t":
            k -= 1
        if k >= 0 and text[k] == "&" and _is_unary_prefix(text, k):
            continue
        slot = "%s[%s]" % (name, idx_expr)
        rd = ("((%s)rr_fn_resolve(%s))" % (pointee, slot)) if is_fn else ("((%s)(uintptr_t)%s)" % (pointee, slot))
        j = acc_end
        while j < len(text) and text[j] in " \t":
            j += 1
        nxt2 = text[j:j + 2]
        out.append(text[pos:s0])
        if nxt2 in ("++", "--"):
            out.append("%s = (u32)(uintptr_t)(%s %s 1)" % (slot, rd, "+" if nxt2 == "++" else "-"))
            pos = j + 2
        elif nxt2 in ("+=", "-="):
            e = _stmt_end(text, j + 2)
            if e < 0:
                out.append(text[s0:acc_end])
                pos = acc_end
                continue
            out.append("%s = (u32)(uintptr_t)(%s %s (%s))" % (slot, rd, nxt2[0], text[j + 2:e].strip()))
            pos = e
        elif text[j:j + 1] == "=" and nxt2 != "==":
            e = _stmt_end(text, j + 1)
            if e < 0:
                out.append(text[s0:acc_end])
                pos = acc_end
                continue
            if is_fn:
                out.append("%s = rr_fn_encode((void *)(%s))" % (slot, text[j + 1:e].strip()))
            else:
                out.append("%s = (u32)(uintptr_t)(%s)" % (slot, text[j + 1:e].strip()))
            pos = e
        else:
            out.append(rd)
            pos = acc_end
    out.append(text[pos:])
    return "".join(out)


def _fix_one_function(fn):
    # (a) T **name  -> u32 *name   (exactly two stars)
    decl2 = re.compile(r"(?<![\w*])(" + _TYPE_PREFIX + r")\s*\*\s*\*\s*(\w+)\b(?=\s*[=;,)\[])")
    names2 = {}

    def sub2(m):
        ty = " ".join(m.group(1).split())
        names2[m.group(2)] = ty + " *"
        return "u32 *%s" % m.group(2)

    fn = decl2.sub(sub2, fn)
    for name, pointee in names2.items():
        fn = _rewrite_slot_accesses(fn, name, pointee)
    # (a') `FnTypedef *name`: pointer to a function-pointer slot (4 bytes on the PS2)
    tds = fn_typedef_names()
    if tds:
        decl_fn = re.compile(r"(?<![\w*])(%s)\s*\*\s*(\w+)\b(?=\s*[=;,)\[])" % "|".join(sorted(tds)))
        names_fn = {}

        def sub_fn(m):
            names_fn[m.group(2)] = m.group(1)
            return "u32 *%s" % m.group(2)

        fn = decl_fn.sub(sub_fn, fn)
        for name, td in names_fn.items():
            fn = _rewrite_slot_accesses(fn, name, td, is_fn=True)
    # (b) single-star locals whose address is taken: `T *q ...; ... &q ...`
    body_start = fn.find("{")
    if body_start > 0:
        head, body = fn[:body_start], fn[body_start:]
        decl1 = re.compile(r"^(\s+)(" + _TYPE_PREFIX + r")\s*\*\s*(\w+)\s*(=[^;]*)?;", re.M)
        for m in list(decl1.finditer(body)):
            name = m.group(3)
            if not re.search(r"&\s*" + re.escape(name) + r"\b(?!\s*(?:\[|->|\.))", body):
                continue
            ty = " ".join(m.group(2).split()) + " *"
            init = m.group(4)
            if init:
                new_decl = "%su32 %s = (u32)(uintptr_t)(%s);" % (m.group(1), name, init[1:].strip())
            else:
                new_decl = "%su32 %s;" % (m.group(1), name)
            body = body.replace(m.group(0), new_decl, 1)
            # uses (excluding the declaration we just wrote)
            di = body.find(new_decl)
            before, after = body[:di + len(new_decl)], body[di + len(new_decl):]
            after = fix_ptr_globals_scalar(after, name, ty)
            body = before + after
        fn = head + body
    return fn


def fix_ptr_globals_scalar(text, name, ty):
    """Reuse the pointer-global machinery for one scalar pointer variable that is now a u32 slot."""
    marker = "extern u32 %s;\n" % name
    t = fix_ptr_globals(marker + text, {name: (ty, False)})
    return t[len(marker):] if t.startswith(marker) else t


def fix_ptrptr_locals(text):
    regions = split_functions(text)
    if not regions:
        return text
    out = []
    pos = 0
    for a, b in regions:
        if a < pos:
            continue
        out.append(text[pos:a])
        out.append(_fix_one_function(text[a:b]))
        pos = b
    out.append(text[pos:])
    return "".join(out)




# ---------------------------------------------------------------------------------------------------------------
# Indexed access through a cast expression:  ((T **)EXPR)[i]
#   read  -> RR_SLOT_RD(T, EXPR, i)          (4-byte slot load, widened to a pointer)
#   write -> RR_SLOT_WR(EXPR, i, rhs)        (4-byte slot store)
# (macros are defined by the generated host ps2types.h)
# ---------------------------------------------------------------------------------------------------------------
_CAST_PP = re.compile(r"\(\s*\(\s*((?:const\s+|volatile\s+|struct\s+|union\s+|unsigned\s+|signed\s+)*[A-Za-z_]\w*)\s*\*\s*\*\s*\)\s*")


def _parse_operand(text, k):
    """Operand starting at k: '(...)', 'ident', 'ident(...)', or a number. Returns end index (exclusive) or -1."""
    if k >= len(text):
        return -1
    if text[k] == "(":
        r = _match_paren(text, k)
        return r + 1 if r >= 0 else -1
    mi = re.compile(r"[A-Za-z_]\w*|0[xX][0-9A-Fa-f]+|\d+").match(text, k)
    if not mi:
        return -1
    e = mi.end()
    if re.compile(r"[A-Za-z_]").match(text[k]):
        k3 = e
        while k3 < len(text) and text[k3] in " \t":
            k3 += 1
        if k3 < len(text) and text[k3] == "(":
            r = _match_paren(text, k3)
            return r + 1 if r >= 0 else -1
    return e


def fix_cast_slot_index(text):
    out = []
    pos = 0
    while True:
        m = _CAST_PP.search(text, pos)
        if not m:
            out.append(text[pos:])
            break
        oe = _parse_operand(text, m.end())
        if oe < 0:
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        k = oe
        while k < len(text) and text[k] in " \t":
            k += 1
        if k >= len(text) or text[k] != ")":
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        k += 1
        while k < len(text) and text[k] in " \t":
            k += 1
        if k >= len(text) or text[k] != "[":
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        depth = 0
        j = k
        while j < len(text):
            if text[j] == "[":
                depth += 1
            elif text[j] == "]":
                depth -= 1
                if depth == 0:
                    break
            j += 1
        if j >= len(text):
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        ty = " ".join(m.group(1).split())
        operand = text[m.end():oe]
        idx = text[k + 1:j]
        after = j + 1
        q = after
        while q < len(text) and text[q] in " \t":
            q += 1
        out.append(text[pos:m.start()])
        if text[q:q + 1] == "=" and text[q + 1:q + 2] != "=":
            e = _stmt_end(text, q + 1)
            if e < 0:
                out.append(text[m.start():after])
                pos = after
                continue
            out.append("RR_SLOT_WR(%s, %s, %s)" % (operand, idx, text[q + 1:e].strip()))
            pos = e
        else:
            out.append("RR_SLOT_RD(%s, %s, %s)" % (ty, operand, idx))
            pos = after
    return "".join(out)




# ---------------------------------------------------------------------------------------------------------------
# Calls through function-pointer struct members. The members were rewritten to u32 (4-byte layout), so
#     recv->member(args)   ->   ((FnType)rr_fn_resolve(recv->member))(args)
# FnType is the member's original function-pointer type (inline `R (*name)(args)` or a function-pointer typedef).
# rr_fn_resolve (rr_compat) maps PS2 code addresses to host functions and passes host addresses (< 4 GB) through.
# ---------------------------------------------------------------------------------------------------------------
_FNPTR_DECL = re.compile(r"^\s*(.*?)\(\s*\*\s*(\w+)\s*\)\s*\((.*)\)\s*;")
_fn_member_cache = None


def _collect_fn_members(text, fn_typedefs):
    """{member_name: cast type} for function-pointer members of struct/union bodies in `text`."""
    found = {}
    td_field = re.compile(r"^\s*(%s)\s+(\w+)\s*;" % "|".join(sorted(fn_typedefs))) if fn_typedefs else None
    stack = []
    prefix = ""
    for ln in text.split("\n"):
        stripped = ln.strip()
        if stack and stack[-1] == "S" and not stripped.startswith(("typedef", "extern", "static", "#", "//", "/*", "*")):
            m = _FNPTR_DECL.match(ln)
            if m and "(" not in m.group(1):
                found[m.group(2)] = "%s(*)(%s)" % (m.group(1).strip(), m.group(3).strip())
            elif td_field is not None:
                m = td_field.match(ln)
                if m:
                    found[m.group(2)] = m.group(1)
        code = re.sub(r"/\*.*?\*/", "", ln)
        code = re.sub(r"//.*", "", code)
        for ch in code:
            if ch == "{":
                stack.append("S" if _STRUCT_OPEN.search(prefix) else "O")
                prefix = ""
            elif ch == "}":
                if stack:
                    stack.pop()
                prefix = ""
            elif ch == ";":
                prefix = ""
            else:
                prefix += ch
        prefix += " "
    return found


def fn_member_types():
    """Function-pointer member names of the PS2 headers (cached)."""
    global _fn_member_cache
    if _fn_member_cache is None:
        members = {}
        tds = fn_typedef_names()
        inc = _os.path.join(_os.path.dirname(_os.path.abspath(__file__)), "..", "ps2-decomp", "include")
        for dp, _, fs in _os.walk(inc):
            for f in fs:
                if f.endswith(".h"):
                    try:
                        members.update(_collect_fn_members(open(_os.path.join(dp, f), newline="").read().replace("\r\n", "\n"), tds))
                    except OSError:
                        pass
        _fn_member_cache = members
    return _fn_member_cache


def _receiver_start(text, arrow_idx):
    """Index where the receiver expression ending right before text[arrow_idx] begins (or -1)."""
    k = arrow_idx - 1
    while k >= 0 and text[k] in " \t":
        k -= 1
    if k < 0:
        return -1
    start = k + 1
    while k >= 0:
        c = text[k]
        if c in ")]":
            close, open_ = c, "(" if c == ")" else "["
            depth = 0
            while k >= 0:
                if text[k] == close:
                    depth += 1
                elif text[k] == open_:
                    depth -= 1
                    if depth == 0:
                        break
                k -= 1
            if k < 0:
                return -1
            start = k
            k -= 1
        elif c.isalnum() or c == "_":
            while k >= 0 and (text[k].isalnum() or text[k] == "_"):
                k -= 1
            start = k + 1
        else:
            break
        # continue the chain over '->' or '.'
        j = k
        while j >= 0 and text[j] in " \t":
            j -= 1
        if j >= 1 and text[j - 1:j + 1] == "->":
            k = j - 2
            while k >= 0 and text[k] in " \t":
                k -= 1
        elif j >= 0 and text[j] == "." and not (j >= 1 and text[j - 1] == "."):
            k = j - 1
            while k >= 0 and text[k] in " \t":
                k -= 1
        else:
            break
    return start



_func_name_cache = None


def known_function_names():
    """Readable names of all functions of the decomp (symbols/function_map.csv)."""
    global _func_name_cache
    if _func_name_cache is None:
        names = set()
        fm = _os.path.join(_os.path.dirname(_os.path.abspath(__file__)), "..", "ps2-decomp", "symbols", "function_map.csv")
        try:
            import csv as _csv
            with open(fm, newline="") as f:
                for row in _csv.reader(f):
                    if len(row) > 4 and row[4]:
                        names.add(row[4])
        except OSError:
            pass
        _func_name_cache = names
    return _func_name_cache


_BARE_FN = re.compile(r"^\s*(?:\(\s*(?:u32|void\s*\*|[A-Za-z_]\w*)\s*\)\s*)*&?\s*([A-Za-z_]\w*)\s*$")


def _is_bare_function(rhs):
    """rhs is just a (possibly cast / &-prefixed) function name known to the decomp."""
    m = _BARE_FN.match(rhs)
    return bool(m) and m.group(1) in known_function_names()


def fix_fn_stores(text):
    """recv->fn_member = EXPR;   ->   recv->fn_member = rr_fn_encode((void *)(EXPR));"""
    members = dict(fn_member_types())
    members.update(_collect_fn_members(text, fn_typedef_names() | set(m.group(1) for m in _FN_TYPEDEF_DECL.finditer(text))))
    if not members:
        return text
    pat = re.compile(r"(->|\.)\s*(%s)\s*=(?!=)" % "|".join(re.escape(n) for n in sorted(members, key=len, reverse=True)))
    out = []
    pos = 0
    for m in pat.finditer(text):
        if m.start() < pos:
            continue
        e = _stmt_end(text, m.end())
        if e < 0:
            continue
        rhs = text[m.end():e].strip()
        out.append(text[pos:m.start()])
        out.append("%s%s = rr_fn_encode((void *)(%s))" % (m.group(1), m.group(2), rhs))
        pos = e
    out.append(text[pos:])
    return "".join(out)


def fix_fn_member_calls(text):
    members = dict(fn_member_types())
    members.update(_collect_fn_members(text, fn_typedef_names() | set(m.group(1) for m in _FN_TYPEDEF_DECL.finditer(text))))
    if not members:
        return text
    pat = re.compile(r"(->|\.)\s*(%s)\s*\(" % "|".join(re.escape(n) for n in sorted(members, key=len, reverse=True)))
    out = []
    pos = 0
    for m in pat.finditer(text):
        if m.start() < pos:
            continue
        rs = _receiver_start(text, m.start())
        if rs < 0 or rs < pos:
            continue
        recv = text[rs:m.start()].strip()
        if not recv:
            continue
        name = m.group(2)
        out.append(text[pos:rs])
        out.append("((%s)rr_fn_resolve(%s%s%s))(" % (members[name], recv, m.group(1), name))
        pos = m.end()
    out.append(text[pos:])
    return "".join(out)




# ---------------------------------------------------------------------------------------------------------------
# Typed access through rewritten pointer members:   recv->next->tag,  recv->items[i],  recv->owner->x
# The member is a u32 now, so dereferencing it needs a cast to its original pointee type:
#     recv->member->f   ->   ((T *)(uintptr_t)(recv->member))->f
# The pointee type comes from the member declaration (`T *member;` in a struct body). Only members whose
# pointee type is the same in every struct declaring that name are rewritten (no type inference of `recv`).
# ---------------------------------------------------------------------------------------------------------------
_PTR_MEMBER_DECL = re.compile(r"^\s*((?:const\s+|volatile\s+|struct\s+|union\s+|unsigned\s+|signed\s+)*[A-Za-z_]\w*)\s*(\*+)\s*(\w+)\s*(?:\[[^\]]*\])*\s*;")
_ptr_member_cache = None


def _collect_ptr_members(text):
    """{member name: set of 'T *'-style pointee types} for single-star pointer members of struct/union bodies."""
    found = {}
    stack = []
    prefix = ""
    for ln in text.split("\n"):
        stripped = ln.strip()
        if stack and stack[-1] == "S" and not stripped.startswith(("typedef", "extern", "static", "#", "//", "/*", "*")):
            m = _PTR_MEMBER_DECL.match(ln)
            if m and "(" not in ln.split("//")[0].split("/*")[0]:
                ty = " ".join(m.group(1).split()) + " " + m.group(2)
                found.setdefault(m.group(3), set()).add(ty)
        code = re.sub(r"/\*.*?\*/", "", ln)
        code = re.sub(r"//.*", "", code)
        for ch in code:
            if ch == "{":
                stack.append("S" if _STRUCT_OPEN.search(prefix) else "O")
                prefix = ""
            elif ch == "}":
                if stack:
                    stack.pop()
                prefix = ""
            elif ch == ";":
                prefix = ""
            else:
                prefix += ch
        prefix += " "
    return found


def ptr_member_types():
    global _ptr_member_cache
    if _ptr_member_cache is None:
        members = {}
        inc = _os.path.join(_os.path.dirname(_os.path.abspath(__file__)), "..", "ps2-decomp", "include")
        for dp, _, fs in _os.walk(inc):
            for f in fs:
                if f.endswith(".h"):
                    try:
                        t = open(_os.path.join(dp, f), newline="").read().replace("\r\n", "\n")
                    except OSError:
                        continue
                    for k, v in _collect_ptr_members(t).items():
                        members.setdefault(k, set()).update(v)
        _ptr_member_cache = members
    return _ptr_member_cache


def fix_ptr_member_chains(text):
    members = {k: set(v) for k, v in ptr_member_types().items()}
    for k, v in _collect_ptr_members(text).items():
        members.setdefault(k, set()).update(v)
    uniq = {k: next(iter(v)) for k, v in members.items() if len(v) == 1}
    if not uniq:
        return text
    pat = re.compile(r"(->|\.)\s*(%s)\s*(?=->|\[|\.[A-Za-z_])" % "|".join(re.escape(n) for n in sorted(uniq, key=len, reverse=True)))
    out = []
    pos = 0
    for m in pat.finditer(text):
        if m.start() < pos:
            continue
        rs = _receiver_start(text, m.start())
        if rs < 0 or rs < pos:
            continue
        recv = text[rs:m.start()].strip()
        if not recv:
            continue
        name = m.group(2)
        out.append(text[pos:rs])
        out.append("((%s)(uintptr_t)(%s%s%s))" % (uniq[name], recv, m.group(1), name))
        pos = m.end()
    out.append(text[pos:])
    return "".join(out)




# ---------------------------------------------------------------------------------------------------------------
# Raw access to a function-pointer slot through a function-pointer typedef:  *(FnTypedef *)(addr)
#   load  ->  ((FnTypedef)rr_fn_resolve(*(u32 *)(addr)))
#   store ->  *(u32 *)(addr) = rr_fn_encode((void *)(value))
# ---------------------------------------------------------------------------------------------------------------
def fix_fn_slot_derefs(text):
    tds = set(fn_typedef_names()) | set(m.group(1) for m in _FN_TYPEDEF_DECL.finditer(text))
    if not tds:
        return text
    pat = re.compile(r"\*\s*\(\s*(%s)\s*\*\s*\)\s*" % "|".join(sorted(tds)))
    out = []
    pos = 0
    while True:
        m = pat.search(text, pos)
        if not m:
            out.append(text[pos:])
            break
        if not _is_unary_prefix(text, m.start()):
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        oe = _parse_operand(text, m.end())
        if oe < 0:
            out.append(text[pos:m.end()])
            pos = m.end()
            continue
        operand = text[m.end():oe]
        if not operand.startswith("("):
            operand = "(" + operand + ")"
        j = oe
        while j < len(text) and text[j] in " \t":
            j += 1
        out.append(text[pos:m.start()])
        if text[j:j + 1] == "=" and text[j + 1:j + 2] != "=":
            e = _stmt_end(text, j + 1)
            if e < 0:
                out.append(text[m.start():oe])
                pos = oe
                continue
            out.append("*(u32 *)%s = rr_fn_encode((void *)(%s))" % (operand, text[j + 1:e].strip()))
            pos = e
        else:
            out.append("((%s)rr_fn_resolve(*(u32 *)%s))" % (m.group(1), operand))
            pos = oe
    return "".join(out)



# libc heap -> arena-backed allocator (rr_compat): newlib's malloc/free would hand out 64-bit host pointers.
_MALLOC = re.compile(r"\bmalloc\s*\(")
_FREE = re.compile(r"\b(?:libc_free|free)\s*\(")
# newlib's float libm (ps2-decomp/src/sdk/libm, listed in legacy_sources32.txt) replaces the host libm for legacy
# code: the game builds its sin/atan lookup tables at boot (math_init_trig_tables) and host sinf/atanf differ by an
# ulp from the EE results, which moves the car physics (memdiff #11). ee_ prefix: no clash with the host C runtime.
_EE_LIBM = re.compile(
    r"\b(sinf|cosf|tanf|atanf|floorf|scalbnf|__kernel_sinf|__kernel_cosf|__kernel_tanf|__ieee754_rem_pio2f|"
    r"__kernel_rem_pio2f|__ieee754_logf)(?=\s*\()"
)

_LOGF = re.compile(r"(?<![\w.])logf\s*\(")


_VF8_READ = re.compile(r"    u64 hi;\n    union \{ u32 u; f32 f; \} w;\n    __asm__ volatile\(\"qmfc2.*?return w\.f;", re.S)
_VF8_WRITE = re.compile(r"    union \{ f32 f; u32 u; \} X, Y, Z, W;\n    u64 t0, t1;\n.*?\"r\"\(W\.u\)\);", re.S)
_EMPTY_ASM = re.compile(r'__asm__\s*(?:volatile\s*)?\(\s*""')


def strip_empty_asm(text):
    """Empty-template asm statements are register-pinning barriers (R5900 codegen steering): no-ops on the host."""
    out, pos = [], 0
    while True:
        m = _EMPTY_ASM.search(text, pos)
        if not m:
            out.append(text[pos:])
            return "".join(out)
        i = text.index("(", m.start())
        depth, j = 0, i
        while j < len(text):
            if text[j] == "(":
                depth += 1
            elif text[j] == ")":
                depth -= 1
                if depth == 0:
                    break
            j += 1
        out.append(text[pos:m.start()])
        out.append("((void)0)")
        pos = j + 1



_STACK_ADDR = "__builtin_stack_address()"
_FUNC_OPEN = re.compile(r"^[A-Za-z_][^;{}#]*?\)\s*\{", re.M)
_FRAME_DECL = "static u8 rr_frame_[8192] __attribute__((aligned(16))); /* host: stands in for the original's fixed-size $sp frame */\n"


def fix_stack_address(text):
    """The decomp reaches into its own frame with __builtin_stack_address() + N (the original frame size is kept by the
    PS2 build's frame_parity pass). On the host the real frame is smaller, so such code gets a file-scope scratch frame
    instead (single-threaded game; helpers of one file share it, like the original's shared $sp)."""
    if _STACK_ADDR not in text:
        return text
    text = text.replace(_STACK_ADDR, "((void *)rr_frame_)")
    k = text.rfind("#include")
    k = text.index("\n", k) + 1 if k >= 0 else 0
    return text[:k] + _FRAME_DECL + text[k:]


# ---------------------------------------------------------------------------------------------------------------
# Argument order of float parameters. The R5900 EABI passes floats in $f12.. and integers/pointers in $a0.. independently,
# so a caller and a callee may order them differently (f(ptr, f32) vs f(f32, ptr)) and still agree. On x86 the
# stack order is positional. Canonicalize: floats first (relative order kept), then everything else -- in
# declarations, definitions, direct calls and function-pointer casts.
# ---------------------------------------------------------------------------------------------------------------
_FLOAT_PARAM = re.compile(r"^(?:const\s+)?(?:f32|float)\b(?!\s*\*)")
_DECL_FN = re.compile(r"^(?:[A-Za-z_][\w \t\*]*?)\b([A-Za-z_]\w*)[ \t]*\(([^()]*)\)[ \t]*(;|\{|\n\{)", re.M)
_FN_CAST = re.compile(r"\(\s*((?:const\s+)?[A-Za-z_][\w\s\*]*?)\(\s*\*\s*\)\s*\(([^()]*)\)\s*\)")
_FNPTR_NAMED = re.compile(r"\(\s*\*\s*([A-Za-z_]\w*)\s*\)\s*\(([^()]*)\)")
_FNPTR_PTR_CAST = re.compile(r"\(\s*\*\s*\*\s*\)\s*\(([^()]*)\)")


def _split_args(text):
    out, depth, cur, i, q = [], 0, [], 0, None
    while i < len(text):
        c = text[i]
        if q:
            cur.append(c)
            if c == "\\" and i + 1 < len(text):
                i += 1
                cur.append(text[i])
            elif c == q:
                q = None
        elif c in "\"'":
            q = c
            cur.append(c)
        elif c in "([{":
            depth += 1
            cur.append(c)
        elif c in ")]}":
            depth -= 1
            cur.append(c)
        elif c == "," and depth == 0:
            out.append("".join(cur))
            cur = []
        else:
            cur.append(c)
        i += 1
    if cur or out:
        out.append("".join(cur))
    return out


def _float_perm(params):
    """Index order putting float params first, or None if already canonical / not applicable."""
    if not params or any(p.strip() in ("", "...", "void") for p in params):
        return None
    fl = [i for i, p in enumerate(params) if _FLOAT_PARAM.match(p.strip())]
    if not fl:
        return None
    perm = fl + [i for i in range(len(params)) if i not in fl]
    return None if perm == list(range(len(params))) else perm


def _matching_paren(text, i):
    depth = 0
    q = None
    while i < len(text):
        c = text[i]
        if q:
            if c == "\\":
                i += 1
            elif c == q:
                q = None
        elif c in "\"'":
            q = c
        elif c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return -1


def fix_float_arg_order(text):
    perms = {}
    # declarations / definitions: reorder the parameter list, remember the permutation per function name
    def decl(m):
        params = _split_args(m.group(2))
        perm = _float_perm(params)
        if perm is None:
            return m.group(0)
        perms[m.group(1)] = perm
        new = ", ".join(params[i].strip() for i in perm)
        return m.group(0)[:m.start(2) - m.start(0)] + new + m.group(0)[m.end(2) - m.start(0):]
    text = _DECL_FN.sub(decl, text)
    # direct calls (not the declarations themselves: those are followed by ; or { and were rewritten above)
    for name, perm in perms.items():
        pos = 0
        pat = re.compile(r"(?<![\w.>])(?:PC\(\s*" + re.escape(name) + r"\s*\)|" + re.escape(name) + r")\s*\(")
        while True:
            m = pat.search(text, pos)
            if not m:
                break
            op = m.end() - 1
            cl = _matching_paren(text, op)
            if cl < 0:
                break
            tail = text[cl + 1:cl + 12].lstrip()
            args = _split_args(text[op + 1:cl])
            already = tail[:1] in (";", "{") and re.match(r"^[A-Za-z_][\w \t\*]*\s*$", text[text.rfind("\n", 0, m.start()) + 1:m.start()] or "x") and "=" not in text[text.rfind("\n", 0, m.start()) + 1:m.start()]
            if already or len(args) != len(perm):
                pos = cl
                continue
            new = ", ".join(args[i].strip() for i in perm)
            text = text[:op + 1] + new + text[cl:]
            pos = op + 1 + len(new)
    # function-pointer casts: ((RET (*)(PARAMS))EXPR)(ARGS)
    pos = 0
    while True:
        m = _FN_CAST.search(text, pos)
        if not m:
            break
        params = _split_args(m.group(2))
        perm = _float_perm(params)
        if perm is None:
            pos = m.end()
            continue
        outer = text.rfind("(", 0, m.start())
        outer_close = _matching_paren(text, m.start() - 1) if m.start() > 0 and text[m.start() - 1] == "(" else -1
        if outer_close < 0 or text[outer_close + 1:outer_close + 2] != "(":
            # cast not wrapped as ((T)expr)(args): rewrite the type only if no call follows; skip unsafe forms
            pos = m.end()
            continue
        call_open = outer_close + 1
        call_close = _matching_paren(text, call_open)
        args = _split_args(text[call_open + 1:call_close])
        if len(args) != len(perm):
            pos = m.end()
            continue
        newp = ", ".join(params[i].strip() for i in perm)
        newargs = ", ".join(args[i].strip() for i in perm)
        head = text[m.start():m.start(2)] + newp + text[m.end(2):m.end()]
        text = text[:m.start()] + head + text[m.end():call_open + 1] + newargs + text[call_close:]
        pos = m.start() + len(head)
    # pointer-to-function-pointer casts: (*(RET (**)(PARAMS))(addr))
    def fnptr_ptr_sub(m):
        params = _split_args(m.group(1))
        perm = _float_perm(params)
        if perm is None:
            return m.group(0)
        newp = ", ".join(params[i].strip() for i in perm)
        return m.group(0)[:m.start(1) - m.start(0)] + newp + m.group(0)[m.end(1) - m.start(0):]
    text = _FNPTR_PTR_CAST.sub(fnptr_ptr_sub, text)
    # named function-pointer locals & struct members: RET (*name)(PARAMS) + calls name(ARGS) / ->name(ARGS)
    fn_var_perms = {}
    def fnptr_named_sub(m):
        params = _split_args(m.group(2))
        perm = _float_perm(params)
        if perm is None:
            return m.group(0)
        fn_var_perms[m.group(1)] = perm
        newp = ", ".join(params[i].strip() for i in perm)
        return m.group(0)[:m.start(2) - m.start(0)] + newp + m.group(0)[m.end(2) - m.start(0):]
    text = _FNPTR_NAMED.sub(fnptr_named_sub, text)
    for name, perm in fn_var_perms.items():
        pos = 0
        pat = re.compile(r"(?<![\w])" + re.escape(name) + r"\s*\(")
        while True:
            m = pat.search(text, pos)
            if not m:
                break
            op = m.end() - 1
            cl = _matching_paren(text, op)
            if cl < 0:
                break
            args = _split_args(text[op + 1:cl])
            if len(args) != len(perm):
                pos = cl
                continue
            new = ", ".join(args[i].strip() for i in perm)
            text = text[:op + 1] + new + text[cl:]
            pos = op + 1 + len(new)
    return text


_VU_QW_ASM = re.compile(r'__asm__\s+volatile\s*\(\s*(?:"[^"]*"\s*)+(?::[^;]*)?\)\s*;')


_VU_QW_LINE = re.compile(r"([ls])qc2\s+\$vf(\d+)\s*,\s*(-?(?:0x[0-9A-Fa-f]+|\d+))\(%0\)")
_VU_QW_OPERAND = re.compile(r'"r"\s*\(')


def _vu_qw_contact_regs(t):
    """Hidden VU0 register contract vf20..vf27 (track_collide_obb_terrain -> phys_solve_wall_contacts: the 8 box
    corners). Emulated with a host register file, else the wall solver reads 8 never-written contact points and
    the car bounces off every wall. Also math_euler_to_matrix (rows left in vf25..vf27) -> dyn_shadow_collect_quads,
    whose sqc2 vf24..vf27 stores those stale .y/.w lanes into the shadow quad buffer (memdiff #32; was a no-op that
    left uninitialized host stack there). Returns C code, or None if the block is not a pure vf20..vf27 hand-off."""
    ops = _VU_QW_LINE.findall(t)
    if not ops or any(not (20 <= int(r) <= 27) for _, r, _ in ops):
        return None
    m = _VU_QW_OPERAND.search(t)
    if not m:
        return None
    op = m.end() - 1
    cl = _matching_paren(t, op)
    if cl < 0:
        return None
    expr = t[op + 1:cl]
    body = ["{ extern f32 rr_vu0_vf[32][4]; u8 *rr_vq_ = (u8 *)(%s);" % expr]
    for k, r, off in ops:
        if k == "l":
            body.append(" __builtin_memcpy(rr_vu0_vf[%s], rr_vq_ + %s, 16);" % (r, off))
        else:
            body.append(" __builtin_memcpy(rr_vq_ + %s, rr_vu0_vf[%s], 16);" % (off, r))
    body.append(" }")
    return "".join(body)


def _vu_qw_filter(m):
    t = m.group(0)
    if not ("lqc2" in t or "sqc2" in t):
        return t
    emu = _vu_qw_contact_regs(t)
    return emu if emu is not None else ";"


# EE mul.s rounds toward zero, x86 to nearest: a sin/cos table index (s32)(16384/(2*pi) * angle) lands one entry
# higher natively whenever the exact product sits just below an integer (pi/4 -> 2047.99997 rounds up to 2048.0).
# Seen first in math_euler_to_matrix (car physics, fnoracle vs retail interpreter, memdiff #3). Use the bit-exact
# EE helpers from the host shim (tools/gen_host_shim.py) at every trig-table index site.
_EE_TRIG_INDEX = (
    ("ix = (s32)(k.f * rx);", "ix = ps2_cvt_w_s(ps2_mul_s(k.f, rx));"),
    ("iy = (s32)(k.f * ry);", "iy = ps2_cvt_w_s(ps2_mul_s(k.f, ry));"),
    ("iz = (s32)(k.f * rz);", "iz = ps2_cvt_w_s(ps2_mul_s(k.f, rz));"),
    ("s32 idx = (s32)(rad_to_idx * angle);", "s32 idx = ps2_cvt_w_s(ps2_mul_s(rad_to_idx, angle));"),
    ("idx = (u32)(angle_y * 2607.5945f);", "idx = (u32)ps2_cvt_w_s(ps2_mul_s(angle_y, 2607.5945f));"),
    ("idx = (u32)(angle_x * 2607.5945f);", "idx = (u32)ps2_cvt_w_s(ps2_mul_s(angle_x, 2607.5945f));"),
    ("f32 scaled_angle = u2f(0x4522f983) * angle;\n        s32 idx = (s32)scaled_angle;",
     "f32 scaled_angle = ps2_mul_s(u2f(0x4522f983), angle);\n        s32 idx = ps2_cvt_w_s(scaled_angle);"),
    ("s32 i1 = (s32)(c_k.f * phase);", "s32 i1 = ps2_cvt_w_s(ps2_mul_s(c_k.f, phase));"),
    ("s32 i2 = (s32)(c_k.f * (c_m.f * phase));", "s32 i2 = ps2_cvt_w_s(ps2_mul_s(c_k.f, ps2_mul_s(c_m.f, phase)));"),
)


def fix_ee_trig_index(text):
    for old, new in _EE_TRIG_INDEX:
        text = text.replace(old, new)
    return text


_EE_DIV_ZERO = (
    # hud_sprite_enqueue_tween: a tween of duration 0 (src+0x9c, e.g. hud_tach_trigger_tween at HUD init) makes the
    # EE inv_scale = 1/0 = +MAX and every (end - start) * inv_scale = 0 * MAX = 0; natively inf and NaN (memdiff #51)
    ("inv_scale = 1.0f / *(f32 *)(src + 0x9c);", "inv_scale = ps2_div_s(1.0f, *(f32 *)(src + 0x9c));"),
)


def fix_ee_div_zero(text):
    for old, new in _EE_DIV_ZERO:
        text = text.replace(old, new)
    return text


_MISSING_STORES = (
    # cam_director_init_players, mount-rig desc s2 (cam_rig_mount_create, 2 mounts): retail stores sw $zero,0xC4($sp)
    # = s2+0x54 = mount 1's rz Euler angle; the decomp folded it into pad54[] -> host read stale stack (memdiff #56).
    # s2+0x58/+0x5C -> rig+0x130/+0x134 = per-mount int index into the target's mount-point list (read by the update
    # callback 0x15A5F0 when target+0x1C & 0x1000000): retail never stores them (stale sp+0xC8/0xCC) but they were 0 in
    # all 244 cached PS2 dumps; the host's stale stack gave 0 (build-32) or 0xBF800000 (build-32-trace) -> seed 0.
    ("s2.f50 = 0;\n", "s2.f50 = 0;\n            s2.pad54[0] = 0;\n"
                      "            s2.pad54[1] = 0; s2.pad54[2] = 0; /* retail: stale stack, observed 0 */\n"),
)


def fix_missing_stores(text):
    """Stores the original makes that the decomp C dropped (struct padding that is in fact a field)."""
    for old, new in _MISSING_STORES:
        if old in text and "void cam_director_init_players(void)" in text:
            text = text.replace(old, new, 1)
    return text


def fix_div_by_zero(text):
    """R5900 divu/div by zero does not trap (LO=-1, HI=dividend); x86 raises #DE. Known decomp sites whose divisor can
    legitimately be 0 on a fresh save are rewritten to the PS2 result (HI = dividend)."""
    return text.replace("uVar15 = math_rand_next_a() % cnt;",
                        "{ u32 r_ = math_rand_next_a(); uVar15 = cnt ? r_ % cnt : r_; }")


def fix_null_low_reads(text):
    """PS2 loads through a NULL pointer read low kernel RAM (no fault); the host faults. Known decomp sites reachable
    with NULL are given a zeroed stand-in. gfx_plate_blit_string: an empty license-plate string (no profile loaded,
    e.g. the sandbox mod's direct boot skips the frontend) has no glyph node for '\\0' and the original reads
    NULL->info (+0x24) and that glyph's metrics; nothing is drawn for an empty string either way."""
    if "void gfx_plate_blit_string(const char *str," in text:
        text = text.replace("void gfx_plate_blit_string(const char *str,",
                            "static struct GlyphInfo rr_null_glyph_; /* host: NULL node stand-in */\n"
                            "void gfx_plate_blit_string(const char *str,", 1)
        text = text.replace("glyph = node ? node->info : NULL;", "glyph = node ? node->info : &rr_null_glyph_;")
    # frontend_screen_trophy_award (screen 0x708): the 0x80-byte message buffer at ctx+0xAEC is only allocated when
    # the screen is not re-entered from itself, and the exit path frees it and zeroes the pointer; a 0x708 -> 0x708
    # re-entry (several unlocks, e.g. "Congratulations ... unlocked" after leaving a race) then strcpy()s into and
    # draws from address 0 (EE low RAM on the PS2: the message box shows empty); the field can also hold a small stale
    # value (seen: a write to address 4). Any pointer below the arena gets a zeroed stand-in.
    if "void frontend_screen_trophy_award(void) {" in text:
        text = text.replace("void frontend_screen_trophy_award(void) {",
                            "static char rr_trophy_null_msg_[0x80]; /* host: EE address 0 stand-in */\n"
                            "#define RR_TROPHY_MSG(b) ((*(u32 *)((b) + 0xAEC) >= 0x100000u) ? *(char **)((b) + 0xAEC) "
                            ": (rr_trophy_null_msg_[0] = 0, rr_trophy_null_msg_))\n"
                            "void frontend_screen_trophy_award(void) {", 1)
        n = text.count("*(char **)(base + 0xAEC)")
        text = text.replace("*(char **)(base + 0xAEC)", "RR_TROPHY_MSG(base)")
        assert n >= 4, "frontend_screen_trophy_award: ctx+0xAEC uses changed"
        # (a NULL ui_string_get() source is handled by the strcpy/strcat wrap, src/game/overrides/ps2_low_ram_str.c)
    return text


_UNCACHED_SITES = (
    # (file marker, old, new): the payload cursor (gs_payload_cursor) is the EE uncached-accelerated alias
    # (`| 0x30000000`, kept as is so game RAM such as the quad-batch base D_001F1B80 matches the PS2); the 32-bit image
    # arena has no mirror mapping, so the sites that write through it use the physical address.
    ("void gs_quad_batch_emit_quad(", "u32 *buf = D_001F1B80;", "u32 *buf = (u32 *)((u32)D_001F1B80 & 0xCFFFFFFFu);"),
    ("void gs_quad_batch_end(", "u32 *hdr = D_001F1B80;", "u32 *hdr = (u32 *)((u32)D_001F1B80 & 0xCFFFFFFFu);"),
    ("void gs_quad_batch_push_state_", "(D_001F1B80 + (", "((u8 *)((u32)D_001F1B80 & 0xCFFFFFFFu) + ("),
    ("gfx_build_quad_batch_vif(", "buf = (u8 *)gs_payload_cursor();", "buf = (u8 *)(gs_payload_cursor() & 0xCFFFFFFFu);"),
)


def fix_uncached_payload(text):
    """Strip the EE uncached alias (0x30000000) where decomp code dereferences a gs_payload_cursor() pointer."""
    for marker, old, new in _UNCACHED_SITES:
        if marker in text and old in text:  # (the marker alone also matches callers' extern declarations)
            text = text.replace(old, new)
    return text


def prep(text, mode32=False):
    """Return the host-compilable version of one decomp source file.

    mode32: the target is a 32-bit process (PS2 pointers == native pointers, PS2 code addresses are made callable by
    trampolines in the executable arena): only register pins, raw PS2 asm and the libc heap need handling; none of
    the pointer-layout rewriting passes apply.
    """
    text = text.replace("\r\n", "\n")
    if mode32:
        text = fix_float_arg_order(text)
        text = fix_stack_address(text)
        text = fix_div_by_zero(text)
        text = fix_ee_trig_index(text)
        text = fix_ee_div_zero(text)
        text = fix_missing_stores(text)
        text = fix_null_low_reads(text)
        text = fix_uncached_payload(text)
        text = text.replace(
            '#define ARGS_HI0() __asm__ volatile("pcpyld $4,$0,$4\\n\\tpcpyld $5,$0,$5\\n\\tpcpyld $6,$0,$6" ::: "$4", "$5", "$6")',
            '#define ARGS_HI0() ((void)0)',
        )
        text = text.replace(
            'extern void strcpy(u64 dst, u32 src);',
            'extern void strcpy(u32 dst, u32 src);',
        )
        text = text.replace(
            'extern s64 text_locate_char(s32, void *, u32, s32, s8, f32 *, s32, f32 *, f32 *);',
            'extern s32 text_locate_char(s32, void *, u32, s32, s8, f32 *, s32, f32 *, f32 *);',
        )
        text = text.replace(
            'u32 val = *(u32 *)(*(u8 **)D_001EDB00 + 0x178);',
            'u32 val = *(u32 *)((u8 *)D_001EDB00 + 0x178);',
        )
        text = text.replace(
            'void cam_rig_fixed_update(StateData *state) {',
            'void cam_rig_fixed_update(f32 dt, StateData *state) { (void)dt;',
        )
        # newlib _malloc_trim_r calls libgcc's 64-bit helpers with 32-bit register values (sign-extended on the EE):
        # the host __udivdi3/__muldi3 take 64-bit stack arguments, so use the exact 32->64 bit equivalents
        text = text.replace(
            'extern s32 __muldi3(s32 val, s32 align); /* func_0011DDA0 */',
            'static inline s32 __muldi3_ee(s32 a, s32 b) { return (s32)((s64)a * (s64)b); }\n#define __muldi3 __muldi3_ee',
        )
        text = text.replace(
            'extern s32 __udivdi3(s32 val, s32 align); /* func_0011DE00 */',
            'static inline s32 __udivdi3_ee(s32 a, s32 b) { return (s32)((u64)(s64)a / (u64)(s64)b); }\n#define __udivdi3 __udivdi3_ee',
        )
        text = _MALLOC.sub("rr_arena_malloc(", text)
        text = _FREE.sub("rr_arena_free(", text)
        # logf (only math_init_log2_table, args in [1,2)): the newlib wrapper only adds errno/matherr for x<=0/NaN,
        # so route it to the bit-exact newlib core instead of the host libm (memdiff #80)
        text = _LOGF.sub("__ieee754_logf(", text)
        text = _EE_LIBM.sub(lambda m: "ee_" + m.group(1), text)
        text = _GLOBAL_REG.sub(
            lambda m: "static %s %s = (%s)0x001F16F0;" % (m.group(1), m.group(2), m.group(1))
            if (m.group(3) and '"$28"' in m.group(3))
            else "static %s %s;" % (m.group(1), m.group(2)),
            text,
        )
        text = _LOCAL_PIN.sub(lambda m: "%s %s" % (m.group(1), m.group(2)), text)
        text = _RAW_WORD.sub(";", text)
        # VU0 vf8 register emulated by a host global (only its stale w lane is ever observed)
        text = _VF8_READ.sub("    extern f32 rr_vu_vf8_w;\n    return rr_vu_vf8_w;", text)
        text = _VF8_WRITE.sub("    extern f32 rr_vu_vf8_w;\n    rr_vu_vf8_w = w; (void)x; (void)y; (void)z;", text)
        # VU0 quadword hand-offs (lqc2/sqc2): no VU0 state on the host, keep only the memory ordering
        text = _VU_QW_ASM.sub(_vu_qw_filter, text)
        text = strip_empty_asm(text)
        text = _MFC0.sub(lambda m: "%s = ps2_mfc0_count();" % m.group(2) if m.group(1) == "9" else "%s = 0;" % m.group(2), text)
        text = _QMFC2.sub(lambda m: "%s = 0;" % m.group(1), text)
        return _PIN.sub("", text)
    text = fix_fn_slot_derefs(text)
    text = fix_fn_stores(text)
    text = fix_fn_member_calls(text)
    text = fix_ptr_member_chains(text)
    text, _ = rewrite_struct_ptr_members(text)
    text = fix_cast_slot_index(text)
    text, macro_decls = ptr_slot_macros(text)
    text = fix_ptr_loads_stores(text)
    text = fix_ptr_globals(text, macro_decls)
    text = fix_ptrptr_locals(text)
    text = _MALLOC.sub("rr_arena_malloc(", text)
    text = _FREE.sub("rr_arena_free(", text)
    text = _GLOBAL_REG.sub(lambda m: "static %s %s;" % (m.group(1), m.group(2)), text)
    text = _LOCAL_PIN.sub(lambda m: "%s %s" % (m.group(1), m.group(2)), text)
    text = _RAW_WORD.sub(";", text)
    text = _MFC0.sub(lambda m: "%s = 0;" % m.group(1), text)
    text = _QMFC2.sub(lambda m: "%s = 0;" % m.group(1), text)
    return _PIN.sub("", text)
