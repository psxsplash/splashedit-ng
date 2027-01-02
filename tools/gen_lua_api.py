#!/usr/bin/env python3
"""Regenerates src/editor/lua_api.inc, the Lua API table the script editor
completes and documents from, and src/editor/psxsplash.d.lua, the same rows
as a lua-language-server definitions file for external editors (VS Code).

Names come from LuaAPI::RegisterAll in psxsplash's src/luaapi/luaapi.cpp and the functions
it calls in the files next to it (what the engine really registers). Signatures and docs
come from the comments above each function in src/luaapi/luaapi.hh and from psxsplash-docs'
lua/api-reference.md and lua/events.md when those are found. The names of FixedPoint's
members come from psyqo-lua's src/lua.cpp (the nugget submodule of psxsplash by default).
The hand-kept tables (path_api.inc, strings_api.inc, scene_names_api.inc: the exporter's, not
psxsplash's) are read back and go into psxsplash.d.lua only, after the rest.
The types in psxsplash.d.lua come from lua_types.txt, kept by hand from
psxsplash's src/luaapi/: a function without a line there, or a
line without a function, stops this script.

    python3 tools/gen_lua_api.py --psxsplash ../psxsplash [--docs ../psxsplash-docs]
        [--psyqo-lua DIR] [-o lua_api.inc] [--defs-out psxsplash.d.lua] [--hand-kept INC ...]
"""

import argparse
import glob
import os
import re
import subprocess
import sys
import textwrap

