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
#include "project_file.hh"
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

std::vector<std::string> CanvasView::fontFiles(const editor::Document& doc) {
    // The asset browser's listing of the project; walked again at most every two seconds.
    const double now = ImGui::GetTime();
    if (m_fontFiles.project() != doc.projectRoot() || now - m_fontFilesAt > 2.0) {
        m_fontFilesAt = now;
        if (!doc.projectRoot().empty()) m_fontFiles.scan(doc.projectRoot());
    }
    std::vector<std::string> out;
    for (const editor::AssetEntry& e : m_fontFiles.entries())
        if (e.type == editor::AssetType::Font) out.push_back(e.path);
    for (const editor::AssetEntry& e : m_fontFiles.entries())
        if (e.type != editor::AssetType::Folder && uic::isBitmapFontFile(e.path)) out.push_back(e.path);
    return out;
}

void CanvasView::readShared(const editor::Document& doc) {
    const double now = ImGui::GetTime();
    if (m_sharedOf == doc.projectRoot() && now - m_sharedAt <= 1.0) return;
    m_sharedOf = doc.projectRoot();
    m_sharedAt = now;
    m_canShare = !splash::findProjectFile(m_sharedOf).empty();
    m_shared = splash::readProjectFonts(m_sharedOf);
}

// The Scene fonts section: each font's name, file, size (or bitmap cells), what
// the export makes of it and a sample line; Add font under them.
void CanvasView::fontsSection(ImDrawList* dl, float x0, float x1, float* yp, editor::Document& doc) {
    Fonts& f = fonts();
    const std::vector<splash::UIFont>& fl = doc.scene().fonts;
    const int n = int(fl.size());
    readShared(doc);
    auto say = [](const std::string& line) {
        std::printf("uicanvas: %s\n", line.c_str());
        std::fflush(stdout);
    };

    // What each font builds to: the info line, the scripted line.
    struct Built {
        const splash::FontSheet* sheet = nullptr;
        std::string error, info, line;
    };
    std::vector<Built> built(static_cast<size_t>(n));
    for (int i = 0; i < n; i++) {
        const splash::UIFont& uf = fl[size_t(i)];
        Built& b = built[size_t(i)];
        const bool bitmap = !uf.bitmap.empty();
        if (uf.source.empty() && uf.bitmap.empty())
            b.error = "no source file: pick a .ttf, .otf or .png";
        else
            b.sheet = m_assets.font(doc.scene(), uf.name, &b.error);
        if (b.sheet) {
            const splash::FontSheet& sh = *b.sheet;
            const size_t vram = sh.vramBytes().size();
            char info[160];
            std::snprintf(info, sizeof info, "%d x %d cells of %d x %d, sheet 256 x %d, VRAM %zu bytes",
                          256 / std::max(1, sh.glyphWidth), sh.height / std::max(1, sh.glyphHeight), sh.glyphWidth,
                          sh.glyphHeight, sh.height, vram);
            b.info = info;
            b.line = "fonts: " + std::to_string(i) + " " + uf.name +
                     (bitmap ? " bitmap " + uf.bitmap + " " + std::to_string(uf.glyphWidth) + "x" +
                                   std::to_string(uf.glyphHeight)
                             : " ttf " + uf.source + " " + std::to_string(uf.size) + "px") +
                     " vram " + std::to_string(vram);
        } else {
            if (b.error.empty()) b.error = "cannot be built";
            b.info = b.error;
            b.line = "fonts: " + std::to_string(i) + " " + uf.name + " error " + b.error;
        }
    }
    if (reportLayout) {
        // Scripted tests: each font's line and the count, when they change.
        m_fontsReported.resize(size_t(n));
        for (int i = 0; i < n; i++)
            if (m_fontsReported[size_t(i)] != built[size_t(i)].line)
                say(m_fontsReported[size_t(i)] = built[size_t(i)].line);
        const std::string count =
            "fonts: count " + std::to_string(n) + (n < uic::kMaxFonts ? " add enabled" : " add disabled");
        if (m_fontsCountReported != count) say(m_fontsCountReported = count);
    }

    Rows rows{dl, x0, x1, *yp};
    if (!rows.sectionHead("cvfonts", icon::type, rgb(0xf2c25c), "Scene fonts")) {
        *yp = rows.y;
        return;
    }
    if (fl.empty()) {
        text(dl, ImVec2(x0 + space::sm, rows.y), f.regular, type::label, color::textFaint,
             "Only the system font (8 x 16).");
        rows.y += 24;
    }
    std::vector<std::string> files;
    bool listed = false;
    auto list = [&]() -> const std::vector<std::string>& {
        if (!listed) files = fontFiles(doc), listed = true;
        return files;
    };
    int remove = -1, share = -1;
    for (int i = 0; i < n; i++) {
        const splash::UIFont& uf = fl[size_t(i)];
        const Built& b = built[size_t(i)];
        const std::string id = "cvfont." + std::to_string(i);
        ImGui::PushID(i);

        // A line per font: which one, how many text elements use it, Delete.
        const int uses = uic::fontUses(doc.scene(), uf.name);
        char head[96];
        std::snprintf(head, sizeof head, "%s %d of %d   %s", uf.shared ? "Shared" : "Font", i + 1, n,
                      uses == 0   ? "unused"
                      : uses == 1 ? "used by 1 text element"
                                  : (std::to_string(uses) + " text elements").c_str());
        text(dl, ImVec2(x0 + space::sm, rows.y + 8), f.medium, type::caption, color::textDim, head);
        const char* delTip =
            "Removes the font. Text elements and canvases that use it go back to the system font (a text element "
            "to its canvas's default font, if that is another). Ctrl+Z brings them back.";
        const float dw = buttonWidth(icon::trash, "Delete");
        if (button((id + ".delete").c_str(), ImVec2(x1 - space::sm - dw, rows.y), icon::trash, "Delete",
                   ButtonKind::Ghost, nullptr, delTip))
            remove = i;
        // Shared with the project's other scenes, or this scene's own.
        const float sq = size::field + 6;
        const ImRect sr(ImVec2(x1 - space::sm - dw - space::xs - sq, rows.y),
                        ImVec2(x1 - space::sm - dw - space::xs, rows.y + sq));
        nameRect(id + ".share", sr);
        const char* shareTip = !m_canShare && !uf.shared
                                   ? "Sharing a font with the project's other scenes needs a project file: make one in "
                                     "the inspector's Project settings tab."
                               : uf.shared ? "Shared with the project: saving this scene changes the font in every "
                                             "scene that uses it. Click to keep a "
                                             "copy of this scene's own."
                                           : "Shares the font with the project's other scenes, once this scene is "
                                             "saved. When the project has a font "
                                             "of this name already, that one is used.";
        ImGui::BeginDisabled(!m_canShare && !uf.shared);
        if (iconButton((id + ".sharebtn").c_str(), sr, icon::link, uf.shared, shareTip)) share = i;
        ImGui::EndDisabled();
        rows.y += size::field + 6 + space::xs;

        // Name: text elements refer to the font by it, so a rename renames theirs.
        ImRect nf = rows.row(
            "lfname", "Name",
            uf.shared
                ? "What text elements pick the font by. A new name makes this a new font of the project's: other "
                  "scenes keep "
                  "the old one."
                : "What text elements pick the font by. Renaming it renames it in every text element that uses it.");
        nameRect(id + ".name", nf);
        // A late commit renames font i only while it still has the name the edit began from.
        textField(
            "fname", nf, uf.name, "(unnamed)",
            [this, say, &doc, i, from = uf.name, root = doc.projectRoot()](const std::string& typed) {
                const std::vector<splash::UIFont>& fonts = doc.scene().fonts;
                if (doc.projectRoot() != root || i < 0 || size_t(i) >= fonts.size() || fonts[size_t(i)].name != from)
                    return;
                std::string why;
                if (!uic::renameFont(doc, i, typed, &why) && !why.empty()) {
                    notice("Font not renamed: " + why, true);
                    if (reportLayout) say("fonts: rename refused: " + why);
                }
            });

        // The file: a TTF/OTF rasterised at Size, or a 256-wide bitmap PNG.
        const bool bitmap = !uf.bitmap.empty();
        ImRect sf = rows.row("lfsrc", "Source",
                             "A project .ttf or .otf, rasterised at Size, or a 256-wide .png of glyph cells "
                             "(characters 32 to 127 in rows).");
        nameRect(id + ".source", sf);
        {
            // A drop target for main_screen (#285).
            ImRect drop = sf;
            drop.ClipWith(ImRect(dl->GetClipRectMin(), dl->GetClipRectMax()));
            fontFields.push_back({drop, i});
        }
        const std::string shown = bitmap ? uf.bitmap : uf.source.empty() ? std::string("pick a source") : uf.source;
        if (pickField("fsrc", sf, bitmap ? icon::image : icon::type, rgb(0xf2c25c), shown.c_str()))
            ImGui::OpenPopup("##fontsrcmenu");
        // The menu opens below the field, or above it when the list needs more room than there is below and
        // there is more above; capped to that room, it scrolls (#285).
        {
            const float margin = space::xs;
            const float below = ImGui::GetIO().DisplaySize.y - (sf.Max.y + space::xs) - margin,
                        above = sf.Min.y - space::xs - margin;
            float need = 0;
            if (ImGui::IsPopupOpen("##fontsrcmenu")) {
                const float rowsN = float(std::max<size_t>(1, list().size()));
                need =
                    space::sm * 2 + 2 + 22 * rowsN + space::xs * (rowsN - 1);  // menuItem rows, pushMenuStyle's padding
            }
            const bool up = need > below && above > below;
            if (up)
                ImGui::SetNextWindowPos(ImVec2(sf.Min.x, sf.Min.y - space::xs), ImGuiCond_Always, ImVec2(0, 1));
            else
                ImGui::SetNextWindowPos(ImVec2(sf.Min.x, sf.Max.y + space::xs));
            ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, std::max(up ? above : below, 60.0f)));
        }
        pushMenuStyle();
        if (ImGui::BeginPopup("##fontsrcmenu")) {
            const std::vector<std::string>& fs = list();
            if (fs.empty()) menuItem(nullptr, color::textDim, "No .ttf, .otf or .png in the project", nullptr, false);
            for (const std::string& p : fs) {
                const bool png = uic::isBitmapFontFile(p);
                const bool cur = png ? p == uf.bitmap : p == uf.source;
                const bool picked = menuItem(cur   ? icon::chevronRight
                                             : png ? icon::image
                                                   : icon::type,
                                             color::accent, p.c_str(), png ? "bitmap" : "TTF/OTF");
                if (cur && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY(0.5f);
                nameRect(id + ".source/" + p,
                         ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));  // --click @cvfont.N.source/<file>
                if (picked) uic::editFont(doc, i, [&](splash::UIFont& x) { uic::setFontFile(x, p); });
            }
            if (reportLayout) {
                // Scripted tests: where the open menu is and how far it scrolls.
                const ImVec2 mp = ImGui::GetWindowPos(), ms = ImGui::GetWindowSize();
                char line[160];
                std::snprintf(line, sizeof line,
                              "fonts: source menu %d at %.0f,%.0f %.0f,%.0f scroll %.0f of %.0f files %zu", i, mp.x,
                              mp.y, mp.x + ms.x, mp.y + ms.y, ImGui::GetScrollY(), ImGui::GetScrollMaxY(), fs.size());
                if (m_fontMenuReported != line) say(m_fontMenuReported = line);
            }
            ImGui::EndPopup();
        }
        popMenuStyle();
        if (bitmap)
            rows.y += textureKeyRow(dl, x0 + space::sm, x1 - space::sm, rows.y, doc, uf.bitmap, id + ".texkey");

        if (!bitmap) {
            ImRect zf = rows.row("lfsize", "Size", "Pixels per em the TTF/OTF is rasterised at, 4 to 64.");
            nameRect(id + ".size", zf);
            float v = float(uf.size);
            FieldEdit fe = numberField("fsize", zf, std::to_string(uf.size).c_str(), "px", 0, nullptr, &v, true);
            if (fe.changed)
                uic::editFont(
                    doc, i, [&](splash::UIFont& x) { x.size = std::clamp(int(std::lround(v)), 4, 64); },
                    "uifontsize" + id);
            if (fe.done) doc.endMerge();
        } else {
            ImRect gf =
                rows.row("lfcell", "Glyph", "The size of one character's cell in the PNG, in pixels (4 to 64 each).");
            const float half = (gf.GetWidth() - space::xs) * 0.5f;
            ImRect wf(gf.Min, ImVec2(gf.Min.x + half, gf.Max.y)), hf(ImVec2(gf.Max.x - half, gf.Min.y), gf.Max);
            nameRect(id + ".gw", wf);
            nameRect(id + ".gh", hf);
            float w = float(uf.glyphWidth), h = float(uf.glyphHeight);
            FieldEdit fw =
                numberField("fgw", wf, std::to_string(uf.glyphWidth).c_str(), nullptr, color::axisX, "W", &w, true);
            if (fw.changed)
                uic::editFont(
                    doc, i, [&](splash::UIFont& x) { x.glyphWidth = std::clamp(int(std::lround(w)), 4, 64); },
                    "uifontgw" + id);
            if (fw.done) doc.endMerge();
            FieldEdit fh =
                numberField("fgh", hf, std::to_string(uf.glyphHeight).c_str(), nullptr, color::axisY, "H", &h, true);
            if (fh.changed)
                uic::editFont(
                    doc, i, [&](splash::UIFont& x) { x.glyphHeight = std::clamp(int(std::lround(h)), 4, 64); },
                    "uifontgh" + id);
            if (fh.done) doc.endMerge();
            // Spacing, unless the scene file lists every advance itself.
            if (uf.advances.empty()) {
                ImRect mf = rows.row("lfmono", "Monospace", "Every character a full glyph cell wide, ink or not.");
                const ImRect mt(ImVec2(mf.Min.x, mf.GetCenter().y - 8), ImVec2(mf.Min.x + 30, mf.GetCenter().y + 8));
                nameRect(id + ".mono", mt);
                if (toggle("fmono", mt, uf.monospace))
                    uic::editFont(doc, i, [](splash::UIFont& x) { x.monospace = !x.monospace; });
                if (!uf.monospace) {
                    ImRect gp = rows.row("lfgap", "Gap",
                                         "Empty columns after each character's ink, 0 to 16; 0 makes them touch.");
                    nameRect(id + ".gap", gp);
                    float g = float(uf.gap);
                    FieldEdit fg = numberField("fgap", gp, std::to_string(uf.gap).c_str(), "px", 0, nullptr, &g, true);
                    if (fg.changed)
                        uic::editFont(
                            doc, i, [&](splash::UIFont& x) { x.gap = std::clamp(int(std::lround(g)), 0, 16); },
                            "uifontgap" + id);
                    if (fg.done) doc.endMerge();
                }
            }
        }

        ImRect lf = rows.row(
            "lfgrey", "Grey levels",
            "Keeps 15 levels of ink instead of one: a bitmap's brightness, a TTF's antialiasing. The text colour "
            "still tints them. Off, every inked texel is full white.");
        const ImRect gt(ImVec2(lf.Min.x, lf.GetCenter().y - 8), ImVec2(lf.Min.x + 30, lf.GetCenter().y + 8));
        nameRect(id + ".grey", gt);
        if (toggle("fgrey", gt, uf.greyLevels))
            uic::editFont(doc, i, [](splash::UIFont& x) { x.greyLevels = !x.greyLevels; });

        // What the export makes of it, or why it cannot: one line, the whole reason in its tooltip.
        {
            // Two lines, wrapped, reserved whether or not the text needs them.
            const ImVec2 at(x0 + space::sm + rows.lw, rows.y - 4);
            ImRect line(at, ImVec2(x1 - space::sm, at.y + 32));
            ImGui::PushClipRect(line.Min, line.Max, true);
            dl->AddText(f.regular, type::caption, at, b.sheet ? color::textFaint : color::warn, b.info.c_str(), nullptr,
                        line.GetWidth());
            ImGui::PopClipRect();
            nameRect(id + ".info", line);
            interact("finfo", line);
            tooltip(b.info.c_str());
            rows.y += 34;
        }

        // A sample line drawn the way the canvas draws custom-font text.
        rows.rowH = 52;
        ImRect pf =
            rows.row("lfsample", "Sample",
                     "The font as the PS1 draws it: white, one texel per pixel, shown at twice the size when it fits.");
        rows.rowH = 32;
        pf = ImRect(ImVec2(pf.Min.x, rows.y - 52 + 4), ImVec2(pf.Max.x, rows.y - 4));
        nameRect(id + ".sample", pf);
        dl->AddRectFilled(pf.Min, pf.Max, color::field, radius::field);
        dl->AddRect(pf.Min, pf.Max, color::border, radius::field);
        if (b.sheet && i < uic::kMaxFonts) {
            FontSample& smp = m_samples[size_t(i)];
            const std::string key = uf.name + "|" + uf.source + "|" + uf.bitmap + "|" + std::to_string(uf.size) + "|" +
                                    std::to_string(uf.glyphWidth) + "x" + std::to_string(uf.glyphHeight) + "|" +
                                    (uf.monospace ? "m" : "g" + std::to_string(uf.gap)) + "|" +
                                    (uf.greyLevels ? "grey|" : "") + std::to_string(doc.assetsId()) + "|" +
                                    doc.projectRoot().string();
            if (!smp.tex || smp.key != key) {
                uic::Screen size;
                std::vector<uint32_t> px =
                    uic::renderSample(doc.scene(), m_assets, uf.name, "AaBbCc 0123 !?", 0, &size);
                if (!smp.tex) glGenTextures(1, &smp.tex);
                glBindTexture(GL_TEXTURE_2D, smp.tex);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, size.w, size.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
                smp.key = key;
                smp.w = size.w;
                smp.h = size.h;
            }
            const float room = pf.GetHeight() - 8, wide = pf.GetWidth() - 2 * space::sm;
            const float scale = (smp.h * 2 <= room && smp.w * 2 <= wide) ? 2.0f : 1.0f;
            const ImVec2 o(std::floor(pf.Min.x + space::sm), std::floor(pf.GetCenter().y - smp.h * scale * 0.5f));
            ImGui::PushClipRect(pf.Min + ImVec2(1, 1), pf.Max - ImVec2(1, 1), true);
            ui::addTextureImage(dl, (ImTextureID)(intptr_t)smp.tex, o, o + ImVec2(smp.w * scale, smp.h * scale));
            ImGui::PopClipRect();
        } else {
            textCentered(dl, pf, f.regular, type::caption, color::textFaint, "No sample: the font cannot be built.");
        }
        rows.y += space::md;
        ImGui::PopID();
    }

    // Add font: from the project's first TTF/OTF; the export takes three at most.
    const bool canAdd = n < uic::kMaxFonts;
    const char* addTip = "A new font from the project's first .ttf or .otf; pick another file under Source.";
    if (canAdd) {
        if (button("cvfonts.add", ImVec2(x0 + space::sm, rows.y), icon::plus, "Add font", ButtonKind::Secondary,
                   nullptr, addTip)) {
            std::string first;
            for (const std::string& p : list())
                if (!uic::isBitmapFontFile(p)) {
                    first = p;
                    break;
                }
            uic::addFont(doc, first);
        }
    } else {
        // Shown but dead: the reason under it.
        ImRect br(ImVec2(x0 + space::sm, rows.y),
                  ImVec2(x0 + space::sm + buttonWidth(icon::plus, "Add font"), rows.y + size::field + 6));
        interact("cvfonts.add", br);
        nameRect("cvfonts.add", br);
        tooltip("The export takes at most 3 fonts per scene. Delete one to add another.");
        dl->AddRect(br.Min, br.Max, color::border, radius::button);
        text(dl, ImVec2(br.Min.x + space::md, br.GetCenter().y - type::icon * 0.5f - 1), f.medium, type::icon,
             color::textFaint, icon::plus);
        text(dl,
             ImVec2(br.Min.x + space::md + measure(f.medium, type::icon, icon::plus).x + space::sm - 2,
                    br.GetCenter().y - type::body * 0.5f - 1),
             f.medium, type::body, color::textFaint, "Add font");
    }
    // The project's fonts this scene does not have.
    if (canAdd) {
        std::vector<const splash::UIFont*> offer;
        for (const splash::UIFont& p : m_shared)
            if (std::none_of(fl.begin(), fl.end(), [&](const splash::UIFont& x) { return x.name == p.name; }))
                offer.push_back(&p);
        if (!offer.empty()) {
            const ImVec2 at(x0 + space::sm + buttonWidth(icon::plus, "Add font") + space::sm, rows.y);
            if (button("cvfonts.addshared", at, icon::link, "From project", ButtonKind::Secondary, nullptr,
                       "Adds a font the project's scenes share."))
                ImGui::OpenPopup("##fontsharedmenu");
            ImGui::SetNextWindowPos(ImVec2(at.x, at.y + size::field + 6 + space::xs));
            pushMenuStyle();
            if (ImGui::BeginPopup("##fontsharedmenu")) {
                for (const splash::UIFont* p : offer) {
                    const bool picked =
                        menuItem(p->bitmap.empty() ? icon::type : icon::image, color::accent, p->name.c_str(),
                                 p->bitmap.empty() ? (std::to_string(p->size) + " px").c_str() : "bitmap");
                    nameRect("cvfonts.addshared/" + p->name, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                    if (picked) uic::addSharedFont(doc, *p);
                }
                ImGui::EndPopup();
            }
            popMenuStyle();
        }
    }
    rows.y += size::field + 6 + space::xs;
    // Reserved either way so the layout under it does not move.
    if (!canAdd)
        text(dl, ImVec2(x0 + space::sm, rows.y), f.regular, type::caption, color::textFaint,
             "At most 3 fonts per scene.");
    rows.y += 18 + space::md;
    if (remove >= 0)
        uic::deleteFont(doc, remove);
    else if (share >= 0)
        uic::setFontShared(doc, share, !doc.scene().fonts[size_t(share)].shared, m_shared);
    *yp = rows.y;
}

}  // namespace ui
