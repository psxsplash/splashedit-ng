#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_stdinc.h>

#include <algorithm>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <unordered_map>

#include "budget.hh"
#include "editor/tv_preview.hh"
#include "ui/colour_hex.hh"
#include "ui/icons.h"
#include "ui/list_scroll.hh"
#include "ui/popup_place.hh"
#include "ui/scrub.hh"
#include "ui/widgets.h"
#include "ui/widgets/internal.hh"

using namespace theme;

namespace ui {

using namespace detail;

ImU32 lerpColor(ImU32 a, ImU32 b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    ImVec4 fa = ImGui::ColorConvertU32ToFloat4(a);
    ImVec4 fb = ImGui::ColorConvertU32ToFloat4(b);
    return ImGui::ColorConvertFloat4ToU32(
        ImVec4(fa.x + (fb.x - fa.x) * t, fa.y + (fb.y - fa.y) * t, fa.z + (fb.z - fa.z) * t, fa.w + (fb.w - fa.w) * t));
}

float anim(ImGuiID id, bool target, float speed) {
    static std::unordered_map<ImGuiID, float> values;
    float& v = values[id];
    float dt = ImGui::GetIO().DeltaTime;
    float goal = target ? 1.0f : 0.0f;
    v += (goal - v) * (1.0f - std::exp(-speed * dt));
    if (std::fabs(goal - v) < 0.001f) v = goal;
    return v;
}

ImVec2 measure(ImFont* font, float size, const char* t) { return font->CalcTextSizeA(size, FLT_MAX, 0, t); }

std::string fit(ImFont* font, float size, const std::string& s, float width) {
    if (measure(font, size, s.c_str()).x <= width) return s;
    std::string t = s;
    while (!t.empty() && measure(font, size, (t + "...").c_str()).x > width) {
        t.pop_back();
        while (!t.empty() && (static_cast<unsigned char>(t.back()) & 0xc0) == 0x80)
            t.pop_back();  // whole UTF-8 characters
    }
    return t + "...";
}

void text(ImDrawList* dl, ImVec2 pos, ImFont* font, float size, ImU32 col, const char* t) {
    dl->AddText(font, size, ImVec2(std::floor(pos.x), std::floor(pos.y)), col, t);
}

// Vertical position that centres a line of `size` text inside [y0, y1].
namespace detail {

float centerY(ImFont* font, float size, float y0, float y1) {
    float h = measure(font, size, "Ag").y;
    return std::floor(y0 + (y1 - y0 - h) * 0.5f);
}

void pushBareInputStyle(ImFont* font, float size, float padY) {
    ImGui::PushFont(font, size);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, padY));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, 0u);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, 0u);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, 0u);
    ImGui::PushStyleColor(ImGuiCol_Text, color::text);
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, rgb(0x8b7bff, 110));
    ImGui::PushStyleColor(ImGuiCol_InputTextCursor, color::accentHover);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, 0u);
}

void popBareInputStyle() {
    ImGui::PopStyleColor(7);
    ImGui::PopStyleVar(2);
    ImGui::PopFont();
}
}  // namespace detail

void textCentered(ImDrawList* dl, ImRect r, ImFont* font, float size, ImU32 col, const char* t) {
    ImVec2 s = measure(font, size, t);
    text(dl, ImVec2(r.Min.x + (r.GetWidth() - s.x) * 0.5f, centerY(font, size, r.Min.y, r.Max.y)), font, size, col, t);
}

std::vector<ImRect>& interactiveRects() {
    static std::vector<ImRect> rects;
    return rects;
}

Hit interact(const char* id, ImRect r, int itemFlags) {
    interactiveRects().push_back(r);
    Hit h;
    ImGuiID gid = ImGui::GetID(id);
    ImGui::SetCursorScreenPos(r.Min);
    ImGui::ItemSize(r.GetSize());
    if (ImGui::ItemAdd(r, gid, nullptr, itemFlags)) h.clicked = ImGui::ButtonBehavior(r, gid, &h.hovered, &h.held);
    h.hover = anim(gid, h.hovered || h.held);
    return h;
}

bool& namedRectsOn() {
    static bool on = false;
    return on;
}

std::map<std::string, ImRect>& namedRects() {
    static std::map<std::string, ImRect> rects;
    return rects;
}

void nameRect(const std::string& name, ImRect r) {
    if (namedRectsOn()) namedRects()[name] = r;
}

