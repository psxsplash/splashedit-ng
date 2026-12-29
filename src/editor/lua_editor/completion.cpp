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
#include "timelineevents.hh"

namespace editor::lua {

using namespace detail;

// --- Completion -------------------------------------------------------------

// 0 best; -1 no match. Prefix, then case-insensitive prefix, then substring,
// then the letters in order.
static int matchScore(std::string_view label, std::string_view prefix) {
    if (prefix.empty()) return 0;
    if (label.substr(0, prefix.size()) == prefix) return 0;
    auto lower = [](std::string_view s) {
        std::string o(s);
        for (char& c : o) c = (char)std::tolower((unsigned char)c);
        return o;
    };
    std::string l = lower(label), p = lower(prefix);
    if (l.compare(0, p.size(), p) == 0) return 1;
    if (l.find(p) != std::string::npos) return 2;
    size_t i = 0;
    for (char c : l)
        if (i < p.size() && c == p[i]) ++i;
    return i == p.size() && p.size() >= 3 ? 3 : -1;
}

static ItemKind kindOf(const ApiSymbol& s) {
    switch (s.kind) {
        case ApiKind::Table:
            return ItemKind::ApiTable;
        case ApiKind::Function:
            return ItemKind::ApiFunction;
        case ApiKind::Constant:
            return ItemKind::ApiConstant;
        case ApiKind::Callback:
            return ItemKind::Callback;
    }
    return ItemKind::ApiFunction;
}

static int kindRank(ItemKind k) {
    switch (k) {
        case ItemKind::Local:
            return 0;
        case ItemKind::Function:
            return 0;
        case ItemKind::Field:
            return 1;
        case ItemKind::Callback:
            return 1;
        case ItemKind::ApiFunction:
            return 1;
        case ItemKind::ApiConstant:
            return 1;
        case ItemKind::ApiTable:
            return 2;
        case ItemKind::Keyword:
            return 3;
    }
    return 3;
}

Completions complete(const std::vector<std::string>& lines, Pos p, bool force, const std::vector<SceneTable>& scene) {
    Completions out;
    if (p.line < 0 || p.line >= (int)lines.size()) return out;
    const std::string& l = lines[p.line];
    p.col = std::clamp(p.col, 0, (int)l.size());

    // Nothing inside comments and strings.
    {
        std::vector<std::vector<Token>> toks =
            tokenize(std::vector<std::string>(lines.begin(), lines.begin() + p.line + 1));
        for (const Token& t : toks.back())
            if ((t.kind == Tok::Comment || t.kind == Tok::String || t.kind == Tok::Error) && t.col < p.col &&
                (p.col < t.col + t.len || (p.col == t.col + t.len && (t.kind != Tok::String || t.len < 2))))
                return out;
    }

    int a = p.col;
    while (a > 0 && isIdent(l[a - 1])) --a;
    if (a < p.col && std::isdigit((unsigned char)l[a])) return out;
    out.from = Pos{p.line, a};
    out.prefix = l.substr(a, p.col - a);

    std::string q;
    bool method = false;
    {
        int k = a;
        while (k > 0 && isSpace(l[k - 1])) --k;
        if (k > 0 && (l[k - 1] == '.' || l[k - 1] == ':') && !(k > 1 && l[k - 2] == '.')) {
            method = l[k - 1] == ':';
            int e = k - 1, s = e;
            while (s > 0 && isIdent(l[s - 1])) --s;
            q = l.substr(s, e - s);
            if (q.empty()) return out;
        }
    }

    std::map<std::string, Completion> found;
    auto add = [&](const std::string& label, ItemKind kind, const std::string& detail, const ApiSymbol* sym) {
        if (label.empty() || matchScore(label, out.prefix) < 0) return;
        auto it = found.find(label);
        if (it == found.end() || kindRank(kind) < kindRank(it->second.kind))
            found[label] = Completion{label, kind, detail, sym};
    };
    std::vector<Lex> toks = lexAll(lines);
    // The word being typed is not a candidate for itself.
    auto typing = [&](const Lex& t) { return t.pos.line == p.line && t.pos.col == a; };

    if (!q.empty()) {
        const auto own = std::find_if(scene.begin(), scene.end(), [&](const SceneTable& t) { return t.table == q; });
        if (own != scene.end()) {
            for (const std::string& n : own->names)
                if (splash::isLuaName(n)) add(n, ItemKind::Field, q + "." + n, nullptr);
        } else if (isApiTable(q)) {
            for (const ApiSymbol& s : api())
                if (q == s.table && *s.name) add(s.name, kindOf(s), s.signature, &s);
        } else {
            // Fields the file uses or defines on that name.
            for (const Definition& d : definitions(lines)) {
                std::string pre = q + (method ? ":" : ".");
                if (d.name.compare(0, pre.size(), pre) == 0)
                    add(d.name.substr(pre.size()), ItemKind::Function, d.signature, nullptr);
                std::string pre2 = q + (method ? "." : ":");
                if (d.name.compare(0, pre2.size(), pre2) == 0)
                    add(d.name.substr(pre2.size()), ItemKind::Function, d.signature, nullptr);
            }
            for (size_t k = 2; k < toks.size(); ++k)
                if (isName(toks[k]) && !typing(toks[k]) && (isOp(toks[k - 1], ".") || isOp(toks[k - 1], ":")) &&
                    toks[k - 2].text == q)
                    add(toks[k].text, ItemKind::Field, "", nullptr);
        }
    } else {
        if (out.prefix.empty() && !force) return out;
        bool afterFunction = false;
        {
            int k = a;
            while (k > 0 && isSpace(l[k - 1])) --k;
            afterFunction = k >= 8 && l.compare(k - 8, 8, "function") == 0 && (k == 8 || !isIdent(l[k - 9]));
        }
        std::vector<Definition> defs = definitions(lines);
        const Pos at{p.line, a};
        for (const Definition& d : defs)
            if (d.name.find_first_of(".:") == std::string::npos && d.pos != at && d.visibleAt(at))
                add(d.name,
                    d.kind == DefKind::Function || d.kind == DefKind::LocalFunction ? ItemKind::Function
                                                                                    : ItemKind::Local,
                    d.signature, nullptr);
        // Other words in the file, but not the locals out of scope here.
        auto outOfScope = [&](const Lex& t) {
            return std::any_of(defs.begin(), defs.end(), [&](const Definition& d) {
                return d.name == t.text && d.visibleAt(t.pos) && !d.visibleAt(at);
            });
        };
        for (const Lex& t : toks)
            if ((t.kind == Tok::Identifier || t.kind == Tok::Function) && !typing(t) && !found.count(t.text) &&
                !outOfScope(t))
                add(t.text, t.kind == Tok::Function ? ItemKind::Function : ItemKind::Local, "", nullptr);
        for (const ApiSymbol& s : api()) {
            bool global = !*s.table || !*s.name;
            if (!global) continue;
            if (s.kind == ApiKind::Callback && !afterFunction) continue;
            add(*s.name ? s.name : s.table, kindOf(s), s.signature, &s);
        }
        if (!afterFunction)
            for (const char* k : kKeywords) add(k, ItemKind::Keyword, "", nullptr);
        if (!afterFunction) add("self", ItemKind::Keyword, "", nullptr);
    }

    for (auto& [label, c] : found) out.items.push_back(std::move(c));
    std::stable_sort(out.items.begin(), out.items.end(), [&](const Completion& x, const Completion& y) {
        int sx = matchScore(x.label, out.prefix), sy = matchScore(y.label, out.prefix);
        if (sx != sy) return sx < sy;
        if (kindRank(x.kind) != kindRank(y.kind)) return kindRank(x.kind) < kindRank(y.kind);
        // Alphabetical, ignoring case, like a word list.
        for (size_t i = 0; i < x.label.size() && i < y.label.size(); ++i) {
            int a = std::tolower((unsigned char)x.label[i]), b = std::tolower((unsigned char)y.label[i]);
            if (a != b) return a < b;
        }
        return x.label.size() < y.label.size();
    });
    // Only the word itself, already typed: nothing to offer.
    if (out.items.size() == 1 && out.items[0].label == out.prefix) out.items.clear();
    return out;
}

}  // namespace editor::lua
