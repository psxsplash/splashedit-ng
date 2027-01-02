#include "splashpack/internal.hh"
#include "uvtile.hh"

namespace splash {

namespace splashpack_detail {

PackedNormal packVertexNormal(Vec3 n) {
    const int x = std::clamp(int(std::lround(n.x * 63)), -63, 63), y = std::clamp(int(std::lround(n.y * 63)), -63, 63),
              z = std::clamp(int(std::lround(n.z * 31)), -31, 31);
    return {uint32_t(x & 0x7F) | uint32_t(y & 0x7F) << 7 | uint32_t(z & 0x3F) << 14, int16_t(x * 65), int16_t(y * 65),
            int16_t(z * 132)};
}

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
    Vec3 light;  // the normal a runtime light shades it with, when the mesh is lit per vertex
    Color color;
    Vec2 uv;
    float w[3];
};

Corner lerpCorner(const Corner& a, const Corner& b, float t) {
    Corner r;
    r.pos = a.pos + (b.pos - a.pos) * t;
    r.normal = normalized(a.normal + (b.normal - a.normal) * t);
    r.light = normalized(a.light + (b.light - a.light) * t);
    r.color = {a.color.r + (b.color.r - a.color.r) * t, a.color.g + (b.color.g - a.color.g) * t,
               a.color.b + (b.color.b - a.color.b) * t};
    r.uv = {a.uv.x + (b.uv.x - a.uv.x) * t, a.uv.y + (b.uv.y - a.uv.y) * t};
    for (int j = 0; j < 3; j++) r.w[j] = a.w[j] + (b.w[j] - a.w[j]) * t;
    return r;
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
        res.warnings.push_back(e.obj->name +
                               ": a skinned mesh does not shine on the console yet; its Shine is left out");
        e.shine = nullptr;
        e.shineTexture = nullptr;
    }
    const std::vector<Color> colors = meshColors(fo, mc, m, lights, ambient);
    // Lit per vertex on the console: with the normals the bake would use.
    std::vector<Vec3> lightNormals;
    if (e.dynamicLitSmooth) {
        lightNormals = mc.smoothNormals ? smoothNormals(m) : m.normals;
        // The two sides of a sheet average to nothing: each keeps its own.
        for (size_t i = 0; i < lightNormals.size(); i++)
            if (dot(lightNormals[i], lightNormals[i]) == 0) lightNormals[i] = m.normals[i];
    }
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
        // The engine turns a normal by the object's rotation only (the scale
        // is in the vertices), so the normal of the scaled surface. A mesh scaled
        // to nothing on an axis is flat across it.
        auto scaledNormal = [&](Vec3 n) {
            const Vec3 s = fo.lossyScale;
            auto over = [](float a, float b) { return a / (b != 0 ? b : 1e-4f); };
            return normalized(Vec3{over(n.x, s.x), over(n.y, s.y), over(n.z, s.z)});
        };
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
                const Vec3 n = scaledNormal(k.normal);
                p.snx = toPsxCoord(n.x);
                p.sny = toPsxCoord(-n.y);
                p.snz = toPsxCoord(n.z);
            }
            return p;
        };
        auto corner = [&](int idx, int slot) {
            size_t i = size_t(idx);
            Corner k{m.positions[i], m.normals[i], lightNormals.empty() ? Vec3{} : lightNormals[i],
                     colors[i],      uvs[i],       {}};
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
            auto drawn = [&](const std::array<Corner, 3>& t) {
                auto rgb = [](const Corner& q) { return Vec3{q.color.r, q.color.g, q.color.b}; };
                e.drawn.push_back({{t[0].pos, t[1].pos, t[2].pos}, {rgb(t[0]), rgb(t[1]), rgb(t[2])}});
            };
            // The normals runtime lights shade it with. A flat triangle takes its
            // face's, so the triangles of one wall agree whatever the corner
            // normals do; one lit per vertex takes each corner's.
            auto setLightNormals = [&](PsxTri& out, const std::array<Corner, 3>& t) {
                if (!e.dynamicLit) return;
                PsxVert& v0 = out.v[0];
                if (e.dynamicLitSmooth) {
                    PackedNormal n[3];
                    for (int j = 0; j < 3; j++) {
                        const Vec3 s = scaledNormal(t[size_t(j)].light);
                        n[j] = packVertexNormal({s.x, -s.y, s.z});
                    }
                    v0.nx = n[0].x;
                    v0.ny = n[0].y;
                    v0.nz = n[0].z;
                    if (n[1].bits != n[0].bits || n[2].bits != n[0].bits)
                        for (int j = 0; j < 2; j++) out.normals12[j] = n[j + 1].bits;
                    return;
                }
                const Vec3 o = scale(t[0].pos, fo.lossyScale);
                Vec3 n = cross(scale(t[1].pos, fo.lossyScale) - o, scale(t[2].pos, fo.lossyScale) - o);
                const float most = std::max({std::abs(n.x), std::abs(n.y), std::abs(n.z)});
                if (most == 0) return;  // no area: keeps its corner's
                n = normalized(n * (1 / most));
                if (dot(n, scaledNormal(t[0].normal)) < 0) n = n * -1.f;
                v0.nx = toPsxCoord(n.x);
                v0.ny = toPsxCoord(-n.y);
                v0.nz = toPsxCoord(n.z);
            };
            std::vector<std::array<Corner, 3>> pieces;
            if (texIndex == -1 || !tileTriangle(k, pieces, lerpCorner)) {
                // One texture copy covers it: emit it as authored, corners in mesh order for the BVH.
                e.tris.push_back({{convert(k[0]), convert(k[1]), convert(k[2])}, texIndex, shiny});
                e.tris.back().blend = mat.blend;
                setLightNormals(e.tris.back(), k);
                drawn(k);
                for (int v : {tri[i], tri[i + 1], tri[i + 2]}) e.triPositions.push_back(m.positions[size_t(v)]);
                if (!e.vertexBone.empty())
                    for (const Corner& q : k) e.triBones.push_back(bonesFor(q));
                continue;
            }
            for (const auto& pc : pieces) {
                e.tris.push_back({{convert(pc[0]), convert(pc[1]), convert(pc[2])}, texIndex, shiny});
                e.tris.back().blend = mat.blend;
                setLightNormals(e.tris.back(), pc);
                drawn(pc);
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
        Vec3 world =
            m.point(center + Vec3{(i & 1) ? ext.x : -ext.x, (i & 2) ? ext.y : -ext.y, (i & 4) ? ext.z : -ext.z});
        mn = vmin(mn, world);
        mx = vmax(mx, world);
    }
    Vec3 p = rl.flat->worldPosition;
    Vec3 c = vmax(mn, vmin(mx, p));
    Vec3 d{c.x - p.x, c.y - p.y, c.z - p.z};
    return d.x * d.x + d.y * d.y + d.z * d.z < range * range;
}

