#include "walkin.hh"

#include <algorithm>
#include <cmath>
#include <limits>

#include "unitymath.hh"

namespace splash {

namespace {

// Larger than this many radii on a side, it is a room.
constexpr float kFurnitureRadii = 10;
// The part of a side, across and up, that something has to cover to be its front.
constexpr float kCovers = 0.75f;

Bounds worldBounds(const NavInputObject& o) {
    Vec3 lo{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()},
        hi = lo * -1.f;
    for (int i = 0; i < 8; i++) {
        const Vec3 e = o.localBounds.extents;
        const Vec3 p = o.localToWorld.point(o.localBounds.center +
                                            Vec3{i & 1 ? e.x : -e.x, i & 2 ? e.y : -e.y, i & 4 ? e.z : -e.z});
        lo = vmin(lo, p), hi = vmax(hi, p);
    }
    Bounds b;
    b.setMinMax(lo, hi);
    return b;
}

bool overlap(const Bounds& a, const Bounds& b) {
    const Vec3 p = a.min(), q = a.max(), r = b.min(), s = b.max();
    return p.x <= s.x && r.x <= q.x && p.y <= s.y && r.y <= q.y && p.z <= s.z && r.z <= q.z;
}

struct Tri {
    Vec3 a, e1, e2;
};
std::vector<Tri> worldTriangles(const NavInputObject& o) {
    std::vector<Tri> out;
    for (size_t t = 0; t + 2 < o.triangles.size(); t += 3) {
        auto at = [&](size_t k) { return o.localToWorld.point((*o.positions)[size_t(o.triangles[t + k])]); };
        out.push_back({at(0), at(1) - at(0), at(2) - at(0)});
    }
    return out;
}
// Whether its box touches the one from lo to hi.
bool touches(const Tri& t, Vec3 lo, Vec3 hi) {
    const Vec3 b = t.a + t.e1, c = t.a + t.e2, mn = vmin(t.a, vmin(b, c)), mx = vmax(t.a, vmax(b, c));
    return mn.x <= hi.x && mx.x >= lo.x && mn.y <= hi.y && mx.y >= lo.y && mn.z <= hi.z && mx.z >= lo.z;
}
// How far they reach along `dir`, both ways.
std::pair<float, float> extent(const std::vector<Tri>& tris, Vec3 dir) {
    float lo = std::numeric_limits<float>::max(), hi = -lo;
    for (const Tri& t : tris)
        for (const Vec3& p : {t.a, t.a + t.e1, t.a + t.e2})
            lo = std::min(lo, dot(p, dir)), hi = std::max(hi, dot(p, dir));
    return {lo, hi};
}
// Whether the segment from `from` along `dir` meets one of them, from either side.
bool meets(const std::vector<Tri>& tris, Vec3 from, Vec3 dir) {
    for (const Tri& t : tris) {
        const Vec3 p = cross(dir, t.e2);
        const float det = dot(t.e1, p);
        if (std::fabs(det) < 1e-9f) continue;
        const Vec3 s = from - t.a, q = cross(s, t.e1);
        const float u = dot(s, p) / det, v = dot(dir, q) / det, d = dot(t.e2, q) / det;
        if (u >= 0 && v >= 0 && u + v <= 1 && d >= 0 && d <= 1) return true;
    }
    return false;
}

bool inside(const NavRegion& r, Vec2 p) {
    for (size_t i = 0; i < r.verts.size(); i++) {
        const Vec2 a = r.verts[i], b = r.verts[(i + 1) % r.verts.size()];
        if ((b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x) < 0) return false;
    }
    return r.verts.size() >= 3;
}

}  // namespace

std::vector<WalkIn> walkInFurniture(const std::vector<NavInputObject>& objects, const std::vector<bool>& cover,
                                    const NavMesh& nav, const std::function<std::vector<bool>()>& reached,
                                    const Mover& by) {
    std::vector<WalkIn> out;
    std::vector<bool> walked;
    std::vector<Bounds> bounds;
    for (const NavInputObject& o : objects) bounds.push_back(worldBounds(o));
    const float most = kFurnitureRadii * by.radius;
    for (size_t shell = 0; shell < objects.size(); shell++) {
        const Bounds& box = bounds[shell];
        const Vec3 lo = box.min(), hi = box.max(), size = box.size();
        if (!objects[shell].walkable || size.x > most || size.z > most || size.y < by.height) continue;
        std::vector<std::pair<size_t, std::vector<Tri>>> covers;
        for (size_t i = 0; i < objects.size(); i++) {
            if (!cover[i] || !overlap(bounds[i], box)) continue;
            // As good as all of the opening: a plant or a door leaf in there is none.
            const float tall = std::min(bounds[i].max().y, hi.y) - std::max(bounds[i].min().y, lo.y);
            if (tall >= size.y * kCovers) covers.push_back({i, worldTriangles(objects[i])});
        }
        if (covers.empty()) continue;
        std::vector<Tri> walls;  // of the shell and what is static around it
        for (size_t i = 0; i < objects.size(); i++) {
            if (!objects[i].walkable || !overlap(bounds[i], box)) continue;
            for (const Tri& t : worldTriangles(objects[i]))
                if (touches(t, lo, hi)) walls.push_back(t);
        }
        if (walked.empty()) walked = reached();
        std::vector<const NavRegion*> floors;
        for (size_t i = 0; i < nav.regions.size() && i < walked.size(); i++) {
            const NavRegion& r = nav.regions[i];
            const bool near = std::any_of(r.verts.begin(), r.verts.end(), [&](Vec2 v) { return v.x >= lo.x; }) &&
                              std::any_of(r.verts.begin(), r.verts.end(), [&](Vec2 v) { return v.x <= hi.x; }) &&
                              std::any_of(r.verts.begin(), r.verts.end(), [&](Vec2 v) { return v.y >= lo.z; }) &&
                              std::any_of(r.verts.begin(), r.verts.end(), [&](Vec2 v) { return v.y <= hi.z; });
            if (walked[i] && near) floors.push_back(&r);
        }
        const std::vector<Tri> own = worldTriangles(objects[shell]);
        const float reach = std::hypot(size.x, size.z);
        Vec3 ax = objects[shell].localToWorld.point({1, 0, 0}) - objects[shell].localToWorld.point({});
        ax.y = 0;
        const float len = std::sqrt(dot(ax, ax));
        ax = len > 1e-6f ? ax * (reach / len) : Vec3{reach, 0, 0};
        const Vec3 ways[4] = {ax, {-ax.z, 0, ax.x}, ax * -1.f, {ax.z, 0, -ax.x}};
        // Whether cover `c` is as wide as the shell, seen along `way`.
        auto wide = [&](const std::vector<Tri>& c, Vec3 way) {
            const Vec3 across{-way.z, 0, way.x};
            const auto [a, b] = extent(own, across);
            const auto [p, q] = extent(c, across);
            return std::min(b, q) - std::max(a, p) >= (b - a) * kCovers;
        };
        auto find = [&]() {
            const float step = std::max(by.radius / 16, 0.02f);
            for (float z = lo.z + step / 2; z < hi.z; z += step)
                for (float x = lo.x + step / 2; x < hi.x; x += step)
                    for (const NavRegion* r : floors) {
                        if (!inside(*r, {x, z})) continue;
                        const Vec3 floor{x, r->planeA * x + r->planeB * z + r->planeD, z};
                        if (floor.y < lo.y - by.stepHeight || floor.y + by.height / 2 > hi.y) continue;
                        // Closed all round: by itself on two sides that meet or more (an arch has two that
                        // do not), and only by a cover on another.
                        const Vec3 waist = floor + Vec3{0, by.height / 2, 0};
                        bool closed = true, side[4] = {};
                        size_t front = objects.size();
                        for (int w = 0; w < 4 && closed; w++) {
                            side[w] = meets(own, waist, ways[w]);
                            if (side[w] || meets(walls, waist, ways[w])) continue;
                            const auto c = std::find_if(covers.begin(), covers.end(), [&](const auto& k) {
                                return meets(k.second, waist, ways[w]) && wide(k.second, ways[w]);
                            });
                            closed = c != covers.end();
                            if (closed) front = c->first;
                        }
                        const bool corner = (side[0] || side[2]) && (side[1] || side[3]);
                        if (closed && corner && front < objects.size()) {
                            out.push_back({shell, front, floor});
                            return;
                        }
                    }
        };
        find();
    }
    return out;
}

}  // namespace splash
