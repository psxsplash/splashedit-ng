#include "editor/lua_editor_view.hh"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>

#include "blocks.hh"
#include "editor/blocks_view.hh"
#include "editor/lua_editor.hh"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets.h"
#include "editor/lua_editor_view/internal.hh"

namespace ui {

using namespace theme;
namespace lua = editor::lua;
using namespace lua_view;

ScriptTabs::ScriptTabs() = default;
ScriptTabs::~ScriptTabs() = default;

static std::string utf8(const std::filesystem::path& p) {
    std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

static bool isBlocksFile(const std::filesystem::path& p) { return p.extension() == ".blocks"; }

// A block script's text; blank (a file not written yet) is an empty script.
static std::optional<splash::BlockScript> readBlocks(const std::string& text, const std::string& name, std::string* error) {
    if (text.find_first_not_of(" \t\r\n") == std::string::npos) return splash::BlockScript{};
    try {
        return splash::parseBlocks(text, name);
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return std::nullopt;
    }
}

// The block editor catches up with the buffer when something else changed
// it (opened, reloaded, rewritten): one undo step there, as in the buffer.
void lua_view::syncBlocks(ScriptTabs::Tab& t) {
    lua::Buffer& b = t.script.buffer;
    if (t.blocksSynced && b.revision() == t.blocksRev) return;
    std::string err;
    std::optional<splash::BlockScript> s = readBlocks(b.text(), t.script.title(), &err);
    if (!s) {
        t.blocks->error = err;
    } else if (!t.blocksSynced || !t.blocks->error.empty()) {
        t.blocks->error.clear();
        t.blocks->reset(std::move(*s));
    } else {
        t.blocks->commit(std::move(*s));
    }
    t.blocksSynced = true;
    t.blocksRev = b.revision();
}

void lua_view::replaceAll(lua::Buffer& b, const std::string& text) {
    b.breakUndoMerge();
    b.replace({0, 0}, {b.lineCount() - 1, (int)b.line(b.lineCount() - 1).size()}, text);
    b.breakUndoMerge();
    b.moveTo({0, 0});
}

// What the block editor did this frame, into the buffer: an edit replaces
// the text, an undo or redo steps the buffer the same way (and writes the
// text when the buffer's step was not the same one).
void lua_view::applyBlocks(ScriptTabs::Tab& t, const BlocksView::Result& res) {
    lua::Buffer& b = t.script.buffer;
    for (const BlocksView::Result::Op& op : res.ops) {
        if (op.kind == BlocksView::Result::Op::Edit) {
            replaceAll(b, op.text);
            continue;
        }
        const bool stepped = op.kind == BlocksView::Result::Op::Undo ? b.undo() : b.redo();
        bool same = stepped && b.text() == op.text;
        if (stepped && !same) {
            std::optional<splash::BlockScript> now = readBlocks(b.text(), std::string(), nullptr);
            same = now && *now == t.blocks->script();
        }
        if (!same) replaceAll(b, op.text);
    }
    t.blocksRev = b.revision();
}

bool ScriptTabs::open(const std::filesystem::path& file, std::string* error) {
    std::error_code ec;
    std::filesystem::path want = std::filesystem::weakly_canonical(file, ec);
    if (ec) want = file;
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        std::filesystem::path have = std::filesystem::weakly_canonical(m_tabs[i]->script.path(), ec);
        if ((ec ? m_tabs[i]->script.path() : have) == want) {
            for (auto& t : m_tabs) t->focused = false;
            m_active = (int)i;
            m_tabs[i]->focused = true;
            return true;
        }
    }
    auto t = std::make_unique<Tab>();
    if (!t->script.open(file, error)) return false;
    if (isBlocksFile(file)) {
        t->blocks = std::make_unique<BlocksView>();
        syncBlocks(*t);
    } else {
        t->script.diagnose();
    }
    t->focused = true;
    t->lastInput = ImGui::GetTime();
    for (auto& o : m_tabs) o->focused = false;
    m_tabs.push_back(std::move(t));
    m_active = (int)m_tabs.size() - 1;
    return true;
}

bool ScriptTabs::showLine(const std::filesystem::path& file, int line, std::string* error) {
    if (!open(file, error)) return false;
    Tab& t = *m_tabs[size_t(m_active)];
    lua::Buffer& b = t.script.buffer;
    const int l = std::clamp(line - 1, 0, std::max(0, b.lineCount() - 1));
    b.moveTo(lua::Pos{l, 0});
    t.reveal = t.revealCenter = true;
    return true;
}

bool ScriptTabs::hasKeyboard() const { return m_active >= 0 && m_active < (int)m_tabs.size() && m_tabs[m_active]->focused; }

int ScriptTabs::dirtyCount() const {
    int n = 0;
    for (const auto& t : m_tabs) n += t->script.dirty();
    return n;
}

bool ScriptTabs::saveAll(std::string* error) {
    bool ok = true;
    for (auto& t : m_tabs) {
        if (!t->script.dirty()) continue;
        std::string err;
        if (t->script.save(&err)) {
            t->diskChanged = t->diskDeleted = false;
            m_saved.push_back(t->script.path());
        } else if (ok) {
            ok = false;
            if (error) *error = err;
        }
    }
    return ok;
}

void ScriptTabs::closeAll() {
    m_tabs.clear();
    if (m_active >= 0) m_active = kScene;
    m_closing = -1;
}

void ScriptTabs::moved(const std::filesystem::path& from, const std::filesystem::path& to) {
    const std::filesystem::path f = from.lexically_normal(), t = to.lexically_normal();
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        std::unique_ptr<Tab>& tab = m_tabs[i];
        const std::filesystem::path p = tab->script.path().lexically_normal();
        if (p == f && isBlocksFile(f) != isBlocksFile(t)) {
            // Blocks turned into Lua (or back, on undo): the tab is another
            // kind of editor now. Close it and open the file where it is.
            const bool wasActive = m_active == (int)i;
            const int keep = m_active;
            m_tabs.erase(m_tabs.begin() + i);
            if (m_closing == (int)i) m_closing = -1;
            if (m_converting == (int)i) m_converting = -1;
            if (m_menuFor == (int)i) m_menuFor = -1;
            std::string err;
            auto nt = std::make_unique<Tab>();
            if (nt->script.open(t, &err)) {
                if (isBlocksFile(t)) {
                    nt->blocks = std::make_unique<BlocksView>();
                    syncBlocks(*nt);
                } else {
                    nt->script.diagnose();
                }
                nt->lastInput = ImGui::GetTime();
                m_tabs.insert(m_tabs.begin() + i, std::move(nt));
                m_active = keep;
                if (wasActive)
                    for (size_t k = 0; k < m_tabs.size(); ++k) m_tabs[k]->focused = k == i;
            } else {
                if (m_active > (int)i || m_active >= (int)m_tabs.size()) --m_active;
                if (m_active < 0 && keep >= 0) m_active = kScene;  // a fixed tab in front stays there
            }
            continue;
        }
        if (p == f) {
            tab->script.setPath(t);
            continue;
        }
        // Under a moved folder: the same place under its new path.
        const std::filesystem::path rel = p.lexically_relative(f);
        if (!rel.empty() && *rel.begin() != "..") tab->script.setPath(t / rel);
    }
}

