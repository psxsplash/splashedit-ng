// Cutting a textured triangle whose UVs repeat the texture, the way the
// exporter does it, shared with the Scene view so the view draws the pieces
// the console draws.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "unitymath.hh"

namespace splash {

namespace uvtile_detail {

// Keep the part of a convex polygon where uv[axis] lies in [lo, hi].
template <class C, class Lerp>
std::vector<C> clipToBand(const std::vector<C>& in, int axis, float lo, float hi, Lerp lerp) {
    auto coord = [axis](const C& c) { return axis == 0 ? c.uv.x : c.uv.y; };
    std::vector<C> poly = in;
    for (int side = 0; side < 2 && poly.size() >= 3; side++) {
        auto inside = [&](const C& c) { return side == 0 ? coord(c) >= lo : coord(c) <= hi; };
        float edge = side == 0 ? lo : hi;
        std::vector<C> out;
        for (size_t i = 0; i < poly.size(); i++) {
            const C& p = poly[i];
            const C& q = poly[(i + 1) % poly.size()];
            bool pin = inside(p), qin = inside(q);
            if (pin) out.push_back(p);
            if (pin != qin) out.push_back(lerp(p, q, (edge - coord(p)) / (coord(q) - coord(p))));
        }
        poly = std::move(out);
    }
    return poly;
}

}  // namespace uvtile_detail

// The PS1 cannot repeat a texture across a polygon, so a face whose UVs span
// more than one copy of the texture is cut along the integer U and V lines.
// Each piece then lies inside one copy and is shifted back into [0,1]. A face
// that already fits one copy is only shifted (not at all when it is the [0,1]
// copy) and false is returned: emit t itself instead of pieces.
// C has `Vec3 pos` and `Vec2 uv`; lerp(a, b, t) interpolates every field.
template <class C, class Lerp>
bool tileTriangle(std::array<C, 3>& t, std::vector<std::array<C, 3>>& pieces, Lerp lerp) {
    constexpr float eps = 1e-4f;
    float lo[2], hi[2];
    for (int ax = 0; ax < 2; ax++) {
        auto c = [ax](const C& k) { return ax == 0 ? k.uv.x : k.uv.y; };
        lo[ax] = std::floor(std::min({c(t[0]), c(t[1]), c(t[2])}) + eps);
        hi[ax] = std::ceil(std::max({c(t[0]), c(t[1]), c(t[2])}) - eps);
        if (hi[ax] <= lo[ax]) hi[ax] = lo[ax] + 1;
    }
    if (hi[0] - lo[0] == 1 && hi[1] - lo[1] == 1) {
        if (lo[0] == 0 && lo[1] == 0) return false;
        for (C& k : t) k.uv = {k.uv.x - lo[0], k.uv.y - lo[1]};
        return false;
    }
    std::vector<C> whole(t.begin(), t.end());
    for (float u = lo[0]; u < hi[0]; u++) {
        std::vector<C> col = uvtile_detail::clipToBand(whole, 0, u, u + 1, lerp);
        if (col.size() < 3) continue;
        for (float v = lo[1]; v < hi[1]; v++) {
            std::vector<C> cell = uvtile_detail::clipToBand(col, 1, v, v + 1, lerp);
            if (cell.size() < 3) continue;
            for (C& k : cell) k.uv = {k.uv.x - u, k.uv.y - v};
            for (size_t j = 1; j + 1 < cell.size(); j++) {
                Vec3 n = cross(cell[j].pos - cell[0].pos, cell[j + 1].pos - cell[0].pos);
                if (sqrMagnitude(n) <= 0) continue;  // sliver along a cut line
                pieces.push_back({cell[0], cell[j], cell[j + 1]});
            }
        }
    }
    return true;
}

}  // namespace splash

namespace splash {

// How many triangles the exporter emits for one submesh drawn with a texture:
// a face that fits one copy of the texture counts once, a repeating one
// counts its pieces. Without UVs nothing is cut.
inline int tiledTriangleCount(const std::vector<Vec3>& positions, const std::vector<Vec2>& uv,
                              const std::vector<int>& tri) {
    struct C {
        Vec3 pos;
        Vec2 uv;
    };
    auto lerp = [](const C& a, const C& b, float t) {
        return C{a.pos + (b.pos - a.pos) * t, {a.uv.x + (b.uv.x - a.uv.x) * t, a.uv.y + (b.uv.y - a.uv.y) * t}};
    };
    int n = 0;
    std::vector<std::array<C, 3>> pieces;
    for (size_t i = 0; i + 2 < tri.size(); i += 3) {
        if (uv.size() != positions.size()) {
            n++;
            continue;
        }
        std::array<C, 3> t;
        for (int j = 0; j < 3; j++)
            t[size_t(j)] = {positions[size_t(tri[i + size_t(j)])], uv[size_t(tri[i + size_t(j)])]};
        pieces.clear();
        n += tileTriangle(t, pieces, lerp) ? int(pieces.size()) : 1;
    }
    return n;
}

}  // namespace splash
