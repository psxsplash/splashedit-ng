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

void dropdown(const char* id, ImRect r, const char* ic, const char* value) {
    Fonts& f = fonts();
    Hit h = interact(id, r);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(r.Min, r.Max, lerpColor(color::raised, color::hover, h.hover), radius::field);
    dl->AddRect(r.Min, r.Max, color::borderStrong, radius::field);
    float x = r.Min.x + space::sm;
    if (ic) {
        text(dl, ImVec2(x, centerY(f.medium, type::icon, r.Min.y, r.Max.y)), f.medium, type::icon - 2, color::textDim,
             ic);
        x += 20;
    }
    const std::string shown = fit(f.regular, type::body, value, r.Max.x - 20 - space::xs - x);
    text(dl, ImVec2(x, centerY(f.regular, type::body, r.Min.y, r.Max.y)), f.regular, type::body, color::text,
         shown.c_str());
    if (shown != value) tooltip(value);
    text(dl, ImVec2(r.Max.x - 20, centerY(f.medium, type::label, r.Min.y, r.Max.y)), f.medium, type::label,
         color::textDim, icon::chevronDown);
}

int dropdownMenu(const char* id, ImRect r, const char* ic, const char* value, std::initializer_list<const char*> items,
                 int current) {
    return dropdownMenu(id, r, ic, value, std::vector<const char*>(items), current);
}

