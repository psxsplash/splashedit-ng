#pragma once

// The confirm prompts the script tabs and the asset browser open (Save
// changes?, Convert to Lua?, Delete?): their frame and their wrapped body.
// Not part of the public API.

#include <imgui.h>

#include <string>

#include "ui/theme.h"

namespace ui {

// Opens the centred modal prompt `id`, `w` wide (no title bar, not movable),
// raised and card-rounded with a strong border. True while it is open.
bool beginPromptModal(const char* id, float w);

// `body` wrapped at `inner` from x, a label line every 18 px; y moves past it.
void promptBody(ImDrawList* dl, theme::Fonts& f, float x, float& y, float inner, const std::string& body);

}  // namespace ui
