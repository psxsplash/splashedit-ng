#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <stdexcept>
#include <system_error>
#include <unordered_map>

#include "editor/lua_editor.hh"
#include "editor/lua_editor/internal.hh"
#include "luacompile.hh"

namespace editor::lua {

using namespace detail;

// --- Tokenizer --------------------------------------------------------------

// `[`, `=`*, `[` at i: the level (count of =), else -1.
static int longOpen(const std::string& s, size_t i) {
    if (i >= s.size() || s[i] != '[') return -1;
    size_t j = i + 1;
    while (j < s.size() && s[j] == '=') ++j;
    return j < s.size() && s[j] == '[' ? (int)(j - i - 1) : -1;
}

// End of `]`, `=`*level, `]` at or after i, or npos.
static size_t longClose(const std::string& s, size_t i, int level) {
    std::string close = "]" + std::string(level, '=') + "]";
    size_t at = s.find(close, i);
    return at == std::string::npos ? at : at + close.size();
}

std::vector<Token> tokenizeLine(const std::string& s, int* longLevel, bool* longComment) {
    std::vector<Token> raw;
    size_t i = 0, n = s.size();
    if (*longLevel >= 0) {
        size_t end = longClose(s, 0, *longLevel);
        Tok k = *longComment ? Tok::Comment : Tok::String;
        if (end == std::string::npos) {
            if (n) raw.push_back({0, (int)n, k});
            return raw;
        }
        raw.push_back({0, (int)end, k});
        i = end;
        *longLevel = -1;
    }
    while (i < n) {
        char c = s[i];
        size_t start = i;
        if (isSpace(c)) {
            ++i;
            continue;
        }
        if (c == '-' && i + 1 < n && s[i + 1] == '-') {
            int level = longOpen(s, i + 2);
            if (level >= 0) {
                size_t end = longClose(s, i + 4 + level, level);
                if (end == std::string::npos) {
                    *longLevel = level;
                    *longComment = true;
                    end = n;
                }
                raw.push_back({(int)start, (int)(end - start), Tok::Comment});
                i = end;
            } else {
                raw.push_back({(int)start, (int)(n - start), Tok::Comment});
                i = n;
            }
            continue;
        }
        if (int level = longOpen(s, i); level >= 0) {
            size_t end = longClose(s, i + 2 + level, level);
            if (end == std::string::npos) {
                *longLevel = level;
                *longComment = false;
                end = n;
            }
            raw.push_back({(int)start, (int)(end - start), Tok::String});
            i = end;
            continue;
        }
        if (c == '"' || c == '\'') {
            ++i;
            bool closed = false;
            while (i < n) {
                if (s[i] == '\\')
                    i += 2;
                else if (s[i++] == c) {
                    closed = true;
                    break;
                }
            }
            i = std::min(i, n);
            raw.push_back({(int)start, (int)(i - start), closed ? Tok::String : Tok::Error});
            continue;
        }
        if (std::isdigit((unsigned char)c) || (c == '.' && i + 1 < n && std::isdigit((unsigned char)s[i + 1]))) {
            if (c == '0' && i + 1 < n && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
                i += 2;
                while (i < n && (std::isxdigit((unsigned char)s[i]) || s[i] == '.')) ++i;
            } else {
                while (i < n && (std::isdigit((unsigned char)s[i]) || s[i] == '.')) ++i;
                if (i < n && (s[i] == 'e' || s[i] == 'E')) {
                    ++i;
                    if (i < n && (s[i] == '+' || s[i] == '-')) ++i;
                    while (i < n && std::isdigit((unsigned char)s[i])) ++i;
                }
            }
            raw.push_back({(int)start, (int)(i - start), Tok::Number});
            continue;
        }
        if (isIdentStart(c) || ((unsigned char)c & 0x80)) {
            while (i < n && (isIdent(s[i]) || ((unsigned char)s[i] & 0x80))) ++i;
            raw.push_back({(int)start, (int)(i - start), Tok::Identifier});
            continue;
        }
        // Longest operator first.
        static const char* const ops[] = {"...", "..", "==", "~=", "<=", ">=", "::"};
        size_t len = 1;
        for (const char* op : ops) {
            size_t l = std::char_traits<char>::length(op);
            if (s.compare(i, l, op) == 0) {
                len = l;
                break;
            }
        }
        raw.push_back({(int)start, (int)len, Tok::Operator});
        i += len;
    }

    // Names: keywords, the API, calls and definitions.
    auto text = [&](size_t k) { return std::string_view(s).substr(raw[k].col, raw[k].len); };
    for (size_t k = 0; k < raw.size(); ++k) {
        if (raw[k].kind != Tok::Identifier) continue;
        std::string_view w = text(k);
        if (w == "nil" || w == "true" || w == "false" || w == "self") {
            raw[k].kind = Tok::Constant;
            continue;
        }
        if (isKeyword(w)) {
            raw[k].kind = Tok::Keyword;
            continue;
        }
        bool member = k >= 2 && raw[k - 1].kind == Tok::Operator && (text(k - 1) == "." || text(k - 1) == ":");
        if (member) {
            if (raw[k - 2].kind == Tok::Api && findApi(text(k - 2), w)) {
                raw[k].kind = Tok::ApiMember;
                continue;
            }
        } else if (const ApiSymbol* a = findApi("", w); a && a->kind != ApiKind::Callback) {
            raw[k].kind = Tok::Api;
            continue;
        }
        size_t next = raw[k].col + raw[k].len;
        while (next < n && isSpace(s[next])) ++next;
        bool called = next < n && (s[next] == '(' || s[next] == '"' || s[next] == '{');
        // function a.b:c(): every part after `function` is the definition.
        bool defined = false;
        for (size_t j = k; j > 0; --j) {
            if (raw[j - 1].kind == Tok::Keyword && text(j - 1) == "function") {
                defined = true;
                break;
            }
            if (!(raw[j - 1].kind == Tok::Operator && (text(j - 1) == "." || text(j - 1) == ":")) &&
                raw[j - 1].kind != Tok::Identifier)
                break;
        }
        if (called || defined) raw[k].kind = Tok::Function;
    }
    return raw;
}

std::vector<std::vector<Token>> tokenize(const std::vector<std::string>& lines) {
    std::vector<std::vector<Token>> out;
    out.reserve(lines.size());
    int level = -1;
    bool comment = false;
    for (const std::string& l : lines) out.push_back(tokenizeLine(l, &level, &comment));
    return out;
}

// --- Live check -------------------------------------------------------------

Diagnostic check(const std::string& source) {
    Diagnostic d;
    try {
        splash::compileLua(source, "=script");
    } catch (const std::runtime_error& e) {
        // "script:12: 'end' expected near <eof>"
        std::string msg = e.what();
        d.line = 0;
        d.message = msg;
        if (msg.compare(0, 7, "script:") == 0) {
            char* end = nullptr;
            long line = std::strtol(msg.c_str() + 7, &end, 10);
            if (end && *end == ':') {
                d.line = (int)std::max(0L, line - 1);
                d.message = trim(std::string(end + 1));
            }
        }
        // At the end of the file: on its last line with text, not the blank after it.
        if (d.message.find("<eof>") != std::string::npos) {
            std::vector<std::string> lines = splitLines(source);
            d.line = std::min(d.line, (int)lines.size() - 1);
            while (d.line > 0 && trim(lines[d.line]).empty()) --d.line;
        }
    }
    return d;
}

// --- Definitions --------------------------------------------------------------

namespace detail {

// Every token but comments, with its text.
std::vector<Lex> lexAll(const std::vector<std::string>& lines, Pos stop) {
    std::vector<Lex> out;
    std::vector<std::vector<Token>> toks = tokenize(lines);
    for (int l = 0; l < (int)lines.size() && l <= stop.line; ++l)
        for (const Token& t : toks[l]) {
            if (t.kind == Tok::Comment) continue;
            if (Pos{l, t.col} < stop) out.push_back({lines[l].substr(t.col, t.len), Pos{l, t.col}, t.kind});
        }
    return out;
}

bool isName(const Lex& t) {
    return t.kind == Tok::Identifier || t.kind == Tok::Function || t.kind == Tok::Api || t.kind == Tok::ApiMember ||
           (t.kind == Tok::Constant && t.text == "self");
}

bool isOp(const Lex& t, const char* op) { return t.kind == Tok::Operator && t.text == op; }

}  // namespace detail

namespace {

Definition def(std::string name, Pos pos, DefKind kind, std::string signature = "") {
    Definition d;
    d.name = std::move(name);
    d.pos = pos;
    d.kind = kind;
    d.signature = std::move(signature);
    return d;
}

// Parameters from the `(` at k; returns the index after `)`.
size_t params(const std::vector<Lex>& t, size_t k, std::vector<Definition>* defs, std::string* sig) {
    if (k >= t.size() || !isOp(t[k], "(")) return k;
    *sig += "(";
    ++k;
    bool first = true;
    while (k < t.size() && !isOp(t[k], ")")) {
        if (isName(t[k]) || isOp(t[k], "...")) {
            if (!first) *sig += ", ";
            *sig += t[k].text;
            first = false;
            if (isName(t[k])) defs->push_back(def(t[k].text, t[k].pos, DefKind::Parameter));
        }
        ++k;
    }
    *sig += ")";
    return k < t.size() ? k + 1 : k;
}

// Where the expression list from k ends: the index of the next statement's
// first token (or t.size()). A function body inside it is skipped whole.
size_t statementEnd(const std::vector<Lex>& t, size_t k) {
    int depth = 0, blocks = 0;
    bool operand = false;  // the last token ends an operand
    for (; k < t.size(); ++k) {
        const std::string& s = t[k].text;
        bool kw = t[k].kind == Tok::Keyword;
        if (kw && (s == "function" || s == "if" || s == "do" || s == "repeat")) {
            if (blocks == 0 && (s != "function" || operand)) return k;  // `function` after an operand: a new statement
            ++blocks;
            continue;
        }
        if (kw && (s == "end" || s == "until")) {
            if (blocks == 0) return k;
            operand = --blocks == 0;
            continue;
        }
        if (blocks > 0) continue;
        if (t[k].kind == Tok::Operator) {
            if (s == "(" || s == "[" || s == "{")
                ++depth;
            else if (s == ")" || s == "]" || s == "}") {
                if (depth == 0) return k;
                --depth;
                operand = true;
                continue;
            } else if (s == ";" && depth == 0)
                return k;
            operand = false;
            continue;
        }
        if (depth > 0) continue;
        bool op = kw && (s == "and" || s == "or" || s == "not");
        if (kw && !op) return k;                                   // return, local, if, ...
        if (operand && !op && t[k].kind != Tok::String) return k;  // a name after an operand: a new statement
        operand = !op;
    }
    return k;
}

bool scoped(DefKind k) { return k == DefKind::Local || k == DefKind::LocalFunction || k == DefKind::Parameter; }

}  // namespace

std::vector<Definition> definitions(const std::vector<std::string>& lines) {
    std::vector<Definition> defs;
    std::vector<Lex> t = lexAll(lines);
    const Pos eof{1 << 30, 0};
    auto posOf = [&](size_t k) { return k < t.size() ? t[k].pos : eof; };
    std::set<std::string> known;  // functions and globals
    // The open blocks, each with the locals that end with it.
    struct Block {
        std::string opener;
        std::vector<size_t> defs;
    };
    std::vector<Block> blocks(1);
    std::vector<size_t> loopVars;  // a `for`'s names, until its `do`
    auto declare = [&](Definition d, Pos from, std::vector<size_t>* into) {
        d.from = from;
        into->push_back(defs.size());
        defs.push_back(std::move(d));
    };
    auto close = [&](Pos at) {
        for (size_t i : blocks.back().defs) defs[i].to = at;
        blocks.back().defs.clear();
    };
    // A function's block and parameters, from the `function` token's next
    // `(` at k; returns the index after `)`.
    auto body = [&](size_t k, std::string* sig) {
        blocks.push_back({"function", {}});
        size_t first = defs.size();
        size_t after = params(t, k, &defs, sig);
        for (size_t i = first; i < defs.size(); ++i) {
            defs[i].from = defs[i].pos;
            blocks.back().defs.push_back(i);
        }
        return after;
    };
    for (size_t k = 0; k < t.size(); ++k) {
        const Lex& tk = t[k];
        bool kw = tk.kind == Tok::Keyword;
        if (kw && (tk.text == "do" || tk.text == "if" || tk.text == "repeat")) {
            blocks.push_back({tk.text, {}});
            if (tk.text == "do") {
                for (size_t i : loopVars) defs[i].from = tk.pos;
                blocks.back().defs = std::move(loopVars);
                loopVars.clear();
            }
            continue;
        }
        if (kw && (tk.text == "elseif" || tk.text == "else") && blocks.back().opener == "if") {
            close(tk.pos);
            continue;
        }
        if (kw && (tk.text == "end" || tk.text == "until")) {
            if (blocks.size() == 1) continue;
            // until's condition still sees the body's locals.
            close(tk.text == "until" ? posOf(statementEnd(t, k + 1)) : tk.pos);
            blocks.pop_back();
            continue;
        }
        bool local = kw && tk.text == "local";
        if (local && k + 2 < t.size() && t[k + 1].text == "function" && isName(t[k + 2])) {
            // Visible from its name on, so inside its own body too.
            declare(def(t[k + 2].text, t[k + 2].pos, DefKind::LocalFunction, "function " + t[k + 2].text), t[k + 2].pos,
                    &blocks.back().defs);
            size_t at = defs.size() - 1;
            std::string sig;  // body() appends the parameters to defs
            body(k + 3, &sig);
            defs[at].signature += sig;
            k += 2;
            continue;
        }
        if (local) {
            std::vector<size_t> names;
            size_t j = k + 1;
            while (j < t.size() && isName(t[j])) {
                names.push_back(j);
                if (j + 1 < t.size() && isOp(t[j + 1], ","))
                    j += 2;
                else
                    break;
            }
            // `local x = x`: the right side's x is the outer one.
            size_t next = names.empty() ? k + 1 : names.back() + 1;
            if (next < t.size() && isOp(t[next], "=")) next = statementEnd(t, next + 1);
            for (size_t n : names) declare(def(t[n].text, t[n].pos, DefKind::Local), posOf(next), &blocks.back().defs);
            continue;
        }
        if (kw && tk.text == "function") {
            size_t j = k + 1;
            std::string name;
            Pos pos = tk.pos;
            while (j < t.size() && isName(t[j])) {
                name += t[j].text;
                pos = t[j].pos;
                if (j + 1 < t.size() && (isOp(t[j + 1], ".") || isOp(t[j + 1], ":"))) {
                    name += t[j + 1].text;
                    j += 2;
                } else {
                    ++j;
                    break;
                }
            }
            size_t at = defs.size();
            if (!name.empty()) {
                defs.push_back(def(name, pos, DefKind::Function, "function " + name));
                known.insert(name);
            }
            std::string sig;
            body(j, &sig);
            if (!name.empty()) defs[at].signature += sig;
            continue;
        }
        if (kw && tk.text == "for") {
            size_t j = k + 1;
            while (j < t.size() && isName(t[j])) {
                loopVars.push_back(defs.size());
                defs.push_back(def(t[j].text, t[j].pos, DefKind::Local));
                if (j + 1 < t.size() && isOp(t[j + 1], ","))
                    j += 2;
                else
                    break;
            }
            continue;
        }
        // name = ... at the start of a statement, with no local of that name
        // in scope: a global, the first time.
        if (isName(tk) && k + 1 < t.size() && isOp(t[k + 1], "=") && !known.count(tk.text)) {
            bool statement = k == 0 || t[k - 1].pos.line < tk.pos.line || isOp(t[k - 1], ";");
            bool member = k > 0 && (isOp(t[k - 1], ".") || isOp(t[k - 1], ":"));
            bool shadowed = std::any_of(defs.begin(), defs.end(), [&](const Definition& d) {
                return scoped(d.kind) && d.name == tk.text && d.visibleAt(tk.pos);
            });
            if (statement && !member && !shadowed) {
                defs.push_back(def(tk.text, tk.pos, DefKind::Global));
                known.insert(tk.text);
            }
        }
    }
    return defs;
}

// The name at p and the `Table.` before it, if any.
static bool nameAt(const std::vector<std::string>& lines, Pos p, std::string* qualifier, std::string* name, Pos* start,
                   Pos* end) {
    if (p.line < 0 || p.line >= (int)lines.size()) return false;
    const std::string& l = lines[p.line];
    int a = std::min(p.col, (int)l.size()), b = a;
    while (a > 0 && isIdent(l[a - 1])) --a;
    while (b < (int)l.size() && isIdent(l[b])) ++b;
    if (a == b || !isIdentStart(l[a])) return false;
    *name = l.substr(a, b - a);
    *start = Pos{p.line, a};
    *end = Pos{p.line, b};
    qualifier->clear();
    int q = a;
    while (q > 0 && isSpace(l[q - 1])) --q;
    if (q > 0 && (l[q - 1] == '.' || l[q - 1] == ':') && !(q > 1 && l[q - 2] == '.')) {
        int e = q - 1;
        while (e > 0 && isSpace(l[e - 1])) --e;
        int s = e;
        while (s > 0 && isIdent(l[s - 1])) --s;
        if (s < e) *qualifier = l.substr(s, e - s);
    }
    return true;
}

Lookup lookup(const std::vector<std::string>& lines, Pos p) {
    Lookup r;
    std::string q, name;
    if (!nameAt(lines, p, &q, &name, &r.start, &r.end)) return r;
    std::string full = q.empty() ? name : q + "." + name;
    std::vector<Definition> defs = definitions(lines);
    const Definition* best = nullptr;
    for (const Definition& d : defs) {
        std::string dn = d.name;
        std::replace(dn.begin(), dn.end(), ':', '.');
        if (dn != full || !d.visibleAt(r.start)) continue;
        // In scope: the last one at or before p, else the first one after.
        if (d.pos <= r.start)
            best = &d;
        else if (!best)
            best = &d;
    }
    // A local shadows the API; the API's own names otherwise.
    if (best && !(q.empty() && best->kind == DefKind::Global && findApi("", name))) r.def = *best;
    if (!r.def) r.api = q.empty() ? findApi("", name) : (isApiTable(q) ? findApi(q, name) : nullptr);
    return r;
}

Lookup callAt(const std::vector<std::string>& lines, Pos p) {
    std::vector<Lex> t = lexAll(lines, p);
    int depth = 0, arg = 0;
    for (size_t k = t.size(); k-- > 0;) {
        if (t[k].pos.line < p.line - 30) break;
        if (isOp(t[k], ")") || isOp(t[k], "}") || isOp(t[k], "]"))
            ++depth;
        else if (isOp(t[k], "{") || isOp(t[k], "[")) {
            if (depth == 0) return Lookup();
            --depth;
        } else if (isOp(t[k], "(")) {
            if (depth == 0) {
                if (k == 0 || !isName(t[k - 1])) return Lookup();
                if (k >= 2 && t[k - 2].kind == Tok::Keyword && t[k - 2].text == "function") return Lookup();
                Lookup r = lookup(lines, t[k - 1].pos);
                r.arg = arg;
                return r;
            }
            --depth;
        } else if (depth == 0 && isOp(t[k], ","))
            ++arg;
        else if (depth == 0 && t[k].kind == Tok::Keyword && t[k].text != "function" && t[k].text != "nil" &&
                 t[k].text != "not" && t[k].text != "and" && t[k].text != "or")
            return Lookup();
    }
    return Lookup();
}

}  // namespace editor::lua
