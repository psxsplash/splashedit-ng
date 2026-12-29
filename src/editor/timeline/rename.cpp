#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <span>

#include "blocks.hh"
#include "editor/document.hh"
#include "editor/gizmo.hh"
#include "editor/lua_editor.hh"
#include "editor/player_view.hh"
#include "editor/timeline.hh"
#include "editor/timeline/internal.hh"
#include "path.hh"
#include "splashpack.hh"
#include "timelineevents.hh"

namespace editor {

using namespace timeline_detail;
using splash::CutsceneTrack;
using splash::Interp;
using splash::Keyframe;
using splash::TrackType;

namespace {

bool identChar(char c) { return std::isalnum(uint8_t(c)) || c == '_'; }
bool spaceChar(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }

// Past a long bracket's opening `[==[` at `i`: the level, or -1 when it is not one.
int longOpen(const std::string& s, size_t i, size_t* after) {
    if (i >= s.size() || s[i] != '[') return -1;
    size_t j = i + 1;
    while (j < s.size() && s[j] == '=') ++j;
    if (j >= s.size() || s[j] != '[') return -1;
    *after = j + 1;
    return int(j - i - 1);
}

size_t longClose(const std::string& s, size_t from, int level) {
    const std::string close = "]" + std::string(size_t(level), '=') + "]";
    const size_t at = s.find(close, from);
    return at == std::string::npos ? s.size() : at + close.size();
}

// A Lua quoted string literal holding `name`.
std::string quoteLua(const std::string& name, char q) {
    std::string out;
    for (char c : name) {
        if (c == '\\' || c == q) out += '\\';
        if (c == '\n') {
            out += "\\n";
            continue;
        }
        if (c == '\r') {
            out += "\\r";
            continue;
        }
        out += c;
    }
    return out;
}

std::optional<std::string> readFile(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::nullopt;
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// Written beside and renamed over, as lua::Script::save, so a failed write leaves the old file.
bool writeFile(const std::filesystem::path& p, const std::string& text) {
    std::filesystem::path tmp = p;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.write(text.data(), std::streamsize(text.size()));
        if (!out) return false;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, p, ec);
    if (ec) std::filesystem::remove(tmp, ec);
    return !ec;
}

// The rename and the scripts it rewrote, one step. A file goes back (or
// forward again) only while it holds what this step left in it.
class RenameCommand : public Command {
  public:
    struct File {
        std::string path;  // project relative
        std::string before, after;
    };
    RenameCommand(std::unique_ptr<Command> scene, std::vector<File> files)
        : m_scene(std::move(scene)), m_files(std::move(files)) {}
    void apply(Document& doc) override {
        m_scene->apply(doc);
        write(doc, false);
    }
    void revert(Document& doc) override {
        m_scene->revert(doc);
        write(doc, true);
    }
    std::vector<std::string> written, failed;  // by the last apply or revert