void ScriptTabs::reloadFromDisk() {
    for (auto& t : m_tabs) {
        if (t->script.dirty()) continue;
        lua::Script fresh;
        if (!fresh.open(t->script.path(), nullptr) || fresh.buffer.text() == t->script.buffer.text()) continue;
        const lua::Pos at = t->script.buffer.cursor();
        if (!t->script.open(t->script.path(), nullptr)) continue;
        t->script.buffer.moveTo(t->script.buffer.clamp(at));
        if (t->blocks) t->blocksSynced = false;  // a fresh start, as the buffer's undo is
        else t->script.diagnose();
    }
}

int ScriptTabs::rewriteUnsaved(const std::vector<std::filesystem::path>& files,
                               const std::function<std::string(const std::string&)>& fn) {
    auto canon = [](const std::filesystem::path& p) {
        std::error_code ec;
        std::filesystem::path c = std::filesystem::weakly_canonical(p, ec);
        return ec ? p : c;
    };
    std::vector<std::filesystem::path> want;
    for (const auto& f : files) want.push_back(canon(f));
    int n = 0;
    for (auto& t : m_tabs) {
        if (t->blocks || !t->script.dirty() || std::find(want.begin(), want.end(), canon(t->script.path())) == want.end()) continue;
        lua::Buffer& b = t->script.buffer;
        const std::string before = b.text(), after = fn(before);
        if (after == before) continue;
        const lua::Pos at = b.cursor();
        b.breakUndoMerge();
        b.replace({0, 0}, {b.lineCount() - 1, (int)b.line(b.lineCount() - 1).size()}, after);
        b.breakUndoMerge();
        b.moveTo(b.clamp(at));
        ++n;
    }
    return n;
}

