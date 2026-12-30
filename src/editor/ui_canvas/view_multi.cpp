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

// Several elements selected: what they share (#364). A field shows its value
// when every one of them has it, else "mixed"; an edit sets it on all of them
// as one undo step (a scrub or a picker drag merges into one until released).
// Position is the top-left of the box around them; editing it moves them all
// together. Fields of one type show only when every one is of that type.
// Their names, texts, text keys, textures and sheets stay one at a time.
void CanvasView::multiInspector(ImDrawList* dl, ImRect r, float y, editor::Document& doc) {
    Fonts& f = fonts();
    const int c = doc.uiSelection().canvas;
    const std::vector<int> sels = uic::selectedElements(doc);
    const UICanvas cv = doc.scene().canvases[size_t(c)];  // a copy: an edit below replaces the canvases
    const int pi = std::binary_search(sels.begin(), sels.end(), doc.uiSelection().element) ? doc.uiSelection().element
                                                                                           : sels.back();
    const UIElement& prim = cv.elements[size_t(pi)];  // what a mixed field starts from
    const uic::SharedFields sf = uic::sharedFields(cv, sels);
    // Scripted tests: what each field shows, once per change.
    static std::map<std::string, std::string> reported;
    auto report = [&](const std::string& id, const std::string& shown) {
        if (!reportLayout) return;
        std::string& last = reported[id];
        if (last == shown) return;
        last = shown;
        std::printf("uicanvas: multi %s %s\n", id.c_str(), shown.c_str());
        std::fflush(stdout);
    };
    auto editAll = [&](const std::function<void(UIElement&)>& fn, const std::string& key = {}) {
        uic::editElements(doc, c, sels, [&](UIElement& el, size_t) { fn(el); }, key);
    };
    auto onOff = [](const std::optional<bool>& v) { return !v ? "mixed" : *v ? "on" : "off"; };

    Rows rows{dl, r.Min.x + space::md, r.Max.x - space::md, y};
    const float x0 = rows.x0, x1 = rows.x1;
    ImRect ic(ImVec2(x0, rows.y), ImVec2(x0 + 40, rows.y + 40));
    dl->AddRectFilled(ic.Min, ic.Max, (color::accent & 0x00ffffffu) | (34u << IM_COL32_A_SHIFT), radius::card);
    textCentered(dl, ic, f.medium, type::icon + 3, color::accent, icon::layers);
    char head[64];
    std::snprintf(head, sizeof head, "%d elements", int(sels.size()));
    text(dl, ImVec2(ic.Max.x + space::md, rows.y + 2), f.medium, type::body, color::text, head);
    text(dl, ImVec2(ic.Max.x + space::md, rows.y + 25), f.regular, type::caption, color::textFaint,
         ("in " + cv.name).c_str());
    {
        // Visible: on when all are; mixed, a click shows them all.
        const std::optional<bool> vis = uic::sharedValue(cv, sels, [](const UIElement& e) { return e.visible; });
        report("visible", onOff(vis));
        const ImRect tr(ImVec2(x1 - 30, rows.y + 12), ImVec2(x1, rows.y + 28));
        nameRect("ui.visible", tr);
        const bool allOn = vis.value_or(false);
        if (toggle("uivisible", tr, allOn, !vis)) editAll([allOn](UIElement& el) { el.visible = !allOn; });
        tooltip("Visible when the scene starts. When some are hidden, a click shows them all.");
    }
    rows.y += 40 + space::lg;

    // A whole number over every element. Typed, it sets that value on all; a
    // scrub on a mixed field moves each by the drag from its own value when
    // the drag began (ui::scrubOffset), so each keeps its offset, and a typed
    // +n, *n, /n works on each from its own (ui::eachValue).
    struct MixedScrub {
        std::string key;
        std::vector<int> sels;
        std::vector<int> from;  // per element, as `sels`
    };
    static MixedScrub scrub;
    auto number = [&](const char* id, ImRect fr, const std::function<int(const UIElement&)>& get, const char* unit,
                      ImU32 axis, const char* axisLabel, int lo, int hi,
                      const std::function<void(UIElement&, int)>& set) {
        const std::optional<int> shared = uic::sharedValue(cv, sels, get);
        const std::string shown = shared ? std::to_string(*shared) : std::string("mixed");
        report(id, shown);
        nameRect(std::string("ui.") + id, fr);
        float v = float(get(prim));
        const std::string key = std::string("uinum") + id;
        FieldEdit fe = numberField(id, fr, shown.c_str(), unit, axis, axisLabel, &v, true, !shared);
        const bool scrubbing = scrub.key == key && scrub.sels == sels;
        if (fe.changed && fe.perValue() && (!shared || scrubbing)) {
            if (!scrubbing) {
                scrub = {key, sels, {}};
                for (int i : sels) scrub.from.push_back(get(cv.elements[size_t(i)]));
            }
            uic::editElements(
                doc, c, sels,
                [&](UIElement& el, size_t k) {
                    set(el, int(ui::eachValue(fe, float(scrub.from[k]), v, float(lo), float(hi), true)));
                },
                key);
        } else if (fe.changed) {
            const int nv = std::clamp(int(std::lround(v)), lo, hi);
            editAll([&](UIElement& el) { set(el, nv); }, key);
        }
        if (fe.done) {
            scrub = {};
            doc.endMerge();
        }
    };

    int x = INT_MAX, yy = INT_MAX;
    for (int i : sels) {
        const uic::Rect b = uic::boundsOf(cv.elements[size_t(i)], m_screen);
        x = std::min(x, b.x), yy = std::min(yy, b.y);
    }
    if (rows.sectionHead("uilayout", icon::move, color::textDim, "Layout")) {
        ImRect field =
            rows.row("lpos", "Position",
                     "Top-left corner of the box around all of them, in pixels. Changing it moves them together.");
        const float half = (field.GetWidth() - space::xs) * 0.5f;
        auto moveBy = [&](const char* id, ImRect fr, int value, ImU32 axis, const char* axisLabel, bool isX) {
            float v = float(value);
            nameRect(std::string("ui.") + id, fr);
            FieldEdit fe = numberField(id, fr, std::to_string(value).c_str(), nullptr, axis, axisLabel, &v, true);
            if (fe.changed) {
                const int d = int(std::lround(v)) - value;
                uic::editElements(
                    doc, c, sels,
                    [&](UIElement& el, size_t) {
                        uic::Rect q = uic::boundsOf(el, m_screen);
                        if (isX)
                            q.x += d;
                        else
                            q.y += d;
                        uic::place(el, q, m_screen);
                    },
                    std::string("uinum") + id);
            }
            if (fe.done) doc.endMerge();
        };
        moveBy("mposa", ImRect(field.Min, ImVec2(field.Min.x + half, field.Max.y)), x, color::axisX, "X", true);
        moveBy("mposb", ImRect(ImVec2(field.Max.x - half, field.Min.y), field.Max), yy, color::axisY, "Y", false);
        if (sf.size) {
            // Size and anchor: lines have neither (their ends are their layout).
            ImRect sz = rows.row(
                "lsize", "Size",
                "Width and height in pixels. Typed, every one gets it; dragging a mixed one grows each by the drag.");
            auto setSize = [this](bool w) {
                return [this, w](UIElement& el, int v) {
                    uic::Rect q = uic::layout(el, m_screen);
                    (w ? q.w : q.h) = std::max(1, v);
                    uic::place(el, q, m_screen);
                };
            };
            number(
                "sizea", ImRect(sz.Min, ImVec2(sz.Min.x + half, sz.Max.y)),
                [this](const UIElement& e) { return uic::layout(e, m_screen).w; }, nullptr, color::axisX, "W", 1,
                100000, setSize(true));
            number(
                "sizeb", ImRect(ImVec2(sz.Max.x - half, sz.Min.y), sz.Max),
                [this](const UIElement& e) { return uic::layout(e, m_screen).h; }, nullptr, color::axisY, "H", 1,
                100000, setSize(false));
            ImRect af = rows.row("lanchor", "Anchor",
                                 "What the positions are kept relative to if the screen size changes. Each stays where "
                                 "it is on screen.");
            nameRect("ui.anchor", af);
            const std::optional<std::string> al =
                uic::sharedValue(cv, sels, [](const UIElement& e) { return anchorLabel(e); });
            report("anchor", al.value_or("mixed"));
            if (pickField("anchor", af, nullptr, 0, al ? al->c_str() : "mixed")) ImGui::OpenPopup("##anchormenu");
            ImGui::SetNextWindowPos(ImVec2(af.Min.x, af.Max.y + space::xs));
            pushMenuStyle();
            if (ImGui::BeginPopup("##anchormenu")) {
                for (const AnchorPreset& a : kAnchors) {
                    const bool picked =
                        menuItem(al && *al == a.label ? icon::chevronRight : nullptr, color::accent, a.label);
                    nameRect(std::string("ui.anchor/") + a.label,
                             ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                    if (picked)
                        editAll([&](UIElement& el) {
                            const uic::Rect keep = uic::layout(el, m_screen);
                            el.anchorMin = {a.minX, a.minY};
                            el.anchorMax = {a.maxX, a.maxY};
                            uic::place(el, keep, m_screen);
                        });
                }
                ImGui::EndPopup();
            }
            popMenuStyle();
        }
        rows.gap();
    }
    if (!sf.look) return;

    // Appearance: the colour and blend all have, and the fields of their one type.
    const std::optional<UIElementType> one = uic::sharedValue(cv, sels, [](const UIElement& e) { return e.type; });
    const char* title = !one                              ? "Appearance"
                        : *one == UIElementType::Text     ? "Text"
                        : *one == UIElementType::Image    ? "Image"
                        : *one == UIElementType::Progress ? "Progress bar"
                        : *one == UIElementType::Line     ? "Line"
                        : *one == UIElementType::Triangle ? "Triangle"
                                                          : "Box";
    if (rows.sectionHead("uilook", one ? typeIcon(*one) : icon::layers, one ? typeColor(*one) : color::textDim,
                         title)) {
        if (sf.text) {
            const UICanvas& ecv = cv;
            const std::string own =
                ecv.defaultFont.empty() ? std::string("System (8 x 16)") : "Canvas default (" + ecv.defaultFont + ")";
            const std::optional<std::string> font =
                uic::sharedValue(cv, sels, [](const UIElement& e) { return e.font; });
            const std::string fl = !font ? std::string("mixed") : font->empty() ? own : *font;
            report("font", fl);
            ImRect ff = rows.row("lfont", "Font", "The system font or one of the scene's fonts, for all of them.");
            nameRect("ui.font", ff);
            if (pickField("font", ff, icon::type, rgb(0xf2c25c), fl.c_str())) ImGui::OpenPopup("##fontmenu");
            ImGui::SetNextWindowPos(ImVec2(ff.Min.x, ff.Max.y + space::xs));
            pushMenuStyle();
            if (ImGui::BeginPopup("##fontmenu")) {
                const bool pickOwn =
                    menuItem(font && font->empty() ? icon::chevronRight : nullptr, color::accent, own.c_str());
                nameRect("ui.font/" + own, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                if (pickOwn) editAll([](UIElement& el) { el.font.clear(); });
                for (const splash::UIFont& uf : doc.scene().fonts) {
                    std::string meta = uf.bitmap.empty() ? std::to_string(uf.size) + " px" : "bitmap";
                    const bool picked = menuItem(font && *font == uf.name ? icon::chevronRight : nullptr, color::accent,
                                                 uf.name.c_str(), meta.c_str());
                    nameRect("ui.font/" + uf.name, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                    if (picked) {
                        const std::string name = uf.name;  // a copy: the edit replaces the scene
                        editAll([&](UIElement& el) { el.font = name; });
                        break;
                    }
                }
                ImGui::EndPopup();
            }
            popMenuStyle();
            const std::optional<splash::UITextAlign> align =
                uic::sharedValue(cv, sels, [](const UIElement& e) { return e.align; });
            static const char* const kAlign[] = {"Left", "Centre", "Right"};
            report("align", align ? kAlign[int(*align)] : "mixed");
            alignRow(rows, doc, c, sels, align);
        }
        if (sf.image) {
            ImRect bf = rows.row("lbpp", "Bit depth", "4 and 8 bpp use a palette (16 and 256 colours) and less VRAM.");
            nameRect("ui.bpp", bf);
            const std::optional<splash::BitDepth> bd =
                uic::sharedValue(cv, sels, [](const UIElement& e) { return e.bitDepth; });
            const int cur = !bd ? -1 : *bd == splash::BitDepth::Bpp4 ? 0 : *bd == splash::BitDepth::Bpp8 ? 1 : 2;
            const char* bl = cur < 0 ? "mixed" : cur == 0 ? "4 bpp" : cur == 1 ? "8 bpp" : "16 bpp";
            report("bpp", bl);
            const int picked = dropdownMenu("bpp", bf, nullptr, bl, {"4 bpp", "8 bpp", "16 bpp"}, cur);
            if (picked >= 0 && picked != cur)
                editAll([&](UIElement& el) {
                    el.bitDepth = picked == 0   ? splash::BitDepth::Bpp4
                                  : picked == 1 ? splash::BitDepth::Bpp8
                                                : splash::BitDepth::Bpp16;
                });
            ImRect cf = rows.row("lcut", "Cutout",
                                 "Transparent texels (alpha under half) are left out instead of drawn black.");
            const std::optional<bool> cut = uic::sharedValue(cv, sels, [](const UIElement& e) { return e.cutout; });
            report("cutout", onOff(cut));
            const ImRect sw(ImVec2(cf.Min.x, cf.GetCenter().y - 8), ImVec2(cf.Min.x + 30, cf.GetCenter().y + 8));
            nameRect("ui.cut", sw);
            const bool allCut = cut.value_or(false);
            if (toggle("cut", sw, allCut, !cut)) editAll([allCut](UIElement& el) { el.cutout = !allCut; });
            if (!cut)
                text(dl, ImVec2(sw.Max.x + space::sm, centerY(f.regular, type::caption, cf.Min.y, cf.Max.y)), f.regular,
                     type::caption, color::textFaint, "mixed");
        }
        auto colour = [&](const char* id, const char* label, const char* tip, std::array<float, 3> UIElement::*field) {
            const std::optional<std::string> hex =
                uic::sharedValue(cv, sels, [field](const UIElement& e) { return ui::colourHex(e.*field); });
            report(id, hex.value_or("mixed"));
            colourRow(
                doc, rows, id, label, tip, prim.*field,
                [field](UIElement& el, const std::array<float, 3>& v) { el.*field = v; }, c, sels, !hex);
        };
        if (sf.progress) {
            ImRect vf = rows.row("lval", "Value",
                                 "How full the bars are, 0 to 100. Lua's UI.SetProgress changes it while playing.");
            number(
                "val", vf, [](const UIElement& e) { return e.value; }, "%", 0, nullptr, -1000000, 1000000,
                [](UIElement& el, int v) { el.value = v; });
            colour("bg", "Background", "The empty part of the bars.", &UIElement::background);
        }
        colour("col", sf.colourLabel,
               one && *one == UIElementType::Image ? "Multiplies the texture by colour/128: #808080 shows it as it is."
                                                   : "Cut to 15-bit colour on the PS1, as the preview shows.",
               &UIElement::color);
        if (sf.blend) {
            const std::optional<splash::UIBlend> b =
                uic::sharedValue(cv, sels, [](const UIElement& e) { return e.blend; });
            static const char* const kBlend[] = {"Opaque", "50% (half)", "Add", "Subtract", "Add 25%"};
            report("blend", !b ? "mixed" : kBlend[int(*b) <= 4 ? int(*b) : 0]);
            blendRow(rows, doc, c, sels, true, b.value_or(splash::UIBlend::Opaque), !b);
        }
        rows.gap();
    }
}

void CanvasView::canvasInspector(ImDrawList* dl, ImRect r, float y, editor::Document& doc) {
    Fonts& f = fonts();
    const int c = validSelection(doc).canvas;
    const UICanvas& cv = doc.scene().canvases[size_t(c)];
    if (m_cvScrolled != c) {
        m_cvScrolled = c;
        m_cvScroll = 0;
    }
    const float top0 = y;
    Rows rows{dl, r.Min.x + space::md, r.Max.x - space::md, y - m_cvScroll};
    const float x0 = rows.x0, x1 = rows.x1;
    ImRect ic(ImVec2(x0, rows.y), ImVec2(x0 + 40, rows.y + 40));
    dl->AddRectFilled(ic.Min, ic.Max, rgb(0x5ccfe0, 34), radius::card);
    textCentered(dl, ic, f.medium, type::icon + 3, rgb(0x5ccfe0), icon::layoutTemplate);
    textField("cvname", ImRect(ImVec2(ic.Max.x + space::md, rows.y), ImVec2(x1, rows.y + 22)), cv.name, "(unnamed)",
              [&doc, c, root = doc.projectRoot()](const std::string& name) {
                  if (doc.projectRoot() != root || c < 0 || size_t(c) >= doc.scene().canvases.size()) return;
                  uic::editCanvas(doc, c, [&](UICanvas& x) { x.name = name; });
              });
    char where[96];
    std::snprintf(where, sizeof where, "UI canvas %d of %d, %d elements", c + 1, int(doc.scene().canvases.size()),
                  int(cv.elements.size()));
    text(dl, ImVec2(ic.Max.x + space::md, rows.y + 25), f.regular, type::caption, color::textFaint, where);
    rows.y += 40 + space::lg;

    for (const uic::Problem& p : uic::canvasProblems(doc, c))
        rows.y += problem(dl, "cvfix", ImVec2(x0, rows.y), x1 - x0, p, nullptr) + space::sm;

    if (rows.sectionHead("cvsec", icon::layoutTemplate, rgb(0x5ccfe0), "Canvas")) {
        ImRect vf = rows.row("lcvvis", "Visible",
                             "Shown when the scene starts. UI.SetCanvasVisible switches it while playing.");
        if (toggle("cvvis", ImRect(ImVec2(vf.Min.x, vf.GetCenter().y - 8), ImVec2(vf.Min.x + 30, vf.GetCenter().y + 8)),
                   cv.visible))
            uic::editCanvas(doc, c, [](UICanvas& x) { x.visible = !x.visible; });
        ImRect sf = rows.row("lcvsort", "Sort order",
                             "0 is at the back, 255 in front; canvases with higher orders draw over lower ones.");
        float v = float(cv.sortOrder);
        FieldEdit fe = numberField("cvsort", sf, std::to_string(cv.sortOrder).c_str(), nullptr, 0, nullptr, &v, true);
        if (fe.changed)
            uic::editCanvas(
                doc, c, [&](UICanvas& x) { x.sortOrder = std::clamp(int(std::lround(v)), 0, 255); }, "uicvsort");
        if (fe.done) doc.endMerge();

        // Default font: what its text elements without a font of their own draw with.
        const std::string dfont = cv.defaultFont;  // a copy: a pick below replaces the canvas
        if (reportLayout && m_cvFontReported != (dfont.empty() ? "none" : dfont)) {
            m_cvFontReported = dfont.empty() ? "none" : dfont;
            std::printf("uicanvas: default font %s\n", m_cvFontReported.c_str());
            std::fflush(stdout);
        }
        ImRect df = rows.row("lcvfont", "Default font", "Text elements without a font of their own use this one.");
        nameRect("cv.font", df);
        const std::string dl0 = dfont.empty() ? std::string("System (8 x 16)") : dfont;
        if (pickField("cvfont", df, icon::type, rgb(0xf2c25c), dl0.c_str())) ImGui::OpenPopup("##cvfontmenu");
        ImGui::SetNextWindowPos(ImVec2(df.Min.x, df.Max.y + space::xs));
        pushMenuStyle();
        if (ImGui::BeginPopup("##cvfontmenu")) {
            const char* sys = "System (8 x 16)";
            const bool pickSys = menuItem(dfont.empty() ? icon::chevronRight : nullptr, color::accent, sys);
            nameRect(std::string("cv.font/") + sys, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
            if (pickSys) uic::editCanvas(doc, c, [](UICanvas& x) { x.defaultFont.clear(); });
            for (const splash::UIFont& uf : doc.scene().fonts) {
                std::string meta = uf.bitmap.empty() ? std::to_string(uf.size) + " px" : "bitmap";
                const bool picked = menuItem(dfont == uf.name ? icon::chevronRight : nullptr, color::accent,
                                             uf.name.c_str(), meta.c_str());
                nameRect("cv.font/" + uf.name, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                if (picked) uic::editCanvas(doc, c, [&](UICanvas& x) { x.defaultFont = uf.name; });
            }
            ImGui::EndPopup();
        }
        popMenuStyle();
        rows.gap();
    }
    fontsSection(dl, x0, x1, &rows.y, doc);
    dl->AddText(f.regular, type::caption, ImVec2(x0, rows.y), color::textFaint,
                "Select an element on the canvas or in the list to edit it.", nullptr, x1 - x0);
    rows.y += 40;

    scrollInspector(dl, r, top0, rows.y, m_cvScroll);
}

void CanvasView::scrollInspector(ImDrawList* dl, ImRect r, float top0, float bottom, float& scroll) {
    const float content = bottom - (top0 - scroll), view = r.Max.y - top0;
    const float maxScroll = std::max(0.0f, content - view);
    if (maxScroll > 0 && ImGui::IsMouseHoveringRect(r.Min, r.Max) &&
        !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
        scroll -= ImGui::GetIO().MouseWheel * 48.0f;
    scroll = std::clamp(scroll, 0.0f, maxScroll);
    if (maxScroll > 0) {
        const float h = view * view / content, t = top0 + (view - h) * (scroll / maxScroll);
        dl->AddRectFilled(ImVec2(r.Max.x - 5, t + 2), ImVec2(r.Max.x - 2, t + h - 2), rgb(0xffffff, 40), 2);
    }
}

}  // namespace ui
