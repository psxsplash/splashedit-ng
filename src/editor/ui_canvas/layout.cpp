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

Screen screenOf(const splash::VramSettings& vram) { return Screen{vram.resolutionX, vram.resolutionY}; }

Screen screenOf(const splash::Scene& scene, int canvas) {
    const std::string& loading = scene.settings.loadingCanvas;
    if (canvas >= 0 && size_t(canvas) < scene.canvases.size() && !loading.empty() &&
        scene.canvases[size_t(canvas)].name == loading)
        return screenOf(splash::VramSettings{});
    return screenOf(splash::vramForScene(splash::VramSettings{}, scene.settings.videoMode));
}

const char* typeName(UIElementType t) {
    switch (t) {
        case UIElementType::Image:
            return "Image";
        case UIElementType::Box:
            return "Box";
        case UIElementType::Text:
            return "Text";
        case UIElementType::Progress:
            return "Progress bar";
        case UIElementType::Line:
            return "Line";
        case UIElementType::Triangle:
            return "Triangle";
    }
    return "Element";
}

// ---- Layout

Rect layout(const UIElement& e, Screen s) {
    if (e.type == UIElementType::Line) {
        int x0 = std::min(e.from[0], e.to[0]), x1 = std::max(e.from[0], e.to[0]);
        int y0 = std::min(e.from[1], e.to[1]), y1 = std::max(e.from[1], e.to[1]);
        return Rect{x0, y0, x1 - x0 + 1, y1 - y0 + 1};
    }
    Rect r;
    const int res[2] = {s.w, s.h};
    int pos[2], size[2];
    for (int a = 0; a < 2; a++) {
        const int amin = anchorPx(e.anchorMin[size_t(a)], res[a]);
        pos[a] = amin + e.rect[size_t(a)];
        size[a] = stretched(e, a) ? anchorPx(e.anchorMax[size_t(a)], res[a]) - amin + e.rect[size_t(a) + 2]
                                  : e.rect[size_t(a) + 2];
    }
    r.x = pos[0];
    r.y = pos[1];
    r.w = size[0];
    r.h = size[1];
    return r;
}

Rect drawn(const UIElement& e, Screen s) {
    Rect r = layout(e, s);
    if (e.type == UIElementType::Line) return r;
    // UISystem::resolveLayout, in its int16 arithmetic.
    int x = int16_t(r.x), y = int16_t(r.y), w = int16_t(r.w), h = int16_t(r.h);
    // A triangle keeps its shape: only the drawing area cuts it.
    if (e.type == UIElementType::Triangle) return Rect{x, y, std::max(1, w), std::max(1, h)};
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (w <= 0) w = 1;
    if (h <= 0) h = 1;
    if (x + w > s.w) w = s.w - x;
    if (y + h > s.h) h = s.h - y;
    return Rect{x, y, w, h};
}

int textLeft(const UIElement& e, Screen s, int width) {
    if (e.align == splash::UITextAlign::Left) return drawn(e, s).x;
    // In the rect as authored, not as cut at the screen's edges (psxsplash
    // uilayout.hh, alignedX).
    const Rect r = layout(e, s);
    return e.align == splash::UITextAlign::Centre ? r.x + ((r.w - width) >> 1) : r.x + r.w - width;
}

void place(UIElement& e, Rect r, Screen s) {
    if (e.type == UIElementType::Line) {
        Rect now = layout(e, s);
        const int dx = r.x - now.x, dy = r.y - now.y;
        e.from = {e.from[0] + dx, e.from[1] + dy};
        e.to = {e.to[0] + dx, e.to[1] + dy};
        return;
    }
    const int res[2] = {s.w, s.h};
    const int pos[2] = {r.x, r.y}, size[2] = {r.w, r.h};
    for (int a = 0; a < 2; a++) {
        const int amin = anchorPx(e.anchorMin[size_t(a)], res[a]);
        e.rect[size_t(a)] = pos[a] - amin;
        e.rect[size_t(a) + 2] = stretched(e, a) ? size[a] - (anchorPx(e.anchorMax[size_t(a)], res[a]) - amin) : size[a];
    }
}

