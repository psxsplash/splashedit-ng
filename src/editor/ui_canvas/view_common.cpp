#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_stdinc.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>

#include "editor/document.hh"
#include "editor/project.hh"
#include "editor/strings_edit.hh"
#include "editor/ui_canvas/view_internal.hh"
#include "editor/ui_canvas_view.hh"
#include "font.hh"
#include "gl.h"
#include "ui/colour_hex.hh"
#include "ui/file_dialog.h"
#include "ui/icons.h"
#include "ui/scrub.hh"
#include "ui/texture_image.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui {

using namespace theme;
using namespace canvas_detail;
namespace uic = editor::uic;
using splash::UICanvas;
using splash::UIElement;
using splash::UIElementType;

namespace canvas_detail {

// That checkerboard as an image of `s` (0xAABBGGRR, as uic::render takes it).
std::vector<uint32_t> checkerboard(uic::Screen s) {
    std::vector<uint32_t> px(size_t(std::max(0, s.w)) * size_t(std::max(0, s.h)));
    for (int y = 0; y < s.h; y++)
        for (int x = 0; x < s.w; x++)
            px[size_t(y) * size_t(s.w) + size_t(x)] =
                ((x / kChecker + y / kChecker) & 1) ? kCheckerDark : kCheckerLight;
    return px;
}

// The texture file dialog answers on its own thread; draw() applies it.
std::mutex g_texMutex;
std::string g_texPicked;
int g_texCanvas = -1, g_texElement = -1;

void SDLCALL onTexturePicked(void*, const char* const* files, int) {
    if (!files || !files[0]) return;
    std::lock_guard<std::mutex> lock(g_texMutex);
    g_texPicked = files[0];
}
float centerY(ImFont* font, float size, float y0, float y1) {
    return std::floor(y0 + (y1 - y0 - measure(font, size, "Ag").y) * 0.5f);
}

const char* typeIcon(UIElementType t) {
    switch (t) {
        case UIElementType::Image:
            return icon::image;
        case UIElementType::Box:
            return icon::square;
        case UIElementType::Text:
            return icon::type;
        case UIElementType::Progress:
            return icon::gauge;
        case UIElementType::Line:
            return icon::slash;
        case UIElementType::Triangle:
            return icon::triangle;
    }
    return icon::square;
}

ImU32 typeColor(UIElementType t) {
    switch (t) {
        case UIElementType::Image:
            return rgb(0x7aa7ff);
        case UIElementType::Box:
            return rgb(0x9fd36b);
        case UIElementType::Text:
            return rgb(0xf2c25c);
        case UIElementType::Progress:
            return rgb(0x46c98a);
        case UIElementType::Line:
            return rgb(0xb49dff);
        case UIElementType::Triangle:
            return rgb(0xff9f6b);
    }
    return color::textDim;
}

void pushMenuStyle() {
    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::raised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::borderStrong);
    ImGui::PushStyleColor(ImGuiCol_Header, color::hover);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, color::hover);
    ImGui::PushStyleColor(ImGuiCol_Text, color::text);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space::sm, space::sm));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, radius::card);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(space::sm, space::xs));
}
void popMenuStyle() {
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(5);
}

// A menu row with an icon; true when picked.
bool menuItem(const char* ic, ImU32 icol, const char* label, const char* meta, bool enabled) {
    Fonts& f = fonts();
    ImGui::PushID(label);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    // Wide enough for the label and its meta side by side.
    const float need =
        26 + measure(f.regular, type::body, label).x + (meta ? measure(f.regular, type::caption, meta).x + 16 : 0);
    const float w = std::max({200.0f, ImGui::GetContentRegionAvail().x, need});
    const bool picked = ImGui::Selectable("##item", false, enabled ? 0 : ImGuiSelectableFlags_Disabled, ImVec2(w, 22));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 tc = enabled ? color::text : color::textFaint;
    if (ic)
        dl->AddText(f.medium, type::icon, ImVec2(p.x + 2, p.y + 11 - type::icon * 0.5f - 1),
                    enabled ? icol : color::textFaint, ic);
    dl->AddText(f.regular, type::body, ImVec2(p.x + 26, p.y + 11 - type::body * 0.5f - 1), tc, label);
    if (meta) {
        const float mw = measure(f.regular, type::caption, meta).x;
        dl->AddText(f.regular, type::caption, ImVec2(p.x + w - mw - 4, p.y + 11 - type::caption * 0.5f),
                    color::textFaint, meta);
    }
    ImGui::PopID();
    return picked && enabled;
}

