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

namespace detail {

int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// The anchor point of one axis in pixels, as the export's bakeAxis corrects it to.
int anchorPx(float a, int res) { return splash::roundToInt(a * float(res)); }

bool stretched(const UIElement& e, int axis) { return e.anchorMin[axis] != e.anchorMax[axis]; }

uint8_t byteOf(float c) { return uint8_t(clampi(splash::roundToInt(c * 255.f), 0, 255)); }

std::string truncateBytes(const std::string& s, size_t bytes) {
    if (s.size() <= bytes) return s;
    size_t cut = bytes;
    while (cut > 0 && (uint8_t(s[cut]) & 0xC0) == 0x80) cut--;
    return s.substr(0, cut);
}

size_t utf16Units(const std::string& s) {
    size_t n = 0;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = uint8_t(s[i]);
        size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        n += len == 4 ? 2 : 1;
        i += len;
    }
    return n;
}

bool sameElement(const UIElement& a, const UIElement& b) {
    return a.type == b.type && a.name == b.name && a.visible == b.visible && a.rect == b.rect &&
           a.anchorMin == b.anchorMin && a.anchorMax == b.anchorMax && a.color == b.color && a.blend == b.blend &&
           a.text == b.text && a.font == b.font && a.align == b.align && a.textKey == b.textKey && a.from == b.from &&
           a.to == b.to && a.background == b.background && a.value == b.value && a.texture == b.texture &&
           a.bitDepth == b.bitDepth && a.cutout == b.cutout && a.sheet == b.sheet && a.cell == b.cell &&
           a.anim == b.anim && a.animAtStart == b.animAtStart &&
           a.points == b.points && a.vertexColors == b.vertexColors && a.uv == b.uv && a.unknown == b.unknown;
}

bool sameCanvas(const UICanvas& a, const UICanvas& b) {
    if (a.name != b.name || a.visible != b.visible || a.sortOrder != b.sortOrder || a.defaultFont != b.defaultFont ||
        a.elements.size() != b.elements.size())
        return false;
    for (size_t i = 0; i < a.elements.size(); i++)
        if (!sameElement(a.elements[i], b.elements[i])) return false;
    return true;
}

namespace {

// Every UI edit: the canvases before and after, and the UI selection with them.
// Also the scene's loading canvas name, which follows a rename of that canvas,
// and the scene's fonts, which text elements refer to by name.
class UiCommand : public Command {
  public:
    UiCommand(std::vector<UICanvas> before, std::vector<UICanvas> after, Document::UiSelection selBefore,
              Document::UiSelection selAfter, std::string key, std::string loadBefore, std::string loadAfter,
              std::vector<splash::UIFont> fontsBefore, std::vector<splash::UIFont> fontsAfter)
        : m_before(std::move(before)),
          m_after(std::move(after)),
          m_selBefore(selBefore),
          m_selAfter(selAfter),
          m_key(std::move(key)),
          m_loadBefore(std::move(loadBefore)),
          m_loadAfter(std::move(loadAfter)),
          m_fontsBefore(std::move(fontsBefore)),
          m_fontsAfter(std::move(fontsAfter)) {}
    void apply(Document& doc) override {
        doc.canvasesMut() = m_after;
        doc.settingsMut().loadingCanvas = m_loadAfter;
        doc.sceneMut().fonts = m_fontsAfter;
        doc.selectUi(m_selAfter);
    }
    void revert(Document& doc) override {
        doc.canvasesMut() = m_before;
        doc.settingsMut().loadingCanvas = m_loadBefore;
        doc.sceneMut().fonts = m_fontsBefore;
        doc.selectUi(m_selBefore);
    }
    bool merge(const Command& next) override {
        auto* n = dynamic_cast<const UiCommand*>(&next);
        if (!n || m_key.empty() || n->m_key != m_key) return false;
        m_after = n->m_after;
        m_selAfter = n->m_selAfter;
        m_loadAfter = n->m_loadAfter;
        m_fontsAfter = n->m_fontsAfter;
        return true;
    }

  private:
    std::vector<UICanvas> m_before, m_after;
    Document::UiSelection m_selBefore, m_selAfter;
    std::string m_key, m_loadBefore, m_loadAfter;
    std::vector<splash::UIFont> m_fontsBefore, m_fontsAfter;
};

}  // namespace

// `fonts`, when given, are the scene's fonts after the edit; otherwise they stay.
void commit(Document& doc, std::vector<UICanvas> after, Document::UiSelection sel, const std::string& key,
            const std::string* loading, const std::vector<splash::UIFont>* fonts) {
    const std::string& now = doc.scene().settings.loadingCanvas;
    doc.execute(
        std::make_unique<UiCommand>(doc.scene().canvases, std::move(after), doc.uiSelection(), sel, key, now,
                                    loading ? *loading : now, doc.scene().fonts, fonts ? *fonts : doc.scene().fonts),
        !key.empty());
}

bool sameFont(const splash::UIFont& a, const splash::UIFont& b) {
    return a.name == b.name && a.source == b.source && a.size == b.size && a.bitmap == b.bitmap &&
           a.glyphWidth == b.glyphWidth && a.glyphHeight == b.glyphHeight && a.monospace == b.monospace &&
           a.gap == b.gap && a.advances == b.advances && a.greyLevels == b.greyLevels && a.shared == b.shared &&
           a.extra == b.extra;
}

bool validCanvas(const Document& doc, int c) { return c >= 0 && c < int(doc.scene().canvases.size()); }
bool validElement(const Document& doc, int c, int e) {
    return validCanvas(doc, c) && e >= 0 && e < int(doc.scene().canvases[size_t(c)].elements.size());
}

// "Box (3)" -> base "Box", 3; "Box" -> "Box", 1.
int splitNumbered(const std::string& name, std::string* base) {
    if (name.size() > 4 && name.back() == ')') {
        size_t open = name.rfind(" (");
        if (open != std::string::npos && open + 2 < name.size() - 1) {
            std::string digits = name.substr(open + 2, name.size() - open - 3);
            if (std::all_of(digits.begin(), digits.end(), [](char ch) { return ch >= '0' && ch <= '9'; }) &&
                digits.size() < 7) {
                *base = name.substr(0, open);
                return std::atoi(digits.c_str());
            }
        }
    }
    *base = name;
    return 1;
}

std::string hexOf(uint8_t r, uint8_t g, uint8_t b) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%02X%02X%02X", r, g, b);
    return buf;
}

}  // namespace detail

}  // namespace editor::uic
