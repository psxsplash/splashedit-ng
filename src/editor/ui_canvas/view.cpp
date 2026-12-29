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

bool CanvasView::reportLayout = false;

CanvasView::CanvasView() = default;
CanvasView::~CanvasView() {
    if (m_tex) glDeleteTextures(1, &m_tex);
    if (m_sheetTex) glDeleteTextures(1, &m_sheetTex);
    for (FontSample& s : m_samples)
        if (s.tex) glDeleteTextures(1, &s.tex);
}

// ---- The tab

void CanvasView::draw(ImDrawList* dl, ImRect r, editor::Document& doc) {
    m_screen = uic::screenOf(doc.scene(), doc.uiSelection().canvas);
    // A texture picked for an image element: adopted into the project, then set.
    {
        std::string picked;
        int pc = -1, pe = -1;
        {
            std::lock_guard<std::mutex> lock(g_texMutex);
            picked.swap(g_texPicked);
            pc = g_texCanvas, pe = g_texElement;
        }
        if (!picked.empty()) {
            editor::AdoptedAsset a = editor::adoptAsset(
                doc.projectRoot(), std::filesystem::path(std::u8string(picked.begin(), picked.end())), "textures");
            if (!a.path.empty()) {
                uic::editElement(doc, pc, pe, [&](UIElement& el) { el.texture = a.path; });
                if (a.copied) doc.refreshAssets({a.path});
            }
        }
    }
    m_assets.refresh(doc.projectRoot(), doc.assetsId());
    const editor::Document::UiSelection sel = validSelection(doc);
    if (!(sel == doc.uiSelection())) doc.selectUi(sel);
    // The list gives up width on a narrow tab so the canvas keeps some.
    const float listW = std::clamp(std::floor(r.GetWidth() * 0.4f), 200.0f, 264.0f);
    ImRect left(r.Min, ImVec2(std::min(r.Max.x, r.Min.x + listW), r.Max.y));
    ImRect right(ImVec2(left.Max.x + size::gutter, r.Min.y), r.Max);
    ImGui::PushID("uicanvasview");
    list(dl, left, doc);
    canvas(dl, right, doc);
    if (takeKeys) keys(doc);
    elementMenu(doc);
    ImGui::PopID();
}

