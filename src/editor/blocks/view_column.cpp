#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <functional>

#include "editor/blocks/view_internal.hh"
#include "editor/blocks_view.hh"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui {

using namespace theme;
using namespace blocks_detail;

void BlocksView::drawColumn(ImDrawList* dl, ImRect col, Result* out) {
    Fonts& f = fonts();
    ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;
    const bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    auto say = [](const std::string& line) {
        if (!namedRectsOn()) return;
        std::printf("%s\n", line.c_str());
        std::fflush(stdout);
    };
    dl->AddRectFilled(col.Min, col.Max, color::panel);
    dl->AddLine(ImVec2(col.Min.x - 0.5f, col.Min.y), ImVec2(col.Min.x - 0.5f, col.Max.y), color::border);
    const float x0 = col.Min.x + space::md, x1 = col.Max.x - space::md;
    float y = col.Min.y + space::md;
    auto header = [&](const char* title, const char* right) {
        text(dl, ImVec2(x0, y), f.semibold, type::label, color::textDim, title);
        if (right) {
            const float w = measure(f.regular, type::caption, right).x;
            text(dl, ImVec2(x1 - w, y + 1), f.regular, type::caption, color::textFaint, right);
        }
        y += 18 + space::sm;
    };

    // --- Variables: two rows each (name and delete; kind and value), whole
    // ones only, scrolled by the wheel when they take more than 40% ---
    // A copy: an edit replaces the script this frame.
    const std::vector<splash::BlockVariable> vars = m_history.current().variables;
    header("Variables", nullptr);
    const float fh = size::field, rowH = fh * 2 + space::xs, perRow = rowH + space::md;
    const int n = int(vars.size());
    const int fit = std::max(1, int((col.GetHeight() * 0.4f + space::md) / perRow));
    const int shown = std::min(n, fit);
    const ImRect list(ImVec2(col.Min.x, y), ImVec2(col.Max.x, y + (shown ? shown * perRow - space::md : 0)));
    if (!popup && io.MouseWheel != 0 && list.Contains(mouse)) m_varScroll -= io.MouseWheel > 0 ? 1 : -1;
    m_varScroll = std::clamp(std::round(m_varScroll), 0.0f, float(std::max(0, n - shown)));
    const int first = int(m_varScroll);
    const float kindW = 118;
    for (int i = first; i < first + shown; i++) {
        const splash::BlockVariable& v = vars[size_t(i)];
        const std::string id = "blocks.var." + std::to_string(i) + ".";
        const float ry = list.Min.y + float(i - first) * perRow;
        // Name, and delete while no block uses it.
        const ImRect nameR(ImVec2(x0, ry), ImVec2(x1 - fh - space::xs, ry + fh));
        std::string typed;
        if (textField((id + "name").c_str(), nameR, v.name, &typed)) {
            std::string why;
            if (auto ns = blk::renameVariable(m_history.current(), v.name, typed, &why)) {
                edit(std::move(*ns), out);
                m_varNote.clear();
            } else {
                m_varNote = "Can't rename to \"" + typed + "\": " + why;
                say("blocks: rename refused: " + why);
            }
        }
        nameRect(id + "name", nameR);
        const int uses = blk::variableUses(m_history.current(), v.name);
        const std::string tip = uses ? "U" + blk::usedBy(uses).substr(1) : std::string("Delete this variable");
        const ImRect delR(ImVec2(x1 - fh, ry), ImVec2(x1, ry + fh));
        if (iconButton((id + "delete").c_str(), delR, icon::trash, false, tip.c_str(), color::textDim, uses == 0)) {
            std::string why;
            if (auto ns = blk::deleteVariable(m_history.current(), i, &why))
                edit(std::move(*ns), out);
            else
                m_varNote = why;
        }
        nameRect(id + "delete", delR);
        // Kind and starting value.
        const float y2 = ry + fh + space::xs;
        const int kind = valueKind(v.value);
        const ImRect kindR(ImVec2(x0, y2), ImVec2(x0 + kindW, y2 + fh));
        const int k =
            dropdownMenu((id + "kind").c_str(), kindR, nullptr, kKinds[kind], {kKinds[0], kKinds[1], kKinds[2]}, kind);
        nameRect(id + "kind", kindR);
        std::optional<std::string> value;
        if (k >= 0 && k != kind) value = k == 0 ? "0" : k == 1 ? "false" : "";
        const float vx = x0 + kindW + space::sm;
        if (kind == 1) {
            const ImRect tr(ImVec2(vx, y2 + 3), ImVec2(vx + 34, y2 + fh - 3));
            if (toggle((id + "value").c_str(), tr, v.value == "true")) value = v.value == "true" ? "false" : "true";
            nameRect(id + "value", tr);
            text(dl, ImVec2(tr.Max.x + space::sm, std::round(tr.GetCenter().y - type::body * 0.5f - 1)), f.regular,
                 type::body, color::textDim, v.value.c_str());
        } else {
            const ImRect vr(ImVec2(vx, y2), ImVec2(x1, y2 + fh));
            if (textField((id + "value").c_str(), vr, v.value, &typed, kind == 2 ? "empty text" : nullptr, 0,
                          kind == 0 ? numberFilter : nullptr)) {
                if (kind == 0 && typed.empty()) typed = "0";
                if (kind == 0 && valueKind(typed) != 0)
                    m_varNote = "\"" + typed + "\" is not a number";
                else
                    value = typed;
            }
            nameRect(id + "value", vr);
        }
        if (value) {
            if (auto ns = blk::setVariableValue(m_history.current(), i, *value)) {
                edit(std::move(*ns), out);
                m_varNote.clear();
            }
        }
    }
    if (n > shown) {
        // Which of them show, under the list's right edge.
        char more[48];
        std::snprintf(more, sizeof more, "%d-%d of %d", first + 1, first + shown, n);
        const float w = measure(f.regular, type::caption, more).x;
        text(dl, ImVec2(x1 - w, list.Max.y + 2), f.regular, type::caption, color::textFaint, more);
    }
    y = list.Max.y + (n ? space::md + (n > shown ? 8 : 0) : 0);
    float bw = 0;
    const ImVec2 bp(x0, y);
    if (button("blocks.vars.add", bp, icon::plus, "Make a variable", ButtonKind::Secondary, &bw)) {
        std::string name;
        edit(blk::addVariable(m_history.current(), &name), out);
        const int idx = int(m_history.current().variables.size()) - 1;
        // Its name selected in its field, so typing replaces it.
        beginTextEdit(("blocks.var." + std::to_string(idx) + ".name").c_str(), name);
        m_varScroll = float(idx);
        m_varNote.clear();
    }
    nameRect("blocks.vars.add", ImRect(bp, bp + ImVec2(bw, fh + 6)));
    y += fh + 6 + space::sm;
    // Two lines kept for why a change was refused (a hint while there is none).
    {
        const char* note =
            m_varNote.empty() ? "Names take letters, digits and _, and don't start with a digit." : m_varNote.c_str();
        const ImVec4 clip(x0, y, x1, y + 34);
        dl->AddText(f.regular, type::caption, ImVec2(x0, y), m_varNote.empty() ? color::textFaint : color::warn, note,
                    nullptr, x1 - x0, &clip);
        y += 34 + space::sm;
    }
    dl->AddLine(ImVec2(col.Min.x, std::round(y) + 0.5f), ImVec2(col.Max.x, std::round(y) + 0.5f), color::border);
    y += space::md;

    // --- The Lua, as blocksToLua makes it ---
    if (!m_checkedAny || !(m_checked == m_history.current())) {
        m_checked = m_history.current();
        m_checkedAny = true;
        m_gen = splash::blocksToLua(m_checked);
    }
    std::vector<std::string_view> lines;
    for (size_t at = 0; at < m_gen.lua.size();) {
        size_t nl = m_gen.lua.find('\n', at);
        if (nl == std::string::npos) nl = m_gen.lua.size();
        lines.push_back(std::string_view(m_gen.lua).substr(at, nl - at));
        at = nl + 1;
    }
    {
        std::string rep = "blocks: lua " + std::to_string(lines.size()) + " lines, " +
                          std::to_string(m_gen.errors.size()) + " errors";
        for (const std::string& e : m_gen.errors) rep += "\nblocks: lua error " + e;
        if (namedRectsOn() && rep != m_luaReported) say(rep);
        m_luaReported = rep;
    }
    char count[48];
    std::snprintf(count, sizeof count, "%zu line%s", lines.size(), lines.size() == 1 ? "" : "s");
    header("Lua", count);
    // What keeps it from running, each with where it is.
    const size_t errShown = m_gen.errors.size() > 4 ? 3 : m_gen.errors.size();
    for (size_t k = 0; k < errShown; k++) {
        dl->PushClipRect(ImVec2(x0, y), ImVec2(x1, y + 16), true);
        text(dl, ImVec2(x0, y), f.regular, type::caption, color::bad, m_gen.errors[k].c_str());
        dl->PopClipRect();
        ImGui::PushID(int(k));
        interact("err", ImRect(ImVec2(x0, y), ImVec2(x1, y + 16)));
        ImGui::PopID();
        tooltip(m_gen.errors[k].c_str());
        y += 16;
    }
    if (errShown < m_gen.errors.size()) {
        const std::string more =
            std::to_string(m_gen.errors.size() - errShown) + " more (the first is in the status line)";
        text(dl, ImVec2(x0, y), f.regular, type::caption, color::bad, more.c_str());
        y += 16;
    }
    if (errShown) y += space::xs;
    const ImRect box(ImVec2(x0, y), ImVec2(x1, std::max(y + 40, col.Max.y - space::md)));
    nameRect("blocks.lua", box);
    dl->AddRectFilled(box.Min, box.Max, color::field, radius::field);
    dl->AddRect(box.Min, box.Max, color::border, radius::field);
    ImFont* mono = f.mono ? f.mono : f.regular;
    const float cs = type::label, lineH = 17, pad = space::sm;
    float wide = 0;
    for (std::string_view l : lines)
        wide = std::max(wide, mono->CalcTextSizeA(cs, FLT_MAX, 0, l.data(), l.data() + l.size()).x);
    const ImVec2 room(box.GetWidth() - pad * 2, box.GetHeight() - pad * 2);
    if (!popup && box.Contains(mouse)) {
        if (io.KeyShift && io.MouseWheel != 0)
            m_luaScroll.x -= io.MouseWheel * 48;
        else if (io.MouseWheel != 0)
            m_luaScroll.y -= io.MouseWheel * 48;
        if (io.MouseWheelH != 0) m_luaScroll.x -= io.MouseWheelH * 48;
    }
    m_luaScroll.x = std::clamp(m_luaScroll.x, 0.0f, std::max(0.0f, wide - room.x));
    m_luaScroll.y = std::clamp(m_luaScroll.y, 0.0f, std::max(0.0f, float(lines.size()) * lineH - room.y));
    dl->PushClipRect(box.Min + ImVec2(1, 1), box.Max - ImVec2(1, 1), true);
    if (lines.empty()) {
        dl->AddText(f.regular, type::caption, box.Min + ImVec2(pad, pad), color::textFaint,
                    "No Lua yet: nothing runs until a stack starts with an Events block.", nullptr, room.x);
    }
    for (size_t k = 0; k < lines.size(); k++) {
        const float ly = std::round(box.Min.y + pad + float(k) * lineH - m_luaScroll.y);
        if (ly + lineH < box.Min.y || ly > box.Max.y) continue;
        dl->AddText(mono, cs, ImVec2(std::round(box.Min.x + pad - m_luaScroll.x), ly), color::text, lines[k].data(),
                    lines[k].data() + lines[k].size());
    }
    dl->PopClipRect();
}

}  // namespace ui
