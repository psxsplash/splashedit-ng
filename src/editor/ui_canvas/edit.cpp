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

// ---- Edits

bool editElement(Document& doc, int c, int e, const std::function<void(UIElement&)>& fn, const std::string& mergeKey) {
    if (!validElement(doc, c, e)) return false;
    std::vector<UICanvas> after = doc.scene().canvases;
    UIElement& el = after[size_t(c)].elements[size_t(e)];
    fn(el);
    if (sameElement(el, doc.scene().canvases[size_t(c)].elements[size_t(e)])) return false;
    commit(doc, std::move(after), doc.uiSelection(), mergeKey);
    return true;
}

const splash::SpriteSheet* imageSheet(const splash::Scene& scene, const UIElement& e) {
    if (!splash::takesTexture(e) || e.sheet.empty()) return nullptr;
    for (const splash::SpriteSheet& s : scene.spriteSheets)
        if (s.name == e.sheet) return &s;
    return nullptr;
}

bool setImageSheet(Document& doc, int c, int e, const std::string& sheet) {
    if (!validElement(doc, c, e) || !splash::takesTexture(doc.scene().canvases[size_t(c)].elements[size_t(e)]))
        return false;
    return editElement(doc, c, e, [&](UIElement& el) {
        if (el.sheet != sheet) {
            el.cell = 0;
            el.anim.clear();
            el.animAtStart = true;
        }
        el.sheet = sheet;
    });
}

bool setImageCell(Document& doc, int c, int e, int cell) {
    if (!validElement(doc, c, e) || cell < 0 || cell > 255) return false;
    const UIElement& cur = doc.scene().canvases[size_t(c)].elements[size_t(e)];
    if (!splash::takesTexture(cur) || cur.sheet.empty()) return false;
    return editElement(doc, c, e, [&](UIElement& el) { el.cell = cell; });
}

bool snapImageToCell(Document& doc, int c, int e, Screen s) {
    if (!validElement(doc, c, e)) return false;
    const splash::SpriteSheet* sh = imageSheet(doc.scene(), doc.scene().canvases[size_t(c)].elements[size_t(e)]);
    if (!sh || sh->cellW <= 0 || sh->cellH <= 0) return false;
    const int w = sh->cellW, h = sh->cellH;
    return editElement(doc, c, e, [&](UIElement& el) {
        Rect q = layout(el, s);
        q.w = w;
        q.h = h;
        place(el, q, s);
    });
}

bool editElements(Document& doc, int c, const std::vector<int>& idx, const std::function<void(UIElement&, size_t)>& fn,
                  const std::string& mergeKey) {
    if (!validCanvas(doc, c)) return false;
    std::vector<UICanvas> after = doc.scene().canvases;
    bool changed = false;
    for (size_t k = 0; k < idx.size(); k++) {
        if (!validElement(doc, c, idx[k])) return false;
        UIElement& el = after[size_t(c)].elements[size_t(idx[k])];
        fn(el, k);
        changed |= !sameElement(el, doc.scene().canvases[size_t(c)].elements[size_t(idx[k])]);
    }
    if (!changed) return false;
    commit(doc, std::move(after), doc.uiSelection(), mergeKey);
    return true;
}

SharedFields sharedFields(const UICanvas& cv, const std::vector<int>& idx) {
    SharedFields f;
    bool any = false, known = true, noLine = true, blend = true, text = true, image = true, bar = true;
    for (int i : idx) {
        if (i < 0 || size_t(i) >= cv.elements.size()) return {};
        const UIElement& e = cv.elements[size_t(i)];
        any = true;
        known &= e.unknown.empty();
        noLine &= e.type != UIElementType::Line;
        blend &= splash::blendable(cv, e);
        text &= e.type == UIElementType::Text;
        image &= e.type == UIElementType::Image && e.sheet.empty();
        bar &= e.type == UIElementType::Progress;
    }
    if (!any) return {};
    f.look = known;
    f.size = noLine;
    f.blend = known && blend;
    f.text = known && text;
    f.image = known && image;
    f.progress = known && bar;
    const bool images =
        known && sharedValue(cv, idx, [](const UIElement& e) { return e.type; }) == UIElementType::Image;
    f.colourLabel = images ? "Tint" : f.progress ? "Fill" : "Colour";
    return f;
}