void CanvasView::list(ImDrawList* dl, ImRect r, editor::Document& doc) {
    Fonts& f = fonts();
    dl->AddRectFilled(r.Min, r.Max, color::panel, radius::window);
    const auto& cvs = doc.scene().canvases;
    const editor::Document::UiSelection sel = doc.uiSelection();
    const float x0 = r.Min.x + space::sm, x1 = r.Max.x - space::sm;
    float y = r.Min.y + space::sm;

    // Canvas picker and its eye.
    ImRect pick(ImVec2(x0, y), ImVec2(x1 - 30, y + size::field));
    ImRect eye(ImVec2(x1 - 26, y), ImVec2(x1, y + size::field));
    const UICanvas* cv = sel.canvas >= 0 ? &cvs[size_t(sel.canvas)] : nullptr;
    std::string shown = cv ? cv->name + (cv->name.empty() ? "(unnamed canvas)" : "") : std::string("No canvas");
    nameRect("ui.canvas", pick);  // scripted tests: --click @ui.canvas, then @ui.canvas/<name>
    if (pickField("canvaspick", pick, icon::layoutTemplate, rgb(0x5ccfe0), shown.c_str()))
        ImGui::OpenPopup("##canvasmenu");
    tooltip("The canvas being edited. A scene can have up to 24; higher sort orders draw in front.");
    if (cv) {
        if (iconButton("canvaseye", eye, cv->visible ? icon::eye : icon::eyeOff, !cv->visible,
                       cv->visible ? "Shown when the scene starts: click to start hidden (UI.SetCanvasVisible shows it)"
                                   : "Hidden when the scene starts: click to show it from the start"))
            uic::editCanvas(doc, sel.canvas, [](UICanvas& c) { c.visible = !c.visible; });
    }
    ImGui::SetNextWindowPos(ImVec2(pick.Min.x, pick.Max.y + space::xs));
    pushMenuStyle();
    if (ImGui::BeginPopup("##canvasmenu")) {
        for (int i = 0; i < int(cvs.size()); i++) {
            ImGui::PushID(i);
            std::string meta =
                std::to_string(cvs[size_t(i)].elements.size()) + " el" + (cvs[size_t(i)].visible ? "" : ", hidden");
            if (!cvs[size_t(i)].name.empty() && cvs[size_t(i)].name == doc.scene().settings.loadingCanvas)
                meta += ", loading screen";
            const bool picked = menuItem(i == sel.canvas ? icon::chevronRight : icon::layoutTemplate, rgb(0x5ccfe0),
                                         cvs[size_t(i)].name.c_str(), meta.c_str());
            nameRect("ui.canvas/" + cvs[size_t(i)].name, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
            if (picked) doc.selectUi({i, -1});
            ImGui::PopID();
        }
        if (!cvs.empty()) ImGui::Separator();
        if (menuItem(icon::plus, color::textDim, "New canvas", nullptr, cvs.size() < size_t(uic::kMaxCanvases)))
            uic::addCanvas(doc);
        if (menuItem(icon::trash, color::bad, "Delete this canvas", nullptr, cv != nullptr))
            uic::deleteCanvas(doc, sel.canvas);
        ImGui::EndPopup();
    }
    popMenuStyle();
    y += size::field + space::sm;

    if (!cv) {
        const char* msg =
            "This scene has no UI canvas yet. A canvas holds the HUD, menus and prompts drawn over the game.";
        dl->AddText(f.regular, type::label, ImVec2(x0, y + space::sm), color::textDim, msg, nullptr, x1 - x0);
        y += f.regular->CalcTextSizeA(type::label, FLT_MAX, x1 - x0, msg).y + space::lg;
        if (button("newcanvas", ImVec2(x0, y), icon::plus, "New canvas", ButtonKind::Primary)) uic::addCanvas(doc);
        return;
    }
    const int c = sel.canvas;
    const int n = int(cv->elements.size());

    // Toolbar.
    const float bs = size::field;
    float bx = x0;
    auto tool = [&](const char* id, const char* ic, const char* tip, bool enabled, ImU32 col = color::textDim) {
        nameRect(std::string("ui.") + id,
                 ImRect(ImVec2(bx, y), ImVec2(bx + bs, y + bs)));  // scripted tests: ui.addel, ...
        bool hit = iconButton(id, ImRect(ImVec2(bx, y), ImVec2(bx + bs, y + bs)), ic, false, tip, col, enabled);
        bx += bs + space::xs;
        return hit;
    };
    const ImVec2 addPos(bx, y + bs + space::xs);
    if (tool("addel", icon::plus, "Add an element", true, color::accent)) ImGui::OpenPopup("##addmenu");
    if (tool("dupel", icon::copy, "Duplicate (Ctrl+D)", sel.element >= 0)) uic::duplicateElement(doc, c, sel.element);
    if (tool("delel", icon::trash, "Delete (Del)", sel.element >= 0)) uic::deleteElement(doc, c, sel.element);
    bx += space::sm;
    if (tool("upel", icon::arrowUp, "Move up: drawn further back (Ctrl+[)", sel.element > 0))
        uic::moveElement(doc, c, sel.element, sel.element - 1);
    if (tool("downel", icon::arrowDown, "Move down: drawn further in front (Ctrl+])",
             sel.element >= 0 && sel.element + 1 < n))
        uic::moveElement(doc, c, sel.element, sel.element + 1);
    ImGui::SetNextWindowPos(addPos);
    pushMenuStyle();
    if (ImGui::BeginPopup("##addmenu")) {
        for (UIElementType t : kTypes) {
            const bool picked = menuItem(typeIcon(t), typeColor(t), uic::typeName(t));
            nameRect(std::string("ui.addel/") + uic::typeName(t),
                     ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
            if (picked) uic::addElement(doc, c, t, m_screen);
        }
        ImGui::EndPopup();
    }
    popMenuStyle();
    y += bs + space::sm;
    text(dl, ImVec2(x0 + space::xs, y), f.regular, type::caption, color::textFaint, "Lower rows draw in front");
    y += 18;

    // Rows, scrolled; the budget under them.
    const float rowH = size::row;
    const float footH = 28;
    ImRect area(ImVec2(r.Min.x, y), ImVec2(r.Max.x, r.Max.y - footH));
    const float content = n * rowH;
    if (area.Contains(ImGui::GetIO().MousePos) && ImGui::GetIO().MouseWheel != 0)
        m_listScroll -= ImGui::GetIO().MouseWheel * rowH * 3;
    m_listScroll = std::clamp(m_listScroll, 0.0f, std::max(0.0f, content - area.GetHeight()));
    const float top = area.Min.y - m_listScroll;
    if (doc.revision() != m_warnRev || doc.loadId() != m_warnLoad || int(m_rowWarn.size()) != n) {
        m_rowWarn.assign(size_t(n), false);
        for (int i = 0; i < n; i++) m_rowWarn[size_t(i)] = !uic::elementProblems(doc, c, i, m_screen).empty();
        m_warnRev = doc.revision();
        m_warnLoad = doc.loadId();
    }
    ImGui::PushClipRect(area.Min, area.Max, true);
    int clickedRow = -1, eyeRow = -1, rightRow = -2;
    const std::vector<int> picked = uic::selectedElements(doc);
    auto isPicked = [&](int i) { return std::binary_search(picked.begin(), picked.end(), i); };
    for (int i = 0; i < n; i++) {
        ImRect rr(ImVec2(x0 - space::xs, top + i * rowH), ImVec2(x1 + space::xs, top + (i + 1) * rowH));
        if (rr.Max.y < area.Min.y || rr.Min.y > area.Max.y) continue;
        const UIElement& e = cv->elements[size_t(i)];
        TreeRow row;
        row.icon = typeIcon(e.type);
        row.iconColor = e.unknown.empty() ? typeColor(e.type) : color::textFaint;
        row.label = e.name.empty() ? "(unnamed)" : e.name.c_str();
        row.meta = e.unknown.empty() ? nullptr : "unknown type";
        row.selected = isPicked(i);
        row.warning = m_rowWarn[size_t(i)];
        row.hidden = !e.visible;
        ImGui::PushID(i);
        bool eyeHit = false;
        Hit h = treeRow("row", rr, row, &eyeHit);
        if (m_renaming && i == sel.element && picked.size() == 1) {
            // F2: the name becomes a text field.
            if (m_renameStart) {
                beginTextEdit("uirename", e.name);
                m_renameStart = false;
            }
            const float lx = rr.Min.x + space::xs + 16 + 22;
            ImRect field(ImVec2(lx - space::xs - 2, rr.Min.y + 2), ImVec2(rr.Max.x - 2, rr.Max.y - 2));
            std::string typed;
            TextEdit res = textEdit("uirename", field, fonts().medium, type::body, lx, field.Max.x - space::xs, &typed);
            if (res == TextEdit::Commit && !typed.empty() && typed != e.name)
                uic::editElement(doc, c, i, [&](UIElement& el) { el.name = typed; });
            if (res != TextEdit::Editing) m_renaming = false;
            eyeHit = false;
        }
        ImGui::PopID();
        if (eyeHit)
            eyeRow = i;
        else if (h.clicked && !m_rowDragging)
            clickedRow = i;
        if (h.hovered && !m_rowDragging && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) rightRow = i;
        if (h.held && !m_rowDragging && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 5)) {
            m_rowDrag = i;
            m_rowDragging = true;
        }
    }
    // Where a dragged row would go: the gap nearest the pointer.
    int gap = -1;
    if (m_rowDragging && m_rowDrag >= 0 && m_rowDrag < n) {
        gap = std::clamp(int(std::floor((ImGui::GetIO().MousePos.y - top) / rowH + 0.5f)), 0, n);
        const float gy = top + gap * rowH;
        dl->AddLine(ImVec2(x0, gy), ImVec2(x1, gy), color::accent, 2.0f);
        dl->AddCircleFilled(ImVec2(x0, gy), 3.5f, color::accent);
    }
    ImGui::PopClipRect();
    if (eyeRow >= 0) uic::editElement(doc, c, eyeRow, [](UIElement& e) { e.visible = !e.visible; });
    if (clickedRow >= 0) {
        ImGuiIO& io = ImGui::GetIO();
        m_renaming = false;
        if (io.KeyShift && m_anchor >= 0 && m_anchor < n) {
            // A range from the row last clicked plain or with Ctrl.
            std::vector<int> range;
            for (int i = std::min(m_anchor, clickedRow); i <= std::max(m_anchor, clickedRow); i++) range.push_back(i);
            select(doc, c, range, clickedRow);
        } else if (io.KeyCtrl) {
            std::vector<int> v = picked;
            const bool was = isPicked(clickedRow);
            if (was)
                v.erase(std::find(v.begin(), v.end(), clickedRow));
            else
                v.push_back(clickedRow);
            select(doc, c, v, was ? -1 : clickedRow);
            m_anchor = clickedRow;
        } else {
            select(doc, c, {clickedRow}, clickedRow);
            m_anchor = clickedRow;
        }
    }
    // Right click: on a row selects it, below the rows selects none; then the element menu.
    if (rightRow == -2 && !m_rowDragging && ImGui::IsMouseHoveringRect(area.Min, area.Max) &&
        !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
        rightRow = -1;
    if (rightRow >= -1) {
        if (rightRow < 0 || !isPicked(rightRow))
            select(doc, c, rightRow < 0 ? std::vector<int>{} : std::vector<int>{rightRow}, rightRow);
        m_menuAtCanvas = false;
        ImGui::OpenPopup("##elmenu");
    }
    if (m_rowDragging && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (gap >= 0) {
            const int to = gap > m_rowDrag ? gap - 1 : gap;
            if (to != m_rowDrag)
                uic::moveElement(doc, c, m_rowDrag, to);
            else
                select(doc, c, {m_rowDrag}, m_rowDrag);
        }
        m_rowDragging = false;
        m_rowDrag = -1;
    }
    if (n == 0)
        dl->AddText(f.regular, type::label, ImVec2(x0 + space::xs, area.Min.y + space::sm), color::textFaint,
                    "No elements. Add one with +.");

    int total = 0;
    for (const UICanvas& x : cvs) total += int(x.elements.size());
    char foot[96];
    std::snprintf(foot, sizeof foot, "%d in this canvas, %d of %d in the scene", n, total, uic::kMaxElements);
    text(dl, ImVec2(x0 + space::xs, r.Max.y - footH + 6), f.regular, type::caption,
         total > uic::kMaxElements ? color::bad : color::textFaint, foot);

    char lay[96];
    std::snprintf(lay, sizeof lay, "list %.0f,%.0f row %.0f eye %.0f,%.0f", x0 - space::xs, area.Min.y, rowH,
                  eye.GetCenter().x, eye.GetCenter().y);
    m_listLayout = lay;
}

void CanvasView::upload(const editor::Document& doc, const std::vector<bool>& show) {
    // Keyed texts show the preview language (projectStrings().previewLanguage()).
    editor::StringsDoc& strs = editor::projectStrings();
    strs.sync(doc.projectRoot());
    if (m_tex && doc.revision() == m_texRev && doc.loadId() == m_texLoad && doc.assetsId() == m_texAssets &&
        show == m_texShow && strs.revision() == m_texStrings)
        return;
    m_texStrings = strs.revision();
    std::vector<uint8_t> covered;
    int tiles = -1;
    const bool anyKeyed = !strs.table().languages.empty() &&
                          std::any_of(doc.scene().canvases.begin(), doc.scene().canvases.end(), [](const UICanvas& cv) {
                              return std::any_of(cv.elements.begin(), cv.elements.end(),
                                                 [](const UIElement& e) { return !e.textKey.empty(); });
                          });
    // Blended elements mix with the checkerboard the texture is drawn over,
    // pixel for pixel, so the preview shows what the blend does.
    const std::vector<uint32_t> under = checkerboard(m_screen);
    std::vector<uint32_t> px =
        anyKeyed ? uic::render(editor::previewScene(doc.scene(), strs.table(), strs.previewLanguage()), show, m_screen,
                               m_assets, 0, &covered, &tiles, &under)
                 : uic::render(doc.scene(), show, m_screen, m_assets, 0, &covered, &tiles, &under);
    if (namedRectsOn()) {
        // Scripted runs: the tilemap layer under the canvases, each time it is built.
        std::printf("ui: tilemap layer %s\n", tiles < 0 ? "none" : ("tiles " + std::to_string(tiles)).c_str());
        std::fflush(stdout);
    }
    if (!m_tex) glGenTextures(1, &m_tex);
    glBindTexture(GL_TEXTURE_2D, m_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m_screen.w, m_screen.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    m_texRev = doc.revision();
    m_texLoad = doc.loadId();
    m_texAssets = doc.assetsId();
    m_texShow = show;
}

// The transform from the zoom and pan. Fit: the largest whole scale that
// fits, centred; below 1, the fraction that fits (not under 25%). Otherwise the zoom, panned, kept so some of the
// screen stays in view. The origin is always on a whole pixel, so whole scales draw the texture pixel for pixel.
void CanvasView::layoutCanvas() {
    const uic::Screen s = m_screen;
    if (m_zoom <= 0) m_pan = ImVec2(0, 0);
    m_scale = m_zoom > 0 ? m_zoom : m_fit;
    const ImVec2 size(s.w * m_scale, s.h * m_scale);
    const ImVec2 centred(std::floor(m_area.GetCenter().x - size.x * 0.5f),
                         std::floor(m_area.GetCenter().y - size.y * 0.5f));
    const float keep = 48;
    const float hx = std::floor(m_area.Max.x - keep - centred.x), hy = std::floor(m_area.Max.y - keep - centred.y);
    m_pan.x = std::clamp(m_pan.x, std::min(hx, std::floor(m_area.Min.x + keep - size.x - centred.x)), hx);
    m_pan.y = std::clamp(m_pan.y, std::min(hy, std::floor(m_area.Min.y + keep - size.y - centred.y)), hy);
    m_origin = centred + m_pan;
}

void CanvasView::zoomAt(float scale, ImVec2 at) {
    scale = std::clamp(scale, 0.25f, 32.0f);
    const ImVec2 cp = toCanvas(at);
    const uic::Screen s = m_screen;
    const ImVec2 size(s.w * scale, s.h * scale);
    const ImVec2 centred(std::floor(m_area.GetCenter().x - size.x * 0.5f),
                         std::floor(m_area.GetCenter().y - size.y * 0.5f));
    m_zoom = scale;
    m_pan = ImVec2(std::round(at.x - cp.x * scale - centred.x), std::round(at.y - cp.y * scale - centred.y));
    layoutCanvas();
}

}  // namespace ui
