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
#include "editor/texture_settings.hh"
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

void CanvasView::elementInspector(ImDrawList* dl, ImRect r, float y, editor::Document& doc) {
    Fonts& f = fonts();
    const editor::Document::UiSelection sel = validSelection(doc);
    const int c = sel.canvas, ei = sel.element;
    const UICanvas& cv = doc.scene().canvases[size_t(c)];
    const UIElement& e = cv.elements[size_t(ei)];
    const uic::Screen s = m_screen;
    if (m_elScrolled != std::array<int, 2>{c, ei}) {
        m_elScrolled = {c, ei};
        m_elScroll = 0;
    }
    const float top0 = y;
    Rows rows{dl, r.Min.x + space::md, r.Max.x - space::md, y - m_elScroll};
    const float x0 = rows.x0, x1 = rows.x1;

    // Header: type badge, name (click to rename), where, visible.
    ImRect ic(ImVec2(x0, rows.y), ImVec2(x0 + 40, rows.y + 40));
    const ImU32 tc = typeColor(e.type);
    dl->AddRectFilled(ic.Min, ic.Max, (tc & 0x00ffffffu) | (34u << IM_COL32_A_SHIFT), radius::card);
    textCentered(dl, ic, f.medium, type::icon + 3, tc, typeIcon(e.type));
    textField("uiname", ImRect(ImVec2(ic.Max.x + space::md, rows.y), ImVec2(x1 - 30 - space::md, rows.y + 22)), e.name,
              "(unnamed)", forElement(doc, c, ei, [c, ei](editor::Document& d, const std::string& name) {
                  uic::editElement(d, c, ei, [&](UIElement& el) { el.name = name; });
              }));
    char where[128];
    std::snprintf(where, sizeof where, "%s in %s, %d of %d", uic::typeName(e.type), cv.name.c_str(), ei + 1,
                  int(cv.elements.size()));
    text(dl, ImVec2(ic.Max.x + space::md, rows.y + 25), f.regular, type::caption, color::textFaint, where);
    if (toggle("uivisible", ImRect(ImVec2(x1 - 30, rows.y + 12), ImVec2(x1, rows.y + 28)), e.visible))
        uic::editElement(doc, c, ei, [](UIElement& el) { el.visible = !el.visible; });
    tooltip("Visible when the scene starts. Lua's UI.SetVisible and cutscene tracks switch it while playing.");
    rows.y += 40 + space::lg;

    // Problems first, each with what to do. While a colour picker is open they
    // stay as they were when it opened: a Tinted warning showing or going as
    // the colour passes #808080 would move the picker under the pointer
    // (#157). They catch up when it closes.
    std::vector<uic::Problem> problems = uic::elementProblems(doc, c, ei, s);
    if (m_colourOpen && m_heldProblems.canvas == c && m_heldProblems.element == ei)
        problems = m_heldProblems.problems;
    else
        m_heldProblems = {c, ei, problems};
    m_colourOpen = false;
    for (size_t i = 0; i < problems.size(); i++) {
        bool fixed = false;
        ImGui::PushID(int(i));
        rows.y += problem(dl, "fix", ImVec2(x0, rows.y), x1 - x0, problems[i], &fixed) + space::sm;
        ImGui::PopID();
        if (fixed) uic::applyFix(doc, c, ei, problems[i].fix, s);
    }
    if (!problems.empty()) rows.y += space::xs;
    if (!e.unknown.empty()) return;

    auto number = [&](const char* id, ImRect field, int value, const char* unit, ImU32 axis, const char* axisLabel,
                      const std::function<void(UIElement&, int)>& set) {
        float v = float(value);
        nameRect(std::string("ui.") + id, field);  // scripted tests: ui.posa, ui.sizeb, ...
        FieldEdit fe = numberField(id, field, std::to_string(value).c_str(), unit, axis, axisLabel, &v, true);
        if (fe.changed)
            uic::editElement(
                doc, c, ei, [&](UIElement& el) { set(el, int(std::lround(v))); }, std::string("uinum") + id);
        if (fe.done) doc.endMerge();
    };
    auto pair = [&](const char* id, const char* label, const char* tip, int a, int b, const char* la, const char* lb,
                    const std::function<void(UIElement&, int)>& setA,
                    const std::function<void(UIElement&, int)>& setB) {
        ImRect field = rows.row((std::string("l") + id).c_str(), label, tip);
        const float half = (field.GetWidth() - space::xs) * 0.5f;
        number((std::string(id) + "a").c_str(), ImRect(field.Min, ImVec2(field.Min.x + half, field.Max.y)), a, nullptr,
               color::axisX, la, setA);
        number((std::string(id) + "b").c_str(), ImRect(ImVec2(field.Max.x - half, field.Min.y), field.Max), b, nullptr,
               color::axisY, lb, setB);
    };

    // Layout.
    if (rows.sectionHead("uilayout", icon::move, color::textDim, "Layout")) {
        if (e.type == UIElementType::Line) {
            pair(
                "from", "From", "One end of the line, in screen pixels.", e.from[0], e.from[1], "X", "Y",
                [](UIElement& el, int v) { el.from[0] = v; }, [](UIElement& el, int v) { el.from[1] = v; });
            pair(
                "to", "To", "The other end, in screen pixels.", e.to[0], e.to[1], "X", "Y",
                [](UIElement& el, int v) { el.to[0] = v; }, [](UIElement& el, int v) { el.to[1] = v; });
        } else {
            const uic::Rect lr = uic::layout(e, s);
            auto setRect = [&](int which) {
                return [this, which](UIElement& el, int v) {
                    uic::Rect q = uic::layout(el, m_screen);
                    (which == 0 ? q.x : which == 1 ? q.y : which == 2 ? q.w : q.h) = which >= 2 ? std::max(1, v) : v;
                    uic::place(el, q, m_screen);
                };
            };
            pair("pos", "Position",
                 "Top-left corner on the screen, in pixels. The scene stores it as an offset from the anchor.", lr.x,
                 lr.y, "X", "Y", setRect(0), setRect(1));
            pair("size", "Size", "Width and height in pixels.", lr.w, lr.h, "W", "H", setRect(2), setRect(3));
            ImRect af = rows.row(
                "lanchor", "Anchor",
                "What the position is kept relative to if the screen size changes. Stretched sides follow both edges.");
            const std::string al = anchorLabel(e);
            if (pickField("anchor", af, nullptr, 0, al.c_str())) ImGui::OpenPopup("##anchormenu");
            ImGui::SetNextWindowPos(ImVec2(af.Min.x, af.Max.y + space::xs));
            pushMenuStyle();
            if (ImGui::BeginPopup("##anchormenu")) {
                for (const AnchorPreset& a : kAnchors)
                    if (menuItem(al == a.label ? icon::chevronRight : nullptr, color::accent, a.label))
                        uic::editElement(doc, c, ei, [&](UIElement& el) {
                            const uic::Rect keep = uic::layout(el, m_screen);
                            el.anchorMin = {a.minX, a.minY};
                            el.anchorMax = {a.maxX, a.maxY};
                            uic::place(el, keep, m_screen);  // stays where it is on screen
                        });
                ImGui::EndPopup();
            }
            popMenuStyle();
        }
        rows.gap();
    }

    // Appearance, per type.
    const char* title = e.type == UIElementType::Text       ? "Text"
                        : e.type == UIElementType::Image    ? "Image"
                        : e.type == UIElementType::Progress ? "Progress bar"
                        : e.type == UIElementType::Line     ? "Line"
                        : e.type == UIElementType::Triangle ? "Triangle"
                                                            : "Box";
    if (rows.sectionHead("uilook", typeIcon(e.type), tc, title)) {
        if (e.type == UIElementType::Text) {
            // Text key: a key of the project's string table (View > Strings).
            editor::StringsDoc& strs = editor::projectStrings();
            strs.sync(doc.projectRoot());
            const splash::StringTable& stab = strs.table();
            const int plang = strs.previewLanguage();
            auto isKeyed = [&] { return !e.textKey.empty() && stab.find(e.textKey) && !stab.languages.empty(); };
            bool keyed = isKeyed();
            {
                ImRect kf = rows.row(
                    "ltextkey", "Text key",
                    "None, or a key of the project's string table (View > Strings): the element then shows the "
                    "key's text in the language the game shows, and the export writes the default language's.");
                nameRect("ui.textkey", kf);
                const std::string kl = e.textKey.empty() ? std::string("None") : e.textKey;
                if (pickField("textkey", kf, icon::type, e.textKey.empty() || keyed ? rgb(0x9a8b2a) : color::warn,
                              kl.c_str())) {
                    m_keyQuery.clear();
                    ImGui::OpenPopup("##textkeys");
                }
                std::vector<std::string> labels{"None"};
                std::vector<std::string> blurbs{"Plain text, typed here"};
                for (const splash::StringEntry& se : stab.entries) {
                    labels.push_back(se.key);
                    blurbs.push_back(se.text.empty() ? std::string() : se.text[0]);
                }
                std::vector<int> shown;
                for (size_t i = 0; i < labels.size(); i++) {
                    std::string lk = labels[i], lq = m_keyQuery;
                    for (char& ch : lk) ch = char(std::tolower((unsigned char)ch));
                    for (char& ch : lq) ch = char(std::tolower((unsigned char)ch));
                    if (lq.empty() || lk.find(lq) != std::string::npos) shown.push_back(int(i));
                }
                std::vector<PickerItem> items;
                for (int i : shown)
                    items.push_back({i == 0 ? icon::x : icon::type, i == 0 ? color::textDim : rgb(0x9a8b2a),
                                     labels[size_t(i)].c_str(), blurbs[size_t(i)].c_str(), nullptr});
                const int pick =
                    picker("##textkeys", ImVec2(kf.Min.x, kf.Max.y + space::xs), 280, "Key", &m_keyQuery, items);
                if (pick >= 0 && size_t(pick) < shown.size()) {
                    const std::string k =
                        shown[size_t(pick)] == 0 ? std::string() : labels[size_t(shown[size_t(pick)])];
                    uic::editElement(doc, c, ei, [&](UIElement& el) { el.textKey = k; });
                    keyed = isKeyed();  // the rows below already see the new key
                }
            }
            const char* tip =
                keyed ? "The key's text in the preview language (the canvas header picks it); typing here edits "
                        "the string table (View > Strings)."
                      : "ASCII, at most 63 bytes. Lua's UI.SetText changes it while playing.";
            ImRect tf =
                rows.row("ltext", keyed ? ("Text (" + stab.languages[size_t(plang)].id + ")").c_str() : "Text", tip);
            nameRect("ui.text", tf);  // scripted tests
            const std::string shownText = keyed ? *stab.text(e.textKey, plang) : e.text;
            if (keyed) {
                // The key's text: only while the element still uses that key.
                textField(
                    "text", tf, shownText, "(empty)",
                    forElement(doc, c, ei, [c, ei, key = e.textKey, plang](editor::Document& d, const std::string& t) {
                        if (d.scene().canvases[size_t(c)].elements[size_t(ei)].textKey != key) return;
                        editor::StringsDoc& sd = editor::projectStrings();
                        if (plang < 0 || size_t(plang) >= sd.table().languages.size()) return;
                        sd.setText(key, plang, t);
                    }));
            } else {
                textField("text", tf, e.text, "(empty)",
                          forElement(doc, c, ei, [c, ei](editor::Document& d, const std::string& t) {
                              uic::editElement(d, c, ei, [&](UIElement& el) { el.text = t; });
                          }));
            }
            // No font of its own: its canvas's default font, else the system
            // font. With a canvas default there is no way to pick the system
            // font for one element (as in Unity's PSXCanvas).
            const UICanvas& ecv = doc.scene().canvases[size_t(c)];
            const std::string own =
                ecv.defaultFont.empty() ? std::string("System (8 x 16)") : "Canvas default (" + ecv.defaultFont + ")";
            ImRect ff =
                rows.row("lfont", "Font",
                         "The system font (8 x 16, fixed width) or one of the scene's fonts. Without one of its own, "
                         "a text element uses its canvas's default font.");
            nameRect("ui.font", ff);
            const std::string fl = e.font.empty() ? own : e.font;
            if (pickField("font", ff, icon::type, rgb(0xf2c25c), fl.c_str())) ImGui::OpenPopup("##fontmenu");
            ImGui::SetNextWindowPos(ImVec2(ff.Min.x, ff.Max.y + space::xs));
            pushMenuStyle();
            if (ImGui::BeginPopup("##fontmenu")) {
                const bool pickOwn =
                    menuItem(e.font.empty() ? icon::chevronRight : nullptr, color::accent, own.c_str());
                nameRect("ui.font/" + own, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                if (pickOwn) uic::editElement(doc, c, ei, [](UIElement& el) { el.font.clear(); });
                for (const splash::UIFont& uf : doc.scene().fonts) {
                    std::string meta = uf.bitmap.empty() ? std::to_string(uf.size) + " px" : "bitmap";
                    const bool picked = menuItem(e.font == uf.name ? icon::chevronRight : nullptr, color::accent,
                                                 uf.name.c_str(), meta.c_str());
                    nameRect("ui.font/" + uf.name, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                    if (picked) uic::editElement(doc, c, ei, [&](UIElement& el) { el.font = uf.name; });
                }
                ImGui::EndPopup();
            }
            popMenuStyle();
            // The width of the font it draws with (its own or its canvas's default).
            const int tw = uic::textWidth(doc.scene(), m_assets,
                                          splash::effectiveFont(doc.scene().canvases[size_t(c)], e), shownText);
            if (reportLayout) {
                // Scripted tests: what the Font field shows and the width it resolves to.
                const std::string line = fl + " width " + std::to_string(tw);
                if (m_elFontReported != line) {
                    std::printf("uicanvas: element font %s\n", (m_elFontReported = line).c_str());
                    std::fflush(stdout);
                }
            }
            char info[96];
            std::snprintf(info, sizeof info, "%d px wide, %d of %d bytes", tw,
                          int(std::min<size_t>(shownText.size(), 999)), uic::kTextMax);
            text(dl, ImVec2(x0 + space::sm + rows.lw, rows.y - 4), f.regular, type::caption, color::textFaint, info);
            rows.y += 16;
            alignRow(rows, doc, c, {ei}, e.align);
        }
        if (e.type == UIElementType::Triangle) {
            // The points, in pixels from the rect's top-left corner; they scale with it.
            const uic::Rect dr = uic::drawn(e, s);
            const auto pts = splash::uiTrianglePoints(e, 0, 0, dr.w, dr.h);
            static const char* const kPoint[] = {"Point A", "Point B", "Point C"};
            for (int i = 0; i < 3; i++) {
                auto setPoint = [this, i](size_t axis) {
                    return [this, i, axis](UIElement& el, int v) {
                        const uic::Rect q = uic::drawn(el, m_screen);
                        el.points[size_t(i)][axis] = std::clamp(float(v) / float(axis ? q.h : q.w), 0.0f, 1.0f);
                    };
                };
                pair(("pt" + std::to_string(i)).c_str(), kPoint[i],
                     "In pixels from the top-left corner of the triangle's rect, kept inside it. Resizing the rect "
                     "scales it. "
                     "Drag the round handle on the canvas, or type.",
                     pts[size_t(i)][0], pts[size_t(i)][1], "X", "Y", setPoint(0), setPoint(1));
            }
        }
        if (splash::takesTexture(e)) {
            const bool tri = e.type == UIElementType::Triangle;
            // Sheet: a scene sprite sheet this image shows one cell of (its
            // texture, bit depth and cutout then stand in for the image's own).
            const auto& sheets = doc.scene().spriteSheets;
            ImRect shf = rows.row(
                "lsheet", "Sheet",
                tri ? "None, or a scene sprite sheet: the triangle then shows one of its cells, from the sheet's "
                      "texture (packed once for both)."
                    : "None, or a scene sprite sheet: the image then shows one of its cells, from the sheet's "
                      "texture (packed once for both). Lua's UI.SetFrame steps through the cells while playing.");
            nameRect("ui.sheet", shf);
            {
                std::vector<const char*> items{"None"};
                int cur = 0;
                for (size_t k = 0; k < sheets.size(); k++) {
                    items.push_back(sheets[k].name.c_str());
                    if (sheets[k].name == e.sheet) cur = int(k) + 1;
                }
                const std::string shown = e.sheet.empty() ? std::string("None")
                                          : cur           ? e.sheet
                                                          : e.sheet + " (missing)";
                const int picked =
                    dropdownMenu("ui.sheet", shf, icon::image, shown.c_str(), items, e.sheet.empty() ? 0 : cur);
                if (picked == 0)
                    uic::setImageSheet(doc, c, ei, "");
                else if (picked > 0)
                    uic::setImageSheet(doc, c, ei, sheets[size_t(picked - 1)].name);
            }
            const splash::SpriteSheet* sheet = uic::imageSheet(doc.scene(), e);
            std::string sheetLine = "none";
            if (!e.sheet.empty() && sheet) {
                static const uic::Assets::Texture none;
                const uic::Assets::Texture& t =
                    sheet->texture.empty() ? none : m_assets.texture(sheet->texture, sheet->bitDepth, true);
                const int cw = std::max(1, sheet->cellW), ch = std::max(1, sheet->cellH);
                const int cols = t.width / cw, rows_ = t.height / ch, cells = cols * rows_;
                const uic::Rect lr = uic::layout(e, s);
                rows.y += 4;
                char info[128];
                if (t.error.empty() && cells > 0)
                    std::snprintf(info, sizeof info, "cell %d of %d, %d x %d texels%s", e.cell, cells, cw, ch,
                                  e.cell >= cells ? ": outside the sheet" : "");
                else
                    std::snprintf(
                        info, sizeof info, "%s",
                        sheet->texture.empty() ? "The sheet has no texture" : "The sheet's texture cannot be read");
                text(dl, ImVec2(x0 + space::sm + rows.lw, rows.y - 4), f.regular, type::caption,
                     e.cell >= cells ? color::bad : color::textFaint, info);
                if (button("ui.snapsize", ImVec2(x1 - space::sm - 100, rows.y - 8), nullptr, "Snap size",
                           ButtonKind::Ghost, nullptr,
                           "Sets the size to one cell of the sheet, one texel per screen pixel."))
                    uic::snapImageToCell(doc, c, ei, m_screen);
                rows.y += 26;
                sheetLine = e.sheet + " cell " + std::to_string(e.cell) + " of " + std::to_string(cells) + " grid " +
                            std::to_string(cols) + "x" + std::to_string(rows_) + " size " + std::to_string(lr.w) + "x" +
                            std::to_string(lr.h);
                if (t.error.empty() && cells > 0) {
                    // The cell picker: the whole sheet as the PS1 shows it, the
                    // grid over it and the image's cell outlined. Click a cell.
                    if (m_sheetKey != sheet->texture + "|" + std::to_string(int(sheet->bitDepth)) + "|" +
                                          std::to_string(doc.assetsId()) ||
                        !m_sheetTex) {
                        m_sheetKey = sheet->texture + "|" + std::to_string(int(sheet->bitDepth)) + "|" +
                                     std::to_string(doc.assetsId());
                        std::vector<uint32_t> px(size_t(t.width) * size_t(t.height), 0);
                        auto ex = [](int c5) { return uint32_t((c5 << 3) | (c5 >> 2)); };
                        for (size_t k = 0; k < px.size(); k++)
                            if (const uint16_t w = t.words[k])
                                px[k] =
                                    0xff000000u | (ex((w >> 10) & 31) << 16) | (ex((w >> 5) & 31) << 8) | ex(w & 31);
                        if (!m_sheetTex) glGenTextures(1, &m_sheetTex);
                        glBindTexture(GL_TEXTURE_2D, m_sheetTex);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
                        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, t.width, t.height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                                     px.data());
                        glBindTexture(GL_TEXTURE_2D, 0);
                    }
                    const float pad = space::sm, availW = x1 - x0 - 2 * space::sm - 2 * pad, maxH = 240;
                    const float fit = std::min(availW / t.width, maxH / t.height);
                    const float z = fit >= 1 ? std::floor(fit) : fit;
                    const ImVec2 box0(x0 + space::sm, rows.y);
                    const ImRect box(box0, ImVec2(x1 - space::sm, rows.y + t.height * z + 2 * pad));
                    dl->AddRectFilled(box.Min, box.Max, rgb(0x14171c), radius::field);
                    dl->AddRect(box.Min, box.Max, color::border, radius::field);
                    const ImVec2 so(std::floor(box.GetCenter().x - t.width * z * 0.5f), box.Min.y + pad);
                    const ImRect sr(so, so + ImVec2(t.width * z, t.height * z));
                    nameRect("ui.sheetcells", sr);
                    dl->PushClipRect(sr.Min, sr.Max, true);
                    const float sq = std::max(4.0f, std::min(8.0f, cw * z / 2));
                    for (float cy = sr.Min.y; cy < sr.Max.y; cy += sq)
                        for (float cx = sr.Min.x; cx < sr.Max.x; cx += sq)
                            dl->AddRectFilled(ImVec2(cx, cy), ImVec2(cx + sq, cy + sq),
                                              (int((cx - sr.Min.x) / sq) + int((cy - sr.Min.y) / sq)) % 2
                                                  ? rgb(0x2a2f39)
                                                  : rgb(0x1f232b));
                    dl->PopClipRect();
                    ui::addTextureImage(dl, (ImTextureID)(intptr_t)m_sheetTex, sr.Min, sr.Max);
                    for (int k = 1; k < cols; k++)
                        dl->AddLine(ImVec2(sr.Min.x + k * cw * z, sr.Min.y), ImVec2(sr.Min.x + k * cw * z, sr.Max.y),
                                    rgb(0xffffff, 70));
                    for (int k = 1; k < rows_; k++)
                        dl->AddLine(ImVec2(sr.Min.x, sr.Min.y + k * ch * z), ImVec2(sr.Max.x, sr.Min.y + k * ch * z),
                                    rgb(0xffffff, 70));
                    auto cellRect = [&](int k) {
                        const ImVec2 m(sr.Min.x + (k % cols) * cw * z, sr.Min.y + (k / cols) * ch * z);
                        return ImRect(m, m + ImVec2(cw * z, ch * z));
                    };
                    for (int k = 0; k < cells && k < 256; k++)
                        nameRect("ui.sheetcell/" + std::to_string(k), cellRect(k));
                    const Hit h = interact("ui.sheetcells", sr);
                    if (h.hovered) {
                        const ImVec2 m = ImGui::GetIO().MousePos;
                        const int hc = std::clamp(int((m.x - sr.Min.x) / (cw * z)), 0, cols - 1) +
                                       std::clamp(int((m.y - sr.Min.y) / (ch * z)), 0, rows_ - 1) * cols;
                        const ImRect hr = cellRect(hc);
                        dl->AddRectFilled(hr.Min, hr.Max, rgb(0xffffff, 28));
                        if (h.clicked && hc != e.cell && hc < 256) uic::setImageCell(doc, c, ei, hc);
                    }
                    if (e.cell >= 0 && e.cell < cells) {
                        const ImRect now = cellRect(e.cell);
                        dl->AddRect(now.Min - ImVec2(1, 1), now.Max + ImVec2(1, 1), color::accentHover, 0.0f, 0, 2.0f);
                    }
                    rows.y = box.Max.y + space::xs;
                    text(dl, ImVec2(x0 + space::sm, rows.y), f.regular, type::caption, color::textFaint,
                         "PS1 colours at the sheet's bit depth. Click a cell to show it.");
                    rows.y += 18 + space::sm;
                }
                if (!tri && (!sheet->anims.empty() || !e.anim.empty())) {
                    ImRect af = rows.row("lanim", "Animation",
                                         "None, or one of the sheet's animations. It plays while the image is shown. "
                                         "Whether it loops is set in the sheet. Lua starts and stops it with "
                                         "UI.PlayAnim and UI.StopAnim. The canvas here keeps showing the cell. On a "
                                         "loading screen it moves while the disc is read, if it plays at start.");
                    nameRect("ui.anim", af);
                    std::vector<const char*> items{"None"};
                    int cur = e.anim.empty() ? 0 : -1;
                    for (size_t k = 0; k < sheet->anims.size(); k++) {
                        items.push_back(sheet->anims[k].name.c_str());
                        if (!e.anim.empty() && sheet->anims[k].name == e.anim) cur = int(k) + 1;
                    }
                    const std::string shown = e.anim.empty() ? "None" : cur < 0 ? e.anim + " (missing)" : e.anim;
                    const int picked = dropdownMenu("ui.anim", af, nullptr, shown.c_str(), items, cur);
                    if (picked >= 0 && picked != cur)
                        uic::editElement(doc, c, ei, [&](UIElement& el) {
                            el.anim = picked == 0 ? std::string() : sheet->anims[size_t(picked - 1)].name;
                            if (el.anim.empty()) el.animAtStart = true;
                        });
                    if (!e.anim.empty()) {
                        ImRect sf =
                            rows.row("lanimstart", "Play at start",
                                     "On: it plays from the first time the image is shown. Off: the image shows "
                                     "the cell until a script calls UI.PlayAnim.");
                        const ImRect sw(ImVec2(sf.Min.x, sf.GetCenter().y - 8),
                                        ImVec2(sf.Min.x + 30, sf.GetCenter().y + 8));
                        nameRect("ui.animstart", sw);
                        if (toggle("animstart", sw, e.animAtStart))
                            uic::editElement(doc, c, ei, [](UIElement& el) { el.animAtStart = !el.animAtStart; });
                    }
                }
            } else if (!e.sheet.empty()) {
                sheetLine = e.sheet + " missing";
            }
            if (reportLayout && m_sheetReported != sheetLine) {
                // Scripted tests: what the Sheet row and the cell picker show.
                std::printf("uicanvas: image sheet %s\n", (m_sheetReported = sheetLine).c_str());
                std::fflush(stdout);
            }
            if (e.sheet.empty()) {
                ImRect pf = rows.row(
                    "ltex", "Texture",
                    tri ? "Empty for a plain colour, or a project-relative image file. Browse copies one from outside "
                          "into textures/."
                        : "A project-relative image file. Browse copies one from outside into textures/.");
                std::string p;
                ImRect tfield(pf.Min, ImVec2(pf.Max.x - size::field - space::xs, pf.Max.y));
                const ImRect browse(ImVec2(pf.Max.x - size::field, pf.Min.y), pf.Max);
                nameRect("ui.tex", tfield);  // scripted tests
                textureField.rect = tfield;
                textureField.rect.ClipWith(ImRect(dl->GetClipRectMin(), dl->GetClipRectMax()));
                textureField.canvas = c, textureField.element = ei;
                nameRect("ui.texbrowse", browse);
                textField("tex", tfield, e.texture, "textures/hud.png",
                          forElement(doc, c, ei, [c, ei](editor::Document& d, const std::string& p) {
                              uic::editElement(d, c, ei, [&](UIElement& el) { el.texture = p; });
                          }));
                if (iconButton("texbrowse", browse, icon::folderOpen, false, "Pick an image")) {
                    {
                        std::lock_guard<std::mutex> lock(g_texMutex);
                        g_texCanvas = c, g_texElement = ei;
                    }
                    static const SDL_DialogFileFilter images[] = {{"Images", "png;jpg;jpeg;bmp;tga;gif"}};
                    // It opens in the project, where the textures are (#160).
                    const std::u8string root8 = doc.projectRoot().u8string();
                    const std::string root(root8.begin(), root8.end());
                    ui::showOpenFileDialog("ui-texture", onTexturePicked, nullptr, images, 1,
                                           root.empty() ? nullptr : root.c_str(), false);
                }
                if (!e.texture.empty()) {
                    const uic::Assets::Texture& t = m_assets.texture(e.texture, e.bitDepth, e.cutout);
                    if (t.error.empty() && t.width > 0) {
                        char info[64];
                        std::snprintf(info, sizeof info, "%d x %d texels", t.width, t.height);
                        text(dl, ImVec2(x0 + space::sm + rows.lw, rows.y - 4), f.regular, type::caption,
                             color::textFaint, info);
                        const uic::Rect lr = uic::layout(e, s);
                        if ((lr.w != t.width || lr.h != t.height) &&
                            button("native", ImVec2(x1 - space::sm - 120, rows.y - 8), nullptr, "Native size",
                                   ButtonKind::Ghost, nullptr,
                                   "Sets the size to the texture's, one texel per screen pixel."))
                            uic::editElement(doc, c, ei, [&](UIElement& el) {
                                uic::Rect q = uic::layout(el, m_screen);
                                q.w = t.width;
                                q.h = t.height;
                                uic::place(el, q, m_screen);
                            });
                        rows.y += 22;
                    }
                }
                if (!tri || !e.texture.empty()) {
                    ImRect bf =
                        rows.row("lbpp", "Bit depth", "4 and 8 bpp use a palette (16 and 256 colours) and less VRAM.");
                    const int cur = e.bitDepth == splash::BitDepth::Bpp4   ? 0
                                    : e.bitDepth == splash::BitDepth::Bpp8 ? 1
                                                                           : 2;
                    const int picked = dropdownMenu("bpp", bf, nullptr,
                                                    cur == 0   ? "4 bpp"
                                                    : cur == 1 ? "8 bpp"
                                                               : "16 bpp",
                                                    {"4 bpp", "8 bpp", "16 bpp"}, cur);
                    if (picked >= 0 && picked != cur)
                        uic::editElement(doc, c, ei, [&](UIElement& el) {
                            el.bitDepth = picked == 0   ? splash::BitDepth::Bpp4
                                          : picked == 1 ? splash::BitDepth::Bpp8
                                                        : splash::BitDepth::Bpp16;
                        });
                    ImRect cf = rows.row("lcut", "Cutout",
                                         "Transparent texels (alpha under half) are left out instead of drawn black.");
                    if (toggle(
                            "cut",
                            ImRect(ImVec2(cf.Min.x, cf.GetCenter().y - 8), ImVec2(cf.Min.x + 30, cf.GetCenter().y + 8)),
                            e.cutout))
                        uic::editElement(doc, c, ei, [](UIElement& el) { el.cutout = !el.cutout; });
                }
                if (!e.texture.empty()) {
                    // What the console will show, next to the source, at the bit depth
                    // and cutout above: like the mesh inspector, after its settings.
                    rows.y += texturePreview(m_texPreview, dl, x0 + space::sm, x1 - space::sm, rows.y, doc, e.texture,
                                             e.bitDepth, e.cutout) +
                              space::sm;
                    rows.y += textureKeyRow(dl, x0 + space::sm, x1 - space::sm, rows.y, doc, e.texture, "ui.texkey",
                                            &m_texPreview);
                    if (!e.cutout && editor::textureSettings(doc, e.texture).settings.transparent) {
                        text(dl, ImVec2(x0 + space::sm, rows.y), f.regular, type::caption, color::warn,
                             "Needs Cutout: without it these texels are drawn.");
                        rows.y += 20;
                    }
                    if (reportLayout && m_texPreview.shown != m_texPreviewReported) {
                        // Scripted tests: what the preview shows when that changes.
                        m_texPreviewReported = m_texPreview.shown;
                        if (!m_texPreview.shown.empty()) {
                            std::printf("uicanvas: texpreview %s\n", m_texPreview.shown.c_str());
                            std::fflush(stdout);
                        }
                    }
                }
            }
        }
        if (e.type == UIElementType::Triangle) {
            // The texel under each point, when there is a texture to count them on.
            const splash::SpriteSheet* sh = uic::imageSheet(doc.scene(), e);
            int tw = 0, th = 0;
            if (sh && !sh->texture.empty()) {
                tw = sh->cellW, th = sh->cellH;
            } else if (e.sheet.empty() && !e.texture.empty()) {
                const uic::Assets::Texture& t = m_assets.texture(e.texture, e.bitDepth, e.cutout);
                if (t.error.empty()) tw = t.width, th = t.height;
            }
            if (tw > 0 && th > 0) {
                const auto uv = e.uv ? *e.uv : e.points;
                static const char* const kUv[] = {"Texel A", "Texel B", "Texel C"};
                for (int i = 0; i < 3; i++) {
                    auto setUv = [i](size_t axis, int size) {
                        return [i, axis, size](UIElement& el, int v) {
                            if (!el.uv) el.uv = el.points;
                            (*el.uv)[size_t(i)][axis] = std::clamp(float(v) / float(size), 0.0f, 1.0f);
                        };
                    };
                    pair(("uv" + std::to_string(i)).c_str(), kUv[i],
                         "The texel of the texture under this point. Until one is set, the texture lies over the rect "
                         "and the points cut "
                         "their triangle out of it.",
                         int(std::lround(uv[size_t(i)][0] * float(tw))), int(std::lround(uv[size_t(i)][1] * float(th))),
                         "U", "V", setUv(0, tw), setUv(1, th));
                }
                if (e.uv) {
                    if (button("ui.uvreset", ImVec2(x1 - space::sm - 140, rows.y), nullptr, "Lay over the rect",
                               ButtonKind::Ghost, nullptr,
                               "The texture lies over the rect again and the points cut their triangle out of it."))
                        uic::editElement(doc, c, ei, [](UIElement& el) { el.uv.reset(); });
                    rows.y += 30;
                }
            }
            static const char* const kColour[] = {"Colour A", "Colour B", "Colour C"};
            for (int i = 0; i < 3; i++)
                m_colourOpen |= colourRow(
                    doc, rows, ("vc" + std::to_string(i)).c_str(), kColour[i],
                    "Multiplies the colour below by this / 128 at the point: #808080 leaves it as it is, white doubles "
                    "it. Different ones shade across the triangle.",
                    e.vertexColors[size_t(i)],
                    [i](UIElement& el, const std::array<float, 3>& v) { el.vertexColors[size_t(i)] = v; }, c, {ei});
        }
        if (e.type == UIElementType::Progress) {
            ImRect vf = rows.row("lval", "Value",
                                 "How full the bar is, 0 to 100. Lua's UI.SetProgress changes it while playing.");
            number("val", vf, e.value, "%", 0, nullptr, [](UIElement& el, int v) { el.value = v; });
            m_colourOpen |= colourRow(doc, rows, "bg", "Background", "The empty part of the bar.", e.background,
                                      [](UIElement& el, const std::array<float, 3>& v) { el.background = v; }, c, {ei});
        }
        const bool tinted = e.type == UIElementType::Image ||
                            (e.type == UIElementType::Triangle && !(e.texture.empty() && e.sheet.empty()));
        m_colourOpen |= colourRow(doc, rows, "col",
                                  tinted                              ? "Tint"
                                  : e.type == UIElementType::Progress ? "Fill"
                                                                      : "Colour",
                                  tinted ? "Multiplies the texture by colour/128: #808080 shows it as it is."
                                         : "Cut to 15-bit colour on the PS1, as the preview shows.",
                                  e.color, [](UIElement& el, const std::array<float, 3>& v) { el.color = v; }, c, {ei});
        blendRow(rows, doc, c, {ei}, splash::blendable(cv, e), e.blend);
        rows.gap();
    }
    scrollInspector(dl, r, top0, rows.y, m_elScroll);
}

}  // namespace ui
