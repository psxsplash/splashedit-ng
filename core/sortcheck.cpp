#include "sortcheck.hh"

#include <algorithm>
#include <array>
#include <cmath>

namespace splash::sortcheck {

namespace {

// psxsplash renderer.hh: the clipper's near plane and the lowest world bucket;
// screenmode.hh: half the box the GPU can rasterize, less the clipper's margin.
constexpr float kClipNear = 8, kWorldDepthMin = 14;
constexpr float kBoxX = 511 - 4, kBoxY = 255 - 4;
constexpr float kSplitQ = 32;    // renderer.hh SPLIT_ERR_Q, quarter pixels
constexpr float kDecalBias = 2;  // otdepth.hh kDecalDepthBias

struct Eye {
    Vec3 pos, right, up, forward;
    explicit Eye(const View& v) : pos(v.eye) {
        const float cy = std::cos(v.yaw), sy = std::sin(v.yaw), cp = std::cos(v.pitch), sp = std::sin(v.pitch);
        right = {cy, 0, -sy};
        forward = {sy * cp, -sp, cy * cp};
        up = {sy * sp, cp, cy * sp};
    }
    Vec3 view(const Vec3& p) const {
        const Vec3 d = p - pos;
        return {dot(right, d), -dot(up, d), dot(forward, d)};
    }
};

struct Raster {
    Pixels& out;
    std::vector<float> bucket;  // of the triangle on top, per pixel
    float h;                    // projection distance at 320x240
    float hx;                   // the same in our pixels
    float lastBucket;

