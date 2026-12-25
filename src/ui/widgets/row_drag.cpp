#include "ui/row_drag.hh"

namespace ui {

RowDragState& rowDragState() {
    static RowDragState s;
    return s;
}

int g_rowDragEscaped = -1;

bool rowDragging() { return rowDragState().dragging || g_rowDragEscaped == ImGui::GetFrameCount(); }

}  // namespace ui
