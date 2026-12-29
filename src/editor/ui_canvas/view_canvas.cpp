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

void CanvasView::canvas(ImDrawList* dl, ImRect r, editor::Document& doc) {
    Fonts& f = fonts();
    ImGuiIO& io = ImGui::GetIO();
    dl->AddRectFilled(r.Min, r.Max, color::chrome, radius::window);
    const editor::Document::UiSelection sel = doc.uiSelection();
    const auto& cvs = doc.scene().canvases;
    const uic::Screen s = m_screen;

    // Header: resolution, the zoom controls, the snap, safe area and borders switches, the hints.
    const float headH = size::panelHeader;
    ImRect head(r.Min, ImVec2(r.Max.x, r.Min.y + headH));
    ImRect area(ImVec2(r.Min.x, head.Max.y), r.Max);
    m_area = area;
    const float pad = area.GetWidth() < 400 ? space::sm : 24;
    float fit = std::min((area.GetWidth() - pad * 2) / s.w, (area.GetHeight() - pad * 2) / s.h);
    m_fit = fit >= 1 ? std::floor(fit) : std::max(fit, 0.25f);  // whole pixels when it fits
    layoutCanvas();

    // Right to left: the borders, safe area and snap switches, fit, zoom in, the zoom, zoom out. When
    // the header is narrow the gaps and the zoom label tighten, then the
    // hints, the resolution and last the zoom label give way; the buttons stay.
    char res[64];
    std::snprintf(res, sizeof res, "%d x %d", s.w, s.h);
    const float resW = measure(f.medium, type::label, res).x;
    const float bw = 26, by0 = head.Min.y + 5, by1 = head.Max.y - 5;
    const float fullW = 6 + bw + 2 + bw + 2 + bw + 12 + bw + 2 + bw + 2 + 50 + 2 + bw;  // 234
    const bool compact = head.Min.x + space::md + resW + space::sm + fullW > head.Max.x;
    const float snapGap = compact ? 6 : 12, pctW0 = compact ? 40 : 50;
    const float needPct = 6 + bw + 2 + bw + 2 + bw + snapGap + bw + 2 + bw + 2 + pctW0 + 2 + bw;
    const float pctW = head.Min.x + space::xs + needPct <= head.Max.x ? pctW0 : 0;
    float x = head.Max.x - 6;
    const ImRect bordersR(ImVec2(x - bw, by0), ImVec2(x, by1));
    x -= bw + 2;
    const ImRect safeR(ImVec2(x - bw, by0), ImVec2(x, by1));
    x -= bw + 2;
    const ImRect snapR(ImVec2(x - bw, by0), ImVec2(x, by1));
    x -= bw + snapGap;
    const ImRect fitR(ImVec2(x - bw, by0), ImVec2(x, by1));
    x -= bw + 2;
    const ImRect inR(ImVec2(x - bw, by0), ImVec2(x, by1));
    x -= bw + 2;
    const ImRect pctR(ImVec2(x - pctW, by0), ImVec2(x, by1));
    if (pctW > 0) x -= pctW + 2;
    const ImRect outR(ImVec2(x - bw, by0), ImVec2(x, by1));
    // The preview language, when the project has a string table: keyed texts
    // show that language's text (the console starts in the first).
    editor::StringsDoc& strs = editor::projectStrings();
    strs.sync(doc.projectRoot());
    const std::vector<splash::StringLanguage>& langs = strs.table().languages;
    const float langW = 96;
    const bool showLang = !langs.empty() && outR.Min.x - space::md - langW > head.Min.x + space::md;
    const ImRect langR(ImVec2(outR.Min.x - space::md - langW, by0), ImVec2(outR.Min.x - space::md, by1));
    const float tools = showLang ? langR.Min.x : outR.Min.x;
    if (showLang) {
        std::vector<const char*> ids;
        for (const splash::StringLanguage& l : langs) ids.push_back(l.id.c_str());
        const int cur = strs.previewLanguage();
        nameRect("uipreviewlang", langR);
        const int picked = dropdownMenu("uipreviewlang", langR, icon::type, ids[size_t(cur)], ids, cur);
        if (ImGui::IsItemHovered()) tooltip("Preview language: keyed UI texts show this language's text");
        if (picked >= 0) strs.setPreviewLanguage(picked);
        if (reportLayout || namedRectsOn()) {
            const std::string line = std::string("strings: preview ") + ids[size_t(strs.previewLanguage())];
            if (m_langReported != line) {
                std::printf("%s\n", (m_langReported = line).c_str());
                std::fflush(stdout);
            }
        }
    }
    const bool showRes = head.Min.x + space::md + resW + space::sm <= tools;
    const float textX = showRes ? head.Min.x + space::md + resW + space::lg : head.Min.x + space::md;
    if (showRes)
        text(dl, ImVec2(head.Min.x + space::md, centerY(f.medium, type::label, head.Min.y, head.Max.y)), f.medium,
             type::label, color::textDim, res);
    if (iconButton(
            "snap", snapR, icon::magnet, m_snap,
            m_snap ? "Snapping to the screen and other elements: on" : "Snapping: off (Ctrl snaps while dragging)"))
        m_snap = !m_snap;
    if (iconButton(
            "safearea", safeR, icon::squareDashed, safeArea,
            safeArea
                ? "Safe area guides: on. Orange: action safe (90%), blue: title safe (80%). A TV may crop outside them"
                : "Show the safe area guides: what a TV's overscan may crop"))
        safeArea = !safeArea;
    nameRect("ui.safearea", safeR);
    if (iconButton("borders", bordersR, icon::square, borders,
                   borders ? "Element borders: shown on every element"
                           : "Element borders: only on the selection and under the pointer"))
        borders = !borders;
    nameRect("ui.borders", bordersR);
    const bool canZoom = sel.canvas >= 0;
    if (iconButton("zoomfit", fitR, icon::maximize, m_zoom <= 0, "Fit the screen in the view (Ctrl+0)", color::textDim,
                   canZoom))
        m_zoom = 0, m_pan = ImVec2(0, 0);
    if (iconButton("zoomin", inR, icon::plus, false, "Zoom in (Ctrl+=, wheel)", color::textDim, canZoom))
        zoomAt(stepZoom(m_scale, 1), area.GetCenter());
    char pct[16];
    std::snprintf(pct, sizeof pct, "%d%%", int(std::lround(m_scale * 100)));
    if (pctW > 0) {
        Hit ph = interact("zoom100", pctR);
        if (ph.hovered) dl->AddRectFilled(pctR.Min, pctR.Max, color::hover, radius::field);
        textCentered(dl, pctR, f.medium, type::caption, m_scale == 1 ? color::text : color::textDim, pct);
        if (ph.hovered) {
            if (showRes)
                tooltip("Actual pixels: 100% (Ctrl+1)");
            else
                tooltip((std::string("Screen ") + res + ". Actual pixels: 100% (Ctrl+1)").c_str());
        }
        if (ph.clicked && canZoom) m_zoom = 1, m_pan = ImVec2(0, 0);
    }
    if (iconButton("zoomout", outR, icon::minus, false, "Zoom out (Ctrl+-, wheel)", color::textDim, canZoom))
        zoomAt(stepZoom(m_scale, -1), area.GetCenter());
    const char* hint = "Drag moves, handles resize, arrows nudge, wheel zooms, Space+drag pans";
    const float hw = measure(f.regular, type::caption, hint).x;
    const bool showHint = tools - space::md - hw >= textX;
    if (showHint)
        text(dl, ImVec2(tools - space::md - hw, centerY(f.regular, type::caption, head.Min.y, head.Max.y)), f.regular,
             type::caption, color::textFaint, hint);
    if (reportLayout) {
        // Each header item as x0-x1, "-" when it gave way.
        auto span = [](bool shown, float a, float b) {
            char t[32];
            if (shown)
                std::snprintf(t, sizeof t, "%.0f-%.0f", a, b);
            else
                std::snprintf(t, sizeof t, "-");
            return std::string(t);
        };
        const float rx = head.Min.x + space::md, hx = tools - space::md - hw;
        std::string line =
            "uicanvas: header " + span(true, head.Min.x, head.Max.x) + " res " + span(showRes, rx, rx + resW) +
            " hint " + span(showHint, hx, hx + hw) + " zoomout " + span(true, outR.Min.x, outR.Max.x) + " pct " +
            span(pctW > 0, pctR.Min.x, pctR.Max.x) + " pcttext " +
            span(pctW > 0, pctR.GetCenter().x - measure(f.medium, type::caption, pct).x * 0.5f,
                 pctR.GetCenter().x + measure(f.medium, type::caption, pct).x * 0.5f) +
            " zoomin " + span(true, inR.Min.x, inR.Max.x) + " zoomfit " + span(true, fitR.Min.x, fitR.Max.x) +
            " snap " + span(true, snapR.Min.x, snapR.Max.x) + " safe " + span(true, safeR.Min.x, safeR.Max.x) +
            " borders " + span(true, bordersR.Min.x, bordersR.Max.x);
        if (m_headReported != line) {
            m_headReported = line;
            std::printf("%s\n", line.c_str());
            std::fflush(stdout);
        }
    }

    // Zoom about the pointer with the wheel; pan with the middle button or
    // Space + left. Before anything reads the transform this frame.
    const bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    const bool overArea =
        canZoom && !popup && ImGui::IsMouseHoveringRect(area.Min, area.Max) && !ImGui::IsAnyItemActive();
    const bool spaceHeld = ImGui::IsKeyDown(ImGuiKey_Space) && !io.WantTextInput;
    if (overArea && io.MouseWheel != 0 && m_drag.element < 0)
        zoomAt(stepZoom(m_scale, io.MouseWheel > 0 ? 1 : -1), io.MousePos);
    if (!m_panning && overArea && m_drag.element < 0) {
        int button = -1;
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
            button = ImGuiMouseButton_Middle;
        else if (spaceHeld && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            button = ImGuiMouseButton_Left;
        if (button >= 0) {
            m_panning = true;
            m_panButton = button;
            m_panMouse = io.MousePos;
            if (m_zoom <= 0) m_zoom = m_scale;
            m_panStart = m_pan;
        }
    }
    if (m_panning) {
        if (!ImGui::IsMouseDown(m_panButton)) {
            m_panning = false;
        } else {
            const ImVec2 d = io.MousePos - m_panMouse;
            m_pan = ImVec2(std::round(m_panStart.x + d.x), std::round(m_panStart.y + d.y));
        }
    }
    layoutCanvas();
    const float scale = m_scale;
    const ImVec2 size(s.w * scale, s.h * scale);
    const ImVec2 origin = m_origin;

    if (sel.canvas < 0) {
        textCentered(dl, area, f.regular, type::body, color::textFaint, "No canvas to show");
        return;
    }
    const UICanvas& cv = cvs[size_t(sel.canvas)];

    // The screen: a checkerboard where nothing draws, then the canvases the
    // game shows at the start, and the one being edited even when hidden. The
    // loading screen's canvas is not among them: the game draws it alone while
    // the scene loads (the scene's splashpack leaves it out), so it is shown
    // alone when it is the one being edited.
    const std::string& loading = doc.scene().settings.loadingCanvas;
    auto isLoading = [&](size_t i) { return !loading.empty() && cvs[i].name == loading; };
    auto atStart = [&](size_t i) { return cvs[i].visible && !isLoading(i); };
    const bool editingLoading = isLoading(size_t(sel.canvas));
    std::vector<bool> show(cvs.size());
    for (size_t i = 0; i < cvs.size(); i++) show[i] = int(i) == sel.canvas || (!editingLoading && atStart(i));
    if (reportLayout) {
        // The canvases on the screen, in the scene's order.
        std::string line = "uicanvas: drawn";
        for (size_t i = 0; i < cvs.size(); i++)
            if (show[i]) line += " " + cvs[i].name;
        if (m_drawnReported != line) {
            m_drawnReported = line;
            std::printf("%s\n", line.c_str());
            std::fflush(stdout);
        }
    }
    upload(doc, show);
    ImGui::PushClipRect(area.Min, area.Max, true);
    const ImVec2 o = origin, end = origin + size;
    const float cell = kChecker * scale;
    dl->AddRectFilled(o, end, kCheckerDark);
    for (int cy = 0; cy * cell < size.y; cy++)
        for (int cx = (cy & 1); cx * cell < size.x; cx += 2)
            dl->AddRectFilled(ImVec2(o.x + cx * cell, o.y + cy * cell),
                              ImVec2(std::min(end.x, o.x + (cx + 1) * cell), std::min(end.y, o.y + (cy + 1) * cell)),
                              kCheckerLight);
    ui::addTextureImage(dl, (ImTextureID)(intptr_t)m_tex, o, end);
    dl->AddRect(o - ImVec2(1, 1), end + ImVec2(1, 1), color::borderStrong);
    if (safeArea) safeAreaGuides(dl, ImRect(o, end));
    nameRect("ui.screen", ImRect(o, end));
    // Centre marks.
    dl->AddLine(ImVec2(o.x + size.x * 0.5f, o.y - 6), ImVec2(o.x + size.x * 0.5f, o.y - 1), color::textFaint);
    dl->AddLine(ImVec2(o.x - 6, o.y + size.y * 0.5f), ImVec2(o.x - 1, o.y + size.y * 0.5f), color::textFaint);
    if (!atStart(size_t(sel.canvas))) {
        const char* note = editingLoading ? "Loading screen: drawn alone while the scene loads"
                                          : "Hidden at start: shown here to edit";
        ImVec2 ns = measure(f.medium, type::caption, note);
        ImRect chip(ImVec2(o.x, end.y + 6), ImVec2(o.x + ns.x + space::md * 2, end.y + 6 + 20));
        dl->AddRectFilled(chip.Min, chip.Max, color::warnSoft, radius::pill);
        textCentered(dl, chip, f.medium, type::caption, color::warn, note);
    }

    const ImVec2 m = io.MousePos;
    const ImVec2 mc = toCanvas(m);
    const float mx = mc.x, my = mc.y;
    const float slop = 5.0f / scale;
    const int threshold = std::max(1, int(std::lround(6.0f / scale)));

    // Mouse.
    Hit h = interact("canvasarea", area);
    const std::vector<int> sels = uic::selectedElements(doc);
    const bool single = sels.size() == 1;
    auto inSel = [&](int i) { return std::binary_search(sels.begin(), sels.end(), i); };
    const UIElement* selEl = single ? &cv.elements[size_t(sels[0])] : nullptr;
    auto handleAt = [&](const UIElement& e) {
        if (e.type == UIElementType::Line) return uic::hitLineHandle(e, mx, my, slop);
        if (e.type == UIElementType::Triangle)
            return uic::hitTriangleHandle(e, uic::drawn(e, s), mx, my, slop, kPointInset / scale, kPointKnob / scale,
                                          kPointRoom / scale);
        uic::Handle hd = uic::hitHandle(uic::layout(e, s), mx, my, slop);
        return hd;
    };
    uic::Handle hoverHandle = uic::Handle::None;
    if (selEl && selEl->unknown.empty()) hoverHandle = handleAt(*selEl);
    auto pointOf = [](uic::Handle p) {
        return p >= uic::Handle::PointA && p <= uic::Handle::PointC ? int(p) - int(uic::Handle::PointA) : -1;
    };
    const int hoverEl = h.hovered ? uic::hitTest(cv, s, mx, my, slop) : -1;
    if (h.hovered && !m_panning && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && m_drag.element < 0) {
        // Right click: selects what is under the pointer (keeping a selection it is part of), then the element menu.
        if (hoverEl >= 0 && !inSel(hoverEl)) select(doc, sel.canvas, {hoverEl}, hoverEl);
        m_menuAtCanvas = true;
        m_menuAt = {int(std::floor(mx)), int(std::floor(my))};
        ImGui::OpenPopup("##elmenu");
    }
    if (h.hovered && !m_panning && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        m_drag = Drag();
        m_band = Band();
        m_renaming = false;
        int el = -1;
        uic::Handle hd = uic::Handle::None;
        if (!io.KeyCtrl && hoverHandle != uic::Handle::None && hoverHandle != uic::Handle::Move) {
            el = sels[0], hd = hoverHandle;
        } else if (hoverEl >= 0) {
            el = hoverEl, hd = uic::Handle::Move;
        } else if (!io.KeyCtrl && hoverHandle == uic::Handle::Move) {
            el = sels[0], hd = uic::Handle::Move;  // a line's own body
        }
        if (io.KeyCtrl && el >= 0) {
            // Ctrl+click toggles the element in the selection.
            std::vector<int> v = sels;
            const bool was = inSel(el);
            if (was)
                v.erase(std::find(v.begin(), v.end(), el));
            else
                v.push_back(el);
            select(doc, sel.canvas, v, was ? -1 : el);
            m_anchor = el;
            el = -1;
        } else if (el >= 0) {
            if (hd == uic::Handle::Move && inSel(el) && sels.size() > 1)
                m_drag.narrowTo = el;  // moves them all
            else
                select(doc, sel.canvas, {el}, el);
            m_anchor = el;
        } else {
            // Empty canvas: a rubber band; plain, it starts from nothing selected, with Ctrl it adds.
            m_band.active = true;
            m_band.start = m_band.now = ImVec2(mx, my);
            if (io.KeyCtrl)
                m_band.base = sels;
            else
                doc.selectUi({sel.canvas, -1});
        }
        if (el >= 0) {
            const UIElement& e = cv.elements[size_t(el)];
            m_drag.canvas = sel.canvas;
            m_drag.element = el;
            m_drag.handle = hd;
            m_drag.mouse = m;
            m_drag.rect = uic::layout(e, s);
            m_drag.from = e.from;
            m_drag.to = e.to;
            if (const int p = pointOf(hd); p >= 0) {
                const uic::Rect dr = uic::drawn(e, s);
                m_drag.from = splash::uiTrianglePoints(e, dr.x, dr.y, dr.w, dr.h)[size_t(p)];
            }
            m_drag.idx = hd == uic::Handle::Move ? uic::selectedElements(doc) : std::vector<int>{el};
            for (int i : m_drag.idx) {
                const UIElement& q = cv.elements[size_t(i)];
                m_drag.rects.push_back(uic::boundsOf(q, s));
                m_drag.froms.push_back(q.from);
                m_drag.tos.push_back(q.to);
            }
        }
    }
    m_guides.clear();
    m_dragLabel.clear();
    if (m_drag.element >= 0) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (m_drag.moved)
                doc.endMerge();
            else if (m_drag.narrowTo >= 0)
                select(doc, sel.canvas, {m_drag.narrowTo}, m_drag.narrowTo);
            m_drag = Drag();
        } else if (m_drag.canvas == sel.canvas && std::all_of(m_drag.idx.begin(), m_drag.idx.end(),
                                                              [&](int i) { return i < int(cv.elements.size()); })) {
            const ImVec2 dm = m - m_drag.mouse;
            if (!m_drag.moved && std::fabs(dm.x) + std::fabs(dm.y) >= 2) m_drag.moved = true;
            if (m_drag.moved) {
                const int dx = int(std::lround(dm.x / scale)), dy = int(std::lround(dm.y / scale));
                const bool snap = m_snap != io.KeyCtrl;
                const int th = snap ? threshold : -1;
                const int ei = m_drag.element;
                const uic::Handle hd = m_drag.handle;
                char label[64] = {};
                if (hd == uic::Handle::LineFrom || hd == uic::Handle::LineTo) {
                    std::array<int, 2> p = hd == uic::Handle::LineFrom ? m_drag.from : m_drag.to;
                    p[0] += dx;
                    p[1] += dy;
                    if (snap) m_guides = uic::snapPoint(cv, ei, &p[0], &p[1], s, th);
                    uic::editElement(
                        doc, sel.canvas, ei, [&](UIElement& e) { (hd == uic::Handle::LineFrom ? e.from : e.to) = p; },
                        kDragKey);
                    std::snprintf(label, sizeof label, "%d, %d", p[0], p[1]);
                } else if (const int pi = pointOf(hd); pi >= 0) {
                    // A triangle's point, kept inside its rect.
                    std::array<int, 2> p{m_drag.from[0] + dx, m_drag.from[1] + dy};
                    if (snap) m_guides = uic::snapPoint(cv, ei, &p[0], &p[1], s, th);
                    uic::editElement(
                        doc, sel.canvas, ei, [&](UIElement& e) { p = uic::setTrianglePoint(e, pi, p[0], p[1], s); },
                        kDragKey);
                    std::snprintf(label, sizeof label, "%c: %d, %d", 'A' + pi, p[0], p[1]);
                } else if (hd == uic::Handle::Move) {
                    // The whole selection moves as one box; it snaps to what is not part of it.
                    int bx0 = INT_MAX, by0 = INT_MAX, bx1 = INT_MIN, by1 = INT_MIN;
                    for (const uic::Rect& q : m_drag.rects)
                        bx0 = std::min(bx0, q.x), by0 = std::min(by0, q.y), bx1 = std::max(bx1, q.right()),
                        by1 = std::max(by1, q.bottom());
                    uic::Rect nr{bx0 + dx, by0 + dy, bx1 - bx0, by1 - by0};
                    if (snap) {
                        UICanvas others = cv;
                        for (size_t k = m_drag.idx.size(); k-- > 0;)
                            others.elements.erase(others.elements.begin() + m_drag.idx[k]);
                        uic::Snapped sn = uic::snapMove(others, -1, nr, s, th);
                        nr = sn.rect;
                        m_guides = sn.guides;
                    }
                    const int mx2 = nr.x - bx0, my2 = nr.y - by0;
                    uic::editElements(
                        doc, sel.canvas, m_drag.idx,
                        [&](UIElement& e, size_t k) {
                            if (e.type == UIElementType::Line) {
                                e.from = {m_drag.froms[k][0] + mx2, m_drag.froms[k][1] + my2};
                                e.to = {m_drag.tos[k][0] + mx2, m_drag.tos[k][1] + my2};
                            } else {
                                const uic::Rect& q = m_drag.rects[k];
                                uic::place(e, uic::Rect{q.x + mx2, q.y + my2, q.w, q.h}, s);
                            }
                        },
                        kDragKey);
                    std::snprintf(label, sizeof label, "%d, %d", nr.x, nr.y);
                } else {
                    uic::Rect nr = uic::resize(m_drag.rect, hd, dx, dy);
                    if (snap) {
                        uic::Snapped sn = uic::snapResize(cv, ei, nr, hd, s, th);
                        nr = sn.rect;
                        m_guides = sn.guides;
                    }
                    uic::editElement(doc, sel.canvas, ei, [&](UIElement& e) { uic::place(e, nr, s); }, kDragKey);
                    std::snprintf(label, sizeof label, "%d x %d", nr.w, nr.h);
                }
                m_dragLabel = label;
            }
        } else {
            m_drag = Drag();
        }
    }
    if (m_band.active) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            m_band = Band();
        } else {
            m_band.now = ImVec2(mx, my);
            const ImVec2 sp = toScreen(m_band.start.x, m_band.start.y);
            if (!m_band.moved && std::fabs(m.x - sp.x) + std::fabs(m.y - sp.y) >= 3) m_band.moved = true;
            if (m_band.moved) {
                std::vector<int> v = uic::elementsInBox(cv, s, m_band.start.x, m_band.start.y, mx, my);
                v.insert(v.end(), m_band.base.begin(), m_band.base.end());
                const editor::Document::UiSelection want = uic::selectionOf(sel.canvas, v);
                if (!(want == doc.uiSelection())) doc.selectUi(want);
            }
        }
    }

    // Cursor.
    const uic::Handle cur = m_drag.element >= 0 ? m_drag.handle : (h.hovered ? hoverHandle : uic::Handle::None);
    switch (cur) {
        case uic::Handle::TopLeft:
        case uic::Handle::BottomRight:
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);
            break;
        case uic::Handle::TopRight:
        case uic::Handle::BottomLeft:
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNESW);
            break;
        case uic::Handle::Left:
        case uic::Handle::Right:
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            break;
        case uic::Handle::Top:
        case uic::Handle::Bottom:
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
            break;
        case uic::Handle::LineFrom:
        case uic::Handle::LineTo:
        case uic::Handle::PointA:
        case uic::Handle::PointB:
        case uic::Handle::PointC:
        case uic::Handle::Move:
            if (m_drag.element >= 0 && m_drag.moved) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            break;
        case uic::Handle::None:
            break;
    }
    if (m_panning || (spaceHeld && overArea)) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    // Outlines: every element faintly (with borders on), the one under the pointer brighter,
    // the selection with its handles.
    const UICanvas& now = doc.scene().canvases[size_t(sel.canvas)];
    const std::vector<int> sels2 = uic::selectedElements(doc);
    for (int i = 0; i < int(now.elements.size()); i++) {
        const UIElement& e = now.elements[size_t(i)];
        if (!e.unknown.empty()) continue;
        const bool selected = std::binary_search(sels2.begin(), sels2.end(), i),
                   hovered = i == hoverEl && m_drag.element < 0;
        if (!e.visible && !selected) continue;
        if (!borders && !selected && !hovered) continue;
        const ImU32 col = selected ? color::accent : hovered ? rgb(0xffffff, 150) : rgb(0xffffff, 26);
        if (e.type == UIElementType::Line) {
            dl->AddLine(toScreen(e.from[0] + 0.5f, e.from[1] + 0.5f), toScreen(e.to[0] + 0.5f, e.to[1] + 0.5f), col,
                        selected || hovered ? 1.5f : 1.0f);
        } else {
            const uic::Rect lr = uic::layout(e, s);
            dl->AddRect(toScreen(float(lr.x), float(lr.y)) - ImVec2(0.5f, 0.5f),
                        toScreen(float(lr.right()), float(lr.bottom())) + ImVec2(0.5f, 0.5f), col, 0, 0,
                        selected ? 1.5f : 1.0f);
            if (e.type == UIElementType::Triangle) {
                const uic::Rect dr = uic::drawn(e, s);
                const auto p = splash::uiTrianglePoints(e, dr.x, dr.y, dr.w, dr.h);
                const auto at = [&](size_t k) { return toScreen(float(p[k][0]), float(p[k][1])); };
                dl->AddTriangle(at(0), at(1), at(2), col, selected || hovered ? 1.5f : 1.0f);
            }
        }
    }
    for (const uic::Guide& g : m_guides) {
        if (g.vertical)
            dl->AddLine(toScreen(float(g.pos), float(g.from) - 4), toScreen(float(g.pos), float(g.to) + 4), kGuide,
                        1.0f);
        else
            dl->AddLine(toScreen(float(g.from) - 4, float(g.pos)), toScreen(float(g.to) + 4, float(g.pos)), kGuide,
                        1.0f);
    }
    if (sels2.size() == 1 && now.elements[size_t(sels2[0])].unknown.empty()) {
        const UIElement& e = now.elements[size_t(sels2[0])];
        auto knob = [&](ImVec2 p) {
            dl->AddRectFilled(p - ImVec2(4, 4), p + ImVec2(4, 4), color::text);
            dl->AddRect(p - ImVec2(4, 4), p + ImVec2(4, 4), color::accent, 0, 0, 1.5f);
        };
        if (e.type == UIElementType::Line) {
            knob(toScreen(e.from[0] + 0.5f, e.from[1] + 0.5f));
            knob(toScreen(e.to[0] + 0.5f, e.to[1] + 0.5f));
        } else {
            const uic::Rect lr = uic::layout(e, s);
            const float l = float(lr.x), t = float(lr.y), rt = float(lr.right()), b = float(lr.bottom());
            for (ImVec2 p : {ImVec2(l, t), ImVec2(rt, t), ImVec2(l, b), ImVec2(rt, b), ImVec2((l + rt) * 0.5f, t),
                             ImVec2((l + rt) * 0.5f, b), ImVec2(l, (t + b) * 0.5f), ImVec2(rt, (t + b) * 0.5f)})
                knob(toScreen(p.x, p.y));
            if (e.type == UIElementType::Triangle) {
                // Round handles named A, B, C as in the inspector, just inside the points.
                const uic::Rect dr = uic::drawn(e, s);
                for (int i = uic::pointHandlesFit(dr, kPointRoom / scale) ? 2 : -1; i >= 0; i--) {
                    const std::array<float, 2> k = uic::pointKnob(e, dr, i, kPointInset / scale);
                    const ImVec2 at = toScreen(k[0], k[1]);
                    const char name[2] = {char('A' + i), 0};
                    dl->AddCircleFilled(at, kPointKnob, color::accent);
                    dl->AddCircle(at, kPointKnob, color::text, 0, 1.5f);
                    const ImRect kr(at - ImVec2(kPointKnob, kPointKnob), at + ImVec2(kPointKnob, kPointKnob));
                    textCentered(dl, kr, f.medium, type::caption, color::text, name);
                    nameRect(std::string("ui.point/") + name, kr);  // scripted tests
                }
            }
        }
    }
    if (m_band.active && m_band.moved) {
        const ImVec2 a = toScreen(m_band.start.x, m_band.start.y), b = toScreen(m_band.now.x, m_band.now.y);
        dl->AddRectFilled(a, b, (color::accent & 0x00ffffffu) | (40u << IM_COL32_A_SHIFT));
        dl->AddRect(a, b, color::accent, 0, 0, 1.0f);
    }
    if (!m_dragLabel.empty()) {
        ImVec2 ls = measure(f.medium, type::caption, m_dragLabel.c_str());
        ImRect chip(m + ImVec2(16, 16), m + ImVec2(16 + ls.x + space::md, 16 + 20));
        dl->AddRectFilled(chip.Min, chip.Max, color::raised, radius::field);
        dl->AddRect(chip.Min, chip.Max, color::borderStrong, radius::field);
        textCentered(dl, chip, f.medium, type::caption, color::text, m_dragLabel.c_str());
    }
    if (!m_notice.empty() && ImGui::GetTime() < m_noticeUntil) {
        ImVec2 ns = measure(f.medium, type::caption, m_notice.c_str());
        const float cx = area.GetCenter().x;
        ImRect chip(ImVec2(cx - ns.x * 0.5f - space::md, area.Max.y - 40),
                    ImVec2(cx + ns.x * 0.5f + space::md, area.Max.y - 16));
        dl->AddRectFilled(chip.Min, chip.Max, m_noticeBad ? color::warnSoft : color::raised, radius::pill);
        dl->AddRect(chip.Min, chip.Max, color::borderStrong, radius::pill);
        textCentered(dl, chip, f.medium, type::caption, m_noticeBad ? color::warn : color::text, m_notice.c_str());
    }
    ImGui::PopClipRect();

    if (reportLayout) {
        char buf[200];
        std::snprintf(buf, sizeof buf, "uicanvas: screen %.0f,%.0f scale %g %s", o.x, o.y, scale, m_listLayout.c_str());
        if (m_reported != buf) {
            m_reported = buf;
            std::printf("%s\n", buf);
            std::fflush(stdout);
        }
    }
}

}  // namespace ui