    // One piece, view-space corners in front of the near plane.
    void piece(const Vec3& a, const Vec3& b, const Vec3& c, uint32_t index, bool decal) {
        const Vec3* v[3] = {&a, &b, &c};
        float x[3], y[3], w[3];
        for (int i = 0; i < 3; i++) {
            w[i] = 1.f / v[i]->z;
            x[i] = kWidth * 0.5f + v[i]->x * hx * w[i];
            y[i] = kHeight * 0.5f + v[i]->y * hx * w[i];
        }
        const float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        if (area <= 0) return;  // back face: Y points down here, so a front face turns clockwise
        float key = std::max(std::floor(std::max({a.z, b.z, c.z})), kWorldDepthMin);
        key = std::min(key, lastBucket);  // what reaches past the table goes in its last bucket
        if (decal) key = std::max(key - kDecalBias, kWorldDepthMin);
        const int x0 = std::max(0, int(std::ceil(std::min({x[0], x[1], x[2]}) - 0.5f)));
        const int x1 = std::min(kWidth - 1, int(std::floor(std::max({x[0], x[1], x[2]}) - 0.5f)));
        const int y0 = std::max(0, int(std::ceil(std::min({y[0], y[1], y[2]}) - 0.5f)));
        const int y1 = std::min(kHeight - 1, int(std::floor(std::max({y[0], y[1], y[2]}) - 0.5f)));
        const float inv = 1.f / area;
        for (int py = y0; py <= y1; py++)
            for (int px = x0; px <= x1; px++) {
                const float fx = float(px) + 0.5f, fy = float(py) + 0.5f;
                const float e0 = (x[2] - x[1]) * (fy - y[1]) - (y[2] - y[1]) * (fx - x[1]);
                const float e1 = (x[0] - x[2]) * (fy - y[2]) - (y[0] - y[2]) * (fx - x[2]);
                const float e2 = (x[1] - x[0]) * (fy - y[0]) - (y[1] - y[0]) * (fx - x[0]);
                if (e0 < 0 || e1 < 0 || e2 < 0) continue;
                const float z = 1.f / ((e0 * w[0] + e1 * w[1] + e2 * w[2]) * inv);
                const size_t p = size_t(py * kWidth + px);
                if (z < out.truthZ[p]) out.truthZ[p] = z, out.truth[p] = index;
                // Two in one bucket go by insertion order, which is not known
                // here: count the nearer one as on top.
                if (key < bucket[p] || (key == bucket[p] && z < out.consoleZ[p]))
                    bucket[p] = key, out.consoleZ[p] = z, out.console[p] = index;
            }
    }
};

// Which edges psxsplash cuts at their midpoint before drawing (bit i: corner i
// to i + 1): those near the camera whose texture would bend by more than 8
// pixels (Renderer::processTriangle, warpEdge). Each piece then sorts alone.
unsigned splitEdges(const Vec3 v[3], float h) {
    float x[3], y[3], z[3];
    for (int i = 0; i < 3; i++) {
        z[i] = std::max(v[i].z, kClipNear);
        x[i] = std::clamp(v[i].x * h / z[i], -511.f, 512.f);
        y[i] = std::clamp(v[i].y * h / z[i], -255.f, 256.f);
    }
    unsigned edges = 0;
    for (int i = 0; i < 3; i++) {
        const int j = (i + 1) % 3;
        const float dx = std::fabs(x[i] - x[j]), dy = std::fabs(y[i] - y[j]);
        const float length = std::max(dx, dy) + std::min(dx, dy) * 0.5f;
        const bool close = std::min(v[i].z, v[j].z) < h * 0.5f;
        if (close && 2 * length * std::fabs(z[i] - z[j]) > kSplitQ * (z[i] + z[j])) edges |= 1u << i;
    }
    return edges;
}

// Renderer.cpp SPLIT_KIDS, SPLIT_COUNT: corners 0-2, 3 + i the midpoint of edge i.
constexpr uint8_t kSplitKids[8][4][3] = {
    {},
    {{0, 3, 2}, {3, 1, 2}},
    {{1, 4, 0}, {4, 2, 0}},
    {{3, 1, 4}, {2, 0, 3}, {2, 3, 4}},
    {{2, 5, 1}, {5, 0, 1}},
    {{5, 0, 3}, {1, 2, 5}, {1, 5, 3}},
    {{4, 2, 5}, {0, 1, 4}, {0, 4, 5}},
    {{0, 3, 5}, {3, 1, 4}, {5, 4, 2}, {3, 4, 5}},
};
constexpr uint8_t kSplitCount[8] = {1, 2, 2, 3, 2, 3, 3, 4};

// What reaches the near plane or leaves the box the GPU can draw is cut, and
// each piece sorts by its own farthest corner.
void clipped(Raster& r, const Vec3& a, const Vec3& b, const Vec3& c, uint32_t index, bool decal) {
    const Vec3 v[3] = {a, b, c};
    auto inBox = [&](const Vec3& p) {
        return p.z >= r.h * 0.5f + 1 && std::fabs(p.x) * r.h <= kBoxX * p.z && std::fabs(p.y) * r.h <= kBoxY * p.z;
    };
    if (inBox(v[0]) && inBox(v[1]) && inBox(v[2])) {
        r.piece(v[0], v[1], v[2], index, decal);
        return;
    }
    std::array<Vec3, 8> poly{v[0], v[1], v[2]}, next;
    int m = 3;
    for (int plane = 0; plane < 5 && m >= 3; plane++) {
        auto dist = [&](const Vec3& p) {
            switch (plane) {
                case 0:
                    return p.z - kClipNear;
                case 1:
                    return kBoxX * p.z + r.h * p.x;
                case 2:
                    return kBoxX * p.z - r.h * p.x;
                case 3:
                    return kBoxY * p.z + r.h * p.y;
                default:
                    return kBoxY * p.z - r.h * p.y;
            }
        };
        int out2 = 0;
        for (int i = 0; i < m; i++) {
            const Vec3 &p = poly[size_t(i)], &q = poly[size_t((i + 1) % m)];
            const float da = dist(p), db = dist(q);
            if (da >= 0) next[size_t(out2++)] = p;
            if ((da >= 0) != (db >= 0)) next[size_t(out2++)] = p + (q - p) * (da / (da - db));
        }
        poly = next;
        m = out2;
    }
    for (int i = 1; i + 1 < m; i++) r.piece(poly[0], poly[size_t(i)], poly[size_t(i + 1)], index, decal);
}

}  // namespace

void draw(const std::vector<Tri>& all, const std::vector<uint32_t>* tris, const View& view, const Options& o,
          Pixels& out) {
    constexpr size_t n = size_t(kWidth) * kHeight;
    constexpr float inf = std::numeric_limits<float>::infinity();
    out.console.assign(n, Pixels::kNone);
    out.truth.assign(n, Pixels::kNone);
    out.consoleZ.assign(n, inf);
    out.truthZ.assign(n, inf);
    const Eye eye(view);
    Raster r{out, std::vector<float>(n, inf), view.h, view.h * float(kWidth) / 320.f, float(o.otSize) - 1};
    const float sideX = 160.f / view.h, sideY = 120.f / view.h;
    const size_t count = tris ? tris->size() : all.size();
    for (size_t k = 0; k < count; k++) {
        const uint32_t index = tris ? (*tris)[k] : uint32_t(k);
        const Tri& t = all[index];
        const Vec3 v[3] = {eye.view(t.v[0]), eye.view(t.v[1]), eye.view(t.v[2])};
        const float lo = std::min({v[0].z, v[1].z, v[2].z}), hi = std::max({v[0].z, v[1].z, v[2].z});
        if (hi < kClipNear || lo >= float(o.otSize) || (o.farZ > 0 && lo > o.farZ)) continue;
        auto beyond = [&](auto side) { return side(v[0]) && side(v[1]) && side(v[2]); };
        if (beyond([&](const Vec3& p) { return p.x > sideX * p.z; }) ||
            beyond([&](const Vec3& p) { return p.x < -sideX * p.z; }) ||
            beyond([&](const Vec3& p) { return p.y > sideY * p.z; }) ||
            beyond([&](const Vec3& p) { return p.y < -sideY * p.z; }))
            continue;
        const unsigned edges = lo < view.h * 0.5f ? splitEdges(v, view.h) : 0;
        if (edges == 0) {
            clipped(r, v[0], v[1], v[2], index, t.decal);
            continue;
        }
        const Vec3 c[6] = {v[0], v[1], v[2], (v[0] + v[1]) * 0.5f, (v[1] + v[2]) * 0.5f, (v[2] + v[0]) * 0.5f};
        for (int k = 0; k < kSplitCount[edges]; k++) {
            const uint8_t* id = kSplitKids[edges][k];
            clipped(r, c[id[0]], c[id[1]], c[id[2]], index, t.decal);
        }
    }
}

bool wrong(const Pixels& p, size_t i, const Options& o) {
    return p.console[i] != p.truth[i] && p.consoleZ[i] > p.truthZ[i] * (1.f + o.tolerance);
}

void accumulate(const std::vector<Tri>& all, const Pixels& p, int view, const Options& o, std::vector<Pair>& pairs) {
    std::vector<Pair> here;
    std::vector<float> nearest;
    for (size_t i = 0; i < p.console.size(); i++) {
        if (!wrong(p, i, o)) continue;
        const uint32_t behind = all[p.console[i]].object, front = all[p.truth[i]].object;
        size_t k = 0;
        while (k < here.size() && (here[k].behind != behind || here[k].front != front)) k++;
        if (k == here.size()) {
            here.push_back({behind, front, 0, view, 1, 0, 0});
            nearest.push_back(std::numeric_limits<float>::infinity());
        }
        here[k].worst++;
        if (p.truthZ[i] < nearest[k]) {
            nearest[k] = p.truthZ[i];
            here[k].behindTri = p.console[i];
            here[k].frontTri = p.truth[i];
        }
    }
    for (const Pair& h : here) {
        auto it = std::lower_bound(pairs.begin(), pairs.end(), h, [](const Pair& a, const Pair& b) {
            return a.behind != b.behind ? a.behind < b.behind : a.front < b.front;
        });
        if (it == pairs.end() || it->behind != h.behind || it->front != h.front) {
            pairs.insert(it, h);
            continue;
        }
        const int views = it->views + 1;
        if (h.worst > it->worst) *it = h;
        it->views = views;
    }
}

bool trianglesCross(const Tri& a, const Tri& b, float slack) {
    // An edge of one passes through the inside of the other, by more than
    // `slack` on both sides of its plane and from its sides.
    auto edgeThrough = [slack](const Tri& e, const Tri& f) {
        const Vec3 n = normalized(cross(f.v[1] - f.v[0], f.v[2] - f.v[0]));
        for (int i = 0; i < 3; i++) {
            const Vec3 p = e.v[i], q = e.v[(i + 1) % 3];
            const float dp = dot(n, p - f.v[0]), dq = dot(n, q - f.v[0]);
            if (!((dp > slack && dq < -slack) || (dp < -slack && dq > slack))) continue;
            const Vec3 x = p + (q - p) * (dp / (dp - dq));
            bool inside = true;
            for (int k = 0; k < 3 && inside; k++) {
                const Vec3 side = f.v[(k + 1) % 3] - f.v[k];
                inside = dot(cross(side, x - f.v[k]), n) > slack * magnitude(side);
            }
            if (inside) return true;
        }
        return false;
    };
    return edgeThrough(a, b) || edgeThrough(b, a);
}

bool meshesCross(const Tri* a, size_t na, const Tri* b, size_t nb, float slack) {
    struct Box {
        Vec3 lo, hi;
        size_t tri;
    };
    auto boxes = [](const Tri* t, size_t n) {
        std::vector<Box> out(n);
        for (size_t i = 0; i < n; i++)
            out[i] = {vmin(vmin(t[i].v[0], t[i].v[1]), t[i].v[2]), vmax(vmax(t[i].v[0], t[i].v[1]), t[i].v[2]), i};
        return out;
    };
    auto apart = [](const Box& p, const Box& q) {
        return p.lo.x > q.hi.x || q.lo.x > p.hi.x || p.lo.y > q.hi.y || q.lo.y > p.hi.y || p.lo.z > q.hi.z ||
               q.lo.z > p.hi.z;
    };
    // Only what lies in the other mesh's bounds, both sorted along x.
    auto within = [&](std::vector<Box> of, const std::vector<Box>& in) {
        if (in.empty()) return std::vector<Box>();
        Box whole = in[0];
        for (const Box& b : in) whole.lo = vmin(whole.lo, b.lo), whole.hi = vmax(whole.hi, b.hi);
        std::erase_if(of, [&](const Box& b) { return apart(b, whole); });
        std::sort(of.begin(), of.end(),
                  [](const Box& p, const Box& q) { return p.lo.x != q.lo.x ? p.lo.x < q.lo.x : p.tri < q.tri; });
        return of;
    };
    const std::vector<Box> all = boxes(b, nb), ab = within(boxes(a, na), all), bb = within(all, ab);
    float widest = 0;
    for (const Box& q : bb) widest = std::max(widest, q.hi.x - q.lo.x);
    for (const Box& p : ab) {
        auto it =
            std::lower_bound(bb.begin(), bb.end(), p.lo.x - widest, [](const Box& q, float x) { return q.lo.x < x; });
        for (; it != bb.end() && it->lo.x <= p.hi.x; ++it)
            if (!apart(p, *it) && trianglesCross(a[p.tri], b[it->tri], slack)) return true;
    }
    return false;
}

float longestEdge(const Tri& t) {
    return std::max({magnitude(t.v[1] - t.v[0]), magnitude(t.v[2] - t.v[1]), magnitude(t.v[0] - t.v[2])});
}

}  // namespace splash::sortcheck
