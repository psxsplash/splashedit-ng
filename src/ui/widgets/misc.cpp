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

void placePopupBelow(const char* popupId, ImRect field, ImVec2 pivot) {
    // BeginPopup's window is "##Popup_<id>"; its size is known from the frame before. The first time it
    // opens ImGui sizes it on a hidden frame (and ignores the position there), so the guess (about a
    // 220 px colour picker) only stands in until then.
    char name[32];
    ImFormatString(name, IM_COUNTOF(name), "##Popup_%08x", ImGui::GetID(popupId));
    const ImGuiWindow* w = ImGui::FindWindowByName(name);
    const ImVec2 sz = w && w->Size.x > 0 && w->Size.y > 0 ? w->Size : ImVec2(240, 300);
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const PopupPos p =
        popupBelow({field.Min.x, field.Min.y, field.Max.x, field.Max.y}, sz.x, sz.y,
                   {vp->WorkPos.x, vp->WorkPos.y, vp->WorkPos.x + vp->WorkSize.x, vp->WorkPos.y + vp->WorkSize.y},
                   pivot.x, space::xs, space::xs);
    ImGui::SetNextWindowPos(ImVec2(p.x, p.y), ImGuiCond_Always);
}

ImRect bottomDock(ImRect area, float& height, ImRect* panel) {
    const float g = size::gutter, lo = 180;
    const float hi = std::max(lo, area.GetHeight() - 200);
    // `height` itself is only written by a drag: a window made short for a moment gives it back.
    float h = std::clamp(height, lo, hi);
    const ImRect bar(ImVec2(area.Min.x, area.Max.y - h - g), ImVec2(area.Max.x, area.Max.y - h));
    ImGui::SetCursorScreenPos(bar.Min);
    ImGui::InvisibleButton("##docksplit", ImMax(bar.GetSize(), ImVec2(1, 1)));
    nameRect("dock.split", bar);
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    if (ImGui::IsItemActive() && ImGui::GetIO().MouseDelta.y != 0)
        height = h = std::clamp(h - ImGui::GetIO().MouseDelta.y, lo, hi);
    *panel = ImRect(ImVec2(area.Min.x, area.Max.y - h), area.Max);
    return ImRect(area.Min, ImVec2(area.Max.x, bar.Min.y));
}

