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

// --- Buffer -----------------------------------------------------------------

void Buffer::setText(std::string_view text) {
    m_lines = splitLines(text);
    m_cursor = m_anchor = Pos();
    m_scope.reset();
    m_undo.clear();
    m_redo.clear();
    m_mergeOpen = false;
    m_wantCol = -1;
    m_revision = m_nextRevision++;
}

std::string Buffer::text() const {
    std::string out;
    for (size_t i = 0; i < m_lines.size(); ++i) {
        if (i) out += '\n';
        out += m_lines[i];
    }
    return out;
}

Pos Buffer::clamp(Pos p) const {
    p.line = std::clamp(p.line, 0, (int)m_lines.size() - 1);
    p.col = std::clamp(p.col, 0, (int)m_lines[p.line].size());
    while (p.col > 0 && p.col < (int)m_lines[p.line].size() && isCont(m_lines[p.line][p.col])) --p.col;
    return p;
}

std::string Buffer::textRange(Pos a, Pos b) const {
    a = clamp(a), b = clamp(b);
    if (b < a) std::swap(a, b);
    if (a.line == b.line) return m_lines[a.line].substr(a.col, b.col - a.col);
    std::string out = m_lines[a.line].substr(a.col);
    for (int l = a.line + 1; l < b.line; ++l) out += "\n" + m_lines[l];
    return out + "\n" + m_lines[b.line].substr(0, b.col);
}

std::string Buffer::selectedText() const { return textRange(selStart(), selEnd()); }

void Buffer::moveTo(Pos p, bool select) {
    m_cursor = clamp(p);
    if (!select) m_anchor = m_cursor;
    m_wantCol = -1;
    m_mergeOpen = false;
}

void Buffer::select(Pos anchor, Pos cursor) {
    m_anchor = clamp(anchor);
    m_cursor = clamp(cursor);
    m_wantCol = -1;
    m_mergeOpen = false;
}

void Buffer::selectAll() { select(Pos(), Pos{lineCount() - 1, (int)m_lines.back().size()}); }

static int charClass(char c) { return isIdent(c) || ((unsigned char)c & 0x80) ? 2 : isSpace(c) ? 0 : 1; }

void Buffer::move(Move m, bool select, int count) {
    Pos p = m_cursor;
    int wantCol = m_wantCol;
    if (!select && hasSelection() && (m == Move::Left || m == Move::Right)) {
        p = m == Move::Left ? selStart() : selEnd();
        moveTo(p, false);
        return;
    }
    for (int n = 0; n < count; ++n) {
        const std::string& l = m_lines[p.line];
        switch (m) {
            case Move::Left:
                if (p.col > 0) {
                    --p.col;
                    while (p.col > 0 && isCont(l[p.col])) --p.col;
                } else if (p.line > 0) {
                    --p.line;
                    p.col = (int)m_lines[p.line].size();
                }
                break;
            case Move::Right:
                if (p.col < (int)l.size()) {
                    ++p.col;
                    while (p.col < (int)l.size() && isCont(l[p.col])) ++p.col;
                } else if (p.line + 1 < lineCount()) {
                    ++p.line;
                    p.col = 0;
                }
                break;
            case Move::Up:
            case Move::Down: {
                if (wantCol < 0) wantCol = columnOf(l, p.col);
                int to = p.line + (m == Move::Up ? -1 : 1);
                if (to < 0)
                    p.col = 0;
                else if (to >= lineCount())
                    p.col = (int)l.size();
                else
                    p = Pos{to, byteAt(m_lines[to], wantCol)};
                break;
            }
            case Move::Home: {
                // First press: the first non-blank; again: column 0.
                int first = (int)indentOf(l).size();
                p.col = p.col == first ? 0 : first;
                break;
            }
            case Move::End:
                p.col = (int)l.size();
                break;
            case Move::WordLeft:
                if (p.col == 0) {
                    if (p.line > 0) p = Pos{p.line - 1, (int)m_lines[p.line - 1].size()};
                    break;
                }
                while (p.col > 0 && isSpace(l[p.col - 1])) --p.col;
                if (p.col > 0) {
                    int k = charClass(l[p.col - 1]);
                    while (p.col > 0 && charClass(l[p.col - 1]) == k) --p.col;
                }
                break;
            case Move::WordRight:
                if (p.col == (int)l.size()) {
                    if (p.line + 1 < lineCount()) p = Pos{p.line + 1, 0};
                    break;
                }
                {
                    int k = charClass(l[p.col]);
                    while (p.col < (int)l.size() && charClass(l[p.col]) == k) ++p.col;
                    while (p.col < (int)l.size() && isSpace(l[p.col])) ++p.col;
                }
                break;
            case Move::Top:
                p = Pos();
                break;
            case Move::Bottom:
                p = Pos{lineCount() - 1, (int)m_lines.back().size()};
                break;
        }
    }
    moveTo(p, select);
    if (m == Move::Up || m == Move::Down) m_wantCol = wantCol;
}

