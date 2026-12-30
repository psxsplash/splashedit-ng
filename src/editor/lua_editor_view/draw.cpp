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
#include "editor/lua_editor_view.hh"
#include "editor/lua_editor_view/internal.hh"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui {

using namespace theme;
namespace lua = editor::lua;
using namespace lua_view;

void ScriptTabs::draw(ImDrawList* dl, ImRect r) {
    if (m_active < 0 || m_active >= (int)m_tabs.size()) return;
    Tab& t = *m_tabs[m_active];
    lua::Script& s = t.script;
    lua::Buffer& b = s.buffer;
    Fonts& f = fonts();
    ImFont* mono = f.mono ? f.mono : f.regular;
    if (t.chunkFor != s.path() || t.chunkProject != m_project) {
        t.chunkFor = s.path();
        t.chunkProject = m_project;
        t.chunk = m_project.empty() ? std::string() : editor::chunkOf(m_project, s.path());
    }
    ImGuiIO& io = ImGui::GetIO();
    const double now = ImGui::GetTime();
    const float fs = type::code, lineH = std::floor(fs * 1.5f);
    const float charW = mono->CalcTextSizeA(fs, FLT_MAX, 0, "M").x;
    ImGui::PushID(&t);
    g_cardBounds = r;

    dl->AddRectFilled(r.Min, r.Max, color::panel, radius::window, ImDrawFlags_RoundCornersBottom);
    const float statusH = 28, barW = 10;
    ImRect status(ImVec2(r.Min.x, r.Max.y - statusH), r.Max);
    ImRect area(r.Min, ImVec2(r.Max.x, status.Min.y));
    // The file changed on disk while this tab has unsaved edits, or was
    // deleted: a bar over the text with what to do about it.
    ImRect diskBar;
    auto width = [&](const char* l) { return space::md * 2 + measure(f.medium, type::body, l).x; };
    auto diskBarFrame = [&](const char* what, const char* detail) {
        const float bh = 38;
        ImRect bar(area.Min, ImVec2(area.Max.x, area.Min.y + bh));
        diskBar = bar;
        area.Min.y = bar.Max.y;
        dl->AddRectFilled(bar.Min, bar.Max, color::warnSoft);
        dl->AddLine(ImVec2(bar.Min.x, bar.Max.y - 0.5f), ImVec2(bar.Max.x, bar.Max.y - 0.5f), color::border);
        const float cy = bar.GetCenter().y;
        float x = bar.Min.x + space::md;
        text(dl, ImVec2(x, cy - type::icon * 0.5f - 1), f.medium, type::icon, color::warn, icon::warning);
        x += measure(f.medium, type::icon, icon::warning).x + space::sm;
        text(dl, ImVec2(x, cy - type::label * 0.5f - 1), f.semibold, type::label, color::text, what);
        x += measure(f.semibold, type::label, what).x + space::sm;
        text(dl, ImVec2(x, cy - type::label * 0.5f - 1), f.regular, type::label, color::textDim, detail);
        return cy - size::field * 0.5f;
    };
    if (t.diskDeleted) {
        const float by = diskBarFrame("Deleted on disk.", "Save writes it again; Close drops the tab.");
        float bx = diskBar.Max.x - space::md - width("Close");
        if (button("closedeleted", ImVec2(bx, by), nullptr, "Close", ButtonKind::Secondary, nullptr,
                   "Close the tab. With unsaved edits it asks first.")) {
            t.closeAsked = true;
        }
        bx -= space::sm + width("Save");
        if (button("recreate", ImVec2(bx, by), nullptr, "Save", ButtonKind::Primary, nullptr,
                   "Write this text to the file again.")) {
            saveTab(*this, t, &m_saved);
            t.focused = true;
        }
    } else if (t.diskChanged) {
        const float by = diskBarFrame("Changed on disk.", "This tab has unsaved edits.");
        float bx = diskBar.Max.x - space::md - width("Keep mine");
        if (button("keepmine", ImVec2(bx, by), nullptr, "Keep mine", ButtonKind::Secondary, nullptr,
                   "Keep editing your text; saving overwrites the file.")) {
            s.keepMine();
            t.diskChanged = false;
            t.focused = true;
        }
        bx -= space::sm + width("Reload");
        if (button("reload", ImVec2(bx, by), nullptr, "Reload", ButtonKind::Primary, nullptr,
                   "Read the file again. Ctrl+Z gets your edits back.")) {
            std::string err;
            if (s.reload(&err)) {
                t.diskChanged = false;
                t.focused = true;
                t.compOpen = false;
                t.reveal = true;
            } else {
                notice = "Reload failed: " + err;
                noticeBad = true;
            }
        }
    }
    if (t.blocks) {
        syncBlocks(t);
        const BlocksView::Result res = t.blocks->draw(dl, ImRect(area.Min, r.Max), &t.focused, m_blockContext);
        applyBlocks(t, res);
        if (res.save) saveTab(*this, t, &m_saved);
        ImGui::PopID();
        return;
    }
    int digits = 3;
    for (int n = b.lineCount(); n >= 1000; n /= 10) ++digits;
    const float gutterW = digits * charW + 30;
    ImRect body(ImVec2(area.Min.x + gutterW, area.Min.y), ImVec2(area.Max.x - barW, area.Max.y));
    const float padTop = space::sm, padLeft = 6;
    auto origin = [&] { return ImVec2(body.Min.x + padLeft - t.scroll.x, body.Min.y + padTop - t.scroll.y); };
    auto xOf = [&](int line, int col) { return origin().x + lua::columnOf(b.line(line), col) * charW; };
    auto yOf = [&](int line) { return origin().y + line * lineH; };
    auto posAt = [&](ImVec2 m) {
        int line = std::clamp((int)std::floor((m.y - origin().y) / lineH), 0, b.lineCount() - 1);
        int column = std::max(0, (int)std::floor((m.x - origin().x) / charW + 0.5f));
        return lua::Pos{line, lua::byteAt(b.line(line), column)};
    };

    // The compile check runs once typing pauses.
    if (b.revision() != t.seenRevision) {
        t.seenRevision = b.revision();
        t.lastEdit = now;
    }
    if (now - t.lastEdit > 0.25) s.diagnose();
    const lua::Diagnostic& diag = s.diagnostic();

    // --- Mouse ---
    const lua::Pos before = b.cursor();
    const uint64_t revBefore = b.revision();
    ImGui::SetCursorScreenPos(area.Min);
    // The find bar's buttons, drawn later on top, take the clicks over it.
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##code", ImMax(ImVec2(area.GetWidth() - barW, area.GetHeight()), ImVec2(1, 1)));
    const bool hovered = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    const ImGuiID codeId = ImGui::GetItemID();
    const ImVec2 mouse = io.MousePos;
    const bool overPopup = (t.compOpen && t.compRect.Contains(mouse)) || (t.findOpen && t.findRect.Contains(mouse));
    if (hovered && !overPopup && mouse.x >= body.Min.x)
        ImGui::SetMouseCursor(io.KeyCtrl ? ImGuiMouseCursor_Hand : ImGuiMouseCursor_TextInput);
    else if (hovered && !overPopup && m_bps && !t.chunk.empty())
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    // Breakpoints: a click in the gutter of a Lua tab inside the project.
    const bool bpGutter = m_bps && !t.chunk.empty() && hovered && !overPopup && mouse.x < body.Min.x;
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) t.gutterPress = bpGutter;
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && bpGutter) {
        const int line = posAt(mouse).line + 1;
        const bool on = m_bps->toggle(t.chunk, line);
        m_bpChanged = true;
        if (namedRectsOn()) {
            std::printf("luaeditor: breakpoint %s:%d %s, %d set\n", t.chunk.c_str(), line, on ? "on" : "off",
                        m_bps->count());
            std::fflush(stdout);
        }
    } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (hovered && !overPopup) {
            t.focused = true;
            t.lastInput = now;
            t.compOpen = false;
            t.peek = nullptr;
            lua::Pos p = posAt(mouse);
            int clicks = io.MouseClickedCount[0];
            if (io.KeyCtrl)
                gotoDefinition(t, p, now);
            else if (clicks == 2) {
                lua::Pos a, e;
                b.wordAt(p, &a, &e);
                b.select(a, e);
            } else if (clicks >= 3)
                b.select(lua::Pos{p.line, 0}, lua::Pos{p.line + 1, 0});
            else
                b.moveTo(p, io.KeyShift);
        } else if (!overPopup && !(t.compOpen && t.compRect.Contains(mouse)) && !diskBar.Contains(mouse)) {
            t.focused = false;
        }
    }
    if (held && ImGui::IsMouseDragging(ImGuiMouseButton_Left) && !io.KeyCtrl && !overPopup && !t.gutterPress) {
        b.moveTo(posAt(mouse), true);
        t.reveal = true;
    }
    if (hovered && !overPopup) {
        float wheel = io.MouseWheel, wheelH = io.MouseWheelH;
        if (io.KeyShift && wheelH == 0) std::swap(wheel, wheelH);
        t.scroll.y -= wheel * lineH * 3;
        t.scroll.x -= wheelH * charW * 6;
    }

    // --- Keyboard ---
    if (t.focused) {
        ImGuiContext& g = *GImGui;
        g.PlatformImeData.WantVisible = true;
        g.PlatformImeData.WantTextInput = true;
        g.PlatformImeData.InputPos = ImVec2(xOf(b.cursor().line, b.cursor().col), yOf(b.cursor().line));
        g.PlatformImeData.InputLineHeight = lineH;
        g.PlatformImeData.ViewportId = ImGui::GetWindowViewport()->ID;

        // Tab and Shift+Tab are the code's (indent, outdent, take a completion).
        // ImGui cycles keyboard focus on Tab even with keyboard navigation off,
        // to the first field in the window (the Scene filter, #262), unless
        // the key has an owner; owning it here keeps it for next frame's check.
        ImGui::SetKeyOwner(ImGuiKey_Tab, codeId);
        auto key = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, true); };
        const bool ctrl = io.KeyCtrl, shift = io.KeyShift, alt = io.KeyAlt;
        const int page = std::max(1, (int)(body.GetHeight() / lineH) - 1);
        using M = lua::Buffer::Move;
        bool used = false;
        if (t.compOpen) {
            int n = (int)t.comp.items.size();
            if (key(ImGuiKey_DownArrow))
                t.compSel = (t.compSel + 1) % n, used = true;
            else if (key(ImGuiKey_UpArrow))
                t.compSel = (t.compSel + n - 1) % n, used = true;
            else if (key(ImGuiKey_PageDown))
                t.compSel = std::min(n - 1, t.compSel + 8), used = true;
            else if (key(ImGuiKey_PageUp))
                t.compSel = std::max(0, t.compSel - 8), used = true;
            else if (key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter) || key(ImGuiKey_Tab))
                acceptCompletion(t), used = true;
            else if (key(ImGuiKey_Escape))
                t.compOpen = false, used = true;
        }
        if (!used) {
            if (key(ImGuiKey_LeftArrow)) b.move(ctrl ? M::WordLeft : M::Left, shift);
            if (key(ImGuiKey_RightArrow)) b.move(ctrl ? M::WordRight : M::Right, shift);
            if (key(ImGuiKey_UpArrow)) {
                if (ctrl)
                    t.scroll.y -= lineH;
                else
                    b.move(M::Up, shift);
            }
            if (key(ImGuiKey_DownArrow)) {
                if (ctrl)
                    t.scroll.y += lineH;
                else
                    b.move(M::Down, shift);
            }
            if (key(ImGuiKey_Home)) b.move(ctrl ? M::Top : M::Home, shift);
            if (key(ImGuiKey_End)) b.move(ctrl ? M::Bottom : M::End, shift);
            if (key(ImGuiKey_PageUp)) b.move(M::Up, shift, page), t.scroll.y -= page * lineH;
            if (key(ImGuiKey_PageDown)) b.move(M::Down, shift, page), t.scroll.y += page * lineH;
            if (key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter)) b.newline();
            if (key(ImGuiKey_Tab)) shift ? b.outdent() : b.indent();
            if (key(ImGuiKey_Backspace)) {
                if (ctrl && !b.hasSelection()) b.move(M::WordLeft, true);
                b.backspace();
                if (t.compOpen) openCompletion(t, t.compForced, m_blockContext);
            }
            if (key(ImGuiKey_Delete)) {
                if (ctrl && !b.hasSelection()) b.move(M::WordRight, true);
                b.del();
            }
            if (key(ImGuiKey_Escape)) {
                t.peek = nullptr;
                if (t.findOpen) t.findOpen = false;
            }
            if (key(ImGuiKey_F12)) gotoDefinition(t, b.cursor(), now);
            if (key(ImGuiKey_F3) && !t.query.empty()) {
                if (auto m = b.find(t.query, shift ? b.selStart() : b.selEnd(), !shift, t.opts))
                    b.select(m->first, m->second);
            }
            if (ctrl && !alt) {
                if (key(ImGuiKey_A)) b.selectAll();
                if (key(ImGuiKey_Z)) shift ? b.redo() : b.undo();
                if (key(ImGuiKey_Y)) b.redo();
                if (key(ImGuiKey_C) || key(ImGuiKey_X)) {
                    // Without a selection, the whole line.
                    bool cut = ImGui::IsKeyPressed(ImGuiKey_X, true);
                    if (!b.hasSelection()) {
                        lua::Pos c = b.cursor();
                        bool last = c.line + 1 >= b.lineCount();
                        ImGui::SetClipboardText((b.line(c.line) + "\n").c_str());
                        if (cut) {
                            if (last && c.line > 0)
                                b.select(lua::Pos{c.line - 1, (int)b.line(c.line - 1).size()},
                                         lua::Pos{c.line, (int)b.line(c.line).size()});
                            else
                                b.select(lua::Pos{c.line, 0},
                                         last ? lua::Pos{c.line, (int)b.line(c.line).size()} : lua::Pos{c.line + 1, 0});
                            b.del();
                        }
                    } else {
                        ImGui::SetClipboardText(b.selectedText().c_str());
                        if (cut) b.del();
                    }
                }
                if (key(ImGuiKey_V)) {
                    if (const char* clip = ImGui::GetClipboardText()) {
                        std::string paste;
                        for (const char* c = clip; *c; ++c)
                            if (*c != '\r') paste += *c;
                        b.insert(paste);
                    }
                }
                if (ImGui::IsKeyPressed(ImGuiKey_S, false)) saveTab(*this, t, &m_saved);
                // Ctrl+F finds, Ctrl+H finds and replaces.
                const bool findKey = ImGui::IsKeyPressed(ImGuiKey_F, false),
                           replaceKey = ImGui::IsKeyPressed(ImGuiKey_H, false);
                if (findKey || replaceKey) {
                    t.findOpen = true;
                    t.replaceOpen = replaceKey;
                    t.findFocus = true;
                    if (b.hasSelection() && b.selStart().line == b.selEnd().line) {
                        t.query = b.selectedText();
                        // Literally, with Regex on.
                        if (t.opts.regex) {
                            std::string q;
                            for (char c : t.query) {
                                if (std::strchr("\\^$.|?*+()[]{}", c)) q += '\\';
                                q += c;
                            }
                            t.query = q;
                        }
                    }
                }
                if (key(ImGuiKey_Slash)) b.toggleComment();
                if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) openCompletion(t, true, m_blockContext);
                if (ImGui::IsKeyPressed(ImGuiKey_W, false)) {
                    ImGui::PopID();
                    close(m_active);
                    return;
                }
            }
        }
        // Typed text. Ctrl+Alt is AltGr on some layouts, which types.
        for (ImWchar c : io.InputQueueCharacters) {
            if (c < 32 || c == 127 || (ctrl && !alt)) continue;
            char buf[5] = {};
            ImTextCharToUtf8(buf, c);
            b.type(buf);
            const bool word = c < 128 && (std::isalnum((int)c) || c == '_');
            if (word && !t.compOpen)
                openCompletion(t, false, m_blockContext);
            else if (c == '.' || c == ':')
                openCompletion(t, false, m_blockContext);
            else if (!word)
                t.compOpen = false;
        }
        io.InputQueueCharacters.resize(0);
    }
    if (b.cursor() != before || b.revision() != revBefore) {
        t.lastInput = now;
        t.reveal = true;
        if (b.cursor() != t.peekAt) t.peek = nullptr;
    }

    // The completion list follows the text; it closes when the cursor leaves the word.
    if (t.compOpen && (b.revision() != t.compRevision || b.cursor() != t.compCursor)) {
        lua::Pos c = b.cursor();
        if (c.line != t.comp.from.line || c < t.comp.from)
            t.compOpen = false;
        else {
            std::string keep = t.comp.items[t.compSel].label;
            openCompletion(t, t.compForced, m_blockContext);
            for (int i = 0; i < (int)t.comp.items.size(); ++i)
                if (t.comp.items[i].label == keep && !t.comp.prefix.empty()) t.compSel = i;
        }
    }

    // --- Scrolling ---
    const float viewH = body.GetHeight() - padTop, viewW = body.GetWidth() - padLeft;
    if (t.reveal) {
        lua::Pos c = b.cursor();
        float cy = c.line * lineH, cx = lua::columnOf(b.line(c.line), c.col) * charW;
        if (t.revealCenter)
            t.scroll.y = cy - viewH * 0.4f;
        else if (cy < t.scroll.y)
            t.scroll.y = cy;
        else if (cy + lineH > t.scroll.y + viewH)
            t.scroll.y = cy + lineH - viewH;
        if (cx < t.scroll.x + charW * 2)
            t.scroll.x = std::max(0.0f, cx - charW * 6);
        else if (cx > t.scroll.x + viewW - charW * 4)
            t.scroll.x = cx - viewW + charW * 8;
        t.reveal = t.revealCenter = false;
    }
    int widest = 0;
    for (const std::string& l : b.lines()) widest = std::max(widest, (int)l.size());
    t.scroll.y = std::clamp(t.scroll.y, 0.0f, std::max(0.0f, (b.lineCount() - 1) * lineH));
    t.scroll.x = std::clamp(t.scroll.x, 0.0f, std::max(0.0f, widest * charW + charW * 8 - viewW));

    // --- Text ---
    const int first = std::max(0, (int)(t.scroll.y / lineH) - 1);
    const int last = std::min(b.lineCount() - 1, first + (int)(body.GetHeight() / lineH) + 2);
    const lua::Pos cur = b.cursor();
    dl->PushClipRect(ImVec2(body.Min.x, area.Min.y), ImVec2(body.Max.x, area.Max.y), true);
    // Current line, find matches, selection, the line go-to-definition landed on.
    if (!b.hasSelection())
        dl->AddRectFilled(ImVec2(body.Min.x, yOf(cur.line)), ImVec2(body.Max.x, yOf(cur.line) + lineH),
                          code::currentLine);
    // The line the game is stopped at.
    const int stopLine = !t.chunk.empty() && t.chunk == m_stopChunk ? m_stopLine - 1 : -1;
    if (stopLine >= 0 && stopLine < b.lineCount())
        dl->AddRectFilled(ImVec2(body.Min.x, yOf(stopLine)), ImVec2(body.Max.x, yOf(stopLine) + lineH),
                          rgb(0xf0a43a, 44));
    if (t.flashLine >= 0 && now - t.flashAt < 1.0) {
        int a = (int)(90 * (1.0 - (now - t.flashAt)));
        dl->AddRectFilled(ImVec2(body.Min.x, yOf(t.flashLine)), ImVec2(body.Max.x, yOf(t.flashLine) + lineH),
                          rgb(0x8b7bff, a));
    }
    // The range In selection searches, then the matches.
    if (t.findOpen && t.opts.inSelection && b.findScope()) {
        auto [a, e] = *b.findScope();
        for (int l = std::max(first, a.line); l <= std::min(last, e.line); ++l) {
            float x0 = l == a.line ? xOf(l, a.col) : origin().x;
            float x1 = l == e.line ? xOf(l, e.col) : xOf(l, (int)b.line(l).size()) + charW * 0.6f;
            dl->AddRectFilled(ImVec2(x0, yOf(l)), ImVec2(x1, yOf(l) + lineH), code::scope);
        }
    }
    std::vector<std::pair<lua::Pos, lua::Pos>> found;
    if (t.findOpen && !t.query.empty()) found = b.matches(t.query, t.opts);
    for (const auto& [ma, mb] : found) {
        if (ma.line < first) continue;
        if (ma.line > last) break;
        dl->AddRectFilled(ImVec2(xOf(ma.line, ma.col), yOf(ma.line) + 1),
                          ImVec2(xOf(ma.line, mb.col), yOf(ma.line) + lineH - 1), code::match, 2);
    }
    if (b.hasSelection()) {
        lua::Pos a = b.selStart(), e = b.selEnd();
        for (int l = std::max(first, a.line); l <= std::min(last, e.line); ++l) {
            float x0 = l == a.line ? xOf(l, a.col) : origin().x;
            float x1 = l == e.line ? xOf(l, e.col) : xOf(l, (int)b.line(l).size()) + charW * 0.6f;
            dl->AddRectFilled(ImVec2(x0, yOf(l)), ImVec2(x1, yOf(l) + lineH), code::selection, 2);
        }
    }
    const std::vector<std::vector<lua::Token>>& toks = s.tokens();
    const float textOff = std::floor((lineH - fs) * 0.5f);
    std::string piece;
    for (int l = first; l <= last; ++l) {
        const std::string& line = b.line(l);
        const float y = yOf(l) + textOff;
        for (const lua::Token& tk : toks[l]) {
            float x = xOf(l, tk.col);
            if (x > body.Max.x) break;
            piece.assign(line, tk.col, tk.len);
            if (piece.find('\t') != std::string::npos) {
                // Tabs inside strings and comments, as spaces to the next stop.
                std::string out;
                int col = lua::columnOf(line, tk.col);
                for (char c : piece) {
                    if (c == '\t') {
                        int n = lua::Buffer::kTab - col % lua::Buffer::kTab;
                        out.append(n, ' ');
                        col += n;
                    } else {
                        out += c;
                        col += ((unsigned char)c & 0xc0) != 0x80;
                    }
                }
                piece = out;
            }
            dl->AddText(mono, fs, ImVec2(std::floor(x), y), tokColor(tk.kind), piece.c_str());
        }
    }
    // The compile error: a squiggle under the offending text, the message after the line.
    bool errorCard = false;  // the error's card is up; the name card waits
    if (!diag.ok() && diag.line < b.lineCount()) {
        const std::string& line = b.line(diag.line);
        int a = (int)line.find_first_not_of(" \t"), e = (int)line.size();
        if (a < 0) a = 0, e = 0;
        size_t near = diag.message.find("near '");
        if (near != std::string::npos) {
            size_t q = diag.message.find('\'', near + 6);
            std::string what = diag.message.substr(near + 6, q == std::string::npos ? std::string::npos : q - near - 6);
            size_t at = what.empty() ? std::string::npos : line.find(what);
            if (at != std::string::npos) a = (int)at, e = (int)(at + what.size());
        }
        float x0 = xOf(diag.line, a), x1 = std::max(xOf(diag.line, e), x0 + charW * 2);
        float y = yOf(diag.line) + lineH - 3;
        if (diag.line >= first && diag.line <= last) {
            squiggle(dl, x0, x1, y, color::bad);
            float mx = xOf(diag.line, (int)line.size()) + charW * 3;
            dl->AddRectFilled(ImVec2(mx - charW, yOf(diag.line) + 2), ImVec2(body.Max.x, yOf(diag.line) + lineH - 2),
                              rgb(0xef5a6f, 22), 3);
            dl->AddText(f.regular, type::label, ImVec2(mx, yOf(diag.line) + (lineH - type::label) * 0.5f - 1),
                        rgb(0xef5a6f, 220), diag.message.c_str());
        }
        // Hovering the squiggle shows the whole message.
        if (hovered && ImRect(ImVec2(x0, yOf(diag.line)), ImVec2(x1, yOf(diag.line) + lineH)).Contains(mouse) &&
            (errorCard = true))
            infoCard(ImVec2(mouse.x, yOf(diag.line) + lineH + 2), false, "Line " + std::to_string(diag.line + 1),
                     diag.message);
    }
    // The caret blinks, solid just after input.
    if (t.focused && std::fmod(now - t.lastInput, 1.06) < 0.62) {
        float x = std::floor(xOf(cur.line, cur.col));
        dl->AddRectFilled(ImVec2(x, yOf(cur.line) + 2), ImVec2(x + 2, yOf(cur.line) + lineH - 2), color::accent);
    }
    // Ctrl over a name: it is a link to its definition.
    lua::Pos mp = posAt(mouse);
    const bool overText = hovered && !overPopup && mouse.x >= body.Min.x && mp.col < (int)b.line(mp.line).size() &&
                          mouse.y < yOf(b.lineCount() - 1) + lineH;
    if (overText) {
        if (t.hoverPos != mp || t.hoverRevision != b.revision()) {
            lua::Lookup l = lua::lookup(b.lines(), mp);
            if (l.start != t.hover.start || l.end != t.hover.end || t.hoverRevision != b.revision()) t.hoverSince = now;
            t.hover = l;
            t.hoverPos = mp;
            t.hoverRevision = b.revision();
        }
        if ((t.hover.def || t.hover.api) && io.KeyCtrl) {
            float y = yOf(t.hover.start.line) + lineH - 3;
            dl->AddLine(ImVec2(xOf(t.hover.start.line, t.hover.start.col), y),
                        ImVec2(xOf(t.hover.end.line, t.hover.end.col), y), code::function);
        }
    } else {
        t.hoverPos = lua::Pos{-1, -1};
        t.hover = lua::Lookup();
    }
    dl->PopClipRect();

    // --- Gutter ---
    dl->PushClipRect(area.Min, ImVec2(body.Min.x, area.Max.y), true);
    char num[16];
    for (int l = first; l <= last; ++l) {
        std::snprintf(num, sizeof num, "%d", l + 1);
        float w = mono->CalcTextSizeA(fs, FLT_MAX, 0, num).x;
        dl->AddText(mono, fs, ImVec2(body.Min.x - 12 - w, yOf(l) + textOff),
                    l == cur.line ? color::textDim : code::lineNumber, num);
    }
    // Breakpoints, a faint one under the pointer, and the stopped line's arrow.
    if (m_bps && !t.chunk.empty()) {
        if (namedRectsOn()) {
            // Scripted runs: where to click for a line (line 1's top, the line height).
            static std::string last;
            char g[160];
            std::snprintf(g, sizeof g, "luaeditor: gutter %s x %.0f-%.0f line1 %.0f step %.0f", t.chunk.c_str(),
                          area.Min.x, body.Min.x, yOf(0), lineH);
            if (last != g) {
                last = g;
                std::printf("%s\n", g);
                std::fflush(stdout);
            }
        }
        auto it = m_bps->lines.find(t.chunk);
        if (it != m_bps->lines.end())
            for (int line : it->second)
                if (line - 1 >= first && line - 1 <= last)
                    dl->AddCircleFilled(ImVec2(area.Min.x + 11, yOf(line - 1) + lineH * 0.5f), 5.0f, rgb(0xe5484d));
        if (hovered && !overPopup && mouse.x < body.Min.x) {
            const int hl = posAt(mouse).line;
            if (!m_bps->has(t.chunk, hl + 1))
                dl->AddCircleFilled(ImVec2(area.Min.x + 11, yOf(hl) + lineH * 0.5f), 5.0f, rgb(0xe5484d, 90));
        }
    }
    if (stopLine >= first && stopLine <= last) {
        const float cy = yOf(stopLine) + lineH * 0.5f, x0 = area.Min.x + 5;
        dl->AddTriangleFilled(ImVec2(x0, cy - 5), ImVec2(x0 + 11, cy), ImVec2(x0, cy + 5), color::warn);
    }
    if (!diag.ok() && diag.line >= first && diag.line <= last) {
        ImVec2 c(area.Min.x + 11, yOf(diag.line) + lineH * 0.5f);
        dl->AddCircleFilled(c, 4.5f, color::bad);
        if (hovered && ImLengthSqr(mouse - c) < 81)
            infoCard(ImVec2(c.x + 10, c.y + 8), false, "Line " + std::to_string(diag.line + 1), diag.message);
    }
    dl->PopClipRect();

    // --- Scrollbar ---
    {
        const float contentH = (b.lineCount() - 1) * lineH + viewH;
        if (contentH > viewH + 1) {
            ImRect bar(ImVec2(area.Max.x - barW, area.Min.y + 2), ImVec2(area.Max.x - 2, area.Max.y - 2));
            float th = std::max(24.0f, bar.GetHeight() * viewH / contentH);
            float range = (b.lineCount() - 1) * lineH;
            float ty = bar.Min.y + (bar.GetHeight() - th) * (range > 0 ? t.scroll.y / range : 0);
            ImGui::SetCursorScreenPos(bar.Min);
            ImGui::InvisibleButton("##vbar", ImMax(bar.GetSize(), ImVec2(1, 1)));
            if (ImGui::IsItemActive() && bar.GetHeight() > th)
                t.scroll.y = std::clamp(t.scroll.y + io.MouseDelta.y * range / (bar.GetHeight() - th), 0.0f, range);
            bool on = ImGui::IsItemHovered() || ImGui::IsItemActive();
            dl->AddRectFilled(ImVec2(bar.Min.x + 1, ty), ImVec2(bar.Max.x - 1, ty + th),
                              on ? color::borderStrong : color::active, radius::pill);
            // Where the error is, on the bar.
            if (!diag.ok() && b.lineCount() > 1) {
                float ey = bar.Min.y + bar.GetHeight() * diag.line / (float)(b.lineCount() - 1);
                dl->AddRectFilled(ImVec2(bar.Min.x, ey - 1.5f), ImVec2(bar.Max.x, ey + 1.5f), color::bad);
            }
        }
    }

    // --- Find and replace bar ---
    drawFindBar(dl, io, t, b, f, body, area, found, notice, noticeBad);

    // --- Popups: completion, signature hint, docs ---
    const ImVec2 caret(xOf(cur.line, cur.col), yOf(cur.line));
    t.compRect = ImRect();
    if (t.compOpen && t.focused) {
        const int n = (int)t.comp.items.size(), rows = std::min(n, 10);
        const float rowH = 24, w = 460;
        t.compSel = std::clamp(t.compSel, 0, n - 1);
        if (t.compSel < t.compTop) t.compTop = t.compSel;
        if (t.compSel >= t.compTop + rows) t.compTop = t.compSel - rows + 1;
        // Inside the panel, as the cards are.
        float px = std::max(r.Min.x + 4, std::min(xOf(t.comp.from.line, t.comp.from.col) - 30, r.Max.x - w - 4));
        float h = rows * rowH + 8;
        bool below = caret.y + lineH + h < std::min(r.Max.y, ImGui::GetIO().DisplaySize.y) - 8;
        ImRect pr(ImVec2(px, below ? caret.y + lineH + 2 : caret.y - h - 2),
                  ImVec2(px + w, below ? caret.y + lineH + 2 + h : caret.y - 2));
        t.compRect = pr;
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        fg->AddRectFilled(pr.Min + ImVec2(0, 3), pr.Max + ImVec2(0, 6), rgb(0x000000, 80), radius::card);
        fg->AddRectFilled(pr.Min, pr.Max, color::raised, radius::card);
        fg->AddRect(pr.Min, pr.Max, color::borderStrong, radius::card);
        if (pr.Contains(mouse) && io.MouseWheel != 0)
            t.compTop = std::clamp(t.compTop - (int)io.MouseWheel * 3, 0, std::max(0, n - rows));
        for (int i = 0; i < rows; ++i) {
            int k = t.compTop + i;
            if (k >= n) break;
            const lua::Completion& c = t.comp.items[k];
            ImRect rr(ImVec2(pr.Min.x + 4, pr.Min.y + 4 + i * rowH),
                      ImVec2(pr.Max.x - 4, pr.Min.y + 4 + (i + 1) * rowH));
            if (rr.Contains(mouse) && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                t.compSel = k;
                acceptCompletion(t);
                t.focused = true;
                break;
            }
            if (k == t.compSel)
                fg->AddRectFilled(rr.Min, rr.Max, color::accentSoft, radius::field);
            else if (rr.Contains(mouse))
                fg->AddRectFilled(rr.Min, rr.Max, color::hover, radius::field);
            ImU32 bc;
            const char* badge = kindBadge(c.kind, &bc);
            ImRect br(ImVec2(rr.Min.x + 4, rr.Min.y + 4), ImVec2(rr.Min.x + 20, rr.Max.y - 4));
            fg->AddRectFilled(br.Min, br.Max, (bc & 0x00ffffff) | 0x30000000, 3);
            ImVec2 bs = mono->CalcTextSizeA(type::label, FLT_MAX, 0, badge);
            fg->AddText(mono, type::label, br.GetCenter() - bs * 0.5f, bc, badge);
            // The typed part of the label is brighter.
            float lx = rr.Min.x + 28, ly = rr.Min.y + (rowH - fs) * 0.5f;
            size_t typed = c.label.compare(0, t.comp.prefix.size(), t.comp.prefix) == 0 ? t.comp.prefix.size() : 0;
            fg->AddText(mono, fs, ImVec2(lx, ly), color::accent, c.label.c_str(), c.label.c_str() + typed);
            float tx = lx + mono->CalcTextSizeA(fs, FLT_MAX, 0, c.label.c_str(), c.label.c_str() + typed).x;
            fg->AddText(mono, fs, ImVec2(tx, ly), color::text, c.label.c_str() + typed);
            if (!c.detail.empty()) {
                float lw = mono->CalcTextSizeA(fs, FLT_MAX, 0, c.label.c_str()).x;
                float room = rr.Max.x - 8 - (lx + lw + 24);
                std::string d = c.detail;
                ImVec2 ds = f.regular->CalcTextSizeA(type::caption, FLT_MAX, 0, d.c_str());
                while (ds.x > room && d.size() > 4) {
                    d = d.substr(0, d.size() - 4) + "...";
                    ds = f.regular->CalcTextSizeA(type::caption, FLT_MAX, 0, d.c_str());
                }
                if (ds.x <= room)
                    fg->AddText(f.regular, type::caption,
                                ImVec2(rr.Max.x - 8 - ds.x, rr.Min.y + (rowH - type::caption) * 0.5f - 1),
                                color::textFaint, d.c_str());
            }
        }
        // The selected item's docs beside the list.
        if (t.compSel < n) {
            const lua::Completion& c = t.comp.items[t.compSel];
            if (c.api && (*c.api->doc || c.kind != lua::ItemKind::ApiTable))
                infoCard(ImVec2(pr.Max.x + 6, pr.Min.y), false, c.api->signature, c.api->doc, -1, &pr);
        }
    }
    // Inside a call's parentheses: the signature, the current argument lit.
    if (t.focused && !t.peek) {
        if (t.callRevision != b.revision() || t.callPos != cur) {
            t.call = lua::callAt(b.lines(), cur);
            t.callRevision = b.revision();
            t.callPos = cur;
        }
        std::string sig = signatureOf(t.call);
        if (!sig.empty() && (t.call.api || (t.call.def && !t.call.def->signature.empty())))
            infoCard(ImVec2(caret.x - 20, caret.y - 4), true, sig, t.compOpen ? std::string() : docOf(t.call),
                     t.call.arg);
    }
    if (t.peek) {
        lua::Lookup l;
        l.api = t.peek;
        infoCard(ImVec2(xOf(t.peekAt.line, t.peekAt.col), yOf(t.peekAt.line) + lineH + 2), false, signatureOf(l),
                 docOf(l));
    }
    // Resting the mouse on a name shows what it is.
    if (overText && (t.hover.def || t.hover.api) && now - t.hoverSince > 0.45 &&
        !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !errorCard)
        infoCard(ImVec2(xOf(t.hover.start.line, t.hover.start.col), yOf(t.hover.start.line) + lineH + 2), false,
                 signatureOf(t.hover), docOf(t.hover));

    // --- Status line ---
    drawStatusLine(dl, f, t, b, status, diag, cur);
    ImGui::PopID();
}

}  // namespace ui
