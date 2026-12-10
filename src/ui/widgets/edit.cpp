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

bool section(const char* id, ImRect r, const char* ic, ImU32 iconColor, const char* title, bool open, bool enabled,
             bool removable, bool* removed, bool* toggled) {
    Fonts& f = fonts();
    nameRect(id, r);  // scripted tests fold a section by clicking @id
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // The ellipsis and the switch register before the header so they win the hover where they overlap.
    ImRect dots(ImVec2(r.Max.x - space::sm - 20, r.Min.y + 5), ImVec2(r.Max.x - space::xs, r.Max.y - 5));
    std::string menuId = std::string(id) + "#menu";
    float dotsHover = 0;
    if (removable && removed) {
        Hit d = interact((std::string(id) + "#dots").c_str(), dots);
        dotsHover = d.hover;
        if (d.clicked) ImGui::OpenPopup(menuId.c_str());
    }
    const float switchRight = r.Max.x - space::sm - (removable ? 26 : 0);
    ImRect sw(ImVec2(switchRight - 26, r.Min.y + 9), ImVec2(switchRight, r.Max.y - 9));
    std::string switchId = std::string(id) + "#on";
    Hit s{};
    if (toggled) {
        s = interact(switchId.c_str(), sw);
        if (s.clicked) *toggled = true;
    }
    Hit h = interact(id, r);
    ImGuiStorage* store = ImGui::GetStateStorage();
    const ImGuiID openKey = ImGui::GetID((std::string(id) + "#open").c_str());
    open = store->GetBool(openKey, open);
    if (h.clicked) {
        open = !open;
        store->SetBool(openKey, open);
    }
    dl->AddRectFilled(r.Min, r.Max, lerpColor(color::raised, color::hover, h.hover * 0.6f), radius::card,
                      open ? ImDrawFlags_RoundCornersTop : ImDrawFlags_RoundCornersAll);
    float x = r.Min.x + space::sm;
    text(dl, ImVec2(x, centerY(f.medium, type::label, r.Min.y, r.Max.y)), f.medium, type::label, color::textFaint,
         open ? icon::chevronDown : icon::chevronRight);
    x += 18;
    text(dl, ImVec2(x, centerY(f.medium, type::icon, r.Min.y, r.Max.y)), f.medium, type::icon - 1, iconColor, ic);
    x += 23;
    text(dl, ImVec2(x, centerY(f.semibold, type::body, r.Min.y, r.Max.y)), f.semibold, type::body,
         enabled ? color::text : color::textFaint, title);
    float right = r.Max.x - space::sm;
    if (removable) {
        if (dotsHover > 0) dl->AddRectFilled(dots.Min, dots.Max, lerpColor(rgb(0x2a2f39, 0), color::active, dotsHover), radius::field);
        text(dl, ImVec2(right - 14, centerY(f.medium, type::icon, r.Min.y, r.Max.y)), f.medium, type::icon - 1,
             lerpColor(color::textFaint, dotsHover > 0 ? color::text : color::textDim, std::max(h.hover, dotsHover)), icon::ellipsis);
        right -= 26;
    }
    if (toggled) drawToggle(dl, switchId.c_str(), sw, enabled, s.hover);
    if (removable && removed) {
        const float pad = space::xs, rowH = size::field + 4, w = 176;
        ImVec2 size(w, pad * 2 + rowH);
        ImGui::SetNextWindowPos(ImVec2(dots.Max.x - w, dots.Max.y + space::xs));
        ImGui::SetNextWindowSize(size);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
        if (ImGui::BeginPopup(menuId.c_str(), ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                                  ImGuiWindowFlags_NoSavedSettings)) {
            ImDrawList* pl = ImGui::GetWindowDrawList();
            ImRect box(ImGui::GetWindowPos(), ImGui::GetWindowPos() + size);
            pl->AddRectFilled(box.Min + ImVec2(0, 2), box.Max + ImVec2(0, 6), rgb(0x000000, 80), radius::card);
            pl->AddRectFilled(box.Min, box.Max, color::raised, radius::card);
            pl->AddRect(box.Min, box.Max, color::borderStrong, radius::card);
            ImRect ir(box.Min + ImVec2(pad, pad), box.Max - ImVec2(pad, pad));
            Hit m = interact("remove", ir);
            if (m.hover > 0) pl->AddRectFilled(ir.Min, ir.Max, lerpColor(rgb(0x2a2f39, 0), color::hover, m.hover), radius::field);
            text(pl, ImVec2(ir.Min.x + space::sm, centerY(f.medium, type::icon, ir.Min.y, ir.Max.y)), f.medium, type::icon - 2, color::bad,
                 icon::x);
            text(pl, ImVec2(ir.Min.x + space::sm + 20, centerY(f.regular, type::body, ir.Min.y, ir.Max.y)), f.regular, type::body,
                 m.hover > 0.5f ? color::text : color::textDim, "Remove component");
            if (m.clicked) {
                *removed = true;
                ImGui::CloseCurrentPopup();
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(2);
    }
    return open;
}

ImRect property(const char* id, ImRect row, float labelWidth, const char* label, const char* tip) {
    Fonts& f = fonts();
    ImRect lr(row.Min, ImVec2(row.Min.x + labelWidth, row.Max.y));
    // Hovered for its tip only: Tab goes from field to field past it.
    Hit h = interact(id, lr, ImGuiItemFlags_NoTabStop | ImGuiItemFlags_NoNav);
    if (tip) tooltip(tip);
    text(ImGui::GetWindowDrawList(), ImVec2(lr.Min.x, centerY(f.regular, type::label, row.Min.y, row.Max.y)), f.regular, type::label,
         lerpColor(color::textDim, color::text, h.hover), label);
    return ImRect(ImVec2(row.Min.x + labelWidth, row.Min.y + (row.GetHeight() - size::field) * 0.5f),
                  ImVec2(row.Max.x, row.Min.y + (row.GetHeight() + size::field) * 0.5f));
}

namespace detail {

void well(ImDrawList* dl, ImRect r, float hover) {
    dl->AddRectFilled(r.Min, r.Max, color::field, radius::field);
    dl->AddRect(r.Min, r.Max, lerpColor(color::border, color::borderStrong, hover), radius::field);
}
}  // namespace detail

// Tab (or Enter) landed on the item `gid` just drawn as Inputable: the
// field goes straight to typing, as ImGui's own inputs do.
namespace detail {

bool keyboardActivated(ImGuiID gid) {
    const ImGuiContext& g = *GImGui;
    return g.NavActivateId == gid && (g.NavActivateFlags & ImGuiActivateFlags_PreferInput);
}
}  // namespace detail

// The one in-place text editor; only one field edits at a time.
struct TextEditState {
    ImGuiID id = 0;
    char buf[256] = {};
    int frames = 0;
    // Whether beginTextEdit or textEdit saw this edit during the current frame.
    bool drawn = false;
    std::string initial;
    std::function<void(const std::string&)> orphanCommit;
};
static TextEditState& textState() {
    static TextEditState s;
    return s;
}

static void endTextEdit(TextEditState& s) {
    s.id = 0;
    s.orphanCommit = nullptr;
}

void beginTextEdit(const char* id, const std::string& initial) { beginTextEdit(id, initial, nullptr); }

void beginTextEdit(const char* id, const std::string& initial, std::function<void(const std::string&)> orphanCommit) {
    TextEditState& s = textState();
    s.id = ImGui::GetID(id);
    std::snprintf(s.buf, sizeof s.buf, "%s", initial.c_str());
    s.frames = 0;
    s.drawn = true;
    s.initial = s.buf;
    s.orphanCommit = std::move(orphanCommit);
}

void textEditNewFrame() {
    TextEditState& s = textState();
    if (s.id != 0 && !s.drawn) {
        // Its field was not drawn last frame: it will not commit by itself.
        std::function<void(const std::string&)> commit = std::move(s.orphanCommit);
        const std::string typed = s.buf;
        const bool changed = typed != s.initial;
        endTextEdit(s);
        if (commit && changed) commit(typed);
    }
    s.drawn = false;
}

bool textEditing(const char* id) { return textState().id != 0 && textState().id == ImGui::GetID(id); }

// What textEdit's InputText callback serves: the caller's character filter
// and, for a number, Up and Down.
struct TextEditCallbacks {
    ImGuiInputTextCallback charFilter;
    float (*upDown)(bool shift);
};
static int textEditCallback(ImGuiInputTextCallbackData* d) {
    const TextEditCallbacks& cb = *static_cast<const TextEditCallbacks*>(d->UserData);
    if (d->EventFlag == ImGuiInputTextFlags_CallbackCharFilter) return cb.charFilter ? cb.charFilter(d) : 0;
    if (d->EventFlag == ImGuiInputTextFlags_CallbackHistory && cb.upDown &&
        (d->EventKey == ImGuiKey_UpArrow || d->EventKey == ImGuiKey_DownArrow)) {
        std::string t(d->Buf, size_t(d->BufTextLen));
        if (stepTyped(t, d->EventKey == ImGuiKey_UpArrow ? 1 : -1, cb.upDown(ImGui::GetIO().KeyShift))) {
            d->DeleteChars(0, d->BufTextLen);
            d->InsertChars(0, t.c_str());
            d->SelectAll();
        }
    }
    return 0;
}

TextEdit textEdit(const char* id, ImRect field, ImFont* font, float size, float textX, float textRight, std::string* out,
                  size_t maxLen, ImGuiInputTextCallback charFilter, float (*upDown)(bool shift)) {
    TextEditState& s = textState();
    if (s.id == 0 || s.id != ImGui::GetID(id)) return TextEdit::Inactive;
    s.drawn = true;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // A focused well: the field colours with an accent border.
    dl->AddRectFilled(field.Min, field.Max, color::field, radius::field);
    dl->AddRect(field.Min, field.Max, color::accent, radius::field);
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        endTextEdit(s);
        return TextEdit::Cancel;
    }
    // Frame padding puts ImGui's text exactly where the static text sits.
    float padY = centerY(font, size, field.Min.y, field.Max.y) - field.Min.y;
    ImGui::SetCursorScreenPos(ImVec2(textX, field.Min.y));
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
    ImGui::SetNextItemWidth(std::max(8.0f, textRight - textX));
    if (s.frames == 0) ImGui::SetKeyboardFocusHere();
    ImGui::PushID(id);
    ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll;
    if (charFilter) flags |= ImGuiInputTextFlags_CallbackCharFilter;
    // History: InputText takes Up and Down for itself (ImGui's keyboard
    // navigation would otherwise move the focus to the next item, #158).
    if (upDown) flags |= ImGuiInputTextFlags_CallbackHistory;
    TextEditCallbacks cbs{charFilter, upDown};
    bool enter = ImGui::InputText("##textedit", s.buf, std::min(sizeof s.buf, maxLen + 1), flags,
                                  charFilter || upDown ? textEditCallback : nullptr, &cbs);
    bool deactivated = ImGui::IsItemDeactivated();
    bool active = ImGui::IsItemActive();
    // Tab and Shift+Tab move to the next or previous field: commit now, so a
    // field that starts typing first (Shift+Tab: one drawn earlier) does not
    // take over the editor before this one has stored its text.
    const bool tabbed = active && ImGui::IsKeyPressed(ImGuiKey_Tab, false);
    ImGui::PopID();
    ImGui::PopStyleColor(7);
    ImGui::PopStyleVar(2);
    ImGui::PopFont();
    ++s.frames;
    if (enter || deactivated || tabbed || (s.frames > 2 && !active)) {
        *out = s.buf;
        endTextEdit(s);
        return TextEdit::Commit;
    }
    return TextEdit::Editing;
}

bool textField(const char* id, ImRect r, const std::string& value, std::string* out, const char* placeholder, size_t maxLen,
               ImGuiInputTextCallback charFilter, size_t countMax) {
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // A value already past the cap stays editable, so it can be shortened.
    const size_t cap = maxLen ? std::max(maxLen, value.size()) : 255;
    const size_t shownMax = countMax ? countMax : maxLen;
    std::string count;
    if (shownMax) count = std::to_string(textEditing(id) ? std::strlen(textState().buf) : value.size()) + "/" + std::to_string(shownMax);
    const float countW = count.empty() ? 0 : measure(f.regular, type::caption, count.c_str()).x;
    const float x = r.Min.x + space::sm, right = r.Max.x - space::sm - (countW > 0 ? countW + space::sm : 0);
    auto drawCount = [&](size_t len) {
        if (count.empty()) return;
        text(dl, ImVec2(r.Max.x - space::sm - countW, centerY(f.regular, type::caption, r.Min.y, r.Max.y)), f.regular,
             type::caption, len > shownMax ? color::warn : color::textFaint, count.c_str());
    };
    if (textEditing(id)) {
        std::string typed;
        TextEdit res = textEdit(id, r, f.regular, type::body, x, right, &typed, cap, charFilter);
        drawCount(std::strlen(textState().buf));
        if (res == TextEdit::Commit && typed != value) {
            *out = typed;
            return true;
        }
        return false;
    }
    Hit h = interact(id, r, ImGuiItemFlags_Inputable);
    if (h.hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    if (h.clicked || keyboardActivated(ImGui::GetID(id))) beginTextEdit(id, value);
    well(dl, r, h.hover);
    drawCount(value.size());
    const bool empty = value.empty() && placeholder;
    const ImVec4 clip(r.Min.x, r.Min.y, right, r.Max.y);
    dl->AddText(f.regular, type::body, ImVec2(x, centerY(f.regular, type::body, r.Min.y, r.Max.y)), empty ? color::textFaint : color::text,
                empty ? placeholder : value.c_str(), nullptr, 0.0f, &clip);
    return false;
}

}  // namespace ui