void Buffer::wordAt(Pos p, Pos* start, Pos* end) const {
    p = clamp(p);
    const std::string& l = m_lines[p.line];
    int a = p.col, b = p.col;
    while (a > 0 && isIdent(l[a - 1])) --a;
    while (b < (int)l.size() && isIdent(l[b])) ++b;
    *start = Pos{p.line, a};
    *end = Pos{p.line, b};
}

Pos Buffer::endOf(Pos at, std::string_view s) const {
    size_t nl = s.rfind('\n');
    if (nl == std::string_view::npos) return Pos{at.line, at.col + (int)s.size()};
    return Pos{at.line + (int)std::count(s.begin(), s.end(), '\n'), (int)(s.size() - nl - 1)};
}

// Where p moves when [at, end) is inserted; `after` moves a p at `at` too.
static Pos shiftInsert(Pos p, Pos at, Pos end, bool after) {
    if (p < at || (p == at && !after)) return p;
    if (p.line == at.line) return Pos{end.line, end.col + (p.col - at.col)};
    return Pos{p.line + (end.line - at.line), p.col};
}

// Where p moves when [a, b) is erased.
static Pos shiftErase(Pos p, Pos a, Pos b) {
    if (p <= a) return p;
    if (p < b) return a;
    if (p.line == b.line) return Pos{a.line, a.col + (p.col - b.col)};
    return Pos{p.line - (b.line - a.line), p.col};
}

Pos Buffer::rawInsert(Pos at, std::string_view s) {
    std::vector<std::string> parts = splitLines(s);
    if (m_scope) {
        Pos end = parts.size() == 1 ? Pos{at.line, at.col + (int)parts[0].size()}
                                    : Pos{at.line + (int)parts.size() - 1, (int)parts.back().size()};
        m_scope =
            std::make_pair(shiftInsert(m_scope->first, at, end, false), shiftInsert(m_scope->second, at, end, true));
    }
    std::string& l = m_lines[at.line];
    std::string tail = l.substr(at.col);
    l.erase(at.col);
    l += parts[0];
    if (parts.size() == 1) {
        l += tail;
        return Pos{at.line, at.col + (int)parts[0].size()};
    }
    Pos end{at.line + (int)parts.size() - 1, (int)parts.back().size()};
    parts.back() += tail;
    m_lines.insert(m_lines.begin() + at.line + 1, std::make_move_iterator(parts.begin() + 1),
                   std::make_move_iterator(parts.end()));
    return end;
}

void Buffer::rawErase(Pos a, Pos b) {
    if (m_scope) m_scope = std::make_pair(shiftErase(m_scope->first, a, b), shiftErase(m_scope->second, a, b));
    if (a.line == b.line) {
        m_lines[a.line].erase(a.col, b.col - a.col);
        return;
    }
    m_lines[a.line] = m_lines[a.line].substr(0, a.col) + m_lines[b.line].substr(b.col);
    m_lines.erase(m_lines.begin() + a.line + 1, m_lines.begin() + b.line + 1);
}

