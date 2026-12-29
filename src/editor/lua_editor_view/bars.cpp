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

namespace lua_view {

// The find and replace bar over the text (or its closed-state reset).
void drawFindBar(ImDrawList* dl, ImGuiIO& io, ScriptTabs::Tab& t, lua::Buffer& b, theme::Fonts& f, const ImRect& body,
                 const ImRect& area, const std::vector<std::pair<lua::Pos, lua::Pos>>& found, std::string& notice,
                 bool& noticeBad) {
    if (t.findOpen) {
        const float fw = 530, rowH = 34, gap = 29;
        const float fh = t.replaceOpen ? gap + rowH : rowH;
        ImRect fr(ImVec2(body.Max.x - fw - space::sm, area.Min.y + space::sm),
                  ImVec2(body.Max.x - space::sm, area.Min.y + space::sm + fh));
        t.findRect = fr;
        dl->AddRectFilled(fr.Min + ImVec2(0, 2), fr.Max + ImVec2(0, 4), rgb(0x000000, 60), radius::card);
        dl->AddRectFilled(fr.Min, fr.Max, color::raised, radius::card);
        dl->AddRect(fr.Min, fr.Max, color::borderStrong, radius::card);
        const float bw = 26, toggleW = 20;
        // The chevron on the left shows or hides the Replace row (Ctrl+H).
        {
            ImRect tr(ImVec2(fr.Min.x + 3, fr.Min.y + 5), ImVec2(fr.Min.x + 3 + toggleW - 2, fr.Max.y - 5));
            Hit h = interact("togglereplace", tr);
            if (h.hovered) dl->AddRectFilled(tr.Min, tr.Max, color::hover, radius::field);
            textCentered(dl, tr, f.medium, type::label, h.hovered ? color::text : color::textDim,
                         t.replaceOpen ? icon::chevronDown : icon::chevronRight);
            tooltip(t.replaceOpen ? "Hide Replace" : "Replace (Ctrl+H)");
            if (h.clicked) {
                t.replaceOpen = !t.replaceOpen;
                if (t.replaceOpen) t.replaceFocus = true;
            }
        }
        const float fieldX = fr.Min.x + 3 + toggleW;
        ImRect field(ImVec2(fieldX, fr.Min.y + 5), ImVec2(fr.Max.x - bw * 7 - 6 - 82, fr.Min.y + rowH - 5));
        // Enter in a field acts and keeps the field (ImGui would let go of it).
        const bool keepActive = io.ConfigInputTextEnterKeepActive;
        io.ConfigInputTextEnterKeepActive = true;
        bool editing = searchField("find", field, "Find", nullptr, &t.query, t.findFocus);
        t.findFocus = false;
        bool replacing = false;
        ImRect rfield;
        if (t.replaceOpen) {
            rfield = ImRect(ImVec2(fieldX, fr.Min.y + gap + 5), ImVec2(field.Max.x, fr.Min.y + gap + rowH - 5));
            replacing = searchField("replace", rfield, "Replace", nullptr, &t.replacement, t.replaceFocus, false);
            t.replaceFocus = false;
        }
        io.ConfigInputTextEnterKeepActive = keepActive;
        const bool inFind = editing || t.findEditing, inReplace = replacing || t.replaceEditing;
        t.findEditing = editing;
        t.replaceEditing = replacing;
        if (editing || replacing) t.focused = false;
        // Tab and Shift+Tab go between the two fields.
        if (t.replaceOpen && inFind && ImGui::IsKeyPressed(ImGuiKey_Tab, false) && !io.KeyShift) t.replaceFocus = true;
        if (inReplace && ImGui::IsKeyPressed(ImGuiKey_Tab, false) && io.KeyShift) t.findFocus = true;
        if (t.query != t.searched) {
            // Typing a search jumps to the first match from where the cursor was.
            t.searched = t.query;
            if (auto m = b.find(t.query, b.selStart(), true, t.opts)) {
                b.select(m->first, m->second);
                t.reveal = true;
            }
        }
        const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, true) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, true);
        bool next = false, prev = false, replaceOne = false, replaceEvery = false;
        if (inFind && enter && !io.KeyCtrl) (io.KeyShift ? prev : next) = true;
        // Enter replaces this match, Ctrl+Alt+Enter all of them (as in VS Code).
        if (inReplace && enter && !io.KeyShift) (io.KeyCtrl && io.KeyAlt ? replaceEvery : replaceOne) = true;
        const int count = (int)found.size();
        int at = 0;
        // Which match the selection is, counting from the top.
        for (int k = 0; k < count; ++k)
            if (found[k].first == b.selStart() && found[k].second == b.selEnd()) {
                at = k + 1;
                break;
            }
        // A pattern that does not compile: the field in red, why under the bar.
        const std::string error = lua::findError(t.query, t.opts);
        if (!error.empty()) {
            dl->AddRect(field.Min, field.Max, color::bad, radius::field, 0, 1.5f);
            ImVec2 es = measure(f.regular, type::caption, error.c_str());
            ImRect er(ImVec2(field.Min.x, fr.Max.y + 2), ImVec2(field.Min.x + es.x + 12, fr.Max.y + 2 + es.y + 8));
            dl->AddRectFilled(er.Min, er.Max, color::raised, radius::field);
            dl->AddRect(er.Min, er.Max, color::bad, radius::field);
            text(dl, er.Min + ImVec2(6, 4), f.regular, type::caption, color::bad, error.c_str());
        }
        char info[32];
        if (!error.empty())
            std::snprintf(info, sizeof info, "Bad regex");
        else if (at)
            std::snprintf(info, sizeof info, "%d of %d", at, count);
        else
            std::snprintf(info, sizeof info, count == 1 ? "%d match" : "%d matches", count);
        ImVec2 is = measure(f.regular, type::caption, info);
        const float row1 = fr.Min.y + rowH * 0.5f;
        text(dl, ImVec2(field.Max.x + 6, row1 - is.y * 0.5f), f.regular, type::caption,
             (count || t.query.empty()) && error.empty() ? color::textDim : color::bad, info);
        float bx = fr.Max.x - bw * 7 - 6;
        auto small = [&](const char* id, const char* label, bool on, const char* tip, float y0, float w = 0) {
            if (!w) w = bw;
            ImRect br(ImVec2(bx, y0 + 5), ImVec2(bx + w, y0 + rowH - 5));
            bx += w + 1;
            Hit h = interact(id, br);
            if (on || h.hovered)
                dl->AddRectFilled(br.Min, br.Max, on ? color::accentSoft : color::hover, radius::field);
            textCentered(dl, br, f.medium, type::label, on ? color::text : color::textDim, label);
            tooltip(tip);
            return h.clicked;
        };
        if (small("case", "Aa", t.opts.matchCase, "Match case", fr.Min.y))
            t.opts.matchCase = !t.opts.matchCase, t.searched.clear();
        if (small("word", "ab", t.opts.wholeWord, "Whole word", fr.Min.y))
            t.opts.wholeWord = !t.opts.wholeWord, t.searched.clear();
        if (small("regex", ".*", t.opts.regex, "Regular expression ($1 in Replace)", fr.Min.y))
            t.opts.regex = !t.opts.regex, t.searched.clear();
        if (small("prev", "\xe2\x86\x91", false, "Previous match (Shift+F3)", fr.Min.y)) prev = true;
        if (small("next", "\xe2\x86\x93", false, "Next match (F3)", fr.Min.y)) next = true;
        // In selection: the selection now (or the cursor's line) is the range
        // searched, until this is turned off.
        if (small("insel", "Sel", t.opts.inSelection, "Find in selection", fr.Min.y)) {
            t.opts.inSelection = !t.opts.inSelection;
            if (t.opts.inSelection) {
                lua::Pos a = b.selStart(), e = b.selEnd();
                if (!b.hasSelection()) a = lua::Pos{a.line, 0}, e = lua::Pos{a.line, (int)b.line(a.line).size()};
                b.setFindScope(a, e);
            } else {
                b.clearFindScope();
            }
            t.searched = t.query;
        }
        if (small("close", icon::x, false, "Close (Escape)", fr.Min.y)) t.findOpen = false, t.focused = true;
        if (t.replaceOpen) {
            bx = rfield.Max.x + 6;
            if (small("preserve", "AB", t.opts.preserveCase, "Preserve case", fr.Min.y + gap))
                t.opts.preserveCase = !t.opts.preserveCase;
            const float w1 = measure(f.medium, type::label, "Replace").x + 14,
                        w2 = measure(f.medium, type::label, "Replace all").x + 14;
            if (small("replaceone", "Replace", false, "Replace this match and go to the next (Enter)", fr.Min.y + gap,
                      w1))
                replaceOne = true;
            if (small("replaceall", "Replace all", false, "Replace every match, one undo step (Ctrl+Alt+Enter)",
                      fr.Min.y + gap, w2))
                replaceEvery = true;
        }
        if (replaceOne && !t.query.empty()) {
            b.replaceNext(t.query, t.replacement, t.opts);
            t.reveal = true;
            t.searched = t.query;
        }
        if (replaceEvery && !t.query.empty()) {
            int n = b.replaceAll(t.query, t.replacement, t.opts);
            notice = n ? "Replaced " + std::to_string(n) + (n == 1 ? " match" : " matches") : "Nothing to replace";
            noticeBad = false;
            t.searched = t.query;
        }
        if ((next || prev) && !t.query.empty())
            if (auto m = b.find(t.query, prev ? b.selStart() : b.selEnd(), next, t.opts)) {
                b.select(m->first, m->second);
                t.reveal = true;
            }
        // Escape empties a field, then closes the bar.
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
            ((inFind && t.query.empty()) || (inReplace && t.replacement.empty())))
            t.findOpen = false, t.focused = true;
    } else {
        t.findRect = ImRect();
        t.findEditing = t.replaceEditing = false;
    }
}