# psxlua's linit.c opens base, coroutine, table, string, bit32 and debug.
# No math, io or os on the PS1: PSXMath stands in for math.
STDLIB = [
    ("", "assert", "assert(v [, message])", "Raises an error if v is false or nil; otherwise returns all its arguments."),
    ("", "error", "error(message [, level])", "Raises an error with message."),
    ("", "getmetatable", "getmetatable(object)", "Returns the metatable of object, or nil."),
    ("", "ipairs", "ipairs(t)", "Iterates t[1], t[2], ... up to the first nil."),
    ("", "next", "next(table [, index])", "Returns the next key and value of table after index."),
    ("", "pairs", "pairs(t)", "Iterates every key and value of t."),
    ("", "pcall", "pcall(f, ...)", "Calls f in protected mode: returns true and its results, or false and the error."),
    ("", "print", "print(...)", "Prints its arguments to the console (TTY)."),
    ("", "rawequal", "rawequal(a, b)", "Compares a and b without calling __eq."),
    ("", "rawget", "rawget(t, k)", "Gets t[k] without calling __index."),
    ("", "rawlen", "rawlen(v)", "Length of a table or string without calling __len."),
    ("", "rawset", "rawset(t, k, v)", "Sets t[k] = v without calling __newindex."),
    ("", "select", "select(n, ...)", "Returns the arguments after the n-th, or their count when n is '#'."),
    ("", "setmetatable", "setmetatable(t, mt)", "Sets the metatable of t and returns t."),
    ("", "tonumber", "tonumber(e [, base])", "Converts e to a number, or nil."),
    ("", "tostring", "tostring(v)", "Converts v to a string."),
    ("", "type", "type(v)", "The type of v as a string: \"nil\", \"number\", \"string\", \"table\", ..."),
    ("", "xpcall", "xpcall(f, handler, ...)", "Calls f in protected mode with handler as the message handler."),
    ("", "collectgarbage", "collectgarbage([opt [, arg]])", "Controls the garbage collector: \"collect\", \"count\", \"step\", ..."),
    ("", "unpack", "unpack(t [, i [, j]])", "Returns t[i], ..., t[j]. Lua 5.2 keeps it as table.unpack too."),
    ("string", "byte", "string.byte(s [, i [, j]])", "Byte values of s[i..j]."),
    ("string", "char", "string.char(...)", "A string from byte values."),
    ("string", "find", "string.find(s, pattern [, init [, plain]])", "Start and end of the first match of pattern in s, or nil."),
    ("string", "format", "string.format(fmt, ...)", "Formats its arguments like C's printf. Numbers are 32-bit integers on the PS1."),
    ("string", "gmatch", "string.gmatch(s, pattern)", "Iterator over the matches of pattern in s."),
    ("string", "gsub", "string.gsub(s, pattern, repl [, n])", "Copy of s with matches of pattern replaced, and the count."),
    ("string", "len", "string.len(s)", "Length of s."),
    ("string", "lower", "string.lower(s)", "s in lower case."),
    ("string", "match", "string.match(s, pattern [, init])", "Captures of the first match of pattern in s."),
    ("string", "rep", "string.rep(s, n [, sep])", "s repeated n times."),
    ("string", "reverse", "string.reverse(s)", "s reversed."),
    ("string", "sub", "string.sub(s, i [, j])", "Substring of s from i to j."),
    ("string", "upper", "string.upper(s)", "s in upper case."),
    ("table", "concat", "table.concat(t [, sep [, i [, j]]])", "Joins the strings t[i..j] with sep."),
    ("table", "insert", "table.insert(t, [pos,] value)", "Inserts value at pos (default: the end)."),
    ("table", "pack", "table.pack(...)", "A table of the arguments with n set to their count."),
    ("table", "remove", "table.remove(t [, pos])", "Removes and returns t[pos] (default: the last element)."),
    ("table", "sort", "table.sort(t [, comp])", "Sorts t in place."),
    ("table", "unpack", "table.unpack(t [, i [, j]])", "Returns t[i], ..., t[j]."),
    ("coroutine", "create", "coroutine.create(f)", "A new coroutine running f."),
    ("coroutine", "resume", "coroutine.resume(co, ...)", "Starts or continues co."),
    ("coroutine", "running", "coroutine.running()", "The running coroutine and whether it is the main one."),
    ("coroutine", "status", "coroutine.status(co)", "\"running\", \"suspended\", \"normal\" or \"dead\"."),
    ("coroutine", "wrap", "coroutine.wrap(f)", "A function that resumes a new coroutine running f."),
    ("coroutine", "yield", "coroutine.yield(...)", "Suspends the running coroutine."),
    ("bit32", "band", "bit32.band(...)", "Bitwise and."),
    ("bit32", "bor", "bit32.bor(...)", "Bitwise or."),
    ("bit32", "bxor", "bit32.bxor(...)", "Bitwise exclusive or."),
    ("bit32", "bnot", "bit32.bnot(x)", "Bitwise not."),
    ("bit32", "btest", "bit32.btest(...)", "True if the bitwise and of the arguments is not zero."),
    ("bit32", "lshift", "bit32.lshift(x, n)", "x shifted left by n bits."),
    ("bit32", "rshift", "bit32.rshift(x, n)", "x shifted right by n bits (logical)."),
    ("bit32", "arshift", "bit32.arshift(x, n)", "x shifted right by n bits (arithmetic)."),
    ("bit32", "extract", "bit32.extract(x, field [, width])", "Bits field..field+width-1 of x."),
    ("bit32", "replace", "bit32.replace(x, v, field [, width])", "x with bits field..field+width-1 replaced by v."),
    ("bit32", "lrotate", "bit32.lrotate(x, n)", "x rotated left by n bits."),
    ("bit32", "rrotate", "bit32.rrotate(x, n)", "x rotated right by n bits."),
]
STDLIB_TABLES = ["string", "table", "coroutine", "bit32", "debug"]

# Callbacks whose arguments events.md gets wrong, as psxsplash calls them:
# {name: (arguments, sentence added to the doc)}. A Trigger component's
# script gets the trigger box's index (Lua::OnTriggerEnterScript and
# OnTriggerExitScript in src/lua/lua.cpp push triggerIndex).
EVENT_ARGS = {
    "onTriggerEnter": ("index", "index is the trigger box's number, from 0. Goes in the script set on a Trigger component."),
    "onTriggerExit": ("index", "index is the trigger box's number, from 0. Goes in the script set on a Trigger component."),
    # SceneManager dispatches every player's buttons and passes the player (1..8) third.
    # psxsplash-docs' events.md says so for onButtonPress already, not for onButtonRelease.
    "onButtonRelease": ("self, button, player", "player is who let go, 1 to 8 (as in Input.IsHeld)."),
}