void Buffer::record(Edit e) {
    m_redo.clear();
    e.revAfter = m_revision = m_nextRevision++;
    if (m_mergeOpen && e.merge && !m_undo.empty() && m_undo.back().merge == e.merge) {
        Edit& last = m_undo.back();
        if (e.merge == 1 && e.removed.empty() && last.removed.empty() && e.at == endOf(last.at, last.inserted)) {
            // Words and the spaces after them are separate steps.
            char prev = last.inserted.back(), next = e.inserted.front();
            if (!(isSpace(prev) && !isSpace(next))) {
                last.inserted += e.inserted;
                last.cursorAfter = e.cursorAfter;
                last.revAfter = e.revAfter;
                return;
            }
        }
        if (e.merge == 2 && e.inserted.empty() && last.inserted.empty() && endOf(e.at, e.removed) == last.at) {
            last.removed = e.removed + last.removed;
            last.at = e.at;
            last.cursorAfter = e.cursorAfter;
            last.revAfter = e.revAfter;
            return;
        }
    }
    m_undo.push_back(std::move(e));
    m_mergeOpen = m_undo.back().merge != 0;
    if (m_undo.size() > 2000) m_undo.erase(m_undo.begin());
}

void Buffer::replace(Pos a, Pos b, std::string_view s) {
    a = clamp(a), b = clamp(b);
    if (b < a) std::swap(a, b);
    Edit e;
    e.at = a;
    e.removed = textRange(a, b);
    e.inserted = std::string(s);
    e.cursorBefore = m_cursor;
    e.anchorBefore = m_anchor;
    e.revBefore = m_revision;
    rawErase(a, b);
    Pos end = rawInsert(a, s);
    m_cursor = m_anchor = end;
    e.cursorAfter = end;
    m_wantCol = -1;
    m_mergeOpen = false;
    record(std::move(e));
}

void Buffer::insert(std::string_view s) {
    bool typing = s.size() == 1 && s[0] != '\n' && !hasSelection();
    // Typed characters may join the previous step; record() decides.
    bool open = m_mergeOpen;
    replace(selStart(), selEnd(), s);
    if (typing) {
        m_mergeOpen = open;
        Edit last = std::move(m_undo.back());
        m_undo.pop_back();
        last.merge = 1;
        record(std::move(last));
    }
}

void Buffer::deleteSelection() { replace(selStart(), selEnd(), ""); }

// --- Auto-closing brackets and quotes ------------------------------------------

static char closerOf(char c) {
    switch (c) {
        case '(':
            return ')';
        case '[':
            return ']';
        case '{':
            return '}';
        case '"':
            return '"';
        case '\'':
            return '\'';
        default:
            return 0;
    }
}

int Buffer::autoClosers() const { return m_closerRevision == m_revision ? (int)m_closers.size() : 0; }

void Buffer::dropStaleClosers() {
    if (m_closerRevision != m_revision) {
        m_closers.clear();
        return;
    }
    // The cursor left the pair: off the line, or past the closer.
    while (!m_closers.empty() && (m_closers.back().line != m_cursor.line || m_closers.back() < m_cursor))
        m_closers.pop_back();
}

// Moves the closers on `line` at or after `col` by `by` bytes.
static void shiftClosers(std::vector<Pos>& closers, int line, int col, int by) {
    for (Pos& p : closers)
        if (p.line == line && p.col >= col) p.col += by;
}

