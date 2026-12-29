#pragma once

// Helpers shared by the block editor's view files. Not part of the public API.

#include <imgui.h>
#include <imgui_internal.h>

#include <functional>
#include <string>
#include <string_view>

#include "editor/blocks_edit.hh"
#include "editor/blocks_view.hh"

namespace ui::blocks_detail {

using editor::blk::Path;
namespace blk = editor::blk;

constexpr float kPaletteW = 272;
constexpr float kColumnW = 320;  // the variables and the Lua
constexpr float kStatusH = 28;
constexpr float kDragStart = 4;  // pixels the pointer moves before a press is a drag
constexpr float kBlockRadius = 5;
const char* const kFieldId = "##blockfield";
const char* const kPickId = "blocks.pick";
const char* const kColourId = "blocks.colour";
const char* const kNoLights = "No runtime lights";
const char* const kNoEmitters = "No particle emitters";
const char* const kNoTriggers = "No triggers";
const char* const kNoEvents = "No Timeline events";

struct DrawOpts {
    Path selected;
    Path hovered;                // the block under the pointer
    Path hoveredField;           // whose field is under it
    bool hoveredPlayer = false;  // its player's well, not its field
    bool names = false;
    // A field value the script or the scene does not have: drawn in the warning colour.
    std::function<bool(std::string_view op, const std::string& value)> unknown;
};

struct PaletteItem {
    std::string name;  // blocks.palette.<name>: the op, or var.<variable>
    std::string_view category;
};
// Starting values by kind: Number, True-false, Text.
extern const char* const kKinds[3];

ImRect screen(const blk::Rect& r, ImVec2 o);
ImU32 categoryColor(std::string_view c);
void drawLayout(ImDrawList* dl, const blk::Layout& l, ImVec2 o, const DrawOpts& d);
Path dragOwner(const splash::BlockScript& s, Path p);
std::string helpLabel(const splash::BlockSpec& s);
int numberFilter(ImGuiInputTextCallbackData* d);
int valueKind(const std::string& v);
std::string lower(std::string_view s);

}  // namespace ui::blocks_detail
