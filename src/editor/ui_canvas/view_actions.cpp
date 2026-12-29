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
#include <utility>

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

// ---- Element commands

bool CanvasView::hasElement(const editor::Document& doc) const { return !uic::selectedElements(doc).empty(); }

void CanvasView::notice(std::string msg, bool bad) {
    if (reportLayout) {
        std::printf("uicanvas: notice %s\n", msg.c_str());
        std::fflush(stdout);
    }
    m_notice = std::move(msg);
    m_noticeBad = bad;
    m_noticeUntil = ImGui::GetTime() + (bad ? 5 : 2.5);
}

namespace {
// "Box" for one element, "3 elements" for more.
std::string describe(const editor::Document& doc, int c, const std::vector<int>& idx) {
    if (idx.size() == 1) return doc.scene().canvases[size_t(c)].elements[size_t(idx[0])].name;
    return std::to_string(idx.size()) + " elements";
}
}  // namespace

bool CanvasView::canRename(const editor::Document& doc) const { return uic::selectedElements(doc).size() == 1; }

void CanvasView::rename(editor::Document& doc) {
    const std::vector<int> sels = uic::selectedElements(doc);
    if (sels.size() != 1) return;
    m_renaming = true;
    m_renameStart = true;
}

void CanvasView::copy(editor::Document& doc) {
    const std::vector<int> sels = uic::selectedElements(doc);
    if (sels.empty()) return;
    const int c = doc.uiSelection().canvas;
    const std::string text = uic::copyElementsText(doc, c, sels);
    if (!SDL_SetClipboardText(text.c_str())) return notice(std::string("Cannot copy: ") + SDL_GetError(), true);
    notice("Copied " + describe(doc, c, sels), false);
}

void CanvasView::cut(editor::Document& doc) {
    const std::vector<int> sels = uic::selectedElements(doc);
    if (sels.empty()) return;
    const int c = doc.uiSelection().canvas;
    const std::string text = uic::copyElementsText(doc, c, sels);
    // Only removed once the clipboard holds it, so a failed copy loses nothing.
    if (!SDL_SetClipboardText(text.c_str())) return notice(std::string("Cannot cut: ") + SDL_GetError(), true);
    notice("Cut " + describe(doc, c, sels), false);
    uic::deleteElements(doc, c, sels);
}

bool CanvasView::pointerOnCanvas(std::array<int, 2>* at) const {
    if (m_scale <= 0 || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) return false;
    if (!ImGui::IsMouseHoveringRect(m_area.Min, m_area.Max)) return false;
    const ImVec2 c = toCanvas(ImGui::GetIO().MousePos);
    *at = {int(std::floor(c.x)), int(std::floor(c.y))};
    return true;
}

void CanvasView::paste(editor::Document& doc, bool atPointer, const std::array<int, 2>* forced) {
    const editor::Document::UiSelection sel = doc.uiSelection();
    if (sel.canvas < 0) return;
    char* raw = SDL_GetClipboardText();
    const std::string text = raw ? raw : "";
    SDL_free(raw);
    const std::vector<int> sels = uic::selectedElements(doc);
    const int after = sels.empty() ? -1 : sels.back();
    // At the pointer when it is over the canvas, snapped the way a drag is; else offset from the originals.
    std::array<int, 2> pos{};
    bool placed = forced != nullptr;
    if (forced)
        pos = *forced;
    else if (atPointer)
        placed = pointerOnCanvas(&pos);
    if (placed && m_snap) {
        if (const std::optional<uic::Rect> b = uic::clipboardBounds(text, m_screen)) {
            const uic::Snapped sn =
                uic::snapMove(doc.scene().canvases[size_t(sel.canvas)], -1, uic::Rect{pos[0], pos[1], b->w, b->h},
                              m_screen, std::max(1, int(std::lround(6.0f / m_scale))));
            pos = {sn.rect.x, sn.rect.y};
        }
    }
    const int r = uic::pasteElements(doc, sel.canvas, after, text, m_screen, placed ? &pos : nullptr);
    if (r == -2) {
        status = "Cannot paste: a canvas holds at most " + std::to_string(uic::kMaxCanvasElements) + " UI elements";
        statusBad = true;
        notice(status, true);
    } else if (r < 0) {
        notice(text.find("splashedit-objects") != std::string::npos
                   ? "The clipboard holds scene objects: paste them on the Scene tab"
                   : "The clipboard holds no UI elements",
               true);
    }
}

