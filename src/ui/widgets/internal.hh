#pragma once

// Helpers shared by the widget files. Not part of the public API.

#include <imgui.h>
#include <imgui_internal.h>

namespace ui::detail {

// Vertical position that centres a line of `size` text inside [y0, y1].
float centerY(ImFont* font, float size, float y0, float y1);

// An ImGui InputText drawn over a custom field: `font` at `size`, no frame or
// border of its own, padY down so its text sits where the static text does.
// popBareInputStyle() takes it off again.
void pushBareInputStyle(ImFont* font, float size, float padY);
void popBareInputStyle();

void well(ImDrawList* dl, ImRect r, float hover);

// Tab (or Enter) landed on the item `gid` just drawn as Inputable: the
// field goes straight to typing, as ImGui's own inputs do.
bool keyboardActivated(ImGuiID gid);

void drawToggle(ImDrawList* dl, const char* id, ImRect r, bool on, float hover, bool mixed = false);

}  // namespace ui::detail