  private:
    void write(Document& doc, bool back) {
        written.clear();
        failed.clear();
        for (const File& f : m_files) {
            const std::filesystem::path p = doc.resolve(f.path);
            const std::optional<std::string> now = readFile(p);
            if (!now || *now != (back ? f.after : f.before)) {
                failed.push_back(f.path);
                continue;
            }
            (writeFile(p, back ? f.before : f.after) ? written : failed).push_back(f.path);
        }
        if (!written.empty()) doc.refreshAssets(written);  // open script tabs reload from this
    }
    std::unique_ptr<Command> m_scene;
    std::vector<File> m_files;
};

void collectScripts(const std::vector<splash::Object>& objs, std::vector<std::string>& out) {
    auto add = [&](const std::string& p) {
        if (!p.empty() && std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
    };
    for (const splash::Object& o : objs) {
        if (o.script) add(o.script->lua);
        if (o.trigger) add(o.trigger->lua);
        collectScripts(o.children, out);
    }
}

// The scanned file as lua_editor tokenizes it (its definitions() share the
// positions), comments dropped, each token with its byte offset in the file.
struct LuaTok {
    std::string text;
    lua::Pos pos;
    lua::Tok kind;
    size_t off;
};
struct LuaLex {
    std::vector<std::string> lines;
    std::vector<LuaTok> toks;
};
LuaLex lexLua(const std::string& s) {
    LuaLex x;
    std::vector<size_t> starts;
    for (size_t b = 0;;) {
        const size_t nl = s.find('\n', b);
        std::string line = s.substr(b, nl == std::string::npos ? std::string::npos : nl - b);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        x.lines.push_back(std::move(line));
        starts.push_back(b);
        if (nl == std::string::npos) break;
        b = nl + 1;
    }
    const std::vector<std::vector<lua::Token>> toks = lua::tokenize(x.lines);
    for (size_t l = 0; l < toks.size(); ++l)
        for (const lua::Token& t : toks[l])
            if (t.kind != lua::Tok::Comment)
                x.toks.push_back({x.lines[l].substr(size_t(t.col), size_t(t.len)), lua::Pos{int(l), t.col}, t.kind,
                                  starts[l] + size_t(t.col)});
    return x;
}
bool nameTok(const LuaTok& t) {
    return t.kind == lua::Tok::Identifier || t.kind == lua::Tok::Function || t.kind == lua::Tok::Api ||
           t.kind == lua::Tok::ApiMember;
}
bool opTok(const LuaTok& t, const char* op) { return t.kind == lua::Tok::Operator && t.text == op; }
// A quoted literal with no escapes: its text.
std::optional<std::string> plainString(const LuaTok& t) {
    if (t.kind != lua::Tok::String || t.text.size() < 2 || (t.text[0] != '"' && t.text[0] != '\'')) return std::nullopt;
    if (t.text.find('\\') != std::string::npos) return std::nullopt;
    return t.text.substr(1, t.text.size() - 2);
}
// A literal's text as written (quoted, or a long bracket on one line).
std::optional<std::string> stringText(const LuaTok& t) {
    if (t.kind != lua::Tok::String || t.text.size() < 2) return std::nullopt;
    if (t.text[0] == '"' || t.text[0] == '\'') return t.text.substr(1, t.text.size() - 2);
    if (t.text[0] != '[') return std::nullopt;  // the rest of a long string begun on an earlier line
    size_t level = 1;
    while (level < t.text.size() && t.text[level] == '=') ++level;
    level -= 1;
    const std::string close = "]" + std::string(level, '=') + "]";
    if (t.text.size() < 2 * close.size() || t.text.compare(t.text.size() - close.size(), close.size(), close) != 0)
        return std::nullopt;
    return t.text.substr(close.size(), t.text.size() - 2 * close.size());
}

// The offsets of the literals spelling `from` that are assigned to a plain
// variable (local x = "intro", x = "intro", local a, x = 1, "intro") which
// the file then passes as the first argument of a `kind` call
// (Cutscene.Play(x)). The assignment and the call must mean the same
// variable: the same local by lua::definitions() scope, or both global.
std::set<size_t> seqNameVars(const std::string& s, SeqKind kind, const std::string& from,
                             std::span<const char* const> fns) {
    std::set<size_t> out;
    const LuaLex x = lexLua(s);
    const std::vector<LuaTok>& t = x.toks;
    const std::string table = kind == SeqKind::Cutscene ? "Cutscene" : "Animation";
    auto at = [&](size_t k) -> const LuaTok* { return k < t.size() ? &t[k] : nullptr; };
    auto member = [&](size_t k) { return k > 0 && (opTok(t[k - 1], ".") || opTok(t[k - 1], ":")); };
    struct Use {
        std::string name;
        lua::Pos pos;
    };
    std::vector<Use> calls;
    for (size_t k = 0; k < t.size(); ++k) {
        if (!nameTok(t[k]) || t[k].text != table || member(k)) continue;
        const LuaTok *dot = at(k + 1), *fn = at(k + 2), *open = at(k + 3), *arg = at(k + 4), *next = at(k + 5);
        if (!dot || !opTok(*dot, ".") || !fn || !open || !opTok(*open, "(") || !arg || !nameTok(*arg) || !next)
            continue;
        if (std::find_if(fns.begin(), fns.end(), [&](const char* f) { return fn->text == f; }) == fns.end()) continue;
        if (opTok(*next, ")") || opTok(*next, ",")) calls.push_back({arg->text, arg->pos});
    }
    if (calls.empty()) return out;
    const std::vector<lua::Definition> defs = lua::definitions(x.lines);
    // The local `name` means at p (the innermost, the last declared), or -1: a global.
    auto resolve = [&](const std::string& name, lua::Pos p) {
        int best = -1;
        for (size_t i = 0; i < defs.size(); ++i) {
            const lua::Definition& d = defs[i];
            const bool scoped = d.kind == lua::DefKind::Local || d.kind == lua::DefKind::LocalFunction ||
                                d.kind == lua::DefKind::Parameter;
            if (!scoped || d.name != name || !d.visibleAt(p) || p < d.pos) continue;
            if (best < 0 || defs[size_t(best)].pos < d.pos) best = int(i);
        }
        return best;
    };
    std::vector<int> callVars;
    for (const Use& c : calls) callVars.push_back(resolve(c.name, c.pos));
    auto keyword = [&](const LuaTok& tk, const char* w) { return tk.kind == lua::Tok::Keyword && tk.text == w; };
    std::vector<char> brackets;  // open ( [ {, innermost last
    for (size_t k = 0; k < t.size(); ++k) {
        const LuaTok& tk = t[k];
        if (tk.kind == lua::Tok::Operator) {
            if (tk.text == "(" || tk.text == "[" || tk.text == "{")
                brackets.push_back(tk.text[0]);
            else if ((tk.text == ")" || tk.text == "]" || tk.text == "}") && !brackets.empty())
                brackets.pop_back();
            continue;
        }
        if (!nameTok(tk) || member(k)) continue;
        if (!brackets.empty() && brackets.back() == '{') continue;  // a table field, { x = "intro" }
        if (k > 0 && (opTok(t[k - 1], ",") || keyword(t[k - 1], "for"))) continue;
        // name {, name} = expr {, expr}
        std::vector<size_t> names{k};
        size_t j = k + 1;
        while (j + 1 < t.size() && opTok(t[j], ",") && nameTok(t[j + 1])) {
            names.push_back(j + 1);
            j += 2;
        }
        if (j >= t.size() || !opTok(t[j], "=")) continue;
        ++j;
        for (size_t e = 0; j < t.size(); ++e, j += 2) {
            const LuaTok& v = t[j];
            const bool simple =
                v.kind == lua::Tok::String || v.kind == lua::Tok::Number || v.kind == lua::Tok::Constant || nameTok(v);
            if (!simple) break;
            const LuaTok* after = at(j + 1);
            const bool more = after && opTok(*after, ",");
            // The literal is the whole expression: what follows starts the next statement.
            const bool ends = !after || more || opTok(*after, ";") ||
                              (after->kind == lua::Tok::Keyword && after->text != "and" && after->text != "or") ||
                              nameTok(*after);
            if (!ends) break;
            if (e < names.size() && plainString(v) == from) {
                const LuaTok& n = t[names[e]];
                const int var = resolve(n.text, n.pos);
                for (size_t c = 0; c < calls.size(); ++c)
                    if (calls[c].name == n.text && callVars[c] == var) {
                        out.insert(v.off);
                        break;
                    }
            }
            if (!more) break;
        }
        k = names.back();
    }
    return out;
}

// The lines (from 1) of the string literals whose text is `name`, but those
// at the offsets in `skip`.
std::vector<int> literalLines(const std::string& lua, const std::string& name, const std::set<size_t>& skip) {
    std::vector<int> out;
    for (const LuaTok& t : lexLua(lua).toks)
        if (stringText(t) == name && !skip.count(t.off)) out.push_back(t.pos.line + 1);
    return out;
}

// The offsets (of the opening quote) of the literals a `kind` rename of
// `from` rewrites: the direct-call ones, Cutscene.Play("intro"), and those
// held in a variable such a call is passed.
std::set<size_t> seqLiterals(const std::string& s, SeqKind kind, const std::string& from) {
    static const char* const cutsceneFns[] = {"Play"};
    static const char* const animationFns[] = {"Play", "Stop", "IsPlaying", "Pause", "Resume", "IsPaused"};
    const bool cs = kind == SeqKind::Cutscene;
    const std::string table = cs ? "Cutscene" : "Animation";
    const std::span<const char* const> fns =
        cs ? std::span<const char* const>(cutsceneFns) : std::span<const char* const>(animationFns);
    // Literals held in a variable that such a call is passed.
    const std::set<size_t> vars = seqNameVars(s, kind, from, fns);
    std::set<size_t> out;
    auto skipSpace = [&](size_t i) {
        while (i < s.size() && spaceChar(s[i])) ++i;
        return i;
    };
    size_t i = 0;
    while (i < s.size()) {
        const char c = s[i];
        size_t after = 0;
        if (c == '-' && i + 1 < s.size() && s[i + 1] == '-') {
            const int level = longOpen(s, i + 2, &after);
            if (level >= 0) {
                i = longClose(s, after, level);
            } else {
                const size_t nl = s.find('\n', i);
                i = nl == std::string::npos ? s.size() : nl + 1;
            }
            continue;
        }
        if (c == '"' || c == '\'') {
            const size_t open = i;
            for (++i; i < s.size() && s[i] != c && s[i] != '\n'; ++i)
                if (s[i] == '\\') ++i;
            if (vars.count(open) && i < s.size() && s[i] == c) out.insert(open);
            ++i;
            continue;
        }
        if (c == '[') {
            const int level = longOpen(s, i, &after);
            i = level >= 0 ? longClose(s, after, level) : i + 1;
            continue;
        }
        if (!identChar(c) || std::isdigit(uint8_t(c))) {
            if (std::isdigit(uint8_t(c)))
                while (i < s.size() && (identChar(s[i]) || s[i] == '.')) ++i;
            else
                ++i;
            continue;
        }
        size_t end = i;
        while (end < s.size() && identChar(s[end])) ++end;
        const std::string word = s.substr(i, end - i);
        // Not a field of something else (x.Cutscene, x:Cutscene).
        size_t back = i;
        while (back > 0 && spaceChar(s[back - 1])) --back;
        const bool member =
            back > 0 && (s[back - 1] == ':' || (s[back - 1] == '.' && (back < 2 || s[back - 2] != '.')));
        i = end;
        if (word != table || member) continue;
        size_t j = skipSpace(end);
        if (j >= s.size() || s[j] != '.') continue;
        j = skipSpace(j + 1);
        size_t fe = j;
        while (fe < s.size() && identChar(s[fe])) ++fe;
        const std::string fn = s.substr(j, fe - j);
        bool known = false;
        for (const char* f : fns) known |= fn == f;
        if (!known) continue;
        j = skipSpace(fe);
        if (j < s.size() && s[j] == '(') j = skipSpace(j + 1);  // Cutscene.Play "intro" is a call too
        if (j >= s.size() || (s[j] != '"' && s[j] != '\'')) continue;
        const char q = s[j];
        size_t k = j + 1;
        while (k < s.size() && s[k] != q && s[k] != '\\' && s[k] != '\n') ++k;
        if (k >= s.size() || s[k] != q) continue;  // escapes or unfinished: the scanner above takes it
        if (s.compare(j + 1, k - j - 1, from) == 0 && k - j - 1 == from.size()) out.insert(j);
        i = k + 1;
    }
    return out;
}

}  // namespace

std::string renameSeqInLua(const std::string& s, SeqKind kind, const std::string& from, const std::string& to,
                           int* count) {
    const std::set<size_t> lits = seqLiterals(s, kind, from);
    std::string out;
    size_t copied = 0;  // s[copied..] is not in `out` yet
    for (size_t open : lits) {
        const size_t close = s.find(s[open], open + 1);  // no escapes: seqLiterals checked
        out.append(s, copied, open + 1 - copied);
        out += quoteLua(to, s[open]);
        copied = close;
    }
    out.append(s, copied, std::string::npos);
    if (count) *count = int(lits.size());
    return out;
}

namespace {

// Every `op` block whose field is `from` gets `to`.
void renameFields(std::vector<splash::Block>& list, std::string_view op, const std::string& from, const std::string& to,
                  int* n) {
    for (splash::Block& b : list) {
        if (b.op == op && b.field == from) {
            b.field = to;
            ++*n;
        }
        renameFields(b.args, op, from, to, n);
        for (std::vector<splash::Block>& body : b.bodies) renameFields(body, op, from, to, n);
    }
}

std::string renameInBlocks(const std::string& text, std::string_view op, const std::string& from, const std::string& to,
                           int* count) {
    int n = 0;
    if (count) *count = 0;
    splash::BlockScript script;
    try {
        script = splash::parseBlocks(text, "");
    } catch (const std::exception&) {
        return text;
    }
    for (splash::BlockStack& st : script.stacks) renameFields(st.blocks, op, from, to, &n);
    if (count) *count = n;
    return n ? splash::saveBlocks(script) : text;
}

}  // namespace

std::string renameSeqInBlocks(const std::string& text, SeqKind kind, const std::string& from, const std::string& to,
                              int* count) {
    if (kind == SeqKind::Cutscene) return renameInBlocks(text, "play_cutscene", from, to, count);
    if (count) *count = 0;  // animations have no block
    return text;
}

std::string renameEventInLua(const std::string& lua, const std::string& from, const std::string& to, int* count) {
    const std::vector<LuaTok> t = lexLua(lua).toks;
    std::string out;
    size_t copied = 0;
    int n = 0;
    for (size_t i = 0; i + 2 < t.size(); ++i) {
        if (!nameTok(t[i]) || t[i].text != "TimelineEvents") continue;
        // Not a field of another table, but _G's is it.
        if (i > 0 && (t[i - 1].text == ":" || (t[i - 1].text == "." && !(i > 1 && t[i - 2].text == "_G")))) continue;
        const LuaTok& name = t[i + 2];
        const bool field = t[i + 1].text == "." && name.text == from;
        const bool quoted =
            t[i + 1].text == "[" && i + 3 < t.size() && t[i + 3].text == "]" && stringText(name) == from;
        if (!field && !quoted) continue;
        const size_t at = name.off + (quoted ? 1 : 0);
        out.append(lua, copied, at - copied);
        out += to;
        copied = at + from.size();
        ++n;
    }
    out.append(lua, copied, std::string::npos);
    if (count) *count = n;
    return out;
}

std::string renameEventInBlocks(const std::string& text, const std::string& from, const std::string& to, int* count) {
    return renameInBlocks(text, "on_timeline_event", from, to, count);
}

// A block script goes through renameSeqInBlocks, anything else is Lua.
static bool isBlocks(const std::string& path) { return std::filesystem::path(path).extension() == ".blocks"; }

std::vector<std::string> sceneScripts(const Document& doc) {
    std::vector<std::string> out;
    collectScripts(doc.scene().objects, out);
    const std::string& scene = doc.scene().settings.script;
    if (!scene.empty() && std::find(out.begin(), out.end(), scene) == out.end()) out.push_back(scene);
    return out;
}

namespace {

// Runs `step` with `rewrite` over the text of the scene's scripts on disk, as
// one undo step. `scanned` gets each script read, its text as it stands after.
ScriptRenames renameWithScripts(Document& doc, std::unique_ptr<Command> step,
                                const std::function<std::string(const std::string& text, bool blocks, int* n)>& rewrite,
                                std::vector<std::pair<std::string, std::string>>* scanned) {
    ScriptRenames result;
    std::vector<RenameCommand::File> files;
    std::map<std::string, int> refs;
    // An unsaved scene has no project to find its scripts in.
    if (!doc.projectRoot().empty())
        for (const std::string& p : sceneScripts(doc)) {
            const std::filesystem::path abs = doc.resolve(p);
            std::error_code ec;
            if (!std::filesystem::is_regular_file(abs, ec)) continue;  // missing: the inspector warns already
            const std::optional<std::string> text = readFile(abs);
            if (!text) {
                result.failed.push_back(p);
                continue;
            }
            if (scanned) scanned->emplace_back(p, *text);
            int n = 0;
            std::string after = rewrite(*text, isBlocks(p), &n);
            if (!n) continue;
            refs[p] = n;
            files.push_back({p, *text, std::move(after)});
        }
    const std::vector<RenameCommand::File> rewritten = files;
    auto cmd = std::make_unique<RenameCommand>(std::move(step), std::move(files));
    RenameCommand* raw = cmd.get();
    doc.execute(std::move(cmd));
    result.files = raw->written;
    for (const std::string& f : raw->written) result.refs += refs[f];
    for (const std::string& f : raw->failed) result.failed.push_back(f);
    if (scanned)
        for (auto& [p, text] : *scanned)
            for (const RenameCommand::File& f : rewritten)
                if (f.path == p && std::find(raw->written.begin(), raw->written.end(), p) != raw->written.end())
                    text = f.after;
    return result;
}

}  // namespace

int timelineEventUses(const Document& doc, int id) {
    int n = 0;
    auto count = [&](const std::vector<CutsceneTrack>& tracks) {
        for (const CutsceneTrack& t : tracks)
            if (t.type == TrackType::LuaEvent)
                for (const Keyframe& k : t.keyframes) n += std::lround(k.value[0]) == id;
    };
    for (const splash::Cutscene& c : doc.scene().cutscenes) count(c.tracks);
    for (const splash::Animation& a : doc.scene().animations) count(a.tracks);
    return n;
}

bool renameTimelineEvent(Document& doc, int id, const std::string& name, ScriptRenames* scripts) {
    const std::vector<splash::TimelineEvent>& now = doc.scene().timelineEvents;
    if (!splash::isLuaName(name)) return false;
    std::vector<splash::TimelineEvent> after = now;
    std::string old;
    for (splash::TimelineEvent& e : after) {
        if (e.name == name) return false;
        if (e.id != id) continue;
        old = e.name;
        e.name = name;
    }
    if (old.empty()) return false;
    ScriptRenames r = renameWithScripts(
        doc, std::make_unique<TimelineEventsCommand>(now, std::move(after)),
        [&](const std::string& text, bool blocks, int* n) {
            return blocks ? renameEventInBlocks(text, old, name, n) : renameEventInLua(text, old, name, n);
        },
        nullptr);
    if (scripts) *scripts = std::move(r);
    return true;
}

bool removeTimelineEvent(Document& doc, int id) {
    const std::vector<splash::TimelineEvent>& now = doc.scene().timelineEvents;
    if (timelineEventUses(doc, id)) return false;
    std::vector<splash::TimelineEvent> after = now;
    if (!std::erase_if(after, [&](const splash::TimelineEvent& e) { return e.id == id; })) return false;
    doc.execute(std::make_unique<TimelineEventsCommand>(now, std::move(after)), false);
    return true;
}

bool renameSequence(Document& doc, SeqRef ref, const std::string& name, ScriptRenames* scripts) {
    if (!valid(doc, ref) || *seqName(doc, ref) == name || !seqNameProblem(doc, ref, name).empty()) return false;
    const std::string old = *seqName(doc, ref);
    std::vector<splash::Cutscene> cs = doc.scene().cutscenes;
    std::vector<splash::Animation> as = doc.scene().animations;
    (ref.kind == SeqKind::Cutscene ? cs[size_t(ref.index)].name : as[size_t(ref.index)].name) = name;
    std::vector<std::pair<std::string, std::string>> scanned;  // path, text as it stands now
    ScriptRenames result = renameWithScripts(
        doc,
        std::make_unique<TimelineCommand>(doc.scene().cutscenes, doc.scene().animations, std::move(cs), std::move(as),
                                          std::string()),
        [&](const std::string& text, bool blocks, int* n) {
            return blocks ? renameSeqInBlocks(text, ref.kind, old, name, n)
                          : renameSeqInLua(text, ref.kind, old, name, n);
        },
        &scanned);
    // What still spells the old name, but for the literals that name the
    // other kind of sequence.
    const SeqKind other = ref.kind == SeqKind::Cutscene ? SeqKind::Animation : SeqKind::Cutscene;
    for (const auto& [p, text] : scanned) {
        if (isBlocks(p)) continue;  // a block names a cutscene in its field, never in a loose literal
        for (int line : literalLines(text, old, seqLiterals(text, other, old)))
            result.leftovers.push_back(p + ":" + std::to_string(line));
    }
    if (scripts) *scripts = std::move(result);
    return true;
}

bool removeSequence(Document& doc, SeqRef ref) {
    if (!valid(doc, ref)) return false;
    std::vector<splash::Cutscene> cs = doc.scene().cutscenes;
    std::vector<splash::Animation> as = doc.scene().animations;
    if (ref.kind == SeqKind::Cutscene)
        cs.erase(cs.begin() + ref.index);
    else
        as.erase(as.begin() + ref.index);
    doc.execute(std::make_unique<TimelineCommand>(doc.scene().cutscenes, doc.scene().animations, std::move(cs),
                                                  std::move(as), std::string()));
    return true;
}

SeqRef shownAfterRemove(const Document& doc, SeqRef open, SeqRef removed) {
    if (open.kind == removed.kind && removed.index < open.index) --open.index;  // it moved down
    if (valid(doc, open)) return open;
    const std::vector<SeqRef> all = allSequences(doc);
    return all.empty() ? SeqRef{} : all.front();
}

}  // namespace editor
