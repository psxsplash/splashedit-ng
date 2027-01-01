#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <system_error>

#include "editor/document.hh"
#include "editor/ui_canvas.hh"
#include "editor/ui_canvas/internal.hh"
#include "font.hh"
#include "splashpack.hh"
#include "texture.hh"
#include "unitymath.hh"

namespace editor::uic {

using namespace detail;
using splash::UICanvas;
using splash::UIElement;
using splash::UIElementType;

// ---- Problems

std::vector<Problem> elementProblems(const Document& doc, int c, int ei, Screen s) {
    std::vector<Problem> out;
    if (!validElement(doc, c, ei)) return out;
    const splash::Scene& scene = doc.scene();
    const UIElement& e = scene.canvases[size_t(c)].elements[size_t(ei)];
    const std::string scr = std::to_string(s.w) + "x" + std::to_string(s.h);
    if (!e.unknown.empty()) {
        out.push_back(
            {"Unknown element type",
             "This build does not know this element's type. It stays in the scene file but is left out of the "
             "export; delete it if it is not needed."});
        return out;
    }

    // Over the runtime's budget.
    int before = 0;
    for (int i = 0; i < c; i++) before += int(scene.canvases[size_t(i)].elements.size());
    int total = 0;
    for (const UICanvas& cv : scene.canvases) total += int(cv.elements.size());
    if (total > kMaxElements && before + ei >= kMaxElements)
        out.push_back({"Over the element budget",
                       "The scene has " + std::to_string(total) + " UI elements and psxsplash loads at most " +
                           std::to_string(kMaxElements) + ", so the export fails. Delete " +
                           std::to_string(total - kMaxElements) + " elements, from this canvas or another."});
    if (ei >= kMaxCanvasElements)
        out.push_back({"Over the canvas budget", "A canvas holds at most " + std::to_string(kMaxCanvasElements) +
                                                     " elements. Move this one to another canvas or delete some."});

    // Where it lands.
    if (e.type == UIElementType::Line) {
        auto off = [&](const std::array<int, 2>& p) { return p[0] < 0 || p[1] < 0 || p[0] >= s.w || p[1] >= s.h; };
        const bool f = off(e.from), t = off(e.to);
        if (f || t)
            out.push_back({"Line off screen", std::string(f && t ? "Both endpoints are"
                                                          : f    ? "The From point is"
                                                                 : "The To point is") +
                                                  " outside the " + scr +
                                                  " screen, so the GPU clips the line there. Keep "
                                                  "X within 0.." +
                                                  std::to_string(s.w - 1) + " and Y within 0.." +
                                                  std::to_string(s.h - 1) + "."});
    } else {
        Rect r = layout(e, s);
        // An aligned text is drawn in the rect as it is, over its edges and the
        // screen's: only one wholly to a side of the screen is a mistake.
        if (e.type == UIElementType::Text && e.align != splash::UITextAlign::Left && r.x < s.w &&
            std::max(r.x, r.right()) >= 0) {
            r.x = 0;
            r.w = s.w;
        }
        if (r.w <= 0 || r.h <= 0) {
            out.push_back({"No size",
                           "Width and height must be at least 1 px; psxsplash draws it 1 px wide. Set W and H, or "
                           "drag a corner handle."});
        } else if (r.right() <= 0 || r.bottom() <= 0 || r.x >= s.w || r.y >= s.h) {
            const int nx = clampi(r.x, 0, std::max(0, s.w - r.w)), ny = clampi(r.y, 0, std::max(0, s.h - r.h));
            out.push_back({"Off screen",
                           "It is entirely outside the " + scr +
                               " screen and never shows. Drag it back on, or "
                               "move it to " +
                               std::to_string(nx) + ", " + std::to_string(ny) + ".",
                           Fix::MoveOnScreen});
        } else {
            if (e.type == UIElementType::Triangle) {
                // Nothing clips its rect: the drawing area cuts it at every edge.
                const auto p = splash::uiTrianglePoints(e, r.x, r.y, r.w, r.h);
                const auto [x0, x1] = std::minmax({p[0][0], p[1][0], p[2][0]});
                const auto [y0, y1] = std::minmax({p[0][1], p[1][1], p[2][1]});
                if (x1 - x0 > 1023 || y1 - y0 > 511 || x0 < -1024 || x1 > 1023 || y0 < -1024 || y1 > 1023)
                    out.push_back(
                        {"Too big",
                         "The PS1 draws no triangle wider than 1023 px or taller than 511, or with a point past "
                         "-1024..1023. Make it smaller."});
                else if (r.x < 0 || r.y < 0 || r.right() > s.w || r.bottom() > s.h)
                    out.push_back({"Partly off screen",
                                   "Part of its rect lies outside the " + scr +
                                       " screen; what is out there is cut off. Drag it back on if that is not meant.",
                                   Fix::MoveOnScreen});
            } else if (r.x < 0 || r.y < 0) {
                const bool l = r.x < 0;
                const int by = l ? -r.x : -r.y;
                out.push_back(
                    {l ? "Cut by the left edge" : "Cut by the top edge",
                     std::string("It starts ") + std::to_string(by) + " px past the " + (l ? "left" : "top") +
                         " edge, so psxsplash draws it " + std::to_string(by) + " px " + (l ? "narrower" : "shorter") +
                         (e.type == UIElementType::Image ? " and squashes the whole image into what is left" : "") +
                         ". Move it " + std::to_string(by) + " px " + (l ? "right" : "down") + ".",
                     Fix::MoveOnScreen});
            }
            if (e.type != UIElementType::Triangle && (r.right() > s.w || r.bottom() > s.h)) {
                const bool rt = r.right() > s.w;
                const int by = rt ? r.right() - s.w : r.bottom() - s.h;
                out.push_back({rt ? "Past the right edge" : "Past the bottom edge",
                               std::to_string(by) + " px of it lie past the " + (rt ? "right" : "bottom") +
                                   " edge of the " + scr + " screen and are cut off. Move it " + std::to_string(by) +
                                   " px " + (rt ? "left" : "up") + " or make it " + std::to_string(by) + " px " +
                                   (rt ? "narrower" : "shorter") + ".",
                               Fix::MoveOnScreen});
            }
        }
    }

    // Per type.
    if (e.type == UIElementType::Text) {
        if (e.text.size() > size_t(kTextMax)) {
            std::string kept = truncateBytes(e.text, kTextMax);
            out.push_back({"Text too long",
                           "The export keeps the first " + std::to_string(kTextMax) + " bytes and drops \"" +
                               e.text.substr(kept.size()) + "\". Shorten it by " +
                               std::to_string(e.text.size() - kept.size()) + " characters.",
                           Fix::TrimText});
        }
        for (unsigned char ch : e.text)
            if (ch < 0x20 || ch > 0x7E) {
                out.push_back({"Characters it cannot draw",
                               "psxsplash draws ASCII only (letters, digits, punctuation); anything else shows as '?'. "
                               "Replace accented letters and symbols.",
                               Fix::AsciiText});
                break;
            }
        // The font it draws with: its own, else its canvas's default (whose
        // absence the canvas reports).
        const std::string& fontName = splash::effectiveFont(scene.canvases[size_t(c)], e);
        const splash::UIFont* font = nullptr;
        for (const splash::UIFont& f : scene.fonts)
            if (f.name == fontName) font = &f;
        if (!e.font.empty() && !font)
            out.push_back({"No such font",
                           "The scene has no font named '" + e.font +
                               "', so the export fails. Pick one of the scene's fonts, or System.",
                           Fix::SystemFont});
        if (font) {
            // Custom-font glyphs are white tinted by colour/128: channels above half clip.
            const uint8_t r8 = byteOf(e.color[0]), g8 = byteOf(e.color[1]), b8 = byteOf(e.color[2]);
            auto shown = [](uint8_t c) { return uint8_t(std::min(255, int(c) * 2)); };
            const bool clips = (r8 > 128 && r8 < 255) || (g8 > 128 && g8 < 255) || (b8 > 128 && b8 < 255);
            if (clips)
                out.push_back(
                    {"Shows lighter than its colour",
                     "psxsplash tints the white glyphs of a custom font by colour/128, which doubles it: this "
                     "text shows as " +
                         hexOf(shown(r8), shown(g8), shown(b8)) + ", not " + hexOf(r8, g8, b8) + ". For " +
                         hexOf(r8, g8, b8) + " set Colour to " +
                         hexOf(uint8_t((r8 + 1) / 2), uint8_t((g8 + 1) / 2), uint8_t((b8 + 1) / 2)) + ".",
                     Fix::HalveColour});
        }
    }
    if (e.type == UIElementType::Triangle) {
        const Rect r = drawn(e, s);
        const auto p = splash::uiTrianglePoints(e, r.x, r.y, r.w, r.h);
        if ((p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) == (p[1][1] - p[0][1]) * (p[2][0] - p[0][0]))
            out.push_back({"Flat triangle",
                           "Its three points lie on one line, so nothing shows. Drag one of its round handles away "
                           "from the line."});
    }
    if (e.type == UIElementType::Image ||
        (e.type == UIElementType::Triangle && !(e.sheet.empty() && e.texture.empty()))) {
        if (!e.sheet.empty()) {
            if (!imageSheet(doc.scene(), e))
                out.push_back({"No such sprite sheet",
                               "The scene has no sprite sheet named '" + e.sheet +
                                   "', so the export refuses it. Pick one of the scene's sheets, or None."});
            else if (const auto& anims = imageSheet(doc.scene(), e)->anims;
                     e.type == UIElementType::Image && !e.anim.empty() &&
                     std::none_of(anims.begin(), anims.end(),
                                  [&](const splash::SpriteAnim& a) { return a.name == e.anim; }))
                out.push_back({"No such animation", "The sheet has no animation named '" + e.anim +
                                                        "', so the export refuses it. Pick another, or None."});
        } else if (e.texture.empty()) {
            out.push_back({"No texture", "Pick a texture; without one the export leaves the image out."});
        } else {
            std::error_code ec;
            if (!std::filesystem::exists(doc.resolve(e.texture), ec))
                out.push_back({"Texture missing",
                               "'" + e.texture + "' is not in the project. Put the file back or pick another."});
        }
        const uint8_t r8 = byteOf(e.color[0]), g8 = byteOf(e.color[1]), b8 = byteOf(e.color[2]);
        auto off = [](uint8_t c) { return std::abs(int(c) - 128) > 2; };
        if (off(r8) || off(g8) || off(b8))
            out.push_back({"Tinted",
                           "psxsplash multiplies the texture by colour/128: 50% grey (#808080) shows it as it is, "
                           "white doubles it. Set Colour to #808080 for the texture's own colours.",
                           Fix::NeutralTint});
    }
    if (e.type == UIElementType::Progress && (e.value < 0 || e.value > 100))
        out.push_back({"Value out of range",
                       "Value " + std::to_string(e.value) + " is outside 0..100; the game reads it as " +
                           std::to_string(uint8_t(e.value)) + ". Set it between 0 and 100.",
                       Fix::ClampValue});
    if (utf16Units(e.name) > 24)
        out.push_back({"Long name",
                       "The game keeps the first 24 characters of the name, so UI.FindElement must use those. "
                       "Shorten it to 24."});
    return out;
}

const char* fixLabel(Fix f) {
    switch (f) {
        case Fix::MoveOnScreen:
            return "Move onto the screen";
        case Fix::TrimText:
            return "Cut to 63 bytes";
        case Fix::AsciiText:
            return "Replace with '?'";
        case Fix::SystemFont:
            return "Use the system font";
        case Fix::HalveColour:
            return "Halve the colour";
        case Fix::NeutralTint:
            return "Set to #808080";
        case Fix::ClampValue:
            return "Clamp to 0..100";
        case Fix::None:
            break;
    }
    return "";
}

bool applyFix(Document& doc, int c, int e, Fix fix, Screen s) {
    return editElement(doc, c, e, [&](UIElement& el) {
        switch (fix) {
            case Fix::MoveOnScreen: {
                if (el.type == UIElementType::Line) {
                    for (auto* p : {&el.from, &el.to}) *p = {clampi((*p)[0], 0, s.w - 1), clampi((*p)[1], 0, s.h - 1)};
                    break;
                }
                Rect r = layout(el, s);
                r.w = clampi(r.w, 1, s.w);
                r.h = clampi(r.h, 1, s.h);
                r.x = clampi(r.x, 0, s.w - r.w);
                r.y = clampi(r.y, 0, s.h - r.h);
                place(el, r, s);
                break;
            }
            case Fix::TrimText:
                el.text = truncateBytes(el.text, kTextMax);
                break;
            case Fix::AsciiText: {
                std::string t;
                for (size_t i = 0; i < el.text.size(); i++) {
                    unsigned char ch = uint8_t(el.text[i]);
                    if (ch >= 0x20 && ch <= 0x7E)
                        t += char(ch);
                    else if ((ch & 0xC0) != 0x80)
                        t += '?';  // one '?' per character, not per byte
                }
                el.text = t;
                break;
            }
            case Fix::SystemFont:
                el.font.clear();
                break;
            case Fix::HalveColour:
                for (float& ch : el.color) ch = float((byteOf(ch) + 1) / 2) / 255.f;
                break;
            case Fix::NeutralTint:
                el.color = {128 / 255.f, 128 / 255.f, 128 / 255.f};
                break;
            case Fix::ClampValue:
                el.value = clampi(el.value, 0, 100);
                break;
            case Fix::None:
                break;
        }
    });
}

std::vector<Problem> canvasProblems(const Document& doc, int c) {
    std::vector<Problem> out;
    if (!validCanvas(doc, c)) return out;
    const splash::Scene& scene = doc.scene();
    const UICanvas& cv = scene.canvases[size_t(c)];
    if (c >= kMaxCanvases)
        out.push_back({"Over the canvas budget", "The scene has " + std::to_string(scene.canvases.size()) +
                                                     " canvases and psxsplash loads at most " +
                                                     std::to_string(kMaxCanvases) +
                                                     ", so the export fails. Merge canvases or delete " +
                                                     std::to_string(scene.canvases.size() - kMaxCanvases) + "."});
    if (int(cv.elements.size()) > kMaxCanvasElements)
        out.push_back({"Too many elements", "This canvas has " + std::to_string(cv.elements.size()) +
                                                " elements and holds at most " + std::to_string(kMaxCanvasElements) +
                                                ", so the export fails. Move " +
                                                std::to_string(cv.elements.size() - kMaxCanvasElements) +
                                                " to another canvas or delete them."});
    int total = 0;
    for (const UICanvas& x : scene.canvases) total += int(x.elements.size());
    if (total > kMaxElements)
        out.push_back({"Over the element budget", "The scene has " + std::to_string(total) +
                                                      " UI elements and psxsplash loads at most " +
                                                      std::to_string(kMaxElements) + ", so the export fails. Delete " +
                                                      std::to_string(total - kMaxElements) + "."});
    for (int i = 0; i < c; i++)
        if (scene.canvases[size_t(i)].name == cv.name) {
            out.push_back({"Name taken", "Canvas " + std::to_string(i + 1) +
                                             " has the same name, so UI.FindCanvas and cutscene "
                                             "tracks only ever find that one. Rename this canvas."});
            break;
        }
    if (cv.sortOrder < 0 || cv.sortOrder > 255)
        out.push_back(
            {"Sort order out of range", "Sort order is stored in a byte: keep it within 0 (back) to 255 (front)."});
    if (!cv.defaultFont.empty() && std::none_of(scene.fonts.begin(), scene.fonts.end(),
                                                [&](const splash::UIFont& f) { return f.name == cv.defaultFont; }))
        out.push_back({"No such default font",
                       "The scene has no font named '" + cv.defaultFont +
                           "', so the export fails. Pick one of the scene's fonts as Default font, or System."});
    return out;
}

}  // namespace editor::uic
