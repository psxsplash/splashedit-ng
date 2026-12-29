#include <cmath>

#include "unity_import_internal.h"

namespace splash::unity {

// ---- Built-in meshes ----

namespace {

// Adds a triangle facing `out` (Unity: clockwise seen from the front, so
// cross(b - a, c - a) points out).
void addTri(Mesh& m, int a, int b, int c, Vec3 out) {
    const Vec3 pa = m.positions[size_t(a)], pb = m.positions[size_t(b)], pc = m.positions[size_t(c)];
    const Vec3 n = cross(pb - pa, pc - pa);
    if (sqrMagnitude(n) < 1e-12f) return;  // degenerate (a pole)
    if (dot(n, out) < 0) std::swap(b, c);
    auto& s = m.submeshes[0];
    s.push_back(a);
    s.push_back(b);
    s.push_back(c);
}

Mesh unityCube() {
    Mesh m;
    const float h = 0.5f;
    m.positions = {{h, -h, h},  {-h, -h, h},  {h, h, h},   {-h, h, h},   {h, h, -h},  {-h, h, -h},
                   {h, -h, -h}, {-h, -h, -h}, {h, h, h},   {-h, h, h},   {h, h, -h},  {-h, h, -h},
                   {h, -h, -h}, {h, -h, h},   {-h, -h, h}, {-h, -h, -h}, {-h, -h, h}, {-h, h, h},
                   {-h, h, -h}, {-h, -h, -h}, {h, -h, -h}, {h, h, -h},   {h, h, h},   {h, -h, h}};
    m.normals = {{0, 0, 1},  {0, 0, 1},  {0, 0, 1},  {0, 0, 1},  {0, 1, 0},  {0, 1, 0},  {0, 0, -1}, {0, 0, -1},
                 {0, 1, 0},  {0, 1, 0},  {0, 0, -1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}, {0, -1, 0}, {0, -1, 0},
                 {-1, 0, 0}, {-1, 0, 0}, {-1, 0, 0}, {-1, 0, 0}, {1, 0, 0},  {1, 0, 0},  {1, 0, 0},  {1, 0, 0}};
    m.uv = {{0, 0}, {1, 0}, {0, 1}, {1, 1}, {0, 1}, {1, 1}, {0, 1}, {1, 1}, {0, 0}, {1, 0}, {0, 0}, {1, 0},
            {0, 0}, {0, 1}, {1, 1}, {1, 0}, {0, 0}, {0, 1}, {1, 1}, {1, 0}, {0, 0}, {0, 1}, {1, 1}, {1, 0}};
    m.submeshes = {{0,  2,  3,  0,  3,  1,  8,  4,  5,  8,  5,  9,  10, 6,  7,  10, 7,  11,
                    12, 13, 14, 12, 14, 15, 16, 17, 18, 16, 18, 19, 20, 21, 22, 20, 22, 23}};
    return m;
}

Mesh unityQuad() {
    Mesh m;
    m.positions = {{-0.5f, -0.5f, 0}, {0.5f, -0.5f, 0}, {-0.5f, 0.5f, 0}, {0.5f, 0.5f, 0}};
    m.normals = {{0, 0, -1}, {0, 0, -1}, {0, 0, -1}, {0, 0, -1}};
    m.uv = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
    m.submeshes = {{0, 3, 1, 3, 0, 2}};
    return m;
}

// 10 x 10 units in XZ, 11 x 11 vertices, facing +Y. Vertex 0 is (5, 0, 5)
// with UV (0, 0), as in Unity's plane.
Mesh unityPlane() {
    Mesh m;
    m.submeshes.resize(1);
    for (int j = 0; j <= 10; ++j)
        for (int i = 0; i <= 10; ++i) {
            m.positions.push_back({5.f - float(i), 0, 5.f - float(j)});
            m.normals.push_back({0, 1, 0});
            m.uv.push_back({float(i) / 10.f, float(j) / 10.f});
        }
    for (int j = 0; j < 10; ++j)
        for (int i = 0; i < 10; ++i) {
            const int a = j * 11 + i, b = a + 1, c = a + 11, d = c + 1;
            addTri(m, a, b, d, {0, 1, 0});
            addTri(m, a, d, c, {0, 1, 0});
        }
    return m;
}

// Rings of a surface of revolution about Y: each ring a (y, radius, normal y,
// normal radial, v) row, joined to the next with quads facing out.
struct Ring {
    float y, r, ny, nr, v;
};
void addRevolution(Mesh& m, const std::vector<Ring>& rings, int segs) {
    const int base = int(m.positions.size());
    const float twoPi = 6.28318530718f;
    for (const Ring& rg : rings)
        for (int s = 0; s <= segs; ++s) {
            const float a = twoPi * float(s) / float(segs);
            const float cx = std::cos(a), sz = std::sin(a);
            m.positions.push_back({rg.r * cx, rg.y, rg.r * sz});
            Vec3 n{rg.nr * cx, rg.ny, rg.nr * sz};
            m.normals.push_back(normalized(n));
            m.uv.push_back({1.f - float(s) / float(segs), rg.v});
        }
    for (size_t k = 0; k + 1 < rings.size(); ++k)
        for (int s = 0; s < segs; ++s) {
            const int a = base + int(k) * (segs + 1) + s, b = a + 1, c = a + segs + 1, d = c + 1;
            const Vec3 out =
                normalized(m.normals[size_t(a)] + m.normals[size_t(b)] + m.normals[size_t(c)] + m.normals[size_t(d)]);
            addTri(m, a, b, d, out);
            addTri(m, a, d, c, out);
        }
}

void addCap(Mesh& m, float y, float r, int segs, bool top) {
    const int center = int(m.positions.size());
    const Vec3 n{0, top ? 1.f : -1.f, 0};
    m.positions.push_back({0, y, 0});
    m.normals.push_back(n);
    m.uv.push_back({0.5f, 0.5f});
    const float twoPi = 6.28318530718f;
    for (int s = 0; s <= segs; ++s) {
        const float a = twoPi * float(s) / float(segs);
        m.positions.push_back({r * std::cos(a), y, r * std::sin(a)});
        m.normals.push_back(n);
        m.uv.push_back({0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * std::sin(a)});
    }
    for (int s = 0; s < segs; ++s) addTri(m, center, center + 1 + s, center + 2 + s, n);
}

Mesh unitySphere() {
    Mesh m;
    m.submeshes.resize(1);
    const int rings = 10, segs = 16;
    std::vector<Ring> rs;
    for (int k = 0; k <= rings; ++k) {
        const float lat = -1.57079632679f + 3.14159265359f * float(k) / float(rings);
        rs.push_back(
            {0.5f * std::sin(lat), 0.5f * std::cos(lat), std::sin(lat), std::cos(lat), float(k) / float(rings)});
    }
    addRevolution(m, rs, segs);
    return m;
}

Mesh unityCylinder() {
    Mesh m;
    m.submeshes.resize(1);
    const int segs = 16;
    addRevolution(m, {{-1, 0.5f, 0, 1, 0}, {1, 0.5f, 0, 1, 1}}, segs);
    addCap(m, 1, 0.5f, segs, true);
    addCap(m, -1, 0.5f, segs, false);
    return m;
}

Mesh unityCapsule() {
    Mesh m;
    m.submeshes.resize(1);
    const int half = 5, segs = 16;
    std::vector<Ring> rs;
    for (int k = 0; k <= half; ++k) {  // bottom hemisphere, centred at y = -0.5
        const float lat = -1.57079632679f + 1.57079632679f * float(k) / float(half);
        const float y = -0.5f + 0.5f * std::sin(lat);
        rs.push_back({y, 0.5f * std::cos(lat), std::sin(lat), std::cos(lat), (y + 1.f) * 0.5f});
    }
    for (int k = 0; k <= half; ++k) {  // top hemisphere, centred at y = 0.5
        const float lat = 1.57079632679f * float(k) / float(half);
        const float y = 0.5f + 0.5f * std::sin(lat);
        rs.push_back({y, 0.5f * std::cos(lat), std::sin(lat), std::cos(lat), (y + 1.f) * 0.5f});
    }
    addRevolution(m, rs, segs);
    return m;
}

}  // namespace

std::optional<Primitive> builtinMesh(long long fileId) {
    switch (fileId) {
        case 10202:
            return Primitive{"cube", true, unityCube()};
        case 10209:
            return Primitive{"plane", true, unityPlane()};
        case 10210:
            return Primitive{"quad", true, unityQuad()};
        case 10207:
            return Primitive{"sphere", false, unitySphere()};
        case 10206:
            return Primitive{"cylinder", false, unityCylinder()};
        case 10208:
            return Primitive{"capsule", false, unityCapsule()};
        default:
            return std::nullopt;
    }
}

// ---- Model internal IDs ----

uint64_t xxh64(std::string_view s, uint64_t seed) {
    constexpr uint64_t P1 = 11400714785074694791ull, P2 = 14029467366897019727ull, P3 = 1609587929392839161ull,
                       P4 = 9650029242287828579ull, P5 = 2870177450012600261ull;
    auto rotl = [](uint64_t x, int r) { return (x << r) | (x >> (64 - r)); };
    auto le = [&](size_t at, int bytes) {
        uint64_t v = 0;
        for (int b = 0; b < bytes; ++b) v |= uint64_t(uint8_t(s[at + size_t(b)])) << (8 * b);
        return v;
    };
    auto round = [&](uint64_t acc, uint64_t in) { return rotl(acc + in * P2, 31) * P1; };
    const size_t n = s.size();
    size_t p = 0;
    uint64_t h;
    if (n >= 32) {
        uint64_t v[4] = {seed + P1 + P2, seed + P2, seed, seed - P1};
        for (; p + 32 <= n; p += 32)
            for (int k = 0; k < 4; ++k) v[k] = round(v[k], le(p + size_t(k) * 8, 8));
        h = rotl(v[0], 1) + rotl(v[1], 7) + rotl(v[2], 12) + rotl(v[3], 18);
        for (uint64_t x : v) h = (h ^ round(0, x)) * P1 + P4;
    } else {
        h = seed + P5;
    }
    h += n;
    for (; p + 8 <= n; p += 8) h = rotl(h ^ round(0, le(p, 8)), 27) * P1 + P4;
    if (p + 4 <= n) {
        h = rotl(h ^ (le(p, 4) * P1), 23) * P2 + P3;
        p += 4;
    }
    for (; p < n; ++p) h = rotl(h ^ (uint64_t(uint8_t(s[p])) * P5), 11) * P1;
    h ^= h >> 33;
    h *= P2;
    h ^= h >> 29;
    h *= P3;
    h ^= h >> 32;
    return h;
}

long long modelObjectId(std::string_view type, std::string_view path, int n) {
    const std::string key = "Type:" + std::string(type) + "->" + std::string(path) + std::to_string(n);
    return (long long)xxh64(key);
}

}  // namespace splash::unity