void tooltip(const char* t) {
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay)) return;
    Fonts& f = fonts();
    // Long tips wrap instead of running off the screen.
    const float wrap = 360;
    ImVec2 s = f.regular->CalcTextSizeA(type::label, FLT_MAX, wrap, t);
    ImVec2 m = ImGui::GetIO().MousePos;
    ImRect r(ImVec2(m.x + 14, m.y + 18), ImVec2(m.x + 14 + s.x + space::md * 2, m.y + 18 + s.y + space::sm * 2));
    // Keep it on screen near the right and bottom edges.
    ImVec2 d = ImGui::GetIO().DisplaySize;
    ImVec2 shift(std::min(0.0f, d.x - space::xs - r.Max.x), std::min(0.0f, d.y - space::xs - r.Max.y));
    r.Min += shift;
    r.Max += shift;
    nameRect("tooltip", r);  // scripted tests: the tooltip on screen
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(r.Min + ImVec2(0, 2), r.Max + ImVec2(0, 4), rgb(0x000000, 70), radius::card);
    dl->AddRectFilled(r.Min, r.Max, color::active, radius::card);
    dl->AddRect(r.Min, r.Max, color::borderStrong, radius::card);
    ImVec2 tp = r.Min + ImVec2(space::md, space::sm);
    dl->AddText(f.regular, type::label, ImVec2(std::floor(tp.x), std::floor(tp.y)), color::text, t, nullptr, wrap);
}

float buttonWidth(const char* ic, const char* label) {
    Fonts& f = fonts();
    const float iconW = ic ? measure(f.medium, type::icon, ic).x : 0;
    const float labelW = label ? measure(f.medium, type::body, label).x : 0;
    return space::md * 2 + iconW + ((ic && label) ? space::sm - 2 : 0) + labelW;
}

bool button(const char* id, ImVec2 pos, const char* ic, const char* label, ButtonKind kind, float* outWidth,
            const char* tip) {
    Fonts& f = fonts();
    float iconW = ic ? measure(f.medium, type::icon, ic).x : 0;
    float gap = (ic && label) ? space::sm - 2 : 0;
    float w = buttonWidth(ic, label);
    ImRect r(pos, pos + ImVec2(w, size::field + 6));
    Hit h = interact(id, r);
    nameRect(id, r);  // --click @id
    if (tip) tooltip(tip);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImU32 bg, fg, border = 0;
    switch (kind) {
        case ButtonKind::Primary:
            bg = lerpColor(color::accent, color::accentHover, h.hover);
            fg = rgb(0xffffff);
            break;
        case ButtonKind::Secondary:
            bg = lerpColor(color::raised, color::hover, h.hover);
            fg = color::text;
            border = color::borderStrong;
            break;
        default:
            bg = lerpColor(rgb(0x2a2f39, 0), color::hover, h.hover);
            fg = lerpColor(color::textDim, color::text, h.hover);
            break;
    }
    if (h.held) bg = lerpColor(bg, rgb(0x000000), 0.15f);
    if (kind == ButtonKind::Primary) {
        // Soft glow under the primary action, growing on hover.
        for (int i = 3; i >= 1; --i)
            dl->AddRectFilled(r.Min - ImVec2(i, i - 1), r.Max + ImVec2(i, i + 1),
                              rgb(0x8b7bff, (int)((10 + 14 * h.hover) / i)), radius::button + i);
    }
    dl->AddRectFilled(r.Min, r.Max, bg, radius::button);
    if (border) dl->AddRect(r.Min, r.Max, border, radius::button);
    if (kind == ButtonKind::Primary)
        dl->AddLine(r.Min + ImVec2(radius::button, 0.5f), ImVec2(r.Max.x - radius::button, r.Min.y + 0.5f),
                    rgb(0xffffff, 40));

    float x = r.Min.x + space::md;
    if (ic) {
        text(dl, ImVec2(x, centerY(f.medium, type::icon, r.Min.y, r.Max.y)), f.medium, type::icon, fg, ic);
        x += iconW + gap;
    }
    if (label) text(dl, ImVec2(x, centerY(f.medium, type::body, r.Min.y, r.Max.y)), f.medium, type::body, fg, label);
    if (outWidth) *outWidth = w;
    return h.clicked;
}

bool iconButton(const char* id, ImRect r, const char* ic, bool toggled, const char* tip, ImU32 iconColor,
                bool enabled) {
    Hit h = interact(id, r);
    if (tip) tooltip(tip);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (!enabled) {
        textCentered(dl, r, fonts().medium, type::icon, (color::textFaint & 0x00ffffffu) | (110u << IM_COL32_A_SHIFT),
                     ic);
        return false;
    }
    if (toggled)
        dl->AddRectFilled(r.Min, r.Max, color::accentSoft, radius::button);
    else if (h.hover > 0)
        dl->AddRectFilled(r.Min, r.Max, rgb(0x2a2f39, (int)(255 * h.hover)), radius::button);
    ImU32 fg = toggled ? color::accentHover : lerpColor(iconColor, color::text, h.hover);
    textCentered(dl, r, fonts().medium, type::icon, fg, ic);
    return h.clicked;
}