int ScriptTabs::rewriteUnsavedBlocks(const std::vector<std::filesystem::path>& files,
                                     const std::function<std::string(const std::string&)>& fn) {
    auto canon = [](const std::filesystem::path& p) {
        std::error_code ec;
        std::filesystem::path c = std::filesystem::weakly_canonical(p, ec);
        return ec ? p : c;
    };
    std::vector<std::filesystem::path> want;
    for (const auto& f : files) want.push_back(canon(f));
    int n = 0;
    for (auto& t : m_tabs) {
        if (!t->blocks || !t->script.dirty() || std::find(want.begin(), want.end(), canon(t->script.path())) == want.end()) continue;
        syncBlocks(*t);
        const std::string before = t->script.buffer.text(), after = fn(before);
        if (after == before || !readBlocks(after, std::string(), nullptr)) continue;
        replaceAll(t->script.buffer, after);
        syncBlocks(*t);  // one step in the block editor too
        ++n;
    }
    return n;
}

const ScriptTabs::Tab* ScriptTabs::tabOf(const std::filesystem::path& file) const {
    std::error_code ec;
    std::filesystem::path want = std::filesystem::weakly_canonical(file, ec);
    if (ec) want = file;
    for (const auto& t : m_tabs) {
        std::filesystem::path have = std::filesystem::weakly_canonical(t->script.path(), ec);
        if ((ec ? t->script.path() : have) == want) return t.get();
    }
    return nullptr;
}

std::optional<std::string> ScriptTabs::tabText(const std::filesystem::path& file) const {
    const Tab* t = tabOf(file);
    if (!t) return std::nullopt;
    return t->script.buffer.text();
}

std::optional<uint64_t> ScriptTabs::tabRevision(const std::filesystem::path& file) const {
    const Tab* t = tabOf(file);
    if (!t) return std::nullopt;
    return t->script.buffer.revision();
}

std::optional<std::filesystem::path> ScriptTabs::takeConvertRequest() {
    std::optional<std::filesystem::path> r;
    r.swap(m_convertRequest);
    return r;
}

std::vector<std::filesystem::path> ScriptTabs::takeSaved() {
    std::vector<std::filesystem::path> out;
    out.swap(m_saved);
    return out;
}

void ScriptTabs::close(int i) {
    if (i < 0 || i >= (int)m_tabs.size()) return;
    if (m_tabs[i]->script.dirty()) {
        m_closing = i;
        m_openClosePrompt = true;
        return;
    }
    m_tabs.erase(m_tabs.begin() + i);
    if (m_active > i || m_active >= (int)m_tabs.size()) --m_active;
    if (m_active >= 0) m_tabs[m_active]->focused = false;
}

void lua_view::saveTab(ScriptTabs& tabs, ScriptTabs::Tab& t, std::vector<std::filesystem::path>* saved) {
    std::string err;
    if (t.script.save(&err)) {
        t.diskChanged = t.diskDeleted = false;
        saved->push_back(t.script.path());
        tabs.notice = "Saved " + t.script.title();
        tabs.noticeBad = false;
    } else {
        tabs.notice = "Save failed: " + err;
        tabs.noticeBad = true;
    }
}