# Callbacks events.md lists only to say psxsplash never calls them: not offered.
NEVER_CALLED = {"onDestroy"}


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def function_body(src, header_re):
    m = re.search(header_re, src)
    if not m:
        sys.exit("gen_lua_api: %s not found" % header_re)
    i = src.index("{", m.end() - 1)
    depth = 0
    for j in range(i, len(src)):
        if src[j] == "{":
            depth += 1
        elif src[j] == "}":
            depth -= 1
            if depth == 0:
                return src[i:j]
    sys.exit("gen_lua_api: unbalanced braces after %s" % header_re)


def registrations(cpp):
    """[(table, name, kind, cfunc)] in registration order."""
    body = function_body(cpp, r"void LuaAPI::RegisterAll\(")
    # A namespace with a file of its own registers itself: Register<Name>(L) ends in a setGlobal.
    def inline(m):
        helper = function_body(cpp, r"void LuaAPI::%s\(" % m.group(1)).lstrip("{")
        return helper if "L.setGlobal(" in helper else m.group(0)
    body = re.sub(r"^ *(Register\w+)\(L\);", inline, body, flags=re.M)
    out = []
    stack = []  # one list of (name, kind, cfunc) per open table
    pending = None  # what the last push left on the stack: ("func", cfunc) or ("value", None)
    table = None  # in a table that Add(L, ...) registers right after it: "Function" or "Constant"
    init = []  # names of a static {"Name", value} table, taken into the open table by a loop over it
    for line in body.splitlines():
        line = line.split("//")[0].strip()
        if not line:
            continue
        m = re.match(r"static const (Function|Constant) \w+\[\] = \{$", line)
        if m:
            table = m.group(1)
            continue
        m = re.match(r'\{"(\w+)",\s*(.+)\},$', line) if table else None
        if m and stack:
            stack[-1].append((m.group(1), "function", m.group(2)) if table == "Function" else (m.group(1), "constant", None))
            continue
        if line == "};":
            table = None
        entries = re.findall(r'\{"(\w+)",\s*[\w:]+\}', line)
        if entries:
            init.extend(entries)
            continue
        m = re.match(r"L\.setField\(-2,\s*\w+\.name\);", line)
        if m and stack:
            stack[-1].extend((n, "constant", None) for n in init)
            init = []
            pending = None
            continue
        m = re.match(r"L\.push\((\w+)\);", line)
        if m:
            pending = ("function", m.group(1))
            continue
        if re.match(r"L\.push(Number|Boolean|String)?\(", line):
            pending = ("constant", None)
            continue
        if line.startswith("L.newTable()"):
            stack.append([])
            continue
        m = re.match(r"(\w+)\(L\);", line)
        if m and stack:
            # A helper that fills the open table, e.g. RegisterInputConstants.
            helper = function_body(cpp, r"void LuaAPI::%s\(" % m.group(1))
            for name in (re.findall(r'\{"(\w+)",\s*[\w:]+(?:<lua_Number>\([\w:]+\))?\}', helper) +
                         re.findall(r'L\.setField\(-2,\s*"(\w+)"\)', helper)):
                stack[-1].append((name, "constant", None))
            continue
        m = re.match(r'L\.setField\(-2,\s*"(\w+)"\);', line)
        if m and stack:
            kind, cfunc = pending if pending else ("constant", None)
            stack[-1].append((m.group(1), kind, cfunc))
            pending = None
            continue
        m = re.match(r'L\.setGlobal\("(\w+)"\);', line)
        if m:
            fields = stack.pop() if stack else []
            out.append((m.group(1), "", "table", None))
            for name, kind, cfunc in fields:
                out.append((m.group(1), name, kind, cfunc))
    return out


