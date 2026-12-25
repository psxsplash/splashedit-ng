#include "editor/ui_canvas.hh"

#include <algorithm>
#include <climits>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <system_error>

#include "editor/document.hh"
#include "editor/ui_canvas/internal.hh"
#include "font.hh"
#include "project_file.hh"
#include "splashpack.hh"
#include "texture.hh"
#include "unitymath.hh"

namespace editor::uic {

using namespace detail;
using splash::UICanvas;
using splash::UIElement;
using splash::UIElementType;


// ---- Fonts

std::string uniqueFontName(const std::vector<splash::UIFont>& fonts, const std::string& name) {
    std::string base;
    splitNumbered(name, &base);
    bool taken = false;
    int next = 1;
    for (const splash::UIFont& f : fonts) {
        if (f.name == name) taken = true;
        std::string b;
        int n = splitNumbered(f.name, &b);
        if (b == base) next = std::max(next, n + 1);
    }
    if (!taken) return name;
    return base + " (" + std::to_string(std::max(next, 2)) + ")";
}

bool isBitmapFontFile(const std::string& path) {
    std::string ext = std::filesystem::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
    return ext == ".png";
}

void setFontFile(splash::UIFont& f, const std::string& path) {
    if (isBitmapFontFile(path)) {
        f.bitmap = path;
        f.source.clear();
    } else {
        f.source = path;
        f.bitmap.clear();
    }
}

int addFont(Document& doc, const std::string& source) {
    std::vector<splash::UIFont> fonts = doc.scene().fonts;
    if (int(fonts.size()) >= kMaxFonts) return -1;
    splash::UIFont f;
    f.name = uniqueFontName(fonts, "font");
    if (!source.empty()) setFontFile(f, source);
    fonts.push_back(std::move(f));
    commit(doc, doc.scene().canvases, doc.uiSelection(), {}, nullptr, &fonts);
    return int(fonts.size()) - 1;
}

bool editFont(Document& doc, int i, const std::function<void(splash::UIFont&)>& fn, const std::string& mergeKey) {
    const std::vector<splash::UIFont>& was = doc.scene().fonts;
    if (i < 0 || i >= int(was.size())) return false;
    std::vector<splash::UIFont> fonts = was;
    const std::string name = fonts[size_t(i)].name;
    fn(fonts[size_t(i)]);
    fonts[size_t(i)].name = name;  // renameFont renames, with the elements that use it
    if (sameFont(fonts[size_t(i)], was[size_t(i)])) return false;
    commit(doc, doc.scene().canvases, doc.uiSelection(), mergeKey, nullptr, &fonts);
    return true;
}

bool setFontShared(Document& doc, int i, bool shared, const std::vector<splash::UIFont>& project) {
    return editFont(doc, i, [&](splash::UIFont& f) {
        if (shared)
            for (const splash::UIFont& p : project)
                if (p.name == f.name) f = p;
        f.shared = shared;
    });
}

int addSharedFont(Document& doc, const splash::UIFont& font) {
    std::vector<splash::UIFont> fonts = doc.scene().fonts;
    if (int(fonts.size()) >= kMaxFonts) return -1;
    for (const splash::UIFont& f : fonts)
        if (f.name == font.name) return -1;
    fonts.push_back(font);
    fonts.back().shared = true;
    commit(doc, doc.scene().canvases, doc.uiSelection(), {}, nullptr, &fonts);
    return int(fonts.size()) - 1;
}

bool renameFont(Document& doc, int i, const std::string& newName, std::string* why) {
    auto refuse = [&](const std::string& reason) {
        if (why) *why = reason;
        return false;
    };
    const std::vector<splash::UIFont>& was = doc.scene().fonts;
    if (i < 0 || i >= int(was.size())) return refuse("no such font");
    const std::string old = was[size_t(i)].name;
    if (newName == old) return false;
    if (newName.empty()) return refuse("a font needs a name");
    for (size_t k = 0; k < was.size(); k++)
        if (int(k) != i && was[k].name == newName) return refuse("another font is already called '" + newName + "'");
    if (was[size_t(i)].shared)
        for (const splash::UIFont& p : splash::readProjectFonts(doc.projectRoot()))
            if (p.name == newName) return refuse("the project shares another font called '" + newName + "'");
    std::vector<splash::UIFont> fonts = was;
    fonts[size_t(i)].name = newName;
    std::vector<UICanvas> after = doc.scene().canvases;
    for (UICanvas& cv : after) {
        if (!old.empty() && cv.defaultFont == old) cv.defaultFont = newName;
        for (UIElement& e : cv.elements)
            if (!old.empty() && e.font == old) e.font = newName;
    }
    commit(doc, std::move(after), doc.uiSelection(), {}, nullptr, &fonts);
    return true;
}

bool deleteFont(Document& doc, int i) {
    const std::vector<splash::UIFont>& was = doc.scene().fonts;
    if (i < 0 || i >= int(was.size())) return false;
    const std::string old = was[size_t(i)].name;
    std::vector<splash::UIFont> fonts = was;
    fonts.erase(fonts.begin() + i);
    // Another font of the same name (a scene written by hand) keeps the elements.
    const bool still = std::any_of(fonts.begin(), fonts.end(), [&](const splash::UIFont& f) { return f.name == old; });
    std::vector<UICanvas> after = doc.scene().canvases;
    if (!still)
        for (UICanvas& cv : after) {
            if (!old.empty() && cv.defaultFont == old) cv.defaultFont.clear();
            for (UIElement& e : cv.elements)
                if (!old.empty() && e.font == old) e.font.clear();
        }
    commit(doc, std::move(after), doc.uiSelection(), {}, nullptr, &fonts);
    return true;
}

int fontUses(const splash::Scene& scene, const std::string& name) {
    int n = 0;
    if (name.empty()) return 0;
    for (const UICanvas& cv : scene.canvases)
        for (const UIElement& e : cv.elements)
            n += (e.type == UIElementType::Text ? splash::effectiveFont(cv, e) : e.font) == name;
    return n;
}


}  // namespace editor::uic
