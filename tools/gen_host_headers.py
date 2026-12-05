#!/usr/bin/env python3
"""Copy ps2-decomp/include/**/*.h to <out>/ with pointer-typed struct members rewritten to u32.

On the PS2 every pointer is 4 bytes; on a 64-bit host the struct layouts (and the _Static_assert
size/offset checks) break. rr_compat identity-maps the PS2 address space, so a 32-bit address stored
in a struct is a valid pointer after zero-extension: we keep the layout by declaring such members u32.
Code that dereferenced them as typed pointers must cast (`RR_P(T, x)`), which the compiler flags.

Rewritten (inside struct/union bodies only):
    T *name;            -> u32 name;
    T *name[N];         -> u32 name[N];
    R (*name)(args);    -> u32 name;
    FnPtrTypedef name;  -> u32 name;      (typedefs of function pointers found in the same tree)
"""
import os, re, sys

src, out = sys.argv[1], sys.argv[2]
files = []
for dp, _, fs in os.walk(src):
    for f in fs:
        if f.endswith(".h"):
            files.append(os.path.join(dp, f))

# pass 1: names of function-pointer typedefs  (typedef R (*Name)(...);)
fn_typedefs = set()
for p in files:
    t = open(p, newline="").read()
    for m in re.finditer(r"typedef\s+[^;{}]*?\(\s*\*\s*(\w+)\s*\)\s*\([^;]*\)\s*;", t):
        fn_typedefs.add(m.group(1))

ptr_field = re.compile(r"^(\s*)(?:const\s+|volatile\s+|struct\s+|union\s+|enum\s+|unsigned\s+|signed\s+)*[\w]+\s*(?:\*\s*)+(?:const\s+)?(\w+)((?:\[[^\]]*\])*)\s*;(.*)$")
fnptr_field = re.compile(r"^(\s*)[^;{}()]*?\(\s*\*\s*(\w+)\s*\)\s*\([^;]*\)\s*;(.*)$")
fn_typedef_field = re.compile(r"^(\s*)(%s)\s+(\w+)((?:\[[^\]]*\])*)\s*;(.*)$" % "|".join(sorted(fn_typedefs)) if fn_typedefs else r"^$a")

count = 0
for p in files:
    rel = os.path.relpath(p, src)
    t = open(p, newline="").read().replace("\r\n", "\n")
    lines = t.split("\n")
    depth = 0
    res = []
    for ln in lines:
        stripped = ln.strip()
        # Blanket "assumes 32-bit pointers" guards: the layout is kept 32-bit by this very rewrite.
        if re.match(r"_Static_assert\(\s*sizeof\(\s*(?:void|u8|u32)\s*\*\s*\)\s*==\s*4\b", stripped):
            res.append("/* host: pointer-size assert removed (members rewritten to u32) */")
            continue
        in_body = depth > 0
        new = ln
        if in_body and not stripped.startswith(("typedef", "extern", "static", "#", "//", "/*", "*")):
            m = fnptr_field.match(ln)
            if m:
                new = "%su32 %s;%s" % (m.group(1), m.group(2), m.group(3)); count += 1
            else:
                m = ptr_field.match(ln)
                if m:
                    new = "%su32 %s%s;%s" % (m.group(1), m.group(2), m.group(3), m.group(4)); count += 1
                else:
                    m = fn_typedef_field.match(ln)
                    if m:
                        new = "%su32 %s%s;%s" % (m.group(1), m.group(3), m.group(4), m.group(5)); count += 1
        res.append(new)
        # track brace depth on the original text without comments/strings (good enough for these headers)
        code = re.sub(r"/\*.*?\*/", "", ln)
        code = re.sub(r"//.*", "", code)
        depth += code.count("{") - code.count("}")
        if depth < 0:
            depth = 0
    dst = os.path.join(out, rel)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    open(dst, "w", newline="\n").write("\n".join(res))
print("gen_host_headers: %d files, %d members rewritten" % (len(files), count))