// ---- Hit testing

static float segmentDistance(float px, float py, float ax, float ay, float bx, float by) {
    const float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
    float t = len2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / len2 : 0;
    t = std::clamp(t, 0.0f, 1.0f);
    const float cx = ax + dx * t - px, cy = ay + dy * t - py;
    return std::sqrt(cx * cx + cy * cy);
}

// Line endpoints sit at pixel centres.
static float lineDistance(const UIElement& e, float x, float y) {
    return segmentDistance(x, y, e.from[0] + 0.5f, e.from[1] + 0.5f, e.to[0] + 0.5f, e.to[1] + 0.5f);
}

// 0 inside the triangle, else the distance to its nearest edge.
static float triangleDistance(const UIElement& e, Rect r, float x, float y) {
    const auto p = splash::uiTrianglePoints(e, r.x, r.y, r.w, r.h);
    float best = 1e9f;
    int positive = 0, negative = 0;
    for (size_t i = 0; i < 3; i++) {
        const float ax = float(p[i][0]), ay = float(p[i][1]), bx = float(p[(i + 1) % 3][0]),
                    by = float(p[(i + 1) % 3][1]);
        const float side = (bx - ax) * (y - ay) - (by - ay) * (x - ax);
        positive += side > 0, negative += side < 0;
        best = std::min(best, segmentDistance(x, y, ax, ay, bx, by));
    }
    return (positive == 3 || negative == 3) ? 0 : best;
}

int hitTest(const UICanvas& cv, Screen s, float x, float y, float slop) {
    for (int i = int(cv.elements.size()) - 1; i >= 0; i--) {
        const UIElement& e = cv.elements[size_t(i)];
        if (!e.visible || !e.unknown.empty()) continue;
        if (e.type == UIElementType::Line) {
            if (lineDistance(e, x, y) <= slop) return i;
            continue;
        }
        if (e.type == UIElementType::Triangle) {
            if (triangleDistance(e, drawn(e, s), x, y) <= slop) return i;
            continue;
        }
        Rect r = layout(e, s);
        if (x >= r.x && x < r.right() && y >= r.y && y < r.bottom()) return i;
    }
    return -1;
}

Handle hitHandle(Rect r, float x, float y, float slop) {
    const float l = float(r.x), t = float(r.y), rt = float(r.right()), b = float(r.bottom());
    auto near = [&](float a, float v) { return std::fabs(a - v) <= slop; };
    if (near(x, l) && near(y, t)) return Handle::TopLeft;
    if (near(x, rt) && near(y, t)) return Handle::TopRight;
    if (near(x, l) && near(y, b)) return Handle::BottomLeft;
    if (near(x, rt) && near(y, b)) return Handle::BottomRight;
    const bool inX = x >= l && x <= rt, inY = y >= t && y <= b;
    if (inY && near(x, l)) return Handle::Left;
    if (inY && near(x, rt)) return Handle::Right;
    if (inX && near(y, t)) return Handle::Top;
    if (inX && near(y, b)) return Handle::Bottom;
    if (inX && inY) return Handle::Move;
    return Handle::None;
}

Handle hitLineHandle(const UIElement& e, float x, float y, float slop) {
    auto near = [&](const std::array<int, 2>& p) {
        return std::fabs(p[0] + 0.5f - x) <= slop && std::fabs(p[1] + 0.5f - y) <= slop;
    };
    if (near(e.to)) return Handle::LineTo;
    if (near(e.from)) return Handle::LineFrom;
    if (lineDistance(e, x, y) <= slop) return Handle::Move;
    return Handle::None;
}

std::array<float, 2> pointKnob(const UIElement& e, Rect r, int i, float inset) {
    const auto p = splash::uiTrianglePoints(e, r.x, r.y, r.w, r.h);
    const float x = float(p[size_t(i)][0]), y = float(p[size_t(i)][1]);
    const float dx = float(p[0][0] + p[1][0] + p[2][0]) / 3 - x, dy = float(p[0][1] + p[1][1] + p[2][1]) / 3 - y;
    const float d = std::sqrt(dx * dx + dy * dy);
    if (d <= 0) return {x, y};
    const float k = std::min(inset, d * 0.5f) / d;
    return {x + dx * k, y + dy * k};
}