def header_comments(hh):
    """cfunc -> list of comment lines directly above its declaration."""
    out = {}
    lines = hh.splitlines()
    for i, line in enumerate(lines):
        m = re.match(r"\s*static int (\w+)\(lua_State", line)
        if not m:
            continue
        comments = []
        j = i - 1
        while j >= 0 and lines[j].strip().startswith("//"):
            text = lines[j].strip()[2:].strip()
            if text and not text.startswith("==="):
                comments.insert(0, text)
            j -= 1
        out[m.group(1)] = comments
    return out


def clean_md(s):
    s = re.sub(r"\*\*(.+?)\*\*", r"\1", s)
    s = re.sub(r"`([^`]*)`", r"\1", s)
    s = re.sub(r"\[([^\]]+)\]\([^)]*\)", r"\1", s)
    return " ".join(s.split())


def docs_entries(md, pattern):
    """{(table, name): (signature, doc, comment)} from ```lua blocks of bare
    signatures. The paragraph after a block is the doc of its function; after a
    block of several functions it is nobody's, and each has only the comment on
    its own line."""
    out = {}
    lines = md.splitlines()
    i = 0
    while i < len(lines):
        if lines[i].strip() != "```lua":
            i += 1
            continue
        j = i + 1
        block = []
        while j < len(lines) and lines[j].strip() != "```":
            block.append(lines[j].strip())
            j += 1
        sigs = [m for m in (re.match(pattern, b) for b in block if b) if m]
        i = j + 1
        if not sigs or len(sigs) != len([b for b in block if b]):
            continue
        prose = []
        k = i
        while k < len(lines) and not lines[k].strip():
            k += 1
        while k < len(lines) and lines[k].strip() and not lines[k].startswith(("```", "#", "!!!", "|", "---")):
            prose.append(lines[k].strip())
            k += 1
        # A setter and its getter count as one.
        alone = len({(m.group("table"), re.sub(r"^(Set|Get|Is)(?=[A-Z])", "", m.group("name"))) for m in sigs}) == 1
        doc = clean_md(" ".join(prose)) if alone else ""
        for m in sigs:
            key = (m.group("table") or "", m.group("name"))
            sig, _, comment = m.group(0).partition("--")
            sig = sig.strip()
            if sig.startswith("function "):
                sig = sig[len("function "):]
            out.setdefault(key, (sig, doc, clean_md(comment)))
    return out


def event_entries(md):
    """{("", name): (signature, doc)} from events.md's stub definitions:
    function onX(args) followed by -- comment lines up to end."""
    out = {}
    lines = md.splitlines()
    for i, line in enumerate(lines):
        m = re.match(r"function (on\w+)\((.*)\)\s*$", line.strip())
        if not m:
            continue
        doc = []
        for body in lines[i + 1:]:
            b = body.strip()
            if not b.startswith("--"):
                break
            doc.append(b[2:].strip())
        out.setdefault(("", m.group(1)), ("%s(%s)" % (m.group(1), m.group(2)), clean_md(" ".join(doc))))
    return out


# Docs prose may carry typographic punctuation; the .d.lua stays ASCII.
ASCII_FOR = {
    "—": "-", "–": "-", "‘": "'", "’": "'", "“": '"',
    "”": '"', "…": "...", " ": " ", "×": "x", "→": "->",
}


def ascii_text(s):
    s = "".join(ASCII_FOR.get(c, c) for c in s)
    bad = sorted({c for c in s if ord(c) > 127})
    if bad:
        sys.exit("gen_lua_api: no ASCII spelling for %s" % ", ".join("U+%04X" % ord(c) for c in bad))
    return s


def split_top(s, sep):
    """s split at sep outside (), {}, [] and <>, each piece stripped."""
    out, depth, cur = [], 0, ""
    for c in s:
        if c in "({[<":
            depth += 1
        elif c in ")}]>":
            depth -= 1
        if c == sep and depth == 0:
            out.append(cur.strip())
            cur = ""
        else:
            cur += c
    if cur.strip() or out:
        out.append(cur.strip())
    return out