void Buffer::type(std::string_view s) {
    dropStaleClosers();
    const char c = s.size() == 1 ? s[0] : 0;
    const std::string& l = m_lines[m_cursor.line];
    // Over a closer type() put there: step over it.
    if (c && !hasSelection() && !m_closers.empty() && m_closers.back() == m_cursor && m_cursor.col < (int)l.size() &&
        l[m_cursor.col] == c) {
        m_closers.pop_back();
        moveTo(Pos{m_cursor.line, m_cursor.col + 1});
        return;
    }
    const char close = closerOf(c);
    if (close && hasSelection() && selStart().line == selEnd().line) {
        // Wraps the selection, which stays selected inside.
        Pos a = selStart();
        std::string inner = selectedText();
        replace(a, selEnd(), std::string(1, c) + inner + close);
        select(Pos{a.line, a.col + 1}, Pos{a.line, a.col + 1 + (int)inner.size()});
        m_closers.clear();
        return;
    }
    if (close && !hasSelection()) {
        const int col = m_cursor.col;
        const char next = col < (int)l.size() ? l[col] : 0;
        bool pair = !next || std::strchr(" \t;:.,=)]}>", next);
        if (pair && (c == '"' || c == '\'')) {
            // Not after a word ("don't"), nor in a string or a comment.
            if (col > 0 && (isIdent(l[col - 1]) || ((unsigned char)l[col - 1] & 0x80))) pair = false;
            int level = -1;  // no long string or comment open
            bool comment = false;
            for (int i = 0; pair && i <= m_cursor.line; ++i) {
                std::vector<Token> toks = tokenizeLine(m_lines[i], &level, &comment);
                if (i < m_cursor.line) continue;
                for (const Token& t : toks) {
                    if (t.kind != Tok::String && t.kind != Tok::Comment && t.kind != Tok::Error) continue;
                    // At a token's end the cursor is still in it when the token
                    // runs on: a comment, an unfinished string, a long string.
                    const bool runsOn = t.col + t.len == (int)l.size() && (t.kind != Tok::String || level >= 0);
                    if (col > t.col && (col < t.col + t.len || (runsOn && col == t.col + t.len))) pair = false;
                }
            }
        }
        if (pair) {
            Pos at = m_cursor;
            shiftClosers(m_closers, at.line, at.col, 2);
            insert(std::string{c, close});
            m_cursor = m_anchor = Pos{at.line, at.col + 1};
            m_undo.back().cursorAfter = m_cursor;
            m_closers.push_back(m_cursor);
            m_closerRevision = m_revision;
            return;
        }
    }
    const bool sel = hasSelection();
    const Pos at = m_cursor;
    insert(s);
    if (!sel && s.find('\n') == std::string_view::npos) {
        shiftClosers(m_closers, at.line, at.col, (int)s.size());
        m_closerRevision = m_revision;
    } else {
        m_closers.clear();
    }
}

static bool opensBlock(const std::string& line) {
    std::string t = line;
    size_t c = t.find("--");
    if (c != std::string::npos) t = t.substr(0, c);
    t = trim(t);
    if (t.empty()) return false;
    auto endsWord = [&](const char* w) {
        size_t n = std::char_traits<char>::length(w);
        return t.size() >= n && t.compare(t.size() - n, n, w) == 0 && (t.size() == n || !isIdent(t[t.size() - n - 1]));
    };
    if (endsWord("then") || endsWord("do") || endsWord("else") || endsWord("repeat")) return true;
    if (t.back() == '{' || t.back() == '(') return true;
    // function f(a, b) / x = function() with the body on the next lines.
    size_t f = t.rfind("function");
    return f != std::string::npos && t.back() == ')' && t.find("end", f) == std::string::npos;
}

static bool closesBlock(const std::string& line) {
    std::string t = trim(line);
    for (const char* w : {"end", "else", "elseif", "until"}) {
        size_t n = std::char_traits<char>::length(w);
        if (t.compare(0, n, w) == 0 && (t.size() == n || !isIdent(t[n]))) return true;
    }
    return !t.empty() && t[0] == '}';
}