int dropdownMenu(const char* id, ImRect r, const char* ic, const char* value, const std::vector<const char*>& items,
                 int current) {
    Fonts& f = fonts();
    dropdown(id, r, ic, value);
    std::string popupId = std::string(id) + "#menu";
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) ImGui::OpenPopup(popupId.c_str());

    const float pad = space::xs, rowH = size::field + 4;
    const float full = pad * 2 + rowH * static_cast<float>(items.size());
    ImVec2 size(r.GetWidth(), full);
    // Wide enough for the widest item (#520), up to 480 px: past that the item is cut and its tooltip has it whole.
    const float itemX = pad + space::sm + (ic ? 20 : 0), itemEnd = pad + space::sm;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    if (ImGui::IsPopupOpen(popupId.c_str())) {
        float widest = 0;
        for (const char* item : items) widest = std::max(widest, std::ceil(measure(f.medium, type::body, item).x));
        size.x = std::max(size.x, std::min({itemX + widest + itemEnd, 480.0f, display.x - space::xs * 2}));
    }
    const float left = std::max(space::xs, std::min(r.Min.x, display.x - space::xs - size.x));
    // A long list that would run off the bottom opens above the field instead; one that fits neither way takes
    // the larger room, a margin off the screen's edge, and scrolls (#285).
    float top = r.Max.y + space::xs;
    const float below = display.y - top, above = r.Min.y - space::xs;
    if (size.y > below && size.y > above) size.y = std::max(below, above) - space::xs;
    if (size.y > below && above > below) top = r.Min.y - space::xs - size.y;
    ImGui::SetNextWindowPos(ImVec2(left, top));
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
    int picked = -1;
    if (ImGui::BeginPopup(popupId.c_str(), ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration |
                                               ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
        // Drawn like the tooltip card: a raised surface with a soft shadow.
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImRect box(ImGui::GetWindowPos(), ImGui::GetWindowPos() + size);
        nameRect(popupId, box);  // scripted tests: where the open menu is
        dl->AddRectFilled(box.Min + ImVec2(0, 2), box.Max + ImVec2(0, 6), rgb(0x000000, 80), radius::card);
        dl->AddRectFilled(box.Min, box.Max, color::raised, radius::card);
        dl->AddRect(box.Min, box.Max, color::borderStrong, radius::card);
        // Taller than the box, the rows scroll with the wheel (the popup's own scroll); the current one shows on open.
        const float scroll = ImGui::GetScrollY();
        if (full > size.y && ImGui::IsWindowAppearing()) {
            const float mid = pad + rowH * (static_cast<float>(current) + 0.5f) - size.y * 0.5f;
            ImGui::SetScrollY(current < 0 ? 0.0f : std::clamp(mid, 0.0f, full - size.y));
        }
        int i = 0;
        for (const char* item : items) {
            ImRect ir(ImVec2(box.Min.x + pad, box.Min.y + pad + rowH * static_cast<float>(i) - scroll),
                      ImVec2(box.Max.x - pad, box.Min.y + pad + rowH * static_cast<float>(i + 1) - scroll));
            ImGui::PushID(i);
            Hit h = interact("item", ir);
            ImGui::PopID();
            nameRect(std::string(id) + "/" + item, ir);  // --click @id/item
            ImFont* font = i == current ? f.medium : f.regular;
            const std::string shown = fit(font, type::body, item, size.x - itemX - itemEnd);
            if (shown != item) tooltip(item);
            if (i == current) {
                dl->AddRectFilled(ir.Min, ir.Max, color::accentSoft, radius::field);
                dl->AddRectFilled(ir.Min + ImVec2(0, 5), ImVec2(ir.Min.x + 2, ir.Max.y - 5), color::accent, 1);
            } else if (h.hover > 0) {
                dl->AddRectFilled(ir.Min, ir.Max, lerpColor(rgb(0x2a2f39, 0), color::hover, h.hover), radius::field);
            }
            text(dl, ImVec2(box.Min.x + itemX, centerY(f.regular, type::body, ir.Min.y, ir.Max.y)), font, type::body,
                 i == current || h.hover > 0.5f ? color::text : color::textDim, shown.c_str());
            if (h.clicked) {
                picked = i;
                ImGui::CloseCurrentPopup();
            }
            ++i;
        }
        if (full > size.y) {
            // The bottom padding as content, then a thin thumb where the rows are.
            ImGui::SetCursorScreenPos(ImVec2(box.Min.x, box.Min.y + full - pad - scroll));
            ImGui::Dummy(ImVec2(0, pad));
            const float th = std::max(24.0f, size.y * size.y / full),
                        ty = box.Min.y + (size.y - th) * scroll / (full - size.y);
            dl->AddRectFilled(ImVec2(box.Max.x - 5, ty + 2), ImVec2(box.Max.x - 2, ty + th - 2), color::active, 2);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    return picked == current ? -1 : picked;
}

static ImRect thumbRect(ImRect view, float scroll, float content) {
    const ui::Thumb th = ui::thumb(scroll, content, view.GetHeight());
    return ImRect(ImVec2(view.Max.x - 7, view.Min.y + th.top), ImVec2(view.Max.x - 1, view.Min.y + th.top + th.height));
}

Hit scrollThumb(const char* id, ImRect view, float scroll, float content, const std::string& name) {
    if (ui::maxScroll(content, view.GetHeight()) <= 0) return {};
    const ImRect r = thumbRect(view, scroll, content);
    if (!name.empty()) nameRect(name, r);
    return interact(id, r);
}

void drawScrollThumb(ImDrawList* dl, ImRect view, float scroll, float content, bool hot) {
    if (ui::maxScroll(content, view.GetHeight()) <= 0) return;
    const ImRect r = thumbRect(view, scroll, content);
    dl->AddRectFilled(ImVec2(r.Max.x - 4, r.Min.y + 2), ImVec2(r.Max.x - 1, r.Max.y - 2),
                      hot ? color::textDim : color::textFaint, 2);
}

MenuScroll menuScroll(ImRect track, float content, const std::string& name) {
    ImGuiStorage* store = ImGui::GetStateStorage();
    const ImGuiID scrollKey = ImGui::GetID("##scroll"), pressKey = ImGui::GetID("##thumbpress");
    const ImGuiIO& io = ImGui::GetIO();
    float scroll = ImGui::IsWindowAppearing() ? 0.0f : store->GetFloat(scrollKey, 0);
    if (ImGui::IsWindowHovered()) scroll -= io.MouseWheel * 48.0f;
    scroll = ui::clampScroll(scroll, content, track.GetHeight());
    const Hit thumb = scrollThumb("##thumb", track, scroll, content, name);
    if (thumb.held) {
        // From where the press was, so the thumb stays under the pointer.
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) store->SetFloat(pressKey, scroll);
        const float dy = io.MousePos.y - io.MouseClickedPos[ImGuiMouseButton_Left].y;
        scroll =
            ui::clampScroll(store->GetFloat(pressKey, scroll) + ui::thumbDragScroll(dy, content, track.GetHeight()),
                            content, track.GetHeight());
    }
    store->SetFloat(scrollKey, scroll);
    return {scroll, thumb.hovered || thumb.held};
}

}  // namespace ui