def typed_call(text, where):
    """([(name, optional, type)], [(name, type)]) of "(a: T, b?: U): R, n: S"."""
    depth = 0
    for end, c in enumerate(text):
        depth += c in "({[<"
        depth -= c in ")}]>"
        if depth == 0:
            break
    if not text.startswith("(") or depth:
        sys.exit("gen_lua_api: %s: not a (name: type, ...) list" % where)
    params = []
    for p in split_top(text[1:end], ","):
        m = re.match(r"(\w+|\.\.\.)(\?)?: *(.+)$", p)
        if not m:
            sys.exit("gen_lua_api: %s: parameter '%s' has no type" % (where, p))
        params.append((m.group(1), bool(m.group(2)), m.group(3)))
    rest = text[end + 1:].strip()
    returns = []
    if rest:
        if not rest.startswith(":"):
            sys.exit("gen_lua_api: %s: '%s' after the parameters" % (where, rest))
        for r in split_top(rest[1:].strip(), ","):
            m = re.match(r"(\w+|\.\.\.): *(.+)$", r)
            returns.append((m.group(1), m.group(2)) if m else ("", r))
    return params, returns


def read_types(path):
    """(classes, aliases, functions) of lua_types.txt; the file's head says how it is written.
    A class is (name, base, fields, operators)."""
    classes, aliases, functions = [], [], {}
    last = None
    for n, raw in enumerate(read(path).splitlines(), 1):
        where = "%s:%d" % (os.path.basename(path), n)
        line = re.match(r'(?:"[^"]*"|[^"#])*', raw).group(0).rstrip()
        if not line:
            continue
        if line.startswith("  |"):
            if last is None:
                sys.exit("gen_lua_api: %s: a call form without a function above it" % where)
            functions[last].append(typed_call(line[3:].strip(), where))
            continue
        last = None
        m = re.match(r"alias (\w+) = (.+)$", line)
        if m:
            aliases.append((m.group(1), m.group(2)))
            continue
        m = re.match(r"class (\w+)(?:: (\w+))? \{(.*)\}$", line)
        if m:
            fields = []
            for p in split_top(m.group(3), ","):
                fm = re.match(r"(\w+|\[\w+\])(\?)?: *(.+)$", p)
                if not fm:
                    sys.exit("gen_lua_api: %s: field '%s' has no type" % (where, p))
                fields.append((fm.group(1) + (fm.group(2) or ""), fm.group(3)))
            classes.append((m.group(1), m.group(2), fields, []))
            continue
        m = re.match(r"operator (\w+) (.+)$", line)
        if m:
            of = [c for c in classes if c[0] == m.group(1)]
            if not of:
                sys.exit("gen_lua_api: %s: no class %s above this operator" % (where, m.group(1)))
            of[0][3].append(m.group(2))
            continue
        m = re.match(r"([\w.]+)(\(.*)$", line)
        if not m or m.group(1) in functions:
            sys.exit("gen_lua_api: %s: %s" % (where, "a second entry for " + m.group(1) if m else "cannot read this line"))
        last = m.group(1)
        functions[last] = [typed_call(m.group(2), where)]
    known = {"any", "nil", "boolean", "string", "number", "integer", "table", "function", "fun"} | {c[0] for c in classes} | {a for a, _ in aliases}
    known |= {f.split(".")[0] for f in functions if "." in f}  # the API tables
    used = [(n, t) for n, t in aliases] + [(n, b) for n, b, _, _ in classes if b]
    used += [(n, t) for n, _, fields, _ in classes for name, t in fields] + [(n, o.partition("(")[2].partition(")")[0]) for n, _, _, ops in classes for o in ops]
    used += [(n, name[1:-1]) for n, _, fields, _ in classes for name, _ in fields if name.startswith("[") and not name[1:-1].isdigit()]
    used += [(n, t) for n, calls in functions.items() for ps, rs in calls for t in [p[2] for p in ps] + [r[1] for r in rs]]
    bad = sorted({"%s (%s)" % (w, n) for n, t in used for w in type_names(t)} - {"%s (%s)" % (w, n) for n, _ in used for w in known})
    if bad:
        sys.exit("gen_lua_api: lua_types.txt uses types it does not declare: " + ", ".join(bad))
    return classes, aliases, functions


