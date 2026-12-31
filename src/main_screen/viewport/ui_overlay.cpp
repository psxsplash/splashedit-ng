#include "main_screen/viewport/ui_overlay.hh"

#include <imgui_impl_opengl3.h>

#include <algorithm>
#include <cstring>

#include "editor/strings_edit.hh"
#include "editor/ui_canvas/view_internal.hh"
#include "gl.h"
#include "ui/texture_image.h"

namespace mainscreen {

namespace uic = editor::uic;
using splash::UICanvas;
using splash::UIElement;

namespace {

void upload(unsigned& tex, uic::Screen s, const std::vector<uint32_t>& px) {
    std::vector<uint8_t> bytes(px.size() * 4);
    std::memcpy(bytes.data(), px.data(), bytes.size());
    ui::uploadNearest(tex, s.w, s.h, bytes);
}

// The blend state for a layer's premultiplied texture, alpha left as it is.
void layerBlend(const ImDrawList*, const ImDrawCmd* cmd) {
    const auto blend = splash::UIBlend(reinterpret_cast<uintptr_t>(cmd->UserCallbackData));
    gl::glBlendEquationSeparate_(blend == splash::UIBlend::Subtract ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD,
                                 GL_FUNC_ADD);
    gl::glBlendFuncSeparate_(GL_ONE, blend == splash::UIBlend::Half ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE, GL_ZERO,
                             GL_ONE);
}

}  // namespace

void UiOverlay::rebuild(const editor::Document& doc) {
    editor::StringsDoc& strs = editor::projectStrings();
    strs.sync(doc.projectRoot());
    if (m_top && doc.revision() == m_revision && doc.loadId() == m_load && doc.assetsId() == m_assetsId &&
        strs.revision() == m_strings)
        return;
    m_revision = doc.revision();
    m_load = doc.loadId();
    m_assetsId = doc.assetsId();
    m_strings = strs.revision();
    m_assets.refresh(doc.projectRoot(), doc.assetsId());

    const splash::Scene& scene = doc.scene();
    m_screen = uic::screenOf(splash::vramForScene(splash::VramSettings{}, scene.settings.videoMode));
    // What the console shows at start: the loading canvas is gone by then.
    std::vector<bool> show;
    for (const UICanvas& c : scene.canvases)
        show.push_back(c.visible && (scene.settings.loadingCanvas.empty() || c.name != scene.settings.loadingCanvas));
    // Keyed texts show the preview language, as on the UI tab.
    const bool keyed = !strs.table().languages.empty() &&
                       std::any_of(scene.canvases.begin(), scene.canvases.end(), [](const UICanvas& c) {
                           return std::any_of(c.elements.begin(), c.elements.end(),
                                              [](const UIElement& e) { return !e.textKey.empty(); });
                       });
    std::vector<uic::BlendLayer> layers;
    int tiles = -1;  // asked for, so the tilemap is drawn
    const std::vector<uint32_t> top =
        keyed ? uic::render(editor::previewScene(scene, strs.table(), strs.previewLanguage()), show, m_screen, m_assets,
                            0, nullptr, &tiles, nullptr, &layers)
              : uic::render(scene, show, m_screen, m_assets, 0, nullptr, &tiles, nullptr, &layers);
    upload(m_top, m_screen, top);
    if (m_layers.size() < layers.size()) m_layers.resize(layers.size());
    for (size_t i = 0; i < m_layers.size(); i++) {
        Layer& l = m_layers[i];
        l.used = i < layers.size() && !layers[i].px.empty();
        if (!l.used) continue;
        l.blend = layers[i].blend;
        upload(l.tex, m_screen, layers[i].px);
    }
}

void UiOverlay::draw(ImDrawList* dl, const editor::Document& doc, ImRect frame) {
    rebuild(doc);
    bool blended = false;
    for (const Layer& l : m_layers) {
        if (!l.used) continue;
        dl->AddCallback(layerBlend, reinterpret_cast<void*>(uintptr_t(l.blend)));
        ui::addTextureImage(dl, (ImTextureID)(intptr_t)l.tex, frame.Min, frame.Max);
        blended = true;
    }
    if (blended) dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
    ui::addTextureImage(dl, (ImTextureID)(intptr_t)m_top, frame.Min, frame.Max);
}

void UiOverlay::backdrop(ImDrawList* dl, const editor::Document& doc, ImRect frame) {
    rebuild(doc);
    const uic::Screen s = m_screen;
    if (!m_checker || s.w != m_checkerScreen.w || s.h != m_checkerScreen.h) {
        m_checkerScreen = s;
        upload(m_checker, s, ui::canvas_detail::checkerboard(s));
    }
    ui::addTextureImage(dl, (ImTextureID)(intptr_t)m_checker, frame.Min, frame.Max);
}

}  // namespace mainscreen
