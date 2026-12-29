#pragma once

// Helpers shared by the CanvasView files. Not part of the public API.

#include <SDL3/SDL_stdinc.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <array>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "editor/document.hh"
#include "editor/ui_canvas.hh"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui::canvas_detail {

using namespace theme;
namespace uic = editor::uic;
using splash::UIElement;
using splash::UIElementType;

constexpr ImU32 kGuide = rgb(0xff4fd8);

// The checkerboard under the screen: cells of kChecker screen pixels, the top
// left one light.
constexpr int kChecker = 8;
constexpr ImU32 kCheckerDark = rgb(0x0c0d10), kCheckerLight = rgb(0x16181d);

// A triangle's round handles: their radius, how far inside the point they sit and
// the least size of a rect that has them; a smaller one is left to moving it.
constexpr float kPointKnob = 7, kPointInset = 14, kPointRoom = 40;

constexpr const char* kDragKey = "uicanvas-drag";

// The texture file dialog answers on its own thread; draw() applies it.
extern std::mutex g_texMutex;
extern std::string g_texPicked;
extern int g_texCanvas, g_texElement;

inline const UIElementType kTypes[] = {UIElementType::Box,      UIElementType::Text, UIElementType::Image,
                                       UIElementType::Progress, UIElementType::Line, UIElementType::Triangle};

struct AnchorPreset {
    const char* label;
    float minX, minY, maxX, maxY;
};
inline const AnchorPreset kAnchors[] = {
    {"Top left", 0, 0, 0, 0},
    {"Top", 0.5f, 0, 0.5f, 0},
    {"Top right", 1, 0, 1, 0},
    {"Left", 0, 0.5f, 0, 0.5f},
    {"Centre", 0.5f, 0.5f, 0.5f, 0.5f},
    {"Right", 1, 0.5f, 1, 0.5f},
    {"Bottom left", 0, 1, 0, 1},
    {"Bottom", 0.5f, 1, 0.5f, 1},
    {"Bottom right", 1, 1, 1, 1},
    {"Stretch across, top", 0, 0, 1, 0},
    {"Stretch across, bottom", 0, 1, 1, 1},
    {"Stretch down, left", 0, 0, 0, 1},
    {"Stretch down, right", 1, 0, 1, 1},
    {"Stretch over the screen", 0, 0, 1, 1},
};

// Inspector layout shared by the element and canvas inspectors.
struct Rows {
    ImDrawList* dl;
    float x0, x1, y;
    float lw = 92, rowH = 32;
    ImRect row(const char* id, const char* label, const char* tip) {
        ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + rowH));
        y += rowH;
        return property(id, rr, lw, label, tip);
    }
    bool sectionHead(const char* id, const char* ic, ImU32 col, const char* title) {
        const bool open = section(id, ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), ic, col, title, true, true, false);
        y += 34 + space::xs;
        return open;
    }
    void gap() { y += space::md; }
};

// What a text field commits: the typed text, applied to what the edit began on.
using Commit = std::function<void(const std::string&)>;

std::vector<uint32_t> checkerboard(uic::Screen s);
void SDLCALL onTexturePicked(void*, const char* const* files, int);
float centerY(ImFont* font, float size, float y0, float y1);
const char* typeIcon(UIElementType t);
ImU32 typeColor(UIElementType t);
void pushMenuStyle();
void popMenuStyle();
bool menuItem(const char* ic, ImU32 icol, const char* label, const char* meta = nullptr, bool enabled = true);
editor::Document::UiSelection validSelection(const editor::Document& doc);
std::string anchorLabel(const UIElement& e);
bool pickField(const char* id, ImRect r, const char* ic, ImU32 icol, const char* value);
float problem(ImDrawList* dl, const char* id, ImVec2 pos, float width, const uic::Problem& p, bool* fixed);
float stepZoom(float scale, int dir);
bool textField(const char* id, ImRect field, const std::string& value, const char* placeholder, const Commit& commit);
Commit forElement(editor::Document& doc, int c, int e,
                  std::function<void(editor::Document&, const std::string&)> apply);
bool colourRow(editor::Document& doc, Rows& rows, const char* id, const char* label, const char* tip,
               std::array<float, 3> value, const std::function<void(UIElement&, const std::array<float, 3>&)>& set,
               int c, const std::vector<int>& idx, bool mixed = false);
void alignRow(Rows& rows, editor::Document& doc, int c, const std::vector<int>& idx,
              std::optional<splash::UITextAlign> align);
void blendRow(Rows& rows, editor::Document& doc, int c, const std::vector<int>& idx, bool can, splash::UIBlend blend,
              bool mixed = false);

}  // namespace ui::canvas_detail