Handle hitPointHandle(const UIElement& e, Rect r, float x, float y, float inset, float slop) {
    for (int i = 2; i >= 0; i--) {
        const std::array<float, 2> k = pointKnob(e, r, i, inset);
        if (std::fabs(k[0] - x) <= slop && std::fabs(k[1] - y) <= slop) return Handle(int(Handle::PointA) + i);
    }
    return Handle::None;
}

bool pointHandlesFit(Rect r, float room) { return float(r.w) >= room && float(r.h) >= room; }

Handle hitTriangleHandle(const UIElement& e, Rect r, float x, float y, float slop, float inset, float knob,
                         float room) {
    const Handle rect = hitHandle(r, x, y, slop);
    if (rect == Handle::TopLeft || rect == Handle::TopRight || rect == Handle::BottomLeft ||
        rect == Handle::BottomRight)
        return rect;
    if (pointHandlesFit(r, room))
        if (const Handle p = hitPointHandle(e, r, x, y, inset, knob); p != Handle::None) return p;
    return rect;
}

std::array<int, 2> setTrianglePoint(UIElement& e, int i, int x, int y, Screen s) {
    const Rect r = drawn(e, s);
    x = clampi(x, r.x, r.right());
    y = clampi(y, r.y, r.bottom());
    e.points[size_t(i)] = {float(x - r.x) / float(r.w), float(y - r.y) / float(r.h)};
    return {x, y};
}

Rect resize(Rect r, Handle h, int dx, int dy) {
    const bool left = h == Handle::Left || h == Handle::TopLeft || h == Handle::BottomLeft;
    const bool right = h == Handle::Right || h == Handle::TopRight || h == Handle::BottomRight;
    const bool top = h == Handle::Top || h == Handle::TopLeft || h == Handle::TopRight;
    const bool bottom = h == Handle::Bottom || h == Handle::BottomLeft || h == Handle::BottomRight;
    Rect o = r;
    if (left) {
        const int edge = clampi(r.x + dx, r.right() - kMaxSize, r.right() - 1);
        o.x = edge;
        o.w = r.right() - edge;
    }
    if (right) o.w = clampi(r.w + dx, 1, kMaxSize);
    if (top) {
        const int edge = clampi(r.y + dy, r.bottom() - kMaxSize, r.bottom() - 1);
        o.y = edge;
        o.h = r.bottom() - edge;
    }
    if (bottom) o.h = clampi(r.h + dy, 1, kMaxSize);
    return o;
}

// ---- Snapping

namespace {

struct Target {
    int pos;
    int from, to;  // the span along the other axis the guide covers
    bool screen;
};

// Snap targets along x (axis 0) or y (axis 1).
std::vector<Target> targets(const UICanvas& cv, int self, Screen s, int axis) {
    const int len = axis == 0 ? s.w : s.h, other = axis == 0 ? s.h : s.w;
    std::vector<Target> t = {{0, 0, other, true}, {len / 2, 0, other, true}, {len, 0, other, true}};
    for (int i = 0; i < int(cv.elements.size()); i++) {
        const UIElement& e = cv.elements[size_t(i)];
        if (i == self || !e.visible || !e.unknown.empty()) continue;
        Rect r = layout(e, s);
        const int a = axis == 0 ? r.x : r.y, n = axis == 0 ? r.w : r.h;
        const int o0 = axis == 0 ? r.y : r.x, o1 = axis == 0 ? r.bottom() : r.right();
        if (e.type == UIElementType::Line) {
            t.push_back({e.from[size_t(axis)], o0, o1, false});
            t.push_back({e.to[size_t(axis)], o0, o1, false});
            continue;
        }
        t.push_back({a, o0, o1, false});
        t.push_back({a + n / 2, o0, o1, false});
        t.push_back({a + n, o0, o1, false});
    }
    return t;
}

// The smallest shift (within threshold) that puts one of `cands` on a
// target, or 0 with *found false.
int bestShift(const std::vector<int>& cands, const std::vector<Target>& ts, int threshold, bool* found) {
    int best = 0, bestAbs = threshold + 1;
    for (int c : cands)
        for (const Target& t : ts) {
            const int d = t.pos - c;
            if (std::abs(d) < bestAbs) {
                bestAbs = std::abs(d);
                best = d;
            }
        }
    *found = bestAbs <= threshold;
    return *found ? best : 0;
}

// Guides for every target one of `cands` lands on; `lo`..`hi` is the
// snapped thing's span along the other axis.
void addGuides(std::vector<Guide>& out, bool vertical, const std::vector<int>& cands, const std::vector<Target>& ts,
               int lo, int hi) {
    for (const Target& t : ts)
        if (std::find(cands.begin(), cands.end(), t.pos) != cands.end()) {
            Guide g{vertical, t.pos, t.screen ? t.from : std::min(t.from, lo), t.screen ? t.to : std::max(t.to, hi)};
            if (std::find(out.begin(), out.end(), g) == out.end()) out.push_back(g);
        }
}

}  // namespace

