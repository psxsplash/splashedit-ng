#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <optional>
#include <string>
#include <utility>

#include "ui/list_reorder.hh"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui {

// Dragging a row of a flat list to reorder it (Build scenes, disc tracks,
// patrol and path points, the Strings window, the Timeline's tracks), as rows move in the Scene
// panel: pressing a row's grip and moving starts it, a line shows the gap it
// would land in, releasing there moves it, and Escape or a release off the
// list leaves it. A press that does not move is left to the row's widgets.
// One list drags at a time; the drag holds ImGui's active item, so hovers
// and Escape-to-close wait for it.
struct RowDragState {
    ImGuiID list = 0;
    int pressed = -1;  // pressed, not moved past the threshold yet
    bool dragging = false;
    int from = -1;
    std::string label;
    int frame = -1;  // the last frame the list was drawn
};

RowDragState& rowDragState();

// The frame Escape ended a drag.
extern int g_rowDragEscaped;

// A row is dragged, or Escape ended a drag this frame (so it closes nothing).
bool rowDragging();

class RowDrag {
  public:
    // `count` rows; `clip` is the list's visible part (a row outside it takes
    // no press or drop), by default the window's clip rectangle as it is now.
    // Disabled, it neither starts nor takes a drag.
    RowDrag(const char* id, int count, bool enabled = true, std::optional<ImRect> clip = std::nullopt)
        : m_id(ImGui::GetID(id)),
          m_count(count),
          m_enabled(enabled),
          m_clip(clip ? *clip
                      : ImRect(ImGui::GetWindowDrawList()->GetClipRectMin(),
                               ImGui::GetWindowDrawList()->GetClipRectMax())) {
        RowDragState& s = rowDragState();
        // A list that was not drawn last frame (closed, scrolled away) lets go.
        if (s.list == m_id && s.frame < ImGui::GetFrameCount() - 1) reset();
    }
    // Row `index` of the list, drawn at `r`; a press in `grip` may drag it.
    void row(int index, ImRect r, ImRect grip, const std::string& label) {
        RowDragState& s = rowDragState();
        ImRect shown = r;
        shown.ClipWith(m_clip);
        grip.ClipWith(m_clip);
        if (!m_enabled || shown.GetWidth() <= 0 || shown.GetHeight() <= 0) return;
        const ImVec2 m = ImGui::GetIO().MousePos;
        if (!s.dragging && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && grip.Contains(m) &&
            !ImGui::GetIO().WantTextInput && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
            s.list = m_id;
            s.pressed = index;
            s.label = label;
        }
        if (!s.dragging || s.list != m_id || !shown.Contains(m)) return;
        // The upper half drops before it, the lower half after it.
        const bool before = m.y < r.GetCenter().y;
        const int slot = before ? index : index + 1;
        m_hasDrop = ui::dropIndex(s.from, slot, m_count) >= 0;
        m_slot = slot;
        const float y = before ? r.Min.y : r.Max.y;
        m_mark = ImRect(ImVec2(r.Min.x, y - 1), ImVec2(r.Max.x, y + 1));
    }
    // The space under the last row, which drops after it. After the rows.
    void tail(ImRect r) {
        const RowDragState& s = rowDragState();
        r.ClipWith(m_clip);
        if (!m_enabled || !s.dragging || s.list != m_id || r.GetWidth() <= 0 || r.GetHeight() <= 0 ||
            !r.Contains(ImGui::GetIO().MousePos))
            return;
        m_hasDrop = ui::dropIndex(s.from, m_count, m_count) >= 0;
        m_slot = m_count;
        m_mark = ImRect(ImVec2(r.Min.x, r.Min.y - 1), ImVec2(r.Max.x, r.Min.y + 1));
    }
    // Whether a row of this list is being dragged.
    bool dragging() const { return rowDragState().dragging && rowDragState().list == m_id; }
    // After the rows: the gap line and the label at the pointer. The move a
    // release made this frame, {from, to} with `to` the row's new index.
    std::optional<std::pair<int, int>> end(ImDrawList* dl) {
        RowDragState& s = rowDragState();
        if (s.list != m_id) return std::nullopt;
        s.frame = ImGui::GetFrameCount();
        if (s.pressed >= 0 && !s.dragging) {
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || !m_enabled || s.pressed >= m_count) {
                s.pressed = -1;
            } else if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 6)) {
                s.dragging = true;
                s.from = s.pressed;
                s.pressed = -1;
                ImGui::SetActiveID(m_id, ImGui::GetCurrentWindow());
            }
            return std::nullopt;
        }
        if (!s.dragging) return std::nullopt;
        if (ImGui::GetActiveID() == m_id) ImGui::KeepAliveID(m_id);
        if (m_hasDrop) {
            dl->PushClipRect(m_clip.Min, m_clip.Max, true);
            dl->AddRectFilled(m_mark.Min, m_mark.Max, theme::color::accent, 1);
            dl->PopClipRect();
        }
        // The dragged row's label follows the pointer.
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        const ImVec2 at = ImGui::GetIO().MousePos + ImVec2(14, 4);
        const ImVec2 ts = measure(theme::fonts().regular, theme::type::body, s.label.c_str());
        const ImRect tag(at, at + ts + ImVec2(theme::space::md * 2, theme::space::xs * 2));
        fg->AddRectFilled(tag.Min, tag.Max, theme::color::raised, theme::radius::field);
        fg->AddRect(tag.Min, tag.Max, m_hasDrop ? theme::color::accent : theme::color::borderStrong,
                    theme::radius::field);
        text(fg, tag.Min + ImVec2(theme::space::md, theme::space::xs), theme::fonts().regular, theme::type::body,
             theme::color::text, s.label.c_str());
        std::optional<std::pair<int, int>> moved;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || !m_enabled || s.from >= m_count) {
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) g_rowDragEscaped = ImGui::GetFrameCount();
            reset();
        } else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const int to = m_hasDrop ? ui::dropIndex(s.from, m_slot, m_count) : -1;
            if (to >= 0) moved = std::make_pair(s.from, to);
            reset();
        }
        return moved;
    }

  private:
    void reset() {
        RowDragState& s = rowDragState();
        if (ImGui::GetActiveID() == s.list && s.dragging) ImGui::ClearActiveID();
        s = RowDragState{};
    }
    ImGuiID m_id;
    int m_count;
    bool m_enabled;
    ImRect m_clip;
    bool m_hasDrop = false;
    int m_slot = -1;
    ImRect m_mark{};
};

}  // namespace ui