// The UI selection made valid for the scene: a canvas when there is one,
// an element only when it exists.
editor::Document::UiSelection validSelection(const editor::Document& doc) {
    editor::Document::UiSelection sel = doc.uiSelection();
    const auto& cvs = doc.scene().canvases;
    if (cvs.empty()) return {-1, -1};
    if (sel.canvas < 0 || sel.canvas >= int(cvs.size())) sel = {0, -1};
    const int n = int(cvs[size_t(sel.canvas)].elements.size());
    if (sel.element >= n) sel.element = -1;
    sel.more.erase(
        std::remove_if(sel.more.begin(), sel.more.end(), [&](int i) { return i < 0 || i >= n || i == sel.element; }),
        sel.more.end());
    return sel;
}

std::string anchorLabel(const UIElement& e) {
    for (const AnchorPreset& a : kAnchors)
        if (e.anchorMin[0] == a.minX && e.anchorMin[1] == a.minY && e.anchorMax[0] == a.maxX &&
            e.anchorMax[1] == a.maxY)
            return a.label;
    char buf[64];
    std::snprintf(buf, sizeof buf, "Custom (%.2f, %.2f)-(%.2f, %.2f)", e.anchorMin[0], e.anchorMin[1], e.anchorMax[0],
                  e.anchorMax[1]);
    return buf;
}

// A field well showing `value`, with a chevron; true when clicked.
bool pickField(const char* id, ImRect r, const char* ic, ImU32 icol, const char* value) {
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Hit h = interact(id, r);
    dl->AddRectFilled(r.Min, r.Max, color::field, radius::field);
    dl->AddRect(r.Min, r.Max, lerpColor(color::border, color::borderStrong, h.hover), radius::field);
    float x = r.Min.x + space::sm;
    const float cy = r.GetCenter().y;
    if (ic) {
        dl->AddText(f.medium, type::icon, ImVec2(x, cy - type::icon * 0.5f - 1), icol, ic);
        x += 22;
    }
    ImGui::PushClipRect(r.Min, ImVec2(r.Max.x - 20, r.Max.y), true);
    dl->AddText(f.regular, type::body, ImVec2(x, cy - type::body * 0.5f - 1), color::text, value);
    ImGui::PopClipRect();
    dl->AddText(f.medium, type::caption, ImVec2(r.Max.x - 18, cy - type::caption * 0.5f), color::textDim,
                icon::chevronDown);
    return h.clicked;
}

// A card for a problem; with a fix, its button. Returns its height.
float problem(ImDrawList* dl, const char* id, ImVec2 pos, float width, const uic::Problem& p, bool* fixed) {
    if (p.fix != uic::Fix::None)
        return problemCard(id, pos, width, p.title.c_str(), p.body.c_str(), uic::fixLabel(p.fix), fixed);
    Fonts& f = fonts();
    const float pad = space::md, textW = width - pad * 2 - 24;
    const ImVec2 bs = f.regular->CalcTextSizeA(type::label, FLT_MAX, textW, p.body.c_str());
    const float h = pad + 18 + space::xs + bs.y + pad;
    ImRect r(pos, pos + ImVec2(width, h));
    dl->AddRectFilled(r.Min, r.Max, color::warnSoft, radius::card);
    dl->AddRect(r.Min, r.Max, rgb(0xf0a43a, 70), radius::card);
    text(dl, r.Min + ImVec2(pad, pad), f.medium, type::icon, color::warn, icon::warning);
    text(dl, ImVec2(r.Min.x + pad + 24, r.Min.y + pad), f.semibold, type::body, color::text, p.title.c_str());
    dl->AddText(f.regular, type::label, ImVec2(r.Min.x + pad + 24, r.Min.y + pad + 18 + space::xs), color::textDim,
                p.body.c_str(), nullptr, textW);
    return h;
}