int segmented(const char* id, ImVec2 pos, std::initializer_list<const char*> items, int selected, float* outWidth) {
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float h = size::field + 2;
    float total = 4;
    for (const char* it : items) total += measure(f.medium, type::label, it).x + space::md * 2;
    ImRect outer(pos, pos + ImVec2(total, h));
    dl->AddRectFilled(outer.Min, outer.Max, rgb(0x0e1014, 210), radius::button + 2);
    dl->AddRect(outer.Min, outer.Max, rgb(0xffffff, 14), radius::button + 2);
    float x = pos.x + 2;
    int i = 0, result = selected;
    for (const char* it : items) {
        float w = measure(f.medium, type::label, it).x + space::md * 2;
        ImRect r(ImVec2(x, pos.y + 2), ImVec2(x + w, pos.y + h - 2));
        ImGui::PushID(i);
        Hit hit = interact(id, r);
        ImGui::PopID();
        if (hit.clicked) result = i;
        if (namedRectsOn()) nameRect(std::string(id) + "/" + it, r);
        if (i == selected)
            dl->AddRectFilled(r.Min, r.Max, color::active, radius::button);
        else if (hit.hover > 0)
            dl->AddRectFilled(r.Min, r.Max, rgb(0x2a2f39, (int)(200 * hit.hover)), radius::button);
        textCentered(dl, r, f.medium, type::label,
                     i == selected ? color::text : lerpColor(color::textDim, color::text, hit.hover), it);
        x += w;
        ++i;
    }
    if (outWidth) *outWidth = total;
    return result;
}

static int resizeString(ImGuiInputTextCallbackData* d) {
    if (d->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        auto* str = static_cast<std::string*>(d->UserData);
        str->resize(static_cast<size_t>(d->BufTextLen));
        d->Buf = str->data();
    }
    return 0;
}

bool searchField(const char* id, ImRect r, const char* placeholder, const char* shortcut, std::string* query,
                 bool focus, bool searchIcon) {
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float textX = r.Min.x + space::sm + (searchIcon ? 22 : 0);
    // The clear button registers first so it wins over the field.
    const bool hasText = query && !query->empty();
    ImRect clear(ImVec2(r.Max.x - space::xs - 22, r.Min.y + 3), ImVec2(r.Max.x - space::xs, r.Max.y - 3));
    Hit c{};
    if (hasText) {
        c = interact((std::string(id) + "#clear").c_str(), clear);
        if (c.clicked) query->clear();
    }
    ImGuiID inputId = 0;
    bool editing = false;
    if (query) {
        ImGui::PushID(id);
        inputId = ImGui::GetID("##input");
        ImGui::PopID();
        editing = ImGui::GetActiveID() == inputId;
    }
    Hit h{};
    if (!query) h = interact(id, r);
    const bool hovered = query ? ImGui::IsMouseHoveringRect(r.Min, r.Max) : h.hovered;
    dl->AddRectFilled(r.Min, r.Max, color::field, radius::field + 1);
    dl->AddRect(r.Min, r.Max,
                editing ? color::accent : lerpColor(color::border, color::borderStrong, hovered ? 1.0f : h.hover),
                radius::field + 1);
    if (searchIcon)
        text(dl, ImVec2(r.Min.x + space::sm, centerY(f.medium, type::icon, r.Min.y, r.Max.y)), f.medium, type::icon - 1,
             hasText || editing ? color::textDim : color::textFaint, icon::search);
    if (query) {
        const float right = hasText ? clear.Min.x : r.Max.x - space::sm;
        float padY = centerY(f.regular, type::body, r.Min.y, r.Max.y) - r.Min.y;
        ImGui::SetCursorScreenPos(ImVec2(textX, r.Min.y));
        pushBareInputStyle(f.regular, type::body, padY);
        ImGui::SetNextItemWidth(std::max(8.0f, right - textX));
        if (focus) ImGui::SetKeyboardFocusHere();
        ImGui::PushID(id);
        // Escape clears the text, then a second Escape leaves the field.
        ImGui::InputText("##input", query->data(), query->capacity() + 1,
                         ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_EscapeClearsAll, resizeString, query);
        interactiveRects().push_back(r);
        ImGui::PopID();
        popBareInputStyle();
        editing = ImGui::GetActiveID() == inputId;
    }
    if (!query || (query->empty() && !editing))
        text(dl, ImVec2(textX, centerY(f.regular, type::body, r.Min.y, r.Max.y)), f.regular, type::body,
             color::textFaint, placeholder);
    if (hasText) {
        textCentered(dl, clear, f.medium, type::icon - 2, lerpColor(color::textFaint, color::text, c.hover), icon::x);
    } else if (shortcut && !editing) {
        ImVec2 s = measure(f.medium, type::caption, shortcut);
        ImRect k(ImVec2(r.Max.x - space::sm - s.x - 10, r.Min.y + 5), ImVec2(r.Max.x - space::sm, r.Max.y - 5));
        dl->AddRect(k.Min, k.Max, color::borderStrong, radius::field);
        textCentered(dl, k, f.medium, type::caption, color::textFaint, shortcut);
    }
    return editing;
}