std::vector<int> selectedElements(const Document& doc) {
    const Document::UiSelection& sel = doc.uiSelection();
    std::vector<int> out;
    if (!validCanvas(doc, sel.canvas)) return out;
    const int n = int(doc.scene().canvases[size_t(sel.canvas)].elements.size());
    if (sel.element >= 0 && sel.element < n) out.push_back(sel.element);
    for (int i : sel.more)
        if (i >= 0 && i < n) out.push_back(i);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

Document::UiSelection selectionOf(int c, std::vector<int> idx, int primary) {
    std::sort(idx.begin(), idx.end());
    idx.erase(std::unique(idx.begin(), idx.end()), idx.end());
    if (idx.empty()) return {c, -1};
    if (primary < 0 || !std::binary_search(idx.begin(), idx.end(), primary)) primary = idx.back();
    Document::UiSelection sel{c, primary, {}};
    for (int i : idx)
        if (i != primary) sel.more.push_back(i);
    return sel;
}

bool editCanvas(Document& doc, int c, const std::function<void(UICanvas&)>& fn, const std::string& mergeKey) {
    if (!validCanvas(doc, c)) return false;
    std::vector<UICanvas> after = doc.scene().canvases;
    fn(after[size_t(c)]);
    const UICanvas& was = doc.scene().canvases[size_t(c)];
    if (sameCanvas(after[size_t(c)], was)) return false;
    // A rename of the loading canvas renames the scene's pick with it.
    std::string loading = doc.scene().settings.loadingCanvas;
    if (!loading.empty() && was.name == loading && after[size_t(c)].name != was.name) loading = after[size_t(c)].name;
    commit(doc, std::move(after), doc.uiSelection(), mergeKey, &loading);
    return true;
}

std::string uniqueElementName(const UICanvas& cv, const std::string& name) {
    std::string base;
    splitNumbered(name, &base);
    bool taken = false;
    int next = 1;
    for (const UIElement& e : cv.elements) {
        if (e.name == name) taken = true;
        std::string b;
        int n = splitNumbered(e.name, &b);
        if (b == base) next = std::max(next, n + 1);
    }
    if (!taken) return name;
    return base + " (" + std::to_string(std::max(next, 2)) + ")";
}

int addElement(Document& doc, int c, UIElementType type, Screen s) {
    if (!validCanvas(doc, c)) return -1;
    std::vector<UICanvas> after = doc.scene().canvases;
    UICanvas& cv = after[size_t(c)];
    UIElement e;
    e.type = type;
    e.name = uniqueElementName(cv, typeName(type));
    int w = 64, h = 32;
    switch (type) {
        case UIElementType::Box:
            e.color = {0.25f, 0.5f, 0.9f};
            break;
        case UIElementType::Text:
            w = 120, h = 16;
            e.text = "Text";
            break;
        case UIElementType::Image:
            w = h = 32;
            e.color = {0.5f, 0.5f, 0.5f};  // tint 128: the texture's own colours
            break;
        case UIElementType::Progress:
            w = 100, h = 8;
            e.color = {0.2f, 0.9f, 0.2f};
            e.value = 50;
            break;
        case UIElementType::Line:
            break;
        case UIElementType::Triangle:
            w = 64, h = 56;
            e.color = {0.95f, 0.6f, 0.15f};
            break;
    }
    if (type == UIElementType::Line) {
        e.from = {s.w / 2 - 32, s.h / 2};
        e.to = {s.w / 2 + 32, s.h / 2};
    } else {
        e.rect = {(s.w - w) / 2, (s.h - h) / 2, w, h};
    }
    cv.elements.push_back(std::move(e));
    const int index = int(cv.elements.size()) - 1;
    commit(doc, std::move(after), {c, index});
    return index;
}

int duplicateElement(Document& doc, int c, int e) {
    if (!validElement(doc, c, e)) return -1;
    std::vector<UICanvas> after = doc.scene().canvases;
    UICanvas& cv = after[size_t(c)];
    UIElement copy = cv.elements[size_t(e)];
    std::string base;
    splitNumbered(copy.name, &base);
    copy.name = uniqueElementName(cv, base);
    cv.elements.insert(cv.elements.begin() + e + 1, std::move(copy));
    commit(doc, std::move(after), {c, e + 1});
    return e + 1;
}

bool deleteElement(Document& doc, int c, int e) {
    if (!validElement(doc, c, e)) return false;
    std::vector<UICanvas> after = doc.scene().canvases;
    after[size_t(c)].elements.erase(after[size_t(c)].elements.begin() + e);
    commit(doc, std::move(after), {c, -1});
    return true;
}

bool deleteElements(Document& doc, int c, const std::vector<int>& idx) {
    if (!validCanvas(doc, c) || idx.empty()) return false;
    std::vector<int> sorted = idx;
    std::sort(sorted.begin(), sorted.end());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
    for (int i : sorted)
        if (!validElement(doc, c, i)) return false;
    std::vector<UICanvas> after = doc.scene().canvases;
    auto& els = after[size_t(c)].elements;
    for (size_t k = sorted.size(); k-- > 0;) els.erase(els.begin() + sorted[k]);
    commit(doc, std::move(after), {c, -1});
    return true;
}

int duplicateElements(Document& doc, int c, const std::vector<int>& idx) {
    if (!validCanvas(doc, c) || idx.empty()) return -1;
    std::vector<int> sorted = idx;
    std::sort(sorted.begin(), sorted.end());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
    for (int i : sorted)
        if (!validElement(doc, c, i)) return -1;
    if (int(doc.scene().canvases[size_t(c)].elements.size() + sorted.size()) > kMaxCanvasElements) return -2;
    std::vector<UICanvas> after = doc.scene().canvases;
    UICanvas& cv = after[size_t(c)];
    std::vector<int> copies;
    for (size_t k = 0; k < sorted.size(); k++) {
        const int at = sorted[k] + int(k);  // earlier copies pushed it down
        UIElement copy = cv.elements[size_t(at)];
        std::string base;
        splitNumbered(copy.name, &base);
        copy.name = uniqueElementName(cv, base);
        cv.elements.insert(cv.elements.begin() + at + 1, std::move(copy));
        copies.push_back(at + 1);
    }
    commit(doc, std::move(after), selectionOf(c, copies));
    return int(copies.size());
}

std::string copyElementsText(const Document& doc, int c, const std::vector<int>& idx) {
    if (!validCanvas(doc, c)) return {};
    std::vector<int> sorted = idx;
    std::sort(sorted.begin(), sorted.end());
    std::vector<UIElement> els;
    for (int i : sorted) {
        if (!validElement(doc, c, i)) return {};
        els.push_back(doc.scene().canvases[size_t(c)].elements[size_t(i)]);
    }
    return els.empty() ? std::string() : splash::writeUIElementsText(els);
}

Rect boundsOf(const UIElement& e, Screen s) {
    if (e.type != UIElementType::Line) return layout(e, s);
    return Rect{std::min(e.from[0], e.to[0]), std::min(e.from[1], e.to[1]), std::abs(e.to[0] - e.from[0]),
                std::abs(e.to[1] - e.from[1])};
}

std::vector<int> elementsInBox(const UICanvas& cv, Screen s, float x0, float y0, float x1, float y1) {
    if (x0 > x1) std::swap(x0, x1);
    if (y0 > y1) std::swap(y0, y1);
    std::vector<int> out;
    for (int i = 0; i < int(cv.elements.size()); i++) {
        const UIElement& e = cv.elements[size_t(i)];
        if (!e.visible || !e.unknown.empty()) continue;
        bool hit;
        if (e.type == UIElementType::Line) {
            // Liang-Barsky on the pixel centres of the endpoints.
            const float ax = e.from[0] + 0.5f, ay = e.from[1] + 0.5f, dx = e.to[0] - e.from[0],
                        dy = e.to[1] - e.from[1];
            float t0 = 0, t1 = 1;
            hit = true;
            const float p[4] = {-dx, dx, -dy, dy}, q[4] = {ax - x0, x1 - ax, ay - y0, y1 - ay};
            for (int k = 0; k < 4 && hit; k++) {
                if (p[k] == 0) {
                    if (q[k] < 0) hit = false;
                } else {
                    const float t = q[k] / p[k];
                    if (p[k] < 0)
                        t0 = std::max(t0, t);
                    else
                        t1 = std::min(t1, t);
                    if (t0 > t1) hit = false;
                }
            }
        } else {
            const Rect r = layout(e, s);
            hit = r.w > 0 && r.h > 0 && float(r.x) <= x1 && float(r.right()) >= x0 && float(r.y) <= y1 &&
                  float(r.bottom()) >= y0;
        }
        if (hit) out.push_back(i);
    }
    return out;
}

std::optional<Rect> clipboardBounds(const std::string& text, Screen s) {
    std::optional<std::vector<UIElement>> els = splash::readUIElementsText(text);
    if (!els || els->empty()) return std::nullopt;
    int x0 = INT_MAX, y0 = INT_MAX, x1 = INT_MIN, y1 = INT_MIN;
    for (const UIElement& e : *els) {
        if (!e.unknown.empty()) continue;
        const Rect r = boundsOf(e, s);
        x0 = std::min(x0, r.x), y0 = std::min(y0, r.y), x1 = std::max(x1, r.right()), y1 = std::max(y1, r.bottom());
    }
    if (x0 == INT_MAX) return std::nullopt;
    return Rect{x0, y0, x1 - x0, y1 - y0};
}

std::string copyElementText(const Document& doc, int c, int e) {
    if (!validElement(doc, c, e)) return {};
    return splash::writeUIElementsText({doc.scene().canvases[size_t(c)].elements[size_t(e)]});
}

int pasteElements(Document& doc, int c, int after, const std::string& text, Screen s, const std::array<int, 2>* where) {
    if (!validCanvas(doc, c)) return -1;
    std::optional<std::vector<UIElement>> pasted = splash::readUIElementsText(text);
    if (!pasted) return -1;
    if (int(doc.scene().canvases[size_t(c)].elements.size() + pasted->size()) > kMaxCanvasElements) return -2;
    std::vector<UICanvas> next = doc.scene().canvases;
    UICanvas& cv = next[size_t(c)];
    int first = -1;
    int at = after >= 0 && after < int(cv.elements.size()) ? after + 1 : int(cv.elements.size());
    // Where an element sits, for "is a copy already there": a line by its
    // endpoints, anything else by its rect on screen.
    auto spot = [&](const UIElement& e) {
        if (e.type == UIElementType::Line) return Rect{e.from[0], e.from[1], e.to[0], e.to[1]};
        return layout(e, s);
    };
    auto taken = [&](const UIElement& e) {
        const Rect r = spot(e);
        return std::any_of(cv.elements.begin(), cv.elements.end(),
                           [&](const UIElement& o) { return o.type == e.type && o.unknown.empty() && spot(o) == r; });
    };
    auto shifted = [&](UIElement e, int dx, int dy) {
        if (!e.unknown.empty()) return e;
        if (e.type == UIElementType::Line) {
            e.from = {e.from[0] + dx, e.from[1] + dy};
            e.to = {e.to[0] + dx, e.to[1] + dy};
        } else {
            const Rect r = layout(e, s);
            place(e, Rect{r.x + dx, r.y + dy, r.w, r.h}, s);
        }
        return e;
    };
    int dx = 0, dy = 0;
    if (where) {
        if (const std::optional<Rect> b = clipboardBounds(text, s)) dx = (*where)[0] - b->x, dy = (*where)[1] - b->y;
    } else {
        // The whole group steps together, and only the elements the canvas
        // held before this paste count, so a group keeps its own layout.
        for (int d = 0; d <= 8 * 64; d += 8) {
            dx = dy = d;
            if (std::none_of(pasted->begin(), pasted->end(),
                             [&](const UIElement& e) { return e.unknown.empty() && taken(shifted(e, d, d)); }))
                break;
        }
    }
    for (UIElement& e : *pasted) {
        e = shifted(std::move(e), dx, dy);
        std::string base;
        splitNumbered(e.name, &base);
        if (std::any_of(cv.elements.begin(), cv.elements.end(), [&](const UIElement& o) { return o.name == e.name; }))
            e.name = uniqueElementName(cv, base);
        if (first < 0) first = at;
        cv.elements.insert(cv.elements.begin() + at, std::move(e));
        at++;
    }
    std::vector<int> added;
    for (int i = first; i < at; i++) added.push_back(i);
    commit(doc, std::move(next), selectionOf(c, added));
    return at - 1;
}

bool moveElement(Document& doc, int c, int from, int to) {
    if (!validElement(doc, c, from)) return false;
    const int n = int(doc.scene().canvases[size_t(c)].elements.size());
    to = clampi(to, 0, n - 1);
    if (to == from) return false;
    std::vector<UICanvas> after = doc.scene().canvases;
    auto& els = after[size_t(c)].elements;
    UIElement moved = std::move(els[size_t(from)]);
    els.erase(els.begin() + from);
    els.insert(els.begin() + to, std::move(moved));
    Document::UiSelection sel = doc.uiSelection();
    if (sel.canvas == c) {
        auto remap = [&](int& i) {
            if (i < 0) return;
            if (i == from)
                i = to;
            else if (from < i && i <= to)
                i--;
            else if (to <= i && i < from)
                i++;
        };
        remap(sel.element);
        for (int& i : sel.more) remap(i);
    }
    commit(doc, std::move(after), sel);
    return true;
}

int addCanvas(Document& doc) {
    std::vector<UICanvas> after = doc.scene().canvases;
    UICanvas cv;
    std::string name = "Canvas";
    for (int n = 2; std::any_of(after.begin(), after.end(), [&](const UICanvas& x) { return x.name == name; }); n++)
        name = "Canvas (" + std::to_string(n) + ")";
    cv.name = name;
    for (const UICanvas& x : after) cv.sortOrder = std::max(cv.sortOrder, std::min(255, x.sortOrder + 1));
    after.push_back(std::move(cv));
    const int index = int(after.size()) - 1;
    commit(doc, std::move(after), {index, -1});
    return index;
}

bool deleteCanvas(Document& doc, int c) {
    if (!validCanvas(doc, c)) return false;
    std::vector<UICanvas> after = doc.scene().canvases;
    after.erase(after.begin() + c);
    const int next = after.empty() ? -1 : std::min(c, int(after.size()) - 1);
    commit(doc, std::move(after), {next, -1});
    return true;
}

}  // namespace editor::uic