// Save, Don't save or Cancel for a changed tab being closed.
void ScriptTabs::closePrompt() {
    const char* id = "##scriptclose";
    if (m_openClosePrompt) {
        m_openClosePrompt = false;
        ImGui::OpenPopup(id);
    }
    if (m_closing < 0 || m_closing >= (int)m_tabs.size()) return;
    const float w = 420;
    ImVec2 d = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(d.x * 0.5f, d.y * 0.42f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::raised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::borderStrong);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space::lg, space::lg));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, radius::card);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    const bool open = ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
    if (!open) {
        m_closing = -1;
        return;
    }
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    float y = o.y;
    Tab& t = *m_tabs[m_closing];
    const std::string title = "Save changes to " + t.script.title() + "?";
    text(dl, ImVec2(o.x, y), f.semibold, type::title, color::text, title.c_str());
    y += 26;
    text(dl, ImVec2(o.x, y), f.regular, type::label, color::textDim, "Your changes are lost if you don't save them.");
    y += 34;
    auto width = [&](const char* l) { return space::md * 2 + measure(f.medium, type::body, l).x; };
    float bx = o.x + w - space::lg * 2 - width("Save");
    int done = 0;  // 1 save, 2 discard, 3 cancel
    if (button("save", ImVec2(bx, y), nullptr, "Save", ButtonKind::Primary) || ImGui::IsKeyPressed(ImGuiKey_Enter, false)) done = 1;
    bx -= space::sm + width("Don't save");
    if (button("discard", ImVec2(bx, y), nullptr, "Don't save", ButtonKind::Secondary)) done = 2;
    if (button("cancel", ImVec2(o.x, y), nullptr, "Cancel", ButtonKind::Ghost) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) done = 3;
    y += size::field + 6;
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(w - space::lg * 2, y - o.y));
    if (done) {
        ImGui::CloseCurrentPopup();
        int i = m_closing;
        if (done == 1) saveTab(*this, t, &m_saved);
        if (done == 2 || (done == 1 && !t.script.dirty())) {
            m_tabs.erase(m_tabs.begin() + i);
            if (m_active > i || m_active >= (int)m_tabs.size()) --m_active;
        }
        m_closing = -1;
    }
    ImGui::EndPopup();
}

// Save, Close and (for blocks) Convert to Lua..., on a script tab's right-click.
void ScriptTabs::tabMenu() {
    const char* id = "##scripttabmenu";
    if (m_openMenu) {
        m_openMenu = false;
        ImGui::OpenPopup(id);
    }
    if (!ImGui::IsPopupOpen(id)) return;
    if (m_menuFor < 0 || m_menuFor >= (int)m_tabs.size()) {
        if (ImGui::BeginPopup(id)) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        return;
    }
    const int i = m_menuFor;
    Tab& t = *m_tabs[i];
    std::vector<MenuItem> items;
    items.push_back({"Save", "", t.script.dirty() || t.diskDeleted, [this, i] { saveTab(*this, *m_tabs[i], &m_saved); }});
    items.push_back({"Close", "", true, [this, i] { close(i); }});
    if (t.blocks) {
        items.push_back({});
        items.push_back({"Convert to Lua...", "", true, [this, i] {
                             m_converting = i;
                             m_openConvert = true;
                         }});
    }
    float w, h;
    menuSize(items, &w, &h);
    placeMenu(m_menuPos, m_menuPos, w, &h);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
    const bool shown = ImGui::BeginPopup(id, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                                 ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(2);
    if (!shown) return;
    std::function<void()> run = menuRows(items, w, h, "tabs.menu");
    if (run || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (run) {
        m_menuFor = -1;
        run();
    }
}

// Convert or Cancel for a blocks tab turning into Lua.
void ScriptTabs::convertPrompt() {
    const char* id = "##scriptconvert";
    if (m_openConvert) {
        m_openConvert = false;
        ImGui::OpenPopup(id);
    }
    if (m_converting < 0 || m_converting >= (int)m_tabs.size() || !m_tabs[m_converting]->blocks) {
        m_converting = -1;
        return;
    }
    const float w = 460;
    ImVec2 d = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(d.x * 0.5f, d.y * 0.42f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::raised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::borderStrong);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space::lg, space::lg));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, radius::card);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    const bool open = ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
    if (!open) {
        m_converting = -1;
        return;
    }
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float inner = w - space::lg * 2;
    float y = o.y;
    Tab& t = *m_tabs[m_converting];
    const std::string title = "Convert " + t.script.title() + " to Lua?";
    text(dl, ImVec2(o.x, y), f.semibold, type::title, color::text, title.c_str());
    y += 26;
    // The body wraps at the prompt's width.
    {
        const std::string body = "The blocks become a Lua script and every reference to the script follows. "
                                 "The editor can't turn Lua back into blocks; Ctrl+Z undoes this.";
        std::string line, word;
        auto flush = [&]() {
            text(dl, ImVec2(o.x, y), f.regular, type::label, color::textDim, line.c_str());
            y += 18;
            line.clear();
        };
        for (size_t k = 0; k <= body.size(); ++k) {
            if (k == body.size() || body[k] == ' ') {
                const std::string next = line.empty() ? word : line + " " + word;
                if (!line.empty() && measure(f.regular, type::label, next.c_str()).x > inner) {
                    flush();
                    line = word;
                } else {
                    line = next;
                }
                word.clear();
            } else {
                word += body[k];
            }
        }
        if (!line.empty()) flush();
    }
    y += 16;
    auto width = [&](const char* l) { return space::md * 2 + measure(f.medium, type::body, l).x; };
    const float bx = o.x + inner - width("Convert");
    int done = 0;  // 1 convert, 2 cancel
    if (button("convert.ok", ImVec2(bx, y), nullptr, "Convert", ButtonKind::Primary) || ImGui::IsKeyPressed(ImGuiKey_Enter, false)) done = 1;
    if (button("convert.cancel", ImVec2(o.x, y), nullptr, "Cancel", ButtonKind::Ghost) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) done = 2;
    y += size::field + 6;
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(inner, y - o.y));
    if (done) {
        ImGui::CloseCurrentPopup();
        if (done == 1) {
            if (t.script.dirty()) saveTab(*this, t, &m_saved);
            if (!t.script.dirty()) m_convertRequest = t.script.path();
        }
        m_converting = -1;
    }
    ImGui::EndPopup();
}