ColorFieldHit colorField(const char* id, ImRect r, const std::array<float, 3>& value, const char* name, bool mixed) {
    Fonts& f = fonts();
    const std::string hex = colourHex(value);
    auto u8 = [](float v) { return static_cast<int>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    Hit h = interact(id, r);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    well(dl, r, h.hover);
    ImRect sw(r.Min + ImVec2(3, 3), ImVec2(r.Min.x + 34, r.Max.y - 3));
    dl->AddRectFilled(sw.Min, sw.Max,
                      mixed ? IM_COL32(110, 112, 118, 255) : IM_COL32(u8(value[0]), u8(value[1]), u8(value[2]), 255),
                      radius::field - 1);
    text(dl, ImVec2(sw.Max.x + space::sm, centerY(f.regular, type::body, r.Min.y, r.Max.y)), f.regular, type::body,
         mixed ? color::textFaint : color::text, mixed ? "mixed" : hex.c_str());
    ColorFieldHit out;
    out.clicked = h.clicked;

    // The right-click menu. Only one is open at a time, so its state is shared:
    // where it opened and the clipboard's colour as it was then.
    static ImVec2 menuPos;
    static std::optional<std::array<float, 3>> clip;
    static std::string clipHex;
    ImGui::PushID(id);
    const char* popup = "##colourmenu";
    if (h.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        clip.reset();
        if (char* raw = SDL_GetClipboardText()) {
            clip = parseColourHex(raw);
            SDL_free(raw);
        }
        clipHex = clip ? colourHex(*clip) : std::string();
        // Under the field, from the pointer across, so the field stays in view.
        menuPos = ImVec2(ImGui::GetIO().MousePos.x, r.Max.y + space::xs);
        ImGui::OpenPopup(popup);
    }
    if (ImGui::IsPopupOpen(popup)) {
        std::vector<MenuItem> items;
        items.push_back({"Copy", hex, true, [hex] { SDL_SetClipboardText(hex.c_str()); }});
        items.push_back({"Paste", clipHex, clip.has_value(), [&out] { out.pasted = clip; }});
        float w, mh;
        menuSize(items, &w, &mh);
        placeMenu(menuPos, ImVec2(menuPos.x, r.Min.y - space::xs), w, &mh);  // no room below: above the field
        const bool shown = beginMenuPopup(popup);
        if (shown) {
            const std::string menuName = std::string(name ? name : id) + ".menu";
            std::function<void()> run = menuRows(items, w, mh, menuName.c_str());
            if (run || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            if (run) run();
        }
    }
    ImGui::PopID();
    return out;
}

void slider(const char* id, ImRect r, float t, const char* value) {
    Fonts& f = fonts();
    Hit h = interact(id, r);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 vs = measure(f.regular, type::body, value);
    float valueW = 52;
    ImRect track(ImVec2(r.Min.x, r.GetCenter().y - 2), ImVec2(r.Max.x - valueW - space::sm, r.GetCenter().y + 2));
    dl->AddRectFilled(track.Min, track.Max, color::active, 2);
    float kx = track.Min.x + track.GetWidth() * t;
    dl->AddRectFilled(track.Min, ImVec2(kx, track.Max.y), color::accent, 2);
    float kr = 6 + 1.5f * h.hover;
    dl->AddCircleFilled(ImVec2(kx, track.GetCenter().y), kr + 4, rgb(0x8b7bff, (int)(50 * h.hover)), 24);
    dl->AddCircleFilled(ImVec2(kx, track.GetCenter().y), kr, rgb(0xf4f5f8), 24);
    ImRect vr(ImVec2(r.Max.x - valueW, r.Min.y), r.Max);
    well(dl, vr, 0);
    text(dl, ImVec2(vr.Max.x - space::sm - vs.x, centerY(f.regular, type::body, r.Min.y, r.Max.y)), f.regular,
         type::body, color::text, value);
}

float problemCard(const char* id, ImVec2 pos, float width, const char* title, const char* body, const char* fixLabel,
                  bool* fixed, ImRect* fixRect) {
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float pad = space::md;
    float textW = width - pad * 2 - 24;
    ImVec2 bodySize = f.regular->CalcTextSizeA(type::label, FLT_MAX, textW, body);
    const float buttonH = fixLabel ? space::md + size::field + 6 : 0;
    float h = pad + 18 + space::xs + bodySize.y + buttonH + pad;
    ImRect r(pos, pos + ImVec2(width, h));
    dl->AddRectFilled(r.Min, r.Max, color::warnSoft, radius::card);
    dl->AddRect(r.Min, r.Max, rgb(0xf0a43a, 70), radius::card);
    text(dl, r.Min + ImVec2(pad, pad), f.medium, type::icon, color::warn, icon::warning);
    float x = r.Min.x + pad + 24;
    text(dl, ImVec2(x, r.Min.y + pad), f.semibold, type::body, color::text, title);
    dl->AddText(f.regular, type::label, ImVec2(x, r.Min.y + pad + 18 + space::xs), color::textDim, body, nullptr,
                textW);
    if (!fixLabel) {
        if (fixed) *fixed = false;
        if (fixRect) *fixRect = ImRect();
        return h;
    }
    const ImVec2 bp(x, r.Max.y - pad - size::field - 6);
    float bw = 0;
    bool hit = button(id, bp, icon::wand, fixLabel, ButtonKind::Secondary, &bw);
    if (fixed) *fixed = hit;
    if (fixRect) *fixRect = ImRect(bp, bp + ImVec2(bw, size::field + 6));
    return h;
}

float meter(const char* id, ImVec2 pos, const char* ic, const char* label, float fraction, const char* value,
            const char* tip, bool* clicked) {
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // A negative fraction is a plain readout: no bar.
    const splash::BudgetBand band = splash::budgetBandOf(fraction);
    ImU32 col = fraction < 0                       ? color::textDim
                : band == splash::BudgetBand::Good ? color::good
                : band == splash::BudgetBand::Warn ? color::warn
                                                   : color::bad;
    float barW = fraction < 0 ? -space::sm : 64;
    float labelW = measure(f.medium, type::caption, label).x;
    float valueW = measure(f.regular, type::caption, value).x;
    float w = 18 + labelW + space::sm + barW + space::sm + valueW;
    ImRect r(pos, pos + ImVec2(w, size::statusBar));
    Hit h = interact(id, r);
    nameRect(id, r);  // --click @m_vram
    if (clicked) *clicked = h.clicked;
    tooltip(tip);
    if (h.hover > 0)
        dl->AddRectFilled(r.Min + ImVec2(-6, 4), r.Max + ImVec2(6, -4), rgb(0x2a2f39, (int)(255 * h.hover)),
                          radius::field);
    float x = pos.x;
    text(dl, ImVec2(x, centerY(f.medium, type::icon, r.Min.y, r.Max.y)), f.medium, type::label, col, ic);
    x += 18;
    text(dl, ImVec2(x, centerY(f.medium, type::caption, r.Min.y, r.Max.y)), f.medium, type::caption, color::textDim,
         label);
    x += labelW + space::sm;
    float cy = r.GetCenter().y;
    if (fraction >= 0) {
        dl->AddRectFilled(ImVec2(x, cy - 2.5f), ImVec2(x + barW, cy + 2.5f), color::active, 3);
        dl->AddRectFilled(ImVec2(x, cy - 2.5f), ImVec2(x + barW * std::min(fraction, 1.0f), cy + 2.5f), col, 3);
    }
    x += barW + space::sm;
    text(dl, ImVec2(x, centerY(f.regular, type::caption, r.Min.y, r.Max.y)), f.regular, type::caption, color::text,
         value);
    return w;
}

// --- Popup menus ---

// A themed popup menu of `items` (open, sized and placed by the caller).
// With a `name`, scripted checks find each row as <name>/<label>.
std::function<void()> menuRows(const std::vector<MenuItem>& items, float w, float h, const char* name) {
    auto centerY = [](ImFont* font, float size, float y0, float y1) {
        return y0 + (y1 - y0 - measure(font, size, "Ag").y) * 0.5f;
    };
    Fonts& f = fonts();
    const float pad = space::xs, rowH = size::field + 4, sepH = 9;
    float fullW, full;  // the width is the caller's `w`
    menuSize(items, &fullW, &full);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImRect box(ImGui::GetWindowPos(), ImGui::GetWindowPos() + ImVec2(w, h));
    if (name) nameRect(std::string(name) + "#popup", box);
    dl->AddRectFilled(box.Min + ImVec2(0, 2), box.Max + ImVec2(0, 6), rgb(0x000000, 80), radius::card);
    dl->AddRectFilled(box.Min, box.Max, color::raised, radius::card);
    dl->AddRect(box.Min, box.Max, color::borderStrong, radius::card);
    const ImRect track(box.Min + ImVec2(0, pad), box.Max - ImVec2(0, pad));
    const float content = full - pad * 2;
    const MenuScroll scroll = menuScroll(track, content, name ? std::string(name) + "/thumb" : std::string());
    float y = box.Min.y + pad - scroll.scroll;
    std::function<void()> run;
    int i = 0;
    for (const MenuItem& e : items) {
        ImGui::PushID(i++);
        if (e.label.empty()) {
            dl->AddLine(ImVec2(box.Min.x + space::sm, y + sepH * 0.5f), ImVec2(box.Max.x - space::sm, y + sepH * 0.5f),
                        color::border);
            y += sepH;
        } else {
            ImRect ir(ImVec2(box.Min.x + pad, y), ImVec2(box.Max.x - pad, y + rowH));
            Hit hit = interact("item", ir);
            if (name && box.Contains(ir.GetCenter()))
                nameRect(std::string(name) + "/" + e.label, ir);  // out of view: not clickable
            const bool on = e.enabled && hit.hover > 0;
            if (on)
                dl->AddRectFilled(ir.Min, ir.Max, lerpColor(rgb(0x2a2f39, 0), color::hover, hit.hover), radius::field);
            const ImU32 tc = !e.enabled ? color::textFaint : on && hit.hover > 0.5f ? color::text : color::textDim;
            text(dl, ImVec2(ir.Min.x + space::md, centerY(f.regular, type::body, ir.Min.y, ir.Max.y)), f.regular,
                 type::body, tc, e.label.c_str());
            if (!e.shortcut.empty()) {
                ImVec2 ss = measure(f.regular, type::label, e.shortcut.c_str());
                text(dl, ImVec2(ir.Max.x - space::sm - ss.x, centerY(f.regular, type::label, ir.Min.y, ir.Max.y)),
                     f.regular, type::label, color::textFaint, e.shortcut.c_str());
            }
            if (hit.clicked && e.enabled && e.run) run = e.run;
            y += rowH;
        }
        ImGui::PopID();
    }
    drawScrollThumb(dl, track, scroll.scroll, content, scroll.hot);
    return run;
}

void placeMenu(ImVec2 at, ImVec2 flip, float w, float* h) {
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    const ui::PopupFit p = ui::popupAt(at.x, at.y, flip.x, flip.y, w, *h, {0, 0, d.x, d.y}, space::xs);
    *h = p.h;
    ImGui::SetNextWindowPos(ImVec2(p.x, p.y));
    ImGui::SetNextWindowSize(ImVec2(w, p.h));
}

bool beginMenuPopup(const char* id) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
    const bool shown = ImGui::BeginPopup(id, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration |
                                                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(2);
    return shown;
}

void menuSize(const std::vector<MenuItem>& items, float* w, float* h) {
    Fonts& f = fonts();
    *w = 200;
    *h = space::xs * 2;
    for (const MenuItem& e : items) {
        if (e.label.empty()) {
            *h += 9;
            continue;
        }
        *h += size::field + 4;
        *w = std::max(*w, space::md + measure(f.regular, type::body, e.label.c_str()).x + space::xl +
                              measure(f.regular, type::label, e.shortcut.c_str()).x + space::md);
    }
}

void safeAreaGuides(ImDrawList* dl, ImRect frame) {
    const editor::tv::Rect f{std::round(frame.Min.x), std::round(frame.Min.y), std::round(frame.Max.x),
                             std::round(frame.Max.y)};
    for (const auto& [fraction, col] :
         {std::pair{editor::tv::kActionSafe, kActionSafeColour}, std::pair{editor::tv::kTitleSafe, kTitleSafeColour}}) {
        const editor::tv::Rect s = editor::tv::safeRect(f, fraction);
        dl->AddRectFilled(ImVec2(s.x0, s.y0), ImVec2(s.x1, s.y0 + 1), col);
        dl->AddRectFilled(ImVec2(s.x0, s.y1 - 1), ImVec2(s.x1, s.y1), col);
        dl->AddRectFilled(ImVec2(s.x0, s.y0 + 1), ImVec2(s.x0 + 1, s.y1 - 1), col);
        dl->AddRectFilled(ImVec2(s.x1 - 1, s.y0 + 1), ImVec2(s.x1, s.y1 - 1), col);
    }
}

}  // namespace ui
