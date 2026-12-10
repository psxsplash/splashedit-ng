#include "ui/widgets.h"
#include "ui/widgets/internal.hh"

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

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_stdinc.h>

#include "budget.hh"
#include "editor/tv_preview.hh"
#include "ui/colour_hex.hh"
#include "ui/icons.h"
#include "ui/list_scroll.hh"
#include "ui/popup_place.hh"
#include "ui/scrub.hh"

using namespace theme;

namespace ui {

using namespace detail;

// Keyboard highlight and scroll of the open picker; only one is open at a time.
struct PickerState {
    int hi = 0;      // highlighted row, index into the items
    int first = 0;   // first visible row
    float drag = 0;  // the scroll in px while its thumb is dragged
    char buf[64] = {};
};
static PickerState& pickerState() {
    static PickerState s;
    return s;
}

int picker(const char* id, ImVec2 pos, float width, const char* placeholder, std::string* query, const std::vector<PickerItem>& items) {
    Fonts& f = fonts();
    const float pad = space::xs, searchH = 36, rowH = 40, chrome = pad * 2 + searchH + space::xs;
    ImVec2 disp = ImGui::GetIO().DisplaySize;
    // As many rows as fit down to the window's bottom, at least 10 when the
    // window holds them (#378); the box shrinks to the matches.
    const int rows = ui::pickerRows(INT_MAX, pos.y, 0, disp.y, chrome, rowH, space::sm, 10);
    const int shown = std::clamp(static_cast<int>(items.size()), 1, rows);
    ImVec2 size(width, chrome + rowH * static_cast<float>(shown));
    pos.x = std::clamp(pos.x, space::sm, std::max(space::sm, disp.x - size.x - space::sm));
    pos.y = std::clamp(pos.y, space::sm, std::max(space::sm, disp.y - size.y - space::sm));
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
    int picked = -1;
    if (!ImGui::BeginPopup(id, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PopStyleVar(2);
        return -1;
    }
    PickerState& s = pickerState();
    const int n = static_cast<int>(items.size());
    auto available = [&](int i) { return i >= 0 && i < n && !items[i].unavailable; };
    auto firstAvailable = [&] {
        for (int i = 0; i < n; ++i)
            if (available(i)) return i;
        return 0;
    };
    bool appearing = ImGui::IsWindowAppearing();
    if (appearing) {
        std::snprintf(s.buf, sizeof s.buf, "%s", query->c_str());
        s.hi = firstAvailable();
        s.first = 0;
    }
    if (s.hi >= n) s.hi = firstAvailable();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImRect box(ImGui::GetWindowPos(), ImGui::GetWindowPos() + size);
    dl->AddRectFilled(box.Min + ImVec2(0, 3), box.Max + ImVec2(0, 10), rgb(0x000000, 90), radius::window);
    dl->AddRectFilled(box.Min, box.Max, color::raised, radius::window);
    dl->AddRect(box.Min, box.Max, color::borderStrong, radius::window);

    // Search well.
    ImRect sr(box.Min + ImVec2(pad, pad), ImVec2(box.Max.x - pad, box.Min.y + pad + searchH));
    dl->AddRectFilled(sr.Min, sr.Max, color::field, radius::field + 1);
    dl->AddRect(sr.Min, sr.Max, color::accent, radius::field + 1);
    float tx = sr.Min.x + space::sm + 22;
    text(dl, ImVec2(sr.Min.x + space::sm, centerY(f.medium, type::icon, sr.Min.y, sr.Max.y)), f.medium, type::icon - 1, color::textDim,
         icon::search);
    if (!s.buf[0])
        text(dl, ImVec2(tx, centerY(f.regular, type::body, sr.Min.y, sr.Max.y)), f.regular, type::body, color::textFaint, placeholder);
    float padY = centerY(f.regular, type::body, sr.Min.y, sr.Max.y) - sr.Min.y;
    ImGui::SetCursorScreenPos(ImVec2(tx, sr.Min.y));
    ImGui::PushFont(f.regular, type::body);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, padY));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, 0u);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, 0u);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, 0u);
    ImGui::PushStyleColor(ImGuiCol_Text, color::text);
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, rgb(0x8b7bff, 110));
    ImGui::PushStyleColor(ImGuiCol_InputTextCursor, color::accentHover);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, 0u);
    ImGui::SetNextItemWidth(std::max(8.0f, sr.Max.x - space::sm - tx));
    if (appearing) ImGui::SetKeyboardFocusHere();
    // CallbackHistory makes the field own Up/Down, so they move the highlight
    // below instead of ImGui's keyboard nav taking focus out of the popup.
    bool enter = ImGui::InputText("##search", s.buf, sizeof s.buf,
                                  ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory,
                                  [](ImGuiInputTextCallbackData*) { return 0; });
    ImGui::PopStyleColor(7);
    ImGui::PopStyleVar(2);
    ImGui::PopFont();
    if (*query != s.buf) {
        *query = s.buf;
        s.hi = 0;  // the list is re-ranked next frame; its best match is first
        s.first = 0;
    }

    // Keyboard: move over the available rows, the list following.
    auto step = [&](int dir) {
        for (int i = s.hi + dir; i >= 0 && i < n; i += dir)
            if (available(i)) {
                s.hi = i;
                if (s.hi < s.first) s.first = s.hi;
                if (s.hi >= s.first + rows) s.first = s.hi - rows + 1;
                return;
            }
    };
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) step(1);
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) step(-1);
    // The wheel and the thumb scroll the list; a highlight they scroll away comes along.
    auto keepHi = [&] {
        if (s.hi < s.first || s.hi >= s.first + rows) {
            s.hi = s.hi < s.first ? s.first : s.first + rows - 1;
            while (s.hi < n && !available(s.hi)) ++s.hi;
            if (s.hi >= n) s.hi = firstAvailable();
        }
    };
    if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel != 0) {
        s.first = std::clamp(s.first - static_cast<int>(ImGui::GetIO().MouseWheel), 0, std::max(0, n - rows));
        keepHi();
    }
    s.first = std::clamp(s.first, 0, std::max(0, n - rows));
    // Matches past the rows show a thumb (#378); dragged, it moves the list by whole rows.
    const ImRect list(ImVec2(box.Min.x, sr.Max.y + space::xs), ImVec2(box.Max.x, sr.Max.y + space::xs + rowH * static_cast<float>(rows)));
    const float content = rowH * static_cast<float>(n);
    const Hit thumb = scrollThumb("##thumb", list, rowH * static_cast<float>(s.first), content, std::string(id) + "/thumb");
    if (thumb.held) {
        s.drag = ui::clampScroll(s.drag + ui::thumbDragScroll(ImGui::GetIO().MouseDelta.y, content, list.GetHeight()), content,
                                 list.GetHeight());
        s.first = std::clamp(static_cast<int>(std::lround(s.drag / rowH)), 0, std::max(0, n - rows));
        keepHi();
    } else {
        s.drag = rowH * static_cast<float>(s.first);
    }
    if (enter && available(s.hi)) picked = s.hi;

    // Rows.
    float y = sr.Max.y + space::xs;
    if (n == 0)
        textCentered(dl, ImRect(ImVec2(box.Min.x, y), ImVec2(box.Max.x, y + rowH)), f.regular, type::body, color::textFaint,
                     "No matches");
    const bool mouseMoved = ImGui::GetIO().MouseDelta.x != 0 || ImGui::GetIO().MouseDelta.y != 0;
    for (int i = s.first; i < std::min(n, s.first + rows); ++i, y += rowH) {
        const PickerItem& it = items[i];
        ImRect ir(ImVec2(box.Min.x + pad, y), ImVec2(box.Max.x - pad, y + rowH));
        ImGui::PushID(i);
        Hit h = interact("row", ir);
        ImGui::PopID();
        if (namedRectsOn()) nameRect(std::string(id) + "/" + it.label, ir);  // --click @id/label
        bool ok = !it.unavailable;
        if (h.hovered && ok && mouseMoved) s.hi = i;
        if (i == s.hi && ok) {
            dl->AddRectFilled(ir.Min, ir.Max, color::accentSoft, radius::field);
            dl->AddRectFilled(ir.Min + ImVec2(0, 8), ImVec2(ir.Min.x + 2, ir.Max.y - 8), color::accent, 1);
        }
        ImRect ic(ImVec2(ir.Min.x + space::sm, ir.Min.y + 6), ImVec2(ir.Min.x + space::sm + 28, ir.Max.y - 6));
        dl->AddRectFilled(ic.Min, ic.Max, ok ? (it.iconColor & 0x00ffffffu) | (34u << IM_COL32_A_SHIFT) : color::field, radius::field);
        textCentered(dl, ic, f.medium, type::icon - 1, ok ? it.iconColor : color::textFaint, it.icon);
        float lx = ic.Max.x + space::md;
        dl->PushClipRect(ir.Min, ImVec2(ir.Max.x - space::sm, ir.Max.y), true);
        text(dl, ImVec2(lx, ir.Min.y + 4), f.medium, type::body, ok ? color::text : color::textFaint, it.label);
        text(dl, ImVec2(lx, ir.Min.y + 22), f.regular, type::caption, ok ? color::textDim : color::warn,
             ok ? it.blurb : it.unavailable);
        dl->PopClipRect();
        if (h.clicked && ok) picked = i;
    }
    drawScrollThumb(dl, list, rowH * static_cast<float>(s.first), content, thumb.hovered || thumb.held);
    bool closing = picked >= 0 || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    if (closing) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    ImGui::PopStyleVar(2);
    // Closing hands focus back to the window under it; keep ImGui's nav
    // cursor hidden so it does not land on the first title-bar button.
    if (closing) ImGui::SetNavCursorVisible(false);
    return picked;
}