def type_names(t):
    """The names in a type, without its string literals and the argument names of fun(...)."""
    return re.findall(r"[A-Za-z_]\w*", re.sub(r"\w+\??:", "", re.sub(r'"[^"]*"', "", t)))


def doc_lines(text, width=96):
    return ["--- " + l for l in textwrap.wrap(text, width, break_long_words=False, break_on_hyphens=False)]


def function_stub(qualified, sig, doc, calls):
    out = doc_lines(doc)
    if out:
        out.append("---")
    out.append("--- `%s`" % sig)
    params, returns = calls[0]
    for name, opt, type_ in params:
        out.append("---@param %s%s %s" % (name, "?" if opt else "", type_))
    for ps, rs in calls[1:]:
        fun = "---@overload fun(%s)" % ", ".join("%s%s: %s" % (n, "?" if o else "", t) for n, o, t in ps)
        out.append(fun + (": " + ", ".join(t for _, t in rs) if rs else ""))
    for name, type_ in returns:
        out.append("---@return %s%s" % (type_, " " + name if name else ""))
    out.append("function %s(%s) end" % (qualified, ", ".join(n for n, _, _ in params)))
    return out


def write_defs(path, rows, rev, types):
    """psxsplash.d.lua: the psxsplash rows of lua_api.inc, then the hand-kept
    rows, as lua-language-server annotations. The Lua standard library is left
    to lua-ls's own copy.
    Callbacks are plain function stubs: measured with lua-ls 3.19, a script's
    own function onCreate(self) then gives no redefinition diagnostic."""
    classes, aliases, functions = types
    order, tables = [], {}
    for table, name, kind, sig, doc in rows:
        if table in STDLIB_TABLES or (table == "" and kind != "Callback"):
            continue
        if table not in tables:
            order.append(table)
            tables[table] = []
        if kind != "Table":
            tables[table].append((name, kind, sig, doc))
    out = [
        "---@meta psxsplash",
        "",
        "-- Generated by tools/gen_lua_api.py from psxsplash %s. Do not edit." % rev,
        "-- lua-language-server definitions of the psxsplash Lua API (psxlua is Lua 5.2).",
        "",
    ]
    names = {(t + "." if t else "") + n for t, members in tables.items() for n, k, _, _ in members if k in ("Function", "Callback")}
    untyped, unknown = sorted(names - set(functions)), sorted(set(functions) - names)
    if untyped or unknown:
        sys.exit("gen_lua_api: lua_types.txt %s" % "; ".join(
            text + ", ".join(l) for text, l in (("has no line for ", untyped), ("names what is not in the API: ", unknown)) if l))
    out += ["---@alias %s %s" % a for a in aliases] + [""]
    for name, base, fields, operators in classes:
        if name in tables:
            continue
        out.append("---@class %s%s" % (name, ": " + base if base else ""))
        out += ["---@field %s %s" % f for f in fields] + ["---@operator " + o for o in operators]
        out.append("")
    for table in order:
        members = tables[table]
        if table == "":
            out += ["-- Event callbacks: define these in a script and the engine calls them.", ""]
            for name, kind, sig, doc in members:
                out += function_stub(name, sig, doc, functions[name]) + [""]
            continue
        out.append("---@class %s" % table + "".join(": " + c[1] for c in classes if c[0] == table and c[1]))
        for name, kind, sig, doc in members:
            if kind == "Constant":
                out.append("---@field %s integer%s" % (name, (" # " + doc) if doc else ""))
        out += ["---@field %s %s" % f for c in classes if c[0] == table for f in c[2]]
        out += ["%s = {}" % table, ""]
        for name, kind, sig, doc in members:
            if kind == "Function":
                out += function_stub(table + "." + name, sig, doc, functions[table + "." + name]) + [""]
    text = ascii_text("\n".join(out).rstrip("\n") + "\n")
    with open(path, "w", encoding="ascii", newline="\n") as f:
        f.write(text)