void Buffer::newline() {
    if (hasSelection()) deleteSelection();
    const std::string& l = m_lines[m_cursor.line];
    std::string unit = indentOf(l).find('\t') != std::string::npos ? "\t" : std::string(kTab, ' ');
    // A line that closes a block lines up with the line that opened it.
    if (closesBlock(l) && m_cursor.line > 0) {
        int prev = m_cursor.line - 1;
        while (prev > 0 && trim(m_lines[prev]).empty()) --prev;
        std::string want = indentOf(m_lines[prev]);
        if (!opensBlock(m_lines[prev]) && want.size() >= unit.size()) want.erase(want.size() - unit.size());
        std::string have = indentOf(l);
        if (have.size() > want.size()) {
            int col = m_cursor.col - (int)(have.size() - want.size());
            replace(Pos{m_cursor.line, 0}, Pos{m_cursor.line, (int)have.size()}, want);
            moveTo(Pos{m_cursor.line, std::max(col, (int)want.size())});
        }
    }
    const std::string& cur = m_lines[m_cursor.line];
    std::string indent = indentOf(cur.substr(0, m_cursor.col));
    if (opensBlock(cur.substr(0, m_cursor.col))) indent += unit;
    // Typing over the indentation: drop the blanks the cursor sits in.
    Pos from = m_cursor, to = m_cursor;
    while (to.col < (int)cur.size() && isSpace(cur[to.col])) ++to.col;
    replace(from, to, "\n" + indent);
}

void Buffer::backspace() {
    if (hasSelection()) return deleteSelection();
    if (m_cursor == Pos()) return;
    dropStaleClosers();
    {
        // Between an opener and its auto-inserted closer: both go.
        const std::string& l = m_lines[m_cursor.line];
        const int col = m_cursor.col;
        if (!m_closers.empty() && m_closers.back() == m_cursor && col > 0 && col < (int)l.size() &&
            closerOf(l[col - 1]) == l[col]) {
            m_closers.pop_back();
            shiftClosers(m_closers, m_cursor.line, col, -2);
            replace(Pos{m_cursor.line, col - 1}, Pos{m_cursor.line, col + 1}, "");
            m_closerRevision = m_revision;
            return;
        }
    }
    bool open = m_mergeOpen;
    Pos to = m_cursor, from = m_cursor;
    const std::string& l = m_lines[m_cursor.line];
    // In leading blanks, back to the previous tab stop.
    if (m_cursor.col > 0 && m_cursor.col <= (int)indentOf(l).size() && l[m_cursor.col - 1] == ' ') {
        int col = columnOf(l, m_cursor.col);
        int stop = (col - 1) / kTab * kTab;
        while (from.col > 0 && l[from.col - 1] == ' ' && columnOf(l, from.col) > stop) --from.col;
    } else {
        Pos keep = m_cursor;
        move(Move::Left, false);
        from = m_cursor;
        m_cursor = m_anchor = keep;
    }
    replace(from, to, "");
    m_mergeOpen = open;
    Edit last = std::move(m_undo.back());
    m_undo.pop_back();
    last.merge = 2;
    record(std::move(last));
    // Typing fixes inside a pair keep its closer.
    if (from.line == to.line) {
        shiftClosers(m_closers, to.line, to.col, from.col - to.col);
        m_closerRevision = m_revision;
    }
}

void Buffer::del() {
    if (hasSelection()) return deleteSelection();
    Pos from = m_cursor;
    move(Move::Right, false);
    Pos to = m_cursor;
    m_cursor = m_anchor = from;
    if (from != to) replace(from, to, "");
}

void Buffer::indent() {
    if (!hasSelection() || selStart().line == selEnd().line) {
        int col = columnOf(m_lines[m_cursor.line], m_cursor.col);
        insert(std::string(kTab - col % kTab, ' '));
        return;
    }
    Pos a = selStart(), b = selEnd();
    int last = b.col == 0 ? b.line - 1 : b.line;
    std::string out;
    for (int l = a.line; l <= last; ++l) {
        if (l > a.line) out += '\n';
        out += (m_lines[l].empty() ? "" : std::string(kTab, ' ')) + m_lines[l];
    }
    Pos end{last, (int)m_lines[last].size()};
    replace(Pos{a.line, 0}, end, out);
    select(Pos{a.line, 0}, Pos{last, (int)m_lines[last].size()});
}

