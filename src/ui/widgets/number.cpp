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

// Scrub state of the number field being dragged.
struct ScrubState {
    ImGuiID id = 0;
    float value = 0;
    float start = 0;
    bool dragging = false;
};
static ScrubState& scrubState() {
    static ScrubState s;
    return s;
}

FieldEdit numberField(const char* id, ImRect r, const char* value, const char* unit, ImU32 axis, const char* axisLabel,
                      float* edit, bool integer, bool mixed) {
    FieldEdit out;
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGuiID gid = ImGui::GetID(id);
    float x = r.Min.x + space::sm;
    ImRect tag(r.Min, ImVec2(r.Min.x + 18, r.Max.y));
    if (axis) x = tag.Max.x + space::xs + 2;
    float unitW = unit ? measure(f.regular, type::label, unit).x : 0;
    float right = unit ? r.Max.x - space::sm - unitW - space::xs : r.Max.x - space::xs;
    auto decorations = [&] {
        if (axis) {
            dl->AddRectFilled(tag.Min, tag.Max, axis & 0x40ffffff, radius::field, ImDrawFlags_RoundCornersLeft);
            textCentered(dl, tag, f.semibold, type::caption, axis, axisLabel);
        }
        if (unit)
            text(dl, ImVec2(r.Max.x - space::sm - unitW, centerY(f.regular, type::label, r.Min.y, r.Max.y)), f.regular,
                 type::label, color::textFaint, unit);
    };

    // Typing.
    if (edit && textEditing(id)) {
        std::string typed;
        // Up and Down step what is typed, by keyStep (#158).
        float (*step)(bool) =
            integer ? +[](bool) { return keyStep(true, false); } : +[](bool fine) { return keyStep(false, fine); };
        TextEdit res = textEdit(id, r, f.regular, type::body, x, right, &typed, 255, nullptr, step);
        decorations();
        if (res == TextEdit::Commit) {
            // A number, or arithmetic, on the value there with a leading +, * or / (#376).
            float v = 0;
            Relative rel;
            if (evalNumber(typed, *edit, v, &rel) && (v != *edit || mixed)) {
                *edit = v;
                out.changed = true;
                if (mixed) out.typed = rel;  // each value works it from its own
            }
        }
        out.done = res == TextEdit::Commit || res == TextEdit::Cancel;
        return out;
    }

    Hit h = interact(id, r, edit ? ImGuiItemFlags_Inputable : 0);
    if (h.hovered || h.held) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (edit) {
        ScrubState& sc = scrubState();
        ImGuiContext& g = *GImGui;
        if (h.held && g.ActiveId == gid && g.ActiveIdIsJustActivated) sc = {gid, *edit, *edit, false};
        if (h.held && sc.id == gid) {
            if (!sc.dragging && ImGui::IsMouseDragPastThreshold(0)) sc.dragging = true;
            float dx = ImGui::GetIO().MouseDelta.x;
            if (sc.dragging && dx != 0) {
                // scrubRate(): one per pixel for whole numbers, else growing with the value.
                const float shown = scrubTo(sc.value, dx, integer, ImGui::GetIO().KeyShift);
                if (shown != *edit) {
                    *edit = shown;
                    out.changed = true;
                    out.scrubbed = true;
                    out.scrubFrom = sc.start;
                }
            }
        } else if (sc.id == gid) {
            out.done = sc.dragging;
            sc.id = 0;
        }
        // Double-click, or Tab or Enter onto it: type a value (#158).
        if ((h.hovered && ImGui::IsMouseDoubleClicked(0)) || keyboardActivated(gid)) {
            char b[32];
            std::snprintf(b, sizeof b, "%.6g", static_cast<double>(*edit));
            beginTextEdit(id, mixed ? "" : b);
        }
    }
    bool scrubbing = edit && scrubState().id == gid && scrubState().dragging;
    well(dl, r, scrubbing ? 1.0f : h.hover);
    if (scrubbing) dl->AddRect(r.Min, r.Max, rgb(0x8b7bff, 150), radius::field);
    decorations();
    text(dl, ImVec2(x, centerY(f.regular, type::body, r.Min.y, r.Max.y)), f.regular, type::body,
         mixed ? color::textFaint : color::text, value);
    return out;
}

FieldEdit vec3Field(const char* id, ImRect r, const char* x, const char* y, const char* z, const char* unit,
                    float* edit, const bool* mixed) {
    FieldEdit out;
    float gap = space::xs;
    float w = (r.GetWidth() - gap * 2) / 3;
    const char* vals[3] = {x, y, z};
    const ImU32 cols[3] = {color::axisX, color::axisY, color::axisZ};
    const char* labels[3] = {"X", "Y", "Z"};
    for (int i = 0; i < 3; ++i) {
        ImRect c(ImVec2(r.Min.x + i * (w + gap), r.Min.y), ImVec2(r.Min.x + i * (w + gap) + w, r.Max.y));
        ImGui::PushID(i);
        FieldEdit e =
            numberField(id, c, vals[i], unit, cols[i], labels[i], edit ? edit + i : nullptr, false, mixed && mixed[i]);
        ImGui::PopID();
        if (e.changed || e.done) {
            out = e;
            out.index = i;
        }
    }
    return out;
}

}  // namespace ui