# What scripts call on a FixedPoint, for the names psyqo-lua registers.
FIXEDPOINT = {
    "new": ("FixedPoint.new(integer [, fraction])", "Creates a fixed-point value. The fraction is in 1/4096ths."),
    "newFromRaw": ("FixedPoint.newFromRaw(raw_value)", "The value whose raw number, in 1/4096ths, is raw_value."),
    "raw": ("FixedPoint.raw(self)", "The value in 1/4096ths, a whole number. Also fp:raw()."),
    "toNumber": ("FixedPoint.toNumber(self)", "The nearest whole number. Also fp:toNumber()."),
}


def fixedpoint_entries(cpp):
    """{("FixedPoint", name): (signature, doc)} for the functions
    Lua::setupFixedPointMetatable in psyqo-lua's src/lua.cpp registers,
    metamethods left out. Their signatures and docs are FIXEDPOINT's; a name on
    one side only stops this script."""
    m = re.search(r"void psyqo::Lua::setupFixedPointMetatable\(\) \{\n(.*?)\n\}", cpp, re.S)
    names = [n for n in re.findall(r'setField\(1, "(\w+)"\)', m.group(1)) if not n.startswith("__")] if m else []
    if set(names) != set(FIXEDPOINT):
        sys.exit("gen_lua_api: psyqo-lua registers FixedPoint's %s, FIXEDPOINT here has %s" % (sorted(names), sorted(FIXEDPOINT)))
    return {("FixedPoint", n): FIXEDPOINT[n] for n in names}


INC_STR = r'"((?:[^"\\]|\\.)*)"'
INC_ROW = re.compile(r'^\{%s, %s, ApiKind::(\w+), %s, %s\},$' % (INC_STR, INC_STR, INC_STR, INC_STR), re.M)


def inc_rows(path):
    """The {table, name, kind, signature, doc} rows of a hand-kept .inc, in order."""
    text = read(path)
    rows = INC_ROW.findall(text)
    if len(rows) != sum(l.startswith("{") for l in text.splitlines()):
        sys.exit("gen_lua_api: %s has a row this script cannot read" % path)
    unescape = lambda s: re.sub(r"\\(.)", r"\1", s)
    return [(unescape(t), unescape(n), k, unescape(sig), unescape(doc)) for t, n, k, sig, doc in rows]


