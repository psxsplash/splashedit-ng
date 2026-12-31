// The canvases shown at start, drawn over the Scene view's picture (#555).
#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <cstdint>
#include <vector>

#include "editor/document.hh"
#include "editor/ui_canvas.hh"

namespace mainscreen {

// View only: the textures of the last scene drawn, rebuilt when it changes.
// Blended elements mix with whatever is already in the frame buffer under
// them, through the GPU's blend state, so nothing is read back.
class UiOverlay {
  public:
    // Draws into `frame`, the game's screen in the view.
    void draw(ImDrawList* dl, const editor::Document& doc, ImRect frame);
    // The UI tab's checkerboard in `frame`, for the UI shown alone.
    void backdrop(ImDrawList* dl, const editor::Document& doc, ImRect frame);

  private:
    struct Layer {
        splash::UIBlend blend = splash::UIBlend::Opaque;
        unsigned tex = 0;
        bool used = false;
    };
    void rebuild(const editor::Document& doc);

    editor::uic::Assets m_assets;
    std::vector<Layer> m_layers;  // blends over the view, bottom first
    unsigned m_top = 0;           // everything else, over them
    unsigned m_checker = 0;
    editor::uic::Screen m_screen, m_checkerScreen{0, 0};
    unsigned m_revision = 0, m_load = 0, m_assetsId = 0, m_strings = 0;
};

}  // namespace mainscreen