// The zoom one step in (dir > 0) or out from `scale`: whole multiples above
// 100% so pixels stay square and sharp.
float stepZoom(float scale, int dir) {
    static const float steps[] = {0.25f, 0.5f, 0.75f, 1, 2, 3, 4, 5, 6, 8, 10, 12, 16, 20, 24, 32};
    if (dir > 0) {
        for (float z : steps)
            if (z > scale + 1e-3f) return z;
        return steps[std::size(steps) - 1];
    }
    for (int i = int(std::size(steps)) - 1; i >= 0; i--)
        if (steps[i] < scale - 1e-3f) return steps[i];
    return steps[0];
}

// An editable text well; `commit` gets a changed value when the edit commits,
// also when the field stops being drawn first (the selection moved on, #303):
// it applies the text to what was being edited when typing began. True on the
// frame of a normal commit.
bool textField(const char* id, ImRect field, const std::string& value, const char* placeholder, const Commit& commit) {
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    std::string typed;
    TextEdit res = textEdit(id, field, f.regular, type::body, field.Min.x + space::sm, field.Max.x - space::sm, &typed);
    if (res == TextEdit::Inactive) {
        Hit h = interact(id, field);
        dl->AddRectFilled(field.Min, field.Max, color::field, radius::field);
        dl->AddRect(field.Min, field.Max, lerpColor(color::border, color::borderStrong, h.hover), radius::field);
        ImGui::PushClipRect(field.Min, field.Max - ImVec2(space::xs, 0), true);
        const bool empty = value.empty();
        dl->AddText(f.regular, type::body, ImVec2(field.Min.x + space::sm, field.GetCenter().y - type::body * 0.5f - 1),
                    empty ? color::textFaint : color::text, empty ? placeholder : value.c_str());
        ImGui::PopClipRect();
        if (h.clicked) beginTextEdit(id, value, commit);
        return false;
    }
    if (res == TextEdit::Commit && typed != value) {
        commit(typed);
        return true;
    }
    return false;
}

// A Commit for element `e` of canvas `c`: `apply` runs only while that is
// still the same kind of element in the same project, so a commit that comes
// late (the edit's field was not drawn) never lands on another one.
Commit forElement(editor::Document& doc, int c, int e,
                  std::function<void(editor::Document&, const std::string&)> apply) {
    const splash::UIElementType type = doc.scene().canvases[size_t(c)].elements[size_t(e)].type;
    return [&doc, c, e, type, root = doc.projectRoot(), apply = std::move(apply)](const std::string& typed) {
        if (doc.projectRoot() != root) return;
        const auto& cvs = doc.scene().canvases;
        if (c < 0 || size_t(c) >= cvs.size() || e < 0 || size_t(e) >= cvs[size_t(c)].elements.size()) return;
        if (cvs[size_t(c)].elements[size_t(e)].type != type) return;
        apply(doc, typed);
    };
}

// A colour well with a picker under it, for the elements `idx` of canvas `c`
// (one, or a multi-selection: `mixed` when their colours differ, and an edit
// sets it on all). Edits merge under `key` until the picker lets go.
// Returns whether the picker is open. Scripted tests: the well is ui.<id>, the picker ui.<id>pick,
// its right-click menu's rows ui.<id>.menu/Copy and ui.<id>.menu/Paste.
bool colourRow(editor::Document& doc, Rows& rows, const char* id, const char* label, const char* tip,
               std::array<float, 3> value, const std::function<void(UIElement&, const std::array<float, 3>&)>& set,
               int c, const std::vector<int>& idx, bool mixed) {
    ImRect field = rows.row((std::string("l") + id).c_str(), label, tip);
    nameRect(std::string("ui.") + id, field);
    std::string popup = std::string("##pick") + id;
    const ColorFieldHit hit = colorField(id, field, value, (std::string("ui.") + id).c_str(), mixed);
    if (hit.clicked) ImGui::OpenPopup(popup.c_str());
    // Paste from the field's right-click menu: one undo step.
    if (hit.pasted) uic::editElements(doc, c, idx, [&](UIElement& el, size_t) { set(el, *hit.pasted); });
    placePopupBelow(popup.c_str(), field, ImVec2(1, 0));
    pushMenuStyle();
    bool open = false;
    if (ImGui::BeginPopup(popup.c_str())) {
        open = true;
        float v[3] = {value[0], value[1], value[2]};
        ImGui::SetNextItemWidth(220);
        if (ImGui::ColorPicker3(
                "##wheel", v,
                ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_NoAlpha))
            uic::editElements(
                doc, c, idx, [&](UIElement& el, size_t) { set(el, {v[0], v[1], v[2]}); }, std::string("uicol") + id);
        if (ImGui::IsItemDeactivated()) doc.endMerge();
        nameRect(std::string("ui.") + id + "pick", ImGui::GetCurrentWindow()->Rect());
        ImGui::EndPopup();
    }
    popMenuStyle();
    return open;
}