def c_str(s):
    s = s.replace("\\", "\\\\").replace('"', '\\"')
    return '"%s"' % s


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser()
    ap.add_argument("--psxsplash", default=os.path.join(here, "..", "..", "psxsplash"))
    ap.add_argument("--docs", default=os.path.join(here, "..", "..", "psxsplash-docs"))
    ap.add_argument("--psyqo-lua", default=None,
                    help="psyqo-lua checkout (default: the psxsplash nugget submodule's)")
    ap.add_argument("-o", "--out", default=os.path.join(here, "..", "src", "editor", "lua_api.inc"))
    ap.add_argument("--defs-out", default=os.path.join(here, "..", "src", "editor", "psxsplash.d.lua"),
                    help="lua-language-server definitions written from the same rows")
    ap.add_argument("--hand-kept", nargs="*",
                    default=[os.path.join(here, "..", "src", "editor", f) for f in ("path_api.inc", "strings_api.inc", "scene_names_api.inc")],
                    help="hand-kept .inc tables added to the definitions only")
    ap.add_argument("--types", default=os.path.join(here, "lua_types.txt"), help="the type of every argument and result")
    a = ap.parse_args()

    types = read_types(a.types)
    cpp = "\n".join(read(f) for f in sorted(glob.glob(os.path.join(a.psxsplash, "src", "luaapi", "*.cpp"))))
    hh = read(os.path.join(a.psxsplash, "src", "luaapi", "luaapi.hh"))
    regs = registrations(cpp)
    comments = header_comments(hh)

    docs = {}
    events = {}
    ref = os.path.join(a.docs, "docs", "lua", "api-reference.md")
    if os.path.exists(ref):
        docs = docs_entries(read(ref), r"(?P<table>[A-Z]\w*)\.(?P<name>\w+)\(.*\)(\s*--.*)?$")
    ev = os.path.join(a.docs, "docs", "lua", "events.md")
    if os.path.exists(ev):
        events = event_entries(read(ev))
    fixed = {}
    psyqo_lua = a.psyqo_lua or os.path.join(a.psxsplash, "third_party", "nugget", "psyqo-lua")
    fp = os.path.join(psyqo_lua, "src", "lua.cpp")
    if os.path.exists(fp):
        fixed = fixedpoint_entries(read(fp))
    else:
        print("gen_lua_api: no %s, FixedPoint gets only what the docs list" % fp, file=sys.stderr)

    hand = [row for inc in a.hand_kept for row in inc_rows(inc)]
    rows = []
    tables = {row[0] for row in hand if row[0]}  # not from the docs a second time
    for table, name, kind, cfunc in regs:
        if kind == "table":
            tables.add(table)
            rows.append((table, "", "Table", table, "psxsplash API table."))
            continue
        sig, doc = "", ""
        lines = comments.get(cfunc, []) if cfunc else []
        if lines and lines[0].startswith(table + "." + name):
            sig, lines = lines[0], lines[1:]
        elif lines and re.match(r"\w+\.%s\(" % name, lines[0]):
            lines = lines[1:]  # the signature under another name (Math.Clamp)
        hdoc = " ".join(lines)
        dsig, ddoc, dcomment = docs.get((table, name), ("", "", ""))
        if not sig:
            # Unknown arguments: "(...)", not "()" which would read as none.
            sig = dsig or (table + "." + name + ("(...)" if kind == "function" else ""))
        doc = ddoc or hdoc
        if not doc:
            # A comment that only says what comes back belongs to the signature.
            m = re.match(r"->\s*(.+)$", dcomment)
            if not m:
                doc = dcomment
            elif "->" not in sig:
                sig += " " + m.group(0)
        rows.append((table, name, "Function" if kind == "function" else "Constant", sig, doc))
    # Documented tables the engine gets from elsewhere (FixedPoint is psyqo-lua's).
    # psyqo-lua's own signature wins, the docs' prose wins.
    for (table, name), (sig, doc, comment) in sorted(docs.items()):
        if table in tables:
            continue
        if not any(r[0] == table and r[1] == "" for r in rows):
            rows.append((table, "", "Table", table, "psxsplash API table."))
        csig, cdoc = fixed.get((table, name), ("", ""))
        rows.append((table, name, "Function", csig or sig, doc or cdoc or comment))
    for (table, name), (sig, doc) in fixed.items():
        if (table, name) in docs:
            continue
        if not any(r[0] == table and r[1] == "" for r in rows):
            rows.append((table, "", "Table", table, "psxsplash API table."))
        rows.append((table, name, "Function", sig, doc))
    for (_, name), (sig, doc) in sorted(events.items()):
        if name in NEVER_CALLED:
            continue
        if name in EVENT_ARGS:
            args, more = EVENT_ARGS[name]
            sig = "%s(%s)" % (name, args)
            doc = (doc + " " + more).strip()
        rows.append(("", name, "Callback", "function " + sig, doc))
    for table in STDLIB_TABLES:
        rows.append((table, "", "Table", table, "Lua standard library."))
    for table, name, sig, doc in STDLIB:
        rows.append((table, name, "Function", sig, doc))

    try:
        rev = subprocess.run(["git", "-C", a.psxsplash, "log", "-1", "--format=%h %cs"],
                             capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        rev = "unknown"
    write_defs(a.defs_out, rows + hand, rev, types)
    with open(a.out, "w", encoding="utf-8", newline="\n") as f:
        f.write("// Generated by tools/gen_lua_api.py from psxsplash %s. Do not edit.\n" % rev)
        f.write("// {table, name, kind, signature, doc}; name is empty for the table itself.\n")
        for table, name, kind, sig, doc in rows:
            f.write("{%s, %s, ApiKind::%s, %s, %s},\n" % (c_str(table), c_str(name), kind, c_str(sig), c_str(doc)))
    print("gen_lua_api: %d symbols -> %s, %s" % (len(rows), os.path.relpath(a.out), os.path.relpath(a.defs_out)))


if __name__ == "__main__":
    main()