// The status line: compile state on the left, cursor position on the right.
void drawStatusLine(ImDrawList* dl, theme::Fonts& f, ScriptTabs::Tab& t, lua::Buffer& b, const ImRect& status,
                    const lua::Diagnostic& diag, const lua::Pos& cur) {
    dl->AddLine(ImVec2(status.Min.x, status.Min.y), ImVec2(status.Max.x, status.Min.y), color::border);
    {
        const float cy = status.GetCenter().y;
        float x = status.Min.x + space::md;
        if (diag.ok()) {
            dl->AddCircleFilled(ImVec2(x + 4, cy), 4, color::good);
            text(dl, ImVec2(x + 14, cy - type::caption * 0.5f - 1), f.regular, type::caption, color::textDim,
                 "Compiles for the PS1");
        } else {
            std::string msg = "Line " + std::to_string(diag.line + 1) + ": " + diag.message;
            ImRect er(ImVec2(x, status.Min.y + 3),
                      ImVec2(std::min(status.Max.x - 260, x + 22 + measure(f.regular, type::caption, msg.c_str()).x),
                             status.Max.y - 3));
            Hit h = interact("goerror", er);
            if (h.hovered) dl->AddRectFilled(er.Min, er.Max, color::hover, radius::field);
            dl->AddCircleFilled(ImVec2(x + 4, cy), 4, color::bad);
            dl->PushClipRect(er.Min, er.Max, true);
            text(dl, ImVec2(x + 14, cy - type::caption * 0.5f - 1), f.regular, type::caption, color::bad, msg.c_str());
            dl->PopClipRect();
            if (h.clicked && diag.line < b.lineCount()) {
                b.moveTo(lua::Pos{diag.line, (int)b.line(diag.line).size()});
                t.reveal = t.revealCenter = true;
                t.focused = true;
            }
        }
        char where[64];
        std::snprintf(where, sizeof where, "Ln %d, Col %d", cur.line + 1, lua::columnOf(b.line(cur.line), cur.col) + 1);
        std::string right = std::string(where) + "     Lua 5.2 (psxlua)";
        ImVec2 rs = measure(f.regular, type::caption, right.c_str());
        text(dl, ImVec2(status.Max.x - space::md - rs.x, cy - rs.y * 0.5f), f.regular, type::caption, color::textFaint,
             right.c_str());
    }
}

}  // namespace lua_view

}  // namespace ui
