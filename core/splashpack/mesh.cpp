#include "splashpack/internal.hh"

namespace splash {

namespace splashpack_detail {

PsxVert toPsxVertex(Vec3 vertex, float gte, Vec3 normal, Vec2 uv, int width, int height, Color c) {
    PsxVert p;
    p.vx = toPsxCoord(vertex.x, gte);
    p.vy = toPsxCoord(-vertex.y, gte);
    p.vz = toPsxCoord(vertex.z, gte);
    p.nx = toPsxCoord(normal.x);
    p.ny = toPsxCoord(-normal.y);
    p.nz = toPsxCoord(normal.z);
    p.u = uint8_t(clampv(uv.x * float(width - 1), 0.f, 255.f));
    p.v = uint8_t(clampv((1.0f - uv.y) * float(height - 1), 0.f, 255.f));
    p.r = colorToPsx(c.r);
    p.g = colorToPsx(c.g);
    p.b = colorToPsx(c.b);
    return p;
}

namespace {

// A triangle corner with everything the exporter interpolates when it cuts a
// face: mesh-space position, normal, baked colour, UV, and barycentric weights
// against the authored triangle (the skinned bone goes with the heaviest one).
struct Corner {
    Vec3 pos, normal;
    Color color;
    Vec2 uv;
    float w[3];
};

Corner lerpCorner(const Corner& a, const Corner& b, float t) {
    Corner r;
    r.pos = a.pos + (b.pos - a.pos) * t;
    r.normal = normalized(a.normal + (b.normal - a.normal) * t);
    r.color = {a.color.r + (b.color.r - a.color.r) * t, a.color.g + (b.color.g - a.color.g) * t,
               a.color.b + (b.color.b - a.color.b) * t};
    r.uv = {a.uv.x + (b.uv.x - a.uv.x) * t, a.uv.y + (b.uv.y - a.uv.y) * t};
    for (int j = 0; j < 3; j++) r.w[j] = a.w[j] + (b.w[j] - a.w[j]) * t;
    return r;
}

// Keep the part of a convex polygon where uv[axis] lies in [lo, hi].
std::vector<Corner> clipToBand(const std::vector<Corner>& in, int axis, float lo, float hi) {
    auto coord = [axis](const Corner& c) { return axis == 0 ? c.uv.x : c.uv.y; };
    std::vector<Corner> poly = in;
    for (int side = 0; side < 2 && poly.size() >= 3; side++) {
        auto inside = [&](const Corner& c) { return side == 0 ? coord(c) >= lo : coord(c) <= hi; };
        float edge = side == 0 ? lo : hi;
        std::vector<Corner> out;
        for (size_t i = 0; i < poly.size(); i++) {
            const Corner& p = poly[i];
            const Corner& q = poly[(i + 1) % poly.size()];
            bool pin = inside(p), qin = inside(q);
            if (pin) out.push_back(p);
            if (pin != qin) out.push_back(lerpCorner(p, q, (edge - coord(p)) / (coord(q) - coord(p))));
        }
        poly = std::move(out);
    }
    return poly;
}

// The PS1 cannot repeat a texture across a polygon, so a face whose UVs span
// more than one copy of the texture is cut along the integer U and V lines.
// Each piece then lies inside one copy and is shifted back into [0,1]. A face
// that already fits one copy is only shifted (not at all when it is the [0,1]
// copy) and false is returned: emit t itself instead of pieces.
bool tileTriangle(std::array<Corner, 3>& t, std::vector<std::array<Corner, 3>>& pieces) {
    constexpr float eps = 1e-4f;
    float lo[2], hi[2];
    for (int ax = 0; ax < 2; ax++) {
        auto c = [ax](const Corner& k) { return ax == 0 ? k.uv.x : k.uv.y; };
        lo[ax] = std::floor(std::min({c(t[0]), c(t[1]), c(t[2])}) + eps);
        hi[ax] = std::ceil(std::max({c(t[0]), c(t[1]), c(t[2])}) - eps);
        if (hi[ax] <= lo[ax]) hi[ax] = lo[ax] + 1;
    }
    if (hi[0] - lo[0] == 1 && hi[1] - lo[1] == 1) {
        if (lo[0] == 0 && lo[1] == 0) return false;
        for (Corner& k : t) k.uv = {k.uv.x - lo[0], k.uv.y - lo[1]};
        return false;
    }
    std::vector<Corner> whole(t.begin(), t.end());
    for (float u = lo[0]; u < hi[0]; u++) {
        std::vector<Corner> col = clipToBand(whole, 0, u, u + 1);
        if (col.size() < 3) continue;
        for (float v = lo[1]; v < hi[1]; v++) {
            std::vector<Corner> cell = clipToBand(col, 1, v, v + 1);
            if (cell.size() < 3) continue;
            for (Corner& k : cell) k.uv = {k.uv.x - u, k.uv.y - v};
            for (size_t j = 1; j + 1 < cell.size(); j++) {
                Vec3 n = cross(cell[j].pos - cell[0].pos, cell[j + 1].pos - cell[0].pos);
                if (sqrMagnitude(n) <= 0) continue;  // sliver along a cut line
                pieces.push_back({cell[0], cell[j], cell[j + 1]});
            }
        }
    }
    return true;
}

}  // namespace

// PSXMesh.BuildFromMesh
void buildTris(ExpObject& e, float gte, const std::vector<SceneLight>& lights, Color ambient, ExportResult& res) {
    const Mesh& m = *e.mesh;
    const MeshComponent& mc = *e.mc;
    const FlatObject& fo = *e.flat;
    if (m.positions.empty()) return;
    if (m.normals.empty()) {
        res.errors.push_back(e.obj->name + ": mesh " + mc.mesh + " has no normals");
        return;
    }
    if (mc.materials.empty()) {
        res.errors.push_back(e.obj->name + ": mesh component has no materials");
        return;
    }
    if (e.shine && !e.vertexBone.empty()) {
        res.warnings.push_back(e.obj->name + ": a skinned mesh does not shine on the console yet; its Shine is left out");
        e.shine = nullptr;
        e.shineTexture = nullptr;
    }
    const std::vector<Color> colors = meshColors(fo, mc, m, lights, ambient);
    std::vector<Vec2> uvs = m.uv;
    if (uvs.empty()) uvs.assign(m.positions.size(), {});

    for (size_t sub = 0; sub < m.submeshes.size(); sub++) {
        size_t mi = std::min(sub, mc.materials.size() - 1);
        const Material& mat = mc.materials[mi];
        int texIndex = -1;
        if (!mat.texture.empty())
            for (size_t i = 0; i < e.textures.size(); i++)
                if (e.textures[i]->source == mat.texture && e.textures[i]->bitDepth == materialDepth(mc, mat) &&
                    e.textures[i]->paletteGroup == materialPaletteGroup(mc, mat)) {
                    texIndex = int(i);
                    break;
                }
        const bool shiny = e.shine && !mat.shine.texture.empty();
        auto convert = [&](const Corner& k) {
            Vec3 v = scale(k.pos, fo.lossyScale);
            Color c = k.color;
            PsxVert p;
            if (texIndex == -1) {
                c = {c.r * mat.color[0], c.g * mat.color[1], c.b * mat.color[2]};
                p = toPsxVertex(v, gte, k.normal, {}, 0, 0, c);
            } else {
                const PsxTexture* t = e.textures[size_t(texIndex)];
                p = toPsxVertex(v, gte, k.normal, k.uv, t->width, t->height, c);
            }
            if (shiny) {
                // The engine turns it by the object's rotation only (the scale
                // is in the vertices), so the normal of the scaled surface.
                const Vec3 s = fo.lossyScale;
                const Vec3 n = normalized(Vec3{s.x != 0 ? k.normal.x / s.x : 0.f, s.y != 0 ? k.normal.y / s.y : 0.f,
                                               s.z != 0 ? k.normal.z / s.z : 0.f});
                p.snx = toPsxCoord(n.x);
                p.sny = toPsxCoord(-n.y);
                p.snz = toPsxCoord(n.z);
            }
            return p;
        };
        auto corner = [&](int idx, int slot) {
            size_t i = size_t(idx);
            Corner k{m.positions[i], m.normals[i], colors[i], uvs[i], {}};
            k.w[slot] = 1;
            return k;
        };
        const auto& tri = m.submeshes[sub];
        for (size_t i = 0; i + 2 < tri.size(); i += 3) {
            int a = tri[i], b = tri[i + 1], c = tri[i + 2];
            Vec3 p0 = m.positions[size_t(a)];
            Vec3 fn = normalized(cross(m.positions[size_t(b)] - p0, m.positions[size_t(c)] - p0));
            if (dot(fn, m.normals[size_t(a)]) < 0) std::swap(b, c);
            int ids[3] = {a, b, c};
            std::array<Corner, 3> k{corner(a, 0), corner(b, 1), corner(c, 2)};
            auto bonesFor = [&](const Corner& q) {
                int best = 0;
                for (int j = 1; j < 3; j++)
                    if (q.w[j] > q.w[best]) best = j;
                return uint8_t(e.vertexBone[size_t(ids[best])]);
            };
            std::vector<std::array<Corner, 3>> pieces;
            if (texIndex == -1 || !tileTriangle(k, pieces)) {
                // One texture copy covers it: emit it as authored, corners in mesh order for the BVH.
                e.tris.push_back({{convert(k[0]), convert(k[1]), convert(k[2])}, texIndex, shiny});
                for (int v : {tri[i], tri[i + 1], tri[i + 2]}) e.triPositions.push_back(m.positions[size_t(v)]);
                if (!e.vertexBone.empty())
                    for (const Corner& q : k) e.triBones.push_back(bonesFor(q));
                continue;
            }
            for (const auto& pc : pieces) {
                e.tris.push_back({{convert(pc[0]), convert(pc[1]), convert(pc[2])}, texIndex, shiny});
                for (const Corner& q : pc) e.triPositions.push_back(q.pos);
                if (!e.vertexBone.empty())
                    for (const Corner& q : pc) e.triBones.push_back(bonesFor(q));
            }
        }
    }
    if (e.tris.size() > 65535)
        res.errors.push_back(e.obj->name + ": " + std::to_string(e.tris.size()) +
                             " triangles after splitting repeating textures, more than 65535");
}

// Same test the engine runs: does the light's range reach the mesh's world AABB?
bool lightReaches(const RuntimeLight& rl, const Mat34& m, const Bounds& local) {
    float range = rl.light->range;
    if (range <= 0) return false;
    Vec3 ext = local.extents, center = local.center;
    Vec3 mn{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    Vec3 mx{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
            std::numeric_limits<float>::lowest()};
    for (int i = 0; i < 8; i++) {
        Vec3 world = m.point(center + Vec3{(i & 1) ? ext.x : -ext.x, (i & 2) ? ext.y : -ext.y, (i & 4) ? ext.z : -ext.z});
        mn = vmin(mn, world);
        mx = vmax(mx, world);
    }
    Vec3 p = rl.flat->worldPosition;
    Vec3 c = vmax(mn, vmin(mx, p));
    Vec3 d{c.x - p.x, c.y - p.y, c.z - p.z};
    return d.x * d.x + d.y * d.y + d.z * d.z < range * range;
}

void writeWorldAabb(BinWriter& w, const Mat34& m, const Bounds& local, float gte) {
    Vec3 ext = local.extents, center = local.center;
    Vec3 mn{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    Vec3 mx{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
            std::numeric_limits<float>::lowest()};
    for (int i = 0; i < 8; i++) {
        Vec3 corner = center + Vec3{(i & 1) ? ext.x : -ext.x, (i & 2) ? ext.y : -ext.y, (i & 4) ? ext.z : -ext.z};
        Vec3 world = m.point(corner);
        mn = vmin(mn, world);
        mx = vmax(mx, world);
    }
    w.i32(toWorldFixed12(mn.x / gte));
    w.i32(toWorldFixed12(-mx.y / gte));
    w.i32(toWorldFixed12(mn.z / gte));
    w.i32(toWorldFixed12(mx.x / gte));
    w.i32(toWorldFixed12(-mn.y / gte));
    w.i32(toWorldFixed12(mx.z / gte));
}

// PSXTrig.ConvertRotationToPSXMatrix
void writeRotation(BinWriter& w, Quat q) {
    for (int32_t v : psxRotation(q)) w.i32(v);
}

// PSXPlayer.FindNavmesh: Physics.Raycast(transform.position, Vector3.down,
// 100) and the hit point raised by the player height. The scene format has no
// physics colliders, so the ray is cast against the front faces of every
// active mesh (what Unity's primitive and mesh colliders amount to).
Vec3 findCamPoint(Vec3 origin, float height, const std::vector<ExpObject>& exporters) {
    double bestT = 100.0;
    bool hit = false;
    for (const ExpObject& e : exporters) {
        if (!e.obj->active || !e.flat->activeInHierarchy) continue;
        const Mat34& m = e.flat->localToWorld;
        for (const auto& sm : e.mesh->submeshes)
            for (size_t i = 0; i + 2 < sm.size(); i += 3) {
                Vec3 a = m.point(e.mesh->positions[size_t(sm[i])]);
                Vec3 b = m.point(e.mesh->positions[size_t(sm[i + 1])]);
                Vec3 c = m.point(e.mesh->positions[size_t(sm[i + 2])]);
                // Edge functions in XZ; a front face seen from above has normal.y > 0.
                double ax = a.x - double(origin.x), az = a.z - double(origin.z);
                double bx = b.x - double(origin.x), bz = b.z - double(origin.z);
                double cx = c.x - double(origin.x), cz = c.z - double(origin.z);
                double w0 = bz * cx - bx * cz, w1 = cz * ax - cx * az, w2 = az * bx - ax * bz;
                double area = w0 + w1 + w2;
                if (area <= 0 || w0 < 0 || w1 < 0 || w2 < 0) continue;
                double y = (w0 * a.y + w1 * b.y + w2 * c.y) / area;
                double t = double(origin.y) - y;
                if (t < 0 || t > bestT) continue;
                bestT = t;
                hit = true;
            }
    }
    if (!hit) return origin + Vec3{0, height, 0};
    Vec3 point{origin.x, float(double(origin.y) - bestT), origin.z};
    return point + Vec3{0, height, 0};
}

}  // namespace splashpack_detail

}  // namespace splash