// About once a second: a tab whose file changed on disk reloads when it has
// no unsaved edits, else asks (the bar over its editor). One whose file was
// deleted says so on its tab and offers Save or Close.
void ScriptTabs::pollDisk() {
    const double now = ImGui::GetTime();
    if (m_polledAt >= 0 && now - m_polledAt < 1.0) return;
    m_polledAt = now;
    for (auto& t : m_tabs) {
        const bool changed = t->script.changedOnDisk();
        if (changed && !t->script.dirty()) {
            std::string err;
            if (t->script.reload(&err)) t->compOpen = false;
        }
        t->diskChanged = changed && t->script.dirty();
        t->diskDeleted = t->script.deletedOnDisk();
    }
}

ImRect ScriptTabs::tabStrip(ImDrawList* dl, ImRect r) {
    closePrompt();
    tabMenu();
    convertPrompt();
    pollDisk();
    for (int i = 0; i < (int)m_tabs.size(); ++i) {
        if (!m_tabs[i]->closeAsked) continue;
        m_tabs[i]->closeAsked = false;
        close(i);
        break;  // the rest wait a frame: close() may be asking about this one
    }
    Fonts& f = fonts();
    const float h = size::panelHeader;
    ImRect strip(r.Min, ImVec2(r.Max.x, r.Min.y + h));
    dl->AddRectFilled(strip.Min, strip.Max, color::panel, radius::window);
    ImGui::PushID("scripttabs");
    float x = strip.Min.x + space::xs;
    // Empty is "none" for both: the fixed tabs (kScene, kUi, kTiles) are negative ids.
    std::optional<int> pick, closeIt;
    if (m_active == kTiles && !m_tilesTab) m_active = kScene;
    std::vector<int> order = {kScene, kUi};
    if (m_tilesTab) order.push_back(kTiles);
    for (int i = 0; i < (int)m_tabs.size(); ++i) order.push_back(i);
    for (int i : order) {
        const bool scene = i < 0;  // Scene, UI or Tilemap: no close button
        std::string label = i == kScene ? std::string("Scene") : i == kUi ? std::string("UI") : i == kTiles ? std::string("Tilemap") : m_tabs[i]->script.title();
        if (i >= 0 && m_tabs[i]->diskDeleted) label += " (deleted)";
        const bool blocksTab = i >= 0 && m_tabs[i]->blocks;
        const char* ic = i == kScene ? icon::box : i == kUi ? icon::layoutTemplate : i == kTiles ? icon::grid : blocksTab ? icon::layers : icon::fileCode;
        const float iw = measure(f.medium, type::icon, ic).x, tw = measure(f.medium, type::label, label.c_str()).x;
        const float w = space::md + iw + space::sm - 2 + tw + (scene ? space::md : 28);
        ImRect tr(ImVec2(x, strip.Min.y + space::xs), ImVec2(x + w, strip.Max.y));
        ImGui::PushID(i);
        nameRect(i == kScene ? std::string("tab.scene") : i == kUi ? std::string("tab.ui") : i == kTiles ? std::string("tab.tiles") : "tab." + std::to_string(i), tr);
        Hit hit = interact("tab", tr);
        const bool active = i == m_active;
        if (active) dl->AddRectFilled(tr.Min, tr.Max, color::raised, radius::button, ImDrawFlags_RoundCornersTop);
        else if (hit.hovered) dl->AddRectFilled(tr.Min, tr.Max, color::hover, radius::button, ImDrawFlags_RoundCornersTop);
        if (active) dl->AddRectFilled(ImVec2(tr.Min.x + 6, tr.Max.y - 2), ImVec2(tr.Max.x - 6, tr.Max.y), color::accent, 1);
        const float cy = tr.GetCenter().y;
        ImU32 icol = i == kScene ? color::textDim : i == kUi ? rgb(0xf2c25c) : i == kTiles ? rgb(0x7fcb55) : blocksTab ? blocks::events : rgb(0x5ccfe0);
        dl->AddText(f.medium, type::icon, ImVec2(tr.Min.x + space::md, cy - type::icon * 0.5f - 1), icol, ic);
        dl->AddText(f.medium, type::label, ImVec2(tr.Min.x + space::md + iw + space::sm - 2, cy - type::label * 0.5f - 1),
                    active ? color::text : color::textDim, label.c_str());
        if (i == kUi) tooltip("The scene's UI canvases: HUD, menus and prompts at PS1 resolution");
        if (i == kTiles) tooltip("The scene's tilemap: paint its cells with the brushes");
        if (!scene) {
            tooltip(utf8(m_tabs[i]->script.path()).c_str());
            ImRect cr(ImVec2(tr.Max.x - 24, cy - 8), ImVec2(tr.Max.x - 8, cy + 8));
            const bool dirty = m_tabs[i]->script.dirty();
            const bool overClose = cr.Contains(ImGui::GetIO().MousePos);
            if (hit.hovered && overClose) dl->AddRectFilled(cr.Min, cr.Max, color::active, radius::field);
            if (dirty && !(hit.hovered && overClose)) dl->AddCircleFilled(cr.GetCenter(), 3.5f, color::text);
            else if (hit.hovered || active)
                dl->AddText(f.medium, type::caption, cr.GetCenter() - measure(f.medium, type::caption, icon::x) * 0.5f, color::textDim, icon::x);
            if (hit.clicked && overClose) closeIt = i;
            if (hit.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) closeIt = i;
            if (hit.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                m_menuFor = i;
                m_openMenu = true;
                m_menuPos = ImGui::GetIO().MousePos;
            }
        }
        if (hit.clicked && closeIt != i) pick = i;
        ImGui::PopID();
        x += w + space::xxs;
    }
    ImGui::PopID();
    if (pick) {
        for (auto& t : m_tabs) t->focused = false;
        m_active = *pick;
        if (m_active >= 0) m_tabs[m_active]->focused = true;
        if (namedRectsOn()) {
            // Scripted tests: which tab a click brought to the front.
            std::printf("scripttabs: active %s\n",
                        m_active == kScene ? "Scene" : m_active == kUi ? "UI" : m_active == kTiles ? "Tilemap" : m_tabs[m_active]->script.title().c_str());
            std::fflush(stdout);
        }
    }
    if (closeIt && *closeIt >= 0) close(*closeIt);
    return ImRect(ImVec2(r.Min.x, strip.Max.y), r.Max);
}

}  // namespace ui