void CanvasView::duplicate(editor::Document& doc) {
    const std::vector<int> sels = uic::selectedElements(doc);
    if (sels.empty()) return;
    if (uic::duplicateElements(doc, doc.uiSelection().canvas, sels) == -2) {
        status = "Cannot duplicate: a canvas holds at most " + std::to_string(uic::kMaxCanvasElements) + " UI elements";
        statusBad = true;
        notice(status, true);
    }
}

void CanvasView::remove(editor::Document& doc) {
    const std::vector<int> sels = uic::selectedElements(doc);
    if (!sels.empty()) uic::deleteElements(doc, doc.uiSelection().canvas, sels);
}

void CanvasView::select(editor::Document& doc, int c, const std::vector<int>& idx, int primary) {
    doc.selectUi(uic::selectionOf(c, idx, primary));
}

// The right-click menu of the canvas and the element list.
void CanvasView::elementMenu(editor::Document& doc) {
    pushMenuStyle();
    if (ImGui::BeginPopup("##elmenu")) {
        const editor::Document::UiSelection sel = doc.uiSelection();
        const bool has = uic::selectedElements(doc).size() == 1;  // the order commands act on one
        const bool any = hasElement(doc);
        const int n = sel.canvas >= 0 ? int(doc.scene().canvases[size_t(sel.canvas)].elements.size()) : 0;
        bool canPaste = false;
        if (sel.canvas >= 0 && SDL_HasClipboardText()) {
            char* raw = SDL_GetClipboardText();
            canPaste = raw && splash::readUIElementsText(raw).has_value();
            SDL_free(raw);
        }
        if (reportLayout) {
            // Scripted tests: where the first row is and how far apart rows are.
            char buf[96];
            const ImVec2 p = ImGui::GetCursorScreenPos();
            std::snprintf(buf, sizeof buf, "uicanvas: menu %.0f,%.0f step %.0f", p.x + 40, p.y + 11,
                          22 + ImGui::GetStyle().ItemSpacing.y);
            if (m_menuReported != buf) {
                m_menuReported = buf;
                std::printf("%s\n", buf);
                std::fflush(stdout);
            }
        }
        if (menuItem(icon::x, color::textDim, "Cut", "Ctrl+X", any)) cut(doc);
        if (menuItem(icon::copy, color::textDim, "Copy", "Ctrl+C", any)) copy(doc);
        if (menuItem(icon::plus, color::textDim, "Paste", "Ctrl+V", canPaste))
            paste(doc, false, m_menuAtCanvas ? &m_menuAt : nullptr);
        if (menuItem(icon::layers, color::textDim, "Duplicate", "Ctrl+D", any)) duplicate(doc);
        if (menuItem(icon::trash, color::bad, "Delete", "Del", any)) remove(doc);
        ImGui::Separator();
        if (menuItem(icon::arrowDown, color::textDim, "Bring forward", "Ctrl+]", has && sel.element + 1 < n))
            uic::moveElement(doc, sel.canvas, sel.element, sel.element + 1);
        if (menuItem(icon::arrowUp, color::textDim, "Send backward", "Ctrl+[", has && sel.element > 0))
            uic::moveElement(doc, sel.canvas, sel.element, sel.element - 1);
        ImGui::EndPopup();
    }
    popMenuStyle();
}