void Buffer::outdent() {
    Pos a = selStart(), b = selEnd();
    int last = hasSelection() && b.col == 0 && b.line > a.line ? b.line - 1 : b.line;
    std::string out;
    bool changed = false;
    for (int l = a.line; l <= last; ++l) {
        const std::string& s = m_lines[l];
        int n = 0;
        if (!s.empty() && s[0] == '\t')
            n = 1;
        else
            while (n < kTab && n < (int)s.size() && s[n] == ' ') ++n;
        changed |= n > 0;
        if (l > a.line) out += '\n';
        out += s.substr(n);
    }
    if (!changed) return;
    bool sel = hasSelection();
    Pos cur = m_cursor;
    int before = (int)m_lines[cur.line].size();
    replace(Pos{a.line, 0}, Pos{last, (int)m_lines[last].size()}, out);
    if (sel)
        select(Pos{a.line, 0}, Pos{last, (int)m_lines[last].size()});
    else
        moveTo(Pos{cur.line, std::max(0, cur.col - (before - (int)m_lines[cur.line].size()))});
}

void Buffer::toggleComment() {
    Pos a = selStart(), b = selEnd();
    int last = hasSelection() && b.col == 0 && b.line > a.line ? b.line - 1 : b.line;
    bool all = true;
    size_t minIndent = std::string::npos;
    for (int l = a.line; l <= last; ++l) {
        std::string t = trim(m_lines[l]);
        if (t.empty()) continue;
        all &= t.compare(0, 2, "--") == 0;
        minIndent = std::min(minIndent, indentOf(m_lines[l]).size());
    }
    if (minIndent == std::string::npos) return;
    std::string out;
    for (int l = a.line; l <= last; ++l) {
        std::string s = m_lines[l];
        if (!trim(s).empty()) {
            size_t i = indentOf(s).size();
            if (all)
                s.erase(i, s.compare(i, 3, "-- ") == 0 ? 3 : 2);
            else
                s.insert(minIndent, "-- ");
        }
        if (l > a.line) out += '\n';
        out += s;
    }
    bool sel = hasSelection();
    Pos cur = m_cursor;
    int before = (int)m_lines[cur.line].size();
    replace(Pos{a.line, 0}, Pos{last, (int)m_lines[last].size()}, out);
    if (sel)
        select(Pos{a.line, 0}, Pos{last, (int)m_lines[last].size()});
    else
        moveTo(Pos{cur.line, std::max(0, cur.col + ((int)m_lines[cur.line].size() - before))});
}

bool Buffer::undo() {
    if (m_undo.empty()) return false;
    Edit e = std::move(m_undo.back());
    m_undo.pop_back();
    rawErase(e.at, endOf(e.at, e.inserted));
    rawInsert(e.at, e.removed);
    m_cursor = clamp(e.cursorBefore);
    m_anchor = clamp(e.anchorBefore);
    m_revision = e.revBefore;
    m_redo.push_back(std::move(e));
    m_mergeOpen = false;
    m_wantCol = -1;
    return true;
}

bool Buffer::redo() {
    if (m_redo.empty()) return false;
    Edit e = std::move(m_redo.back());
    m_redo.pop_back();
    rawErase(e.at, endOf(e.at, e.removed));
    rawInsert(e.at, e.inserted);
    m_cursor = m_anchor = clamp(e.cursorAfter);
    m_revision = e.revAfter;
    m_undo.push_back(std::move(e));
    m_mergeOpen = false;
    m_wantCol = -1;
    return true;
}

}  // namespace editor::lua