Hit treeRow(const char* id, ImRect r, const TreeRow& row, bool* visibilityClicked) {
    Fonts& f = fonts();
    // The eye registers before the row so it wins the click where they overlap.
    ImRect eye(ImVec2(r.Max.x - space::sm - 18, r.Min.y), ImVec2(r.Max.x - space::sm + 4, r.Max.y));
    Hit e{};
    if (visibilityClicked) {
        e = interact((std::string(id) + "#eye").c_str(), eye);
        if (e.clicked) *visibilityClicked = true;
    }
    Hit h = interact(id, r);
    const float rowHover = std::max(h.hover, e.hover);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (row.selected) {
        dl->AddRectFilled(r.Min, r.Max, color::accentSoft, radius::field);
        dl->AddRectFilled(r.Min, ImVec2(r.Min.x + 2, r.Max.y), color::accent, 1);
    } else if (rowHover > 0) {
        dl->AddRectFilled(r.Min, r.Max, rgb(0x2a2f39, (int)(160 * rowHover)), radius::field);
    }
    float x = r.Min.x + space::xs + row.depth * 16.0f;
    const bool faint = row.hidden || row.inheritedOff || row.readOnly;
    ImU32 dimmed = faint ? color::textFaint : row.labelColor ? row.labelColor : color::text;
    if (row.hasChildren)
        text(dl, ImVec2(x, centerY(f.medium, type::label, r.Min.y, r.Max.y)), f.medium, type::label, color::textFaint,
             row.expanded ? icon::chevronDown : icon::chevronRight);
    x += 16;
    if (row.icon) {
        text(dl, ImVec2(x, centerY(f.medium, type::icon, r.Min.y, r.Max.y)), f.medium, type::icon - 1,
             faint ? color::textFaint : row.iconColor, row.icon);
        x += 22;
    }
    const float labelX = x;
    float right = r.Max.x - space::sm;
    // Visibility toggle shows on hover, or always when the object is hidden.
    if (visibilityClicked && (rowHover > 0.01f || row.hidden)) {
        float a = row.hidden ? 1.0f : rowHover;
        ImU32 col = lerpColor(rgb(0xa0a7b6, (int)(255 * a)), color::text, e.hover);
        text(dl, ImVec2(right - 14, centerY(f.medium, type::icon, r.Min.y, r.Max.y)), f.medium, type::icon - 2, col,
             row.hidden ? icon::eyeOff : icon::eye);
        right -= 22;
    }
    if (row.warning) {
        text(dl, ImVec2(right - 14, centerY(f.medium, type::icon, r.Min.y, r.Max.y)), f.medium, type::icon - 2,
             color::warn, icon::warning);
        right -= 22;
    }
    // The label ends before what is at the right: cut with "...", and where
    // the meta would leave it next to nothing, the meta goes instead.
    ImFont* labelFont = row.selected ? f.medium : f.regular;
    const float labelW = measure(labelFont, type::body, row.label).x;
    if (row.meta) {
        const ImVec2 s = measure(f.regular, type::caption, row.meta);
        constexpr float kLeastLabel = 56;
        if (right - s.x - space::sm - labelX >= std::min(labelW, kLeastLabel)) {
            text(dl, ImVec2(right - s.x, centerY(f.regular, type::caption, r.Min.y, r.Max.y)), f.regular, type::caption,
                 color::textFaint, row.meta);
            if (namedRectsOn())
                nameRect(std::string("row.meta/") + row.label,
                         ImRect(ImVec2(right - s.x, r.Min.y), ImVec2(right, r.Max.y)));
            right -= s.x + space::sm;
        }
    }
    const std::string label = fit(labelFont, type::body, row.label, std::max(0.0f, right - labelX));
    text(dl, ImVec2(labelX, centerY(f.regular, type::body, r.Min.y, r.Max.y)), labelFont, type::body, dimmed,
         label.c_str());
    if (namedRectsOn())
        nameRect(std::string("row.label/") + row.label,
                 ImRect(ImVec2(labelX, r.Min.y),
                        ImVec2(labelX + measure(labelFont, type::body, label.c_str()).x, r.Max.y)));
    return h;
}

}  // namespace ui