// The Blend row: opaque or one of the PS1's four semi-transparency modes, one
// undo step per pick. Text in the system font cannot blend (psxsplash draws it
// with psyqo's font), so for it the row shows Opaque, greyed, and says why. For the elements `idx` of
// canvas `c` (`can`: they can blend), showing `blend` or, `mixed`, "mixed".
// Scripted tests: the field is ui.blend, its menu rows ui.blend/<label>.
// nullopt: the elements differ.
void alignRow(Rows& rows, editor::Document& doc, int c, const std::vector<int>& idx,
              std::optional<splash::UITextAlign> align) {
    static const char* const kLabels[] = {"Left", "Centre", "Right"};
    ImRect field =
        rows.row("lalign", "Align",
                 "Where the text sits between the left and right of its rect. The PS1 measures the text when it "
                 "draws it, so one that Lua's UI.SetText changes stays aligned.");
    nameRect("ui.align", field);
    const int cur = align ? int(*align) : -1;
    const int picked = dropdownMenu("ui.align", field, nullptr, align ? kLabels[cur] : "mixed",
                                    {kLabels[0], kLabels[1], kLabels[2]}, cur);
    if (picked >= 0 && picked != cur)
        uic::editElements(doc, c, idx, [picked](UIElement& el, size_t) { el.align = splash::UITextAlign(picked); });
}

void blendRow(Rows& rows, editor::Document& doc, int c, const std::vector<int>& idx, bool can, splash::UIBlend blend,
              bool mixed) {
    static const char* const kLabels[] = {"Opaque", "50% (half)", "Add", "Subtract", "Add 25%"};
    const char* tip =
        can ? "How it mixes with what is behind it. Opaque covers it. 50% (half) averages the two. "
              "Add brightens what is behind it by the colour. Subtract darkens what is behind it by the colour. "
              "Add 25% brightens what is behind it by a quarter of the colour."
            : "Text in the system font always draws opaque on the PS1. Pick a font (here or as the "
              "canvas's default font) to blend it.";
    ImRect field = rows.row("lblend", "Blend", tip);
    nameRect("ui.blend", field);
    if (!can) {
        Fonts& f = fonts();
        interact("ui.blend", field);
        tooltip(tip);
        rows.dl->AddRectFilled(field.Min, field.Max, color::field, radius::field);
        rows.dl->AddRect(field.Min, field.Max, color::border, radius::field);
        text(rows.dl, ImVec2(field.Min.x + space::sm, centerY(f.regular, type::body, field.Min.y, field.Max.y)),
             f.regular, type::body, color::textFaint, kLabels[0]);
        return;
    }
    const int cur = int(blend) <= 4 ? int(blend) : 0;
    const int picked = dropdownMenu("ui.blend", field, nullptr, mixed ? "mixed" : kLabels[cur],
                                    {kLabels[0], kLabels[1], kLabels[2], kLabels[3], kLabels[4]}, mixed ? -1 : cur);
    if (ImGui::IsItemHovered()) tooltip(tip);
    if (picked >= 0 && (mixed || picked != cur))
        uic::editElements(doc, c, idx, [picked](UIElement& el, size_t) { el.blend = splash::UIBlend(picked); });
}

}  // namespace canvas_detail

}  // namespace ui