void writeWorldBox(BinWriter& w, const Vec3& mn, const Vec3& mx, float gte) {
    w.i32(toWorldFixed12(mn.x / gte));
    w.i32(toWorldFixed12(-mx.y / gte));
    w.i32(toWorldFixed12(mn.z / gte));
    w.i32(toWorldFixed12(mx.x / gte));
    w.i32(toWorldFixed12(-mn.y / gte));
    w.i32(toWorldFixed12(mx.z / gte));
}

void worldBox(const Mat34& m, const Bounds& local, Vec3* lo, Vec3* hi) {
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
    *lo = mn;
    *hi = mx;
}

void writeWorldAabb(BinWriter& w, const Mat34& m, const Bounds& local, float gte) {
    Vec3 mn, mx;
    worldBox(m, local, &mn, &mx);
    writeWorldBox(w, mn, mx, gte);
}

static Mat34 noTransform() {
    Mat34 m;
    m.m[0][0] = m.m[1][1] = m.m[2][2] = 1;
    return m;
}

std::pair<Mat34, Bounds> drawnBounds(const ExpObject& e) {
    const Facing f = facingOf(*e.obj);
    const std::vector<Vec3>& points = e.triPositions.empty() ? e.mesh->positions : e.triPositions;
    if (f == Facing::None || points.empty())
        return {e.flat->localToWorld, e.pieceBounds ? *e.pieceBounds : e.mesh->bounds()};
    return {noTransform(), facingBounds(f, e.flat->localToWorld, points.data(), points.size())};
}

CullPoints cullPoints(const ExpObject& e, std::deque<std::vector<Vec3>>& store) {
    const Facing f = facingOf(*e.obj);
    if (f == Facing::None) return {e.flat->localToWorld, &e.triPositions};
    std::vector<Vec3>& out = store.emplace_back();
    out.reserve(e.triPositions.size());
    for (size_t i = 0; i + 2 < e.triPositions.size(); i += 3) {
        const Bounds b = facingBounds(f, e.flat->localToWorld, &e.triPositions[i], 3);
        out.insert(out.end(), {b.min(), b.center, b.max()});
    }
    return {noTransform(), &out};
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
        if (!e.obj->active || !e.flat->activeInHierarchy || e.obj->spawnPool > 0) continue;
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