Snapped snapMove(const UICanvas& cv, int self, Rect r, Screen s, int threshold) {
    Snapped out{r, {}};
    const std::vector<Target> tx = targets(cv, self, s, 0), ty = targets(cv, self, s, 1);
    bool fx = false, fy = false;
    out.rect.x += bestShift({r.x, r.x + r.w / 2, r.right()}, tx, threshold, &fx);
    out.rect.y += bestShift({r.y, r.y + r.h / 2, r.bottom()}, ty, threshold, &fy);
    const Rect& q = out.rect;
    if (fx) addGuides(out.guides, true, {q.x, q.x + q.w / 2, q.right()}, tx, q.y, q.bottom());
    if (fy) addGuides(out.guides, false, {q.y, q.y + q.h / 2, q.bottom()}, ty, q.x, q.right());
    return out;
}

Snapped snapResize(const UICanvas& cv, int self, Rect r, Handle h, Screen s, int threshold) {
    Snapped out{r, {}};
    const bool left = h == Handle::Left || h == Handle::TopLeft || h == Handle::BottomLeft;
    const bool right = h == Handle::Right || h == Handle::TopRight || h == Handle::BottomRight;
    const bool top = h == Handle::Top || h == Handle::TopLeft || h == Handle::TopRight;
    const bool bottom = h == Handle::Bottom || h == Handle::BottomLeft || h == Handle::BottomRight;
    bool fx = false, fy = false;
    const std::vector<Target> tx = targets(cv, self, s, 0), ty = targets(cv, self, s, 1);
    Rect& q = out.rect;
    if (left || right) {
        const int d = bestShift({left ? r.x : r.right()}, tx, threshold, &fx);
        if (fx && left && d < r.w)
            q.x += d, q.w -= d;
        else if (fx && right && r.w + d >= 1)
            q.w += d;
        else
            fx = false;
    }
    if (top || bottom) {
        const int d = bestShift({top ? r.y : r.bottom()}, ty, threshold, &fy);
        if (fy && top && d < r.h)
            q.y += d, q.h -= d;
        else if (fy && bottom && r.h + d >= 1)
            q.h += d;
        else
            fy = false;
    }
    if (fx) addGuides(out.guides, true, {left ? q.x : q.right()}, tx, q.y, q.bottom());
    if (fy) addGuides(out.guides, false, {top ? q.y : q.bottom()}, ty, q.x, q.right());
    return out;
}

std::vector<Guide> snapPoint(const UICanvas& cv, int self, int* x, int* y, Screen s, int threshold) {
    std::vector<Guide> guides;
    const std::vector<Target> tx = targets(cv, self, s, 0), ty = targets(cv, self, s, 1);
    bool fx = false, fy = false;
    *x += bestShift({*x}, tx, threshold, &fx);
    *y += bestShift({*y}, ty, threshold, &fy);
    if (fx) addGuides(guides, true, {*x}, tx, *y, *y + 1);
    if (fy) addGuides(guides, false, {*y}, ty, *x, *x + 1);
    return guides;
}

}  // namespace editor::uic