AssetAction assetMenu(const char* id, ImRect r, bool hovered, const char* menuName, bool hasFile, bool clearable) {
    // One menu is open at a time, so where it opened is shared.
    static ImVec2 menuPos;
    AssetAction out = AssetAction::None;
    ImGui::PushID(id);
    const char* popup = "##assetmenu";
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        // Under the field, from the pointer across, so the field stays in view.
        menuPos = ImVec2(ImGui::GetIO().MousePos.x, r.Max.y + space::xs);
        ImGui::OpenPopup(popup);
    }
    if (ImGui::IsPopupOpen(popup)) {
        std::vector<MenuItem> items;
        items.push_back({"Browse...", "", true, [&out] { out = AssetAction::Browse; }});
        items.push_back({"Show in Project", "", hasFile, [&out] { out = AssetAction::ShowInProject; }});
        items.push_back({"Show in file explorer", "", hasFile, [&out] { out = AssetAction::ShowInExplorer; }});
        items.push_back({"", "", true, {}});
        items.push_back({"Clear", "", hasFile && clearable, [&out] { out = AssetAction::Clear; }});
        float w, mh;
        menuSize(items, &w, &mh);
        placeMenu(menuPos, ImVec2(menuPos.x, r.Min.y - space::xs), w, &mh);  // no room below: above the field
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
        const bool shown = ImGui::BeginPopup(popup, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration |
                                                        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
        ImGui::PopStyleVar(2);
        if (shown) {
            const std::string name = std::string(menuName ? menuName : id) + ".menu";
            std::function<void()> run = menuRows(items, w, mh, name.c_str());
            if (run || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            if (run) run();
        }
    }
    ImGui::PopID();
    return out;
}

AssetAction assetField(const char* id, ImRect r, const char* ic, ImU32 iconColor, const char* name, const char* meta,
                       const char* menuName, bool hasFile, bool clearable) {
    Fonts& f = fonts();
    Hit h = interact(id, r);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    well(dl, r, h.hover);
    ImRect thumb(r.Min + ImVec2(3, 3), ImVec2(r.Min.x + r.GetHeight() - 3, r.Max.y - 3));
    dl->AddRectFilled(thumb.Min, thumb.Max, color::raised, radius::field - 1);
    textCentered(dl, thumb, f.medium, type::icon - 3, iconColor, ic);
    float x = thumb.Max.x + space::sm;
    text(dl, ImVec2(x, centerY(f.regular, type::body, r.Min.y, r.Max.y)), f.regular, type::body, color::text, name);
    if (meta) {
        ImVec2 s = measure(f.regular, type::caption, meta);
        text(dl, ImVec2(r.Max.x - space::sm - s.x, centerY(f.regular, type::caption, r.Min.y, r.Max.y)), f.regular, type::caption,
             color::textFaint, meta);
    }
    const AssetAction menu = menuName ? assetMenu(id, r, h.hovered, menuName, hasFile, clearable) : AssetAction::None;
    return h.clicked ? AssetAction::Clicked : menu;
}

// `mixed` (several objects that differ): the knob sits in the middle of a
// half-lit track with a dash on it, neither on nor off.
namespace detail {

void drawToggle(ImDrawList* dl, const char* id, ImRect r, bool on, float hover, bool mixed) {
    float t = anim(ImGui::GetID((std::string(id) + "#k").c_str()), on, 18.0f);
    if (mixed) t = 0.5f;
    ImU32 track = lerpColor(color::active, color::accent, mixed ? 0.35f : t);
    if (hover > 0 && !on) track = lerpColor(track, color::borderStrong, hover);
    float rad = r.GetHeight() * 0.5f;
    dl->AddRectFilled(r.Min, r.Max, track, rad);
    float cx = r.Min.x + rad + (r.GetWidth() - rad * 2) * t;
    dl->AddCircleFilled(ImVec2(cx, r.Min.y + rad + 0.5f), rad - 2.5f, rgb(0x000000, 50), 20);
    dl->AddCircleFilled(ImVec2(cx, r.Min.y + rad), rad - 2.5f, rgb(0xf4f5f8), 20);
    if (mixed) {
        const float d = (rad - 2.5f) * 0.5f;
        dl->AddLine(ImVec2(cx - d, r.Min.y + rad), ImVec2(cx + d, r.Min.y + rad), color::textFaint, 2.0f);
    }
}
}  // namespace detail

bool toggle(const char* id, ImRect r, bool on, bool mixed) {
    Hit h = interact(id, r);
    drawToggle(ImGui::GetWindowDrawList(), id, r, on, h.hover, mixed);
    return h.clicked;
}

}  // namespace ui