void CanvasView::keys(editor::Document& doc) {
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) return;
    const editor::Document::UiSelection sel = doc.uiSelection();
    if (sel.canvas < 0) return;
    const bool ctrl = io.KeyCtrl, shift = io.KeyShift;
    auto pressed = [](ImGuiKey k, bool repeat = true) { return ImGui::IsKeyPressed(k, repeat); };
    if (ctrl && !shift && pressed(ImGuiKey_V, false)) paste(doc);
    if (ctrl && !shift && pressed(ImGuiKey_0, false)) m_zoom = 0, m_pan = ImVec2(0, 0);
    if (ctrl && !shift && pressed(ImGuiKey_1, false)) m_zoom = 1, m_pan = ImVec2(0, 0);
    if (ctrl && (pressed(ImGuiKey_Equal) || pressed(ImGuiKey_KeypadAdd)))
        zoomAt(stepZoom(m_scale, 1), m_area.GetCenter());
    if (ctrl && (pressed(ImGuiKey_Minus) || pressed(ImGuiKey_KeypadSubtract)))
        zoomAt(stepZoom(m_scale, -1), m_area.GetCenter());
    const std::vector<int> sels = uic::selectedElements(doc);
    if (sels.empty()) return;
    const int c = sel.canvas, e = sel.element;
    const int n = int(doc.scene().canvases[size_t(c)].elements.size());
    if (ctrl && !shift && pressed(ImGuiKey_C, false)) copy(doc);
    if (ctrl && !shift && pressed(ImGuiKey_X, false)) {
        cut(doc);
        return;
    }
    if (!ctrl && m_drag.element < 0) {
        const int step = shift ? 8 : 1;
        int dx = 0, dy = 0;
        if (pressed(ImGuiKey_LeftArrow)) dx -= step;
        if (pressed(ImGuiKey_RightArrow)) dx += step;
        if (pressed(ImGuiKey_UpArrow)) dy -= step;
        if (pressed(ImGuiKey_DownArrow)) dy += step;
        if (dx || dy)
            uic::editElements(doc, c, sels, [&](UIElement& el, size_t) {
                if (el.type == UIElementType::Line) {
                    el.from = {el.from[0] + dx, el.from[1] + dy};
                    el.to = {el.to[0] + dx, el.to[1] + dy};
                    return;
                }
                uic::Rect r = uic::layout(el, m_screen);
                r.x += dx;
                r.y += dy;
                uic::place(el, r, m_screen);
            });
        if (pressed(ImGuiKey_Delete, false)) remove(doc);
        if (pressed(ImGuiKey_Escape, false)) doc.selectUi({c, -1});
    }
    if (ctrl && !shift && pressed(ImGuiKey_D, false)) duplicate(doc);
    if (sels.size() != 1) return;
    if (ctrl && pressed(ImGuiKey_RightBracket, false)) uic::moveElement(doc, c, e, shift ? n - 1 : e + 1);
    if (ctrl && pressed(ImGuiKey_LeftBracket, false) && e > 0) uic::moveElement(doc, c, e, shift ? 0 : e - 1);
}

// ---- Inspector

void CanvasView::inspector(ImDrawList* dl, ImRect r, float y, editor::Document& doc) {
    // A press on the canvas has selected by now, and a field being typed in
    // commits on that same press: draw what it edits once more, so it does (#521).
    const editor::Document::UiSelection now = doc.uiSelection();
    const editor::Document::UiSelection shown = std::exchange(m_inspected, now);
    const bool committing = textEditOpen() && m_inspectedLoad == doc.loadId() && !(shown == now);
    m_inspectedLoad = doc.loadId();
    if (committing) doc.selectUi(shown);
    drawInspector(dl, r, y, doc);
    if (committing) doc.selectUi(now);
}

void CanvasView::drawInspector(ImDrawList* dl, ImRect r, float y, editor::Document& doc) {
    const editor::Document::UiSelection sel = validSelection(doc);
    if (reportLayout) {
        // Scripted tests: what the inspector shows when that changes.
        const size_t n = uic::selectedElements(doc).size();
        const std::string what =
            n > 1    ? std::to_string(n) + " elements"
            : n == 1 ? "element " + doc.scene().canvases[size_t(sel.canvas)].elements[size_t(sel.element)].name
                     : "canvas";
        if (m_inspReported != what) {
            m_inspReported = what;
            std::printf("uicanvas: inspector %s\n", what.c_str());
            std::fflush(stdout);
        }
    }
    textureField = {};
    fontFields.clear();
    ImGui::PushID("uicanvasinspector");
    ImGui::PushClipRect(ImVec2(r.Min.x, y), ImVec2(r.Max.x, r.Max.y - 1), true);
    // The ids inside are those of what is shown (#303): a field being edited
    // when the selection changes is another id from the same field of the
    // newly shown element, so its typed text cannot be committed there.
    if (sel.canvas >= 0 && uic::selectedElements(doc).size() > 1) {
        std::string ids = "multi." + std::to_string(sel.canvas);
        for (int i : uic::selectedElements(doc)) ids += "." + std::to_string(i);
        ImGui::PushID(ids.c_str());
        multiInspector(dl, r, y, doc);
        ImGui::PopID();
    } else if (sel.canvas >= 0 && sel.element >= 0) {
        ImGui::PushID(("element." + std::to_string(sel.canvas) + "." + std::to_string(sel.element)).c_str());
        elementInspector(dl, r, y, doc);
        ImGui::PopID();
    } else if (sel.canvas >= 0) {
        ImGui::PushID(("canvas." + std::to_string(sel.canvas)).c_str());
        canvasInspector(dl, r, y, doc);
        ImGui::PopID();
    } else {
        textCentered(dl, ImRect(ImVec2(r.Min.x, y), r.Max), fonts().regular, type::body, color::textFaint, "No canvas");
    }
    ImGui::PopClipRect();
    ImGui::PopID();
}

}  // namespace ui
