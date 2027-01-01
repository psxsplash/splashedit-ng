#include <stb_image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

#include "decal.hh"
#include "editor/document.hh"
#include "editor/palette_edit.hh"
#include "editor/pick.hh"
#include "facing.hh"
#include "gl.h"
#include "lod.hh"
#include "scene.hh"
#include "splashpack.hh"
#include "terrain.hh"
#include "unitymath.hh"
#include "uvtile.hh"
#include "viewport/ps1view.h"
#include "viewport/ps1view/internal.hh"

namespace viewport {

using namespace gl;
using namespace detail;

namespace {

// A Scene view corner, cut by splash::tileTriangle like the exporter's.
struct TileCorner {
    splash::Vec3 pos;
    splash::Vec2 uv;
    Vec3 col;
    splash::Vec3 baked;  // the mesh's colour, without the material's
    Vec3 n{0, 0, 0};     // in render space, on a shiny material
};

TileCorner lerpTileCorner(const TileCorner& a, const TileCorner& b, float t) {
    return {a.pos + (b.pos - a.pos) * t,
            {a.uv.x + (b.uv.x - a.uv.x) * t, a.uv.y + (b.uv.y - a.uv.y) * t},
            {a.col.x + (b.col.x - a.col.x) * t, a.col.y + (b.col.y - a.col.y) * t, a.col.z + (b.col.z - a.col.z) * t},
            a.baked + (b.baked - a.baked) * t,
            {a.n.x + (b.n.x - a.n.x) * t, a.n.y + (b.n.y - a.n.y) * t, a.n.z + (b.n.z - a.n.z) * t}};
}

}  // namespace

void Ps1View::rebuild() {
    m_verts.clear();
    m_bakeAttrs.clear();
    m_batches.clear();
    m_shineSrc.clear();
    m_shineBatches.clear();
    m_pick.clear();
    m_pickUv.clear();
    m_pickTexture.clear();
    m_decalInfo.clear();
    m_facing.clear();
    m_facingFor.reset();
    m_posed.reset();
    const std::vector<LodShown> lodsBefore = std::move(m_lods);
    m_lods.clear();
    if (!m_doc) {
        // No scene: the screen-space sky fills the background on its own.
        m_built = true;
        return;
    }

    // A preview poses a copy; picking indexes it in the same flatten order.
    if (!m_preview.empty()) {
        m_posed = m_doc->scene();
        editor::applyPreview(*m_posed, m_preview);
    }
    const splash::Scene& scene = m_posed ? *m_posed : m_doc->scene();
    std::vector<splash::FlatObject> flats = splash::flatten(scene);
    for (auto& [key, c] : m_cycling) c.used = false;
    m_cycleSeen.clear();

    // Collect geometry into buckets by blend and texture.
    using BucketKey = std::pair<splash::Blend, unsigned>;
    std::map<BucketKey, std::vector<Vertex>> buckets;
    std::map<BucketKey, std::vector<BakeAttr>> attrBuckets;  // m_bakeWantAttrs: in step with buckets
    std::map<std::tuple<unsigned, bool, bool>, std::vector<ShineVert>> shineBuckets;  // texture, half, blended material
    std::map<std::string, splash::Mesh>& meshCache = m_meshCache;
    if (m_doc->loadId() != m_meshCacheLoad || m_doc->assetsId() != m_meshCacheAssets) {
        meshCache.clear();
        // An import may have rewritten a texture under the same name.
        if (m_doc->assetsId() != m_meshCacheAssets)
            for (auto& [path, id] : m_texCache)
                if (id != m_white && id != m_fallback) glDeleteTextures(1, &id);
        if (m_doc->assetsId() != m_meshCacheAssets) {
            m_texCache.clear();
            m_averages.clear();
            for (auto& [key, c] : m_cycling)
                if (c.id) glDeleteTextures(1, &c.id);
            m_cycling.clear();
        }
        m_meshCacheLoad = m_doc->loadId();
        m_meshCacheAssets = m_doc->assetsId();
    }
    m_pick.clear();
    m_pickUv.clear();
    m_pickTexture.clear();
    std::set<std::string> uvPosed;
    // Where each facing mesh's triangles went: turned to the camera later.
    struct FacedPart {
        splash::FlatObject placed;
        BucketKey bucket;
        size_t first, count;  // in the bucket
        std::optional<std::tuple<unsigned, bool, bool>> shine;
        size_t shineFirst;
        size_t pickFirst, pickCount;
    };
    std::vector<FacedPart> facedParts;
    std::vector<splash::DecalSurface> decalSurfaces;  // every drawn mesh, for the decals below
    const bool prefabUnlit =
        m_doc->inPrefabMode() && std::none_of(flats.begin(), flats.end(), [](const splash::FlatObject& fo) {
            return fo.activeInHierarchy && fo.object->light && fo.object->light->enabled;
        });
    const auto meshAt = [&](const std::string& path) -> const splash::Mesh* {
        const auto it = meshCache.find(path);
        if (it != meshCache.end()) return &it->second;
        try {
            splash::Mesh m = splash::loadMesh(m_doc->resolve(path));
            return &(meshCache[path] = std::move(m));
        } catch (const std::exception& e) {
            std::fprintf(stderr, "viewport: cannot load mesh %s: %s\n", path.c_str(), e.what());
            return nullptr;
        }
    };
    const auto averageOf = [&](const std::string& texture) {
        const auto it = m_averages.find(texture);
        if (it != m_averages.end()) return it->second;
        std::array<float, 3> average{1, 1, 1};
        try {
            average = splash::averageColour(splash::loadImage(m_doc->resolve(texture)));
        } catch (const std::exception&) {
        }
        return m_averages[texture] = average;
    };
    // A bake draws the full mesh, and so does the console with a Fixed camera in the scene.
    const bool useLods =
        !m_bakeCam && !m_bakeWantAttrs && std::none_of(flats.begin(), flats.end(), [](const splash::FlatObject& fo) {
            return fo.activeInHierarchy && fo.object->fixedCamera;
        });
    const bool hasDecal = std::any_of(flats.begin(), flats.end(), [](const splash::FlatObject& fo) {
        return fo.activeInHierarchy && fo.object->decal.has_value();
    });
    for (size_t fi = 0; fi < flats.size(); ++fi) {
        // A bake has its one camera: a mesh that faces it is drawn turned from the start.
        const splash::FlatObject fo =
            m_bakeCam ? splash::facedObject(flats[fi],
                                            splash::axesRotation(m_bakeCam->right, m_bakeCam->up, m_bakeCam->forward))
                      : flats[fi];
        const bool faces = !m_bakeCam && splash::facingOf(*fo.object) != splash::Facing::None;
        // Inactive objects ship switched off and the runtime skips them until a
        // script turns them on; their lights still bake, so only meshes drop out.
        if (!fo.activeInHierarchy || !fo.object->active || !fo.object->mesh) continue;
        if (m_include && (fi >= m_include->size() || !(*m_include)[fi])) continue;
        const splash::MeshComponent& own = *fo.object->mesh;
        if (own.hidden) continue;  // sceneOverlays outlines it
        // The level of detail for the view's distance, in place of the object's own mesh.
        splash::Object version;
        const splash::Mesh* decalMesh = nullptr;  // its own mesh, when that is not the one drawn
        if (useLods && !own.lods.empty() && !fo.object->terrain && !fo.object->skin) {
            if (const splash::Mesh* base = meshAt(own.mesh); base && !base->positions.empty()) {
                LodShown l{fi, fo.localToWorld.point(base->positions[0]), {}, {}, 0};
                l.hi = l.lo;
                for (const splash::Vec3& p : base->positions) {
                    const splash::Vec3 w = fo.localToWorld.point(p);
                    l.lo = {std::min(l.lo.x, w.x), std::min(l.lo.y, w.y), std::min(l.lo.z, w.z)};
                    l.hi = {std::max(l.hi.x, w.x), std::max(l.hi.y, w.y), std::max(l.hi.z, w.z)};
                }
                for (const splash::LodLevel& level : own.lods) l.from.push_back(level.from);
                for (const LodShown& b : lodsBefore)
                    if (b.object == fi && b.from.size() == l.from.size()) l.level = b.level;
                l.level = lodLevelAt(l);
                const splash::Mesh* shown = l.level > 0 ? meshAt(own.lods[l.level - 1].mesh) : nullptr;
                if (shown) {
                    decalMesh = base;
                    version.mesh = splash::lodVersion(own, l.level - 1, averageOf);
                    if (own.vertexColors == splash::VertexColorMode::Painted)
                        version.mesh->paint = splash::lodPaint(own.paint, *base, *shown);
                }
                m_lods.push_back(std::move(l));
            }
        }
        const splash::MeshComponent& mc = version.mesh ? *version.mesh : own;
        if ((mc.mesh.empty() && !fo.object->terrain) || mc.materials.empty()) continue;
        const splash::Mesh* mesh = nullptr;
        splash::Mesh terrainMesh;
        if (fo.object->terrain) {
            // Built from the grid every rebuild (the exporter's builder), so a
            // brush stroke shows as it is painted.
            const splash::TerrainComponent* t = &*fo.object->terrain;
            splash::TerrainComponent fromFile;
            if (!splash::terrainLoaded(*t) && !t->data.empty()) {
                fromFile = *t;
                try {
                    splash::loadTerrainData(fromFile, m_doc->resolve(t->data));
                } catch (const std::exception&) {
                }
                t = &fromFile;
            }
            terrainMesh = splash::buildTerrainMesh(*t, int(mc.materials.size()));
            mesh = &terrainMesh;
        } else if (mesh = meshAt(mc.mesh); !mesh) {
            continue;
        }
        if (mesh->positions.empty() || mesh->normals.size() != mesh->positions.size()) continue;

        // World positions (Unity space); render space negates Z.
        std::vector<splash::Vec3> wp(mesh->positions.size());
        // A skin pose bends the mesh with the bones psxsplash computes for it:
        // each vertex moved by its one bone, in the exporter's 4.12 GTE space.
        std::vector<splash::BoneMatrix> bones;
        const SkinBake* bake = nullptr;
        if (auto pit = m_preview.objects.find(fo.object->name);
            pit != m_preview.objects.end() && pit->second.skin && fo.object->skin && mesh->skin) {
            bake = &skinBake(fo, mc.mesh, *mesh->skin);
            if (!bake->ok || bake->vertexBone.size() != mesh->positions.size() ||
                !splash::skinPose(bake->clips, bake->bind, editor::skinPlay(*pit->second.skin, bake->clips), bones))
                bake = nullptr;
        }
        const float gte = scene.settings.gteScaling;
        for (size_t i = 0; i < mesh->positions.size(); ++i) {
            splash::Vec3 p = mesh->positions[i];
            if (bake) {
                size_t b = size_t(bake->vertexBone[i]);
                p = splash::skinVertex(bones[b < bones.size() ? b : 0], p, fo.lossyScale, gte);
            }
            wp[i] = fo.localToWorld.point(p);
        }
        const bool haveUv = mesh->uv.size() == mesh->positions.size();
        // A UV offset track: texels added to the triangles the exporter flags,
        // those whose texture index (splash::uvTextureSlot) is uvOffsetMaterial.
        std::optional<std::array<float, 2>> uvOff;
        if (auto pit = m_preview.objects.find(fo.object->name);
            pit != m_preview.objects.end() && pit->second.uvOffset && uvPosed.insert(fo.object->name).second)
            uvOff = pit->second.uvOffset;
        splash::FlatObject coloured = flats[fi];
        if (version.mesh) coloured.object = &version;
        std::vector<splash::Vec3> colors = splash::exportVertexColors(flats, coloured, *mesh, scene.settings.ambient);
        // A prefab edited on its own seldom carries a light, and baked
        // lighting without one is black: drawn at the neutral colour instead.
        if (prefabUnlit) colors.clear();
        // Decals take the triangles drawn below, cut where a texture repeats, as in the export.
        splash::DecalSurface& decalOn = decalSurfaces.emplace_back();
        decalOn.object = int(fi);
        decalOn.excluded = splash::decalExclusion(*fo.object);
        const bool mirrored = splash::mirrors(fo.localToWorld);
        // A Full bake lights per pixel what the exporter lights per vertex
        // (meshColors' Baked mode, and a painted layer that no longer fits),
        // with its lighting normals.
        std::vector<splash::Vec3> lightNormals;
        bool lit = false;
        if (m_bakeWantAttrs) {
            // One that faces the camera keeps its vertex colours, an average over its headings.
            lit = !colors.empty() && splash::facingOf(*fo.object) == splash::Facing::None &&
                  (mc.vertexColors == splash::VertexColorMode::Baked ||
                   (mc.vertexColors == splash::VertexColorMode::Painted && mc.paint.size() != mesh->positions.size()));
            lightNormals = mc.smoothNormals ? splash::smoothNormals(*mesh) : mesh->normals;
            for (splash::Vec3& n : lightNormals) n = splash::normalized(splash::rotate(fo.worldRotation, n));
        }

        for (size_t sub = 0; sub < mesh->submeshes.size(); ++sub) {
            const splash::Material& mat = mc.materials[std::min(sub, mc.materials.size() - 1)];
            bool textured = !mat.texture.empty();
            // The export ignores a sidecar on a texture in a palette group (they share one CLUT).
            const splash::BitDepth matDepth = splash::materialDepth(mc, mat);
            unsigned tex =
                textured && matDepth != splash::BitDepth::Bpp16 && splash::materialPaletteGroup(mc, mat).empty()
                    ? cyclingTextureFor(mat.texture, matDepth)
                    : 0;
            if (!tex) tex = textureFor(mat.texture);
            splash::Vec2 duv{0, 0};
            if (uvOff && textured &&
                splash::uvTextureSlot(mc, std::min(sub, mc.materials.size() - 1)) == mc.uvOffsetMaterial) {
                // PSX u = uv.x * (w - 1), v = (1 - uv.y) * (h - 1).
                auto ts = m_texSize.find(tex);
                if (ts != m_texSize.end() && ts->second.first > 1 && ts->second.second > 1)
                    duv = {(*uvOff)[0] / float(ts->second.first - 1), -(*uvOff)[1] / float(ts->second.second - 1)};
            }
            std::vector<Vertex>& bucket = buckets[{mat.blend, tex}];
            const std::vector<int> tri = editor::exportOrder(*mesh, mesh->submeshes[sub]);
            // The same triangles in Unity world space for picking, tagged with the object.
            const size_t firstTri = m_pick.positions.size() / 3;
            for (size_t k = 0; k + 2 < tri.size(); k += 3)
                for (size_t j = 0; j < 3; ++j) {
                    const size_t i = (size_t)tri[k + j];
                    m_pick.positions.push_back(wp[i]);
                    m_pickUv.push_back(haveUv ? splash::Vec2{mesh->uv[i].x + duv.x, mesh->uv[i].y + duv.y}
                                              : splash::Vec2{});
                }
            m_pick.ranges.push_back({(int)fi, firstTri, m_pick.positions.size() / 3 - firstTri});
            m_pickTexture.push_back(matDepth == splash::BitDepth::Bpp16 ? textureFor("") : tex);
            const size_t firstVertex = bucket.size();
            // Shine: the same triangles again with their normals, cut where the
            // mesh is, so that both snap to the same places and depths.
            // A normal goes through the object's rotation and the inverse of
            // its scale (localToWorld is R * S: R * S^-1 n = M * S^-2 n).
            std::vector<ShineVert>* shine = nullptr;
            const float grey = std::clamp(mat.shine.strength, 0.0f, 1.0f) * 0.5f;
            std::optional<std::tuple<unsigned, bool, bool>> shineKey;
            if (!m_bakeCam && !mat.shine.texture.empty()) {
                shineKey = {textureFor(mat.shine.texture), mat.shine.blend == splash::ShineBlend::Half,
                            mat.blend != splash::Blend::Opaque};
                shine = &shineBuckets[*shineKey];
            }
            const size_t firstShine = shine ? shine->size() : 0;
            auto shineNormal = [&](size_t i) {
                const splash::Vec3 n = mesh->normals[i], s = fo.lossyScale;
                const splash::Vec3 q{s.x != 0 ? n.x / (s.x * s.x) : 0.f, s.y != 0 ? n.y / (s.y * s.y) : 0.f,
                                     s.z != 0 ? n.z / (s.z * s.z) : 0.f};
                const splash::Mat34& m = fo.localToWorld;
                return normalize(Vec3{m.m[0][0] * q.x + m.m[0][1] * q.y + m.m[0][2] * q.z,
                                      m.m[1][0] * q.x + m.m[1][1] * q.y + m.m[1][2] * q.z,
                                      -(m.m[2][0] * q.x + m.m[2][1] * q.y + m.m[2][2] * q.z)});
            };
            // The exporter's colour, so this view lights the scene the way the game does.
            auto corner = [&](int idx) {
                const size_t i = (size_t)idx;
                TileCorner k;
                k.pos = wp[i];
                k.uv = haveUv ? mesh->uv[i] : splash::Vec2{};
                k.col = i < colors.size() ? Vec3{colors[i].x, colors[i].y, colors[i].z} : Vec3{0.5f, 0.5f, 0.5f};
                k.baked = i < colors.size() ? colors[i] : splash::Vec3{1, 1, 1};
                if (!textured) k.col = {k.col.x * mat.color[0], k.col.y * mat.color[1], k.col.z * mat.color[2]};
                if (shine) k.n = shineNormal(i);
                return k;
            };
            auto emit = [&](const TileCorner& k) {
                bucket.push_back(
                    {k.pos.x, k.pos.y, -k.pos.z, k.uv.x + duv.x, k.uv.y + duv.y, k.col.x, k.col.y, k.col.z});
                if (!shine) return;
                const Vec3 n = normalize(k.n);
                shine->push_back({k.pos.x, k.pos.y, -k.pos.z, n.x, n.y, n.z, grey});
            };
            auto emitTriangle = [&](const std::array<TileCorner, 3>& t) {
                for (const TileCorner& c : t) emit(c);
                if (!decalMesh)
                    splash::addDecalTriangle(
                        decalOn, {{t[0].pos, t[1].pos, t[2].pos}, {t[0].baked, t[1].baked, t[2].baked}}, mirrored);
            };
            // A texture repeating across a face is cut into the pieces the
            // exporter makes, each drawn affine on its own as the console
            // does. The bakes keep the authored corners (bakeClip and the
            // attribute buckets are indexed by them) and sample per pixel.
            const bool cut = textured && haveUv && !m_bakeCam && !m_bakeWantAttrs;
            std::vector<std::array<TileCorner, 3>> pieces;
            for (size_t k = 0; k + 2 < tri.size(); k += 3) {
                std::array<TileCorner, 3> t{corner(tri[k]), corner(tri[k + 1]), corner(tri[k + 2])};
                pieces.clear();
                if (!cut || !splash::tileTriangle(t, pieces, lerpTileCorner)) {
                    emitTriangle(t);
                    continue;
                }
                for (const auto& pc : pieces) emitTriangle(pc);
            }
            if (m_bakeCam) bakeClip(fo, *mesh, tri, &bucket[firstVertex]);
            if (faces)
                facedParts.push_back({fo,
                                      {mat.blend, tex},
                                      firstVertex,
                                      bucket.size() - firstVertex,
                                      shineKey,
                                      firstShine,
                                      firstTri * 3,
                                      m_pick.positions.size() - firstTri * 3});
            if (m_bakeWantAttrs) {
                std::vector<BakeAttr>& ab = attrBuckets[{mat.blend, tex}];
                for (int idx : tri) {
                    const size_t i = size_t(idx);
                    BakeAttr a;
                    a.wx = wp[i].x, a.wy = wp[i].y, a.wz = wp[i].z;
                    a.nx = lightNormals[i].x, a.ny = lightNormals[i].y, a.nz = lightNormals[i].z;
                    if (!textured) a.ar = mat.color[0], a.ag = mat.color[1], a.ab = mat.color[2];
                    a.lit = lit ? 1.f : 0.f;
                    ab.push_back(a);
                }
            }
        }
        // A decal lies on the object's own mesh whatever is drawn, as in the export.
        if (decalMesh && hasDecal) {
            std::vector<splash::Vec3> baked = splash::exportVertexColors(flats, fo, *decalMesh, scene.settings.ambient);
            if (prefabUnlit) baked.clear();
            const bool uvs = decalMesh->uv.size() == decalMesh->positions.size();
            for (size_t sub = 0; sub < decalMesh->submeshes.size(); ++sub) {
                const std::vector<int> tri = editor::exportOrder(*decalMesh, decalMesh->submeshes[sub]);
                const bool textured = !own.materials[std::min(sub, own.materials.size() - 1)].texture.empty();
                for (size_t k = 0; k + 2 < tri.size(); k += 3) {
                    std::array<TileCorner, 3> t;
                    for (size_t j = 0; j < 3; ++j) {
                        const size_t i = size_t(tri[k + j]);
                        t[j].pos = fo.localToWorld.point(decalMesh->positions[i]);
                        t[j].uv = uvs ? decalMesh->uv[i] : splash::Vec2{};
                        t[j].baked = i < baked.size() ? baked[i] : splash::Vec3{1, 1, 1};
                    }
                    std::vector<std::array<TileCorner, 3>> pieces;
                    if (!textured || !uvs || !splash::tileTriangle(t, pieces, lerpTileCorner)) pieces = {t};
                    for (const auto& p : pieces)
                        splash::addDecalTriangle(
                            decalOn, {{p[0].pos, p[1].pos, p[2].pos}, {p[0].baked, p[1].baked, p[2].baked}}, mirrored);
                }
            }
        }
    }

    // Decals: the exporter's pieces (core/decal.hh) on the meshes drawn above,
    // pickable as the decal object.
    std::map<unsigned, std::vector<Vertex>> decalBuckets;
    std::map<unsigned, std::vector<BakeAttr>> decalAttrs;
    for (size_t fi = 0; fi < flats.size(); ++fi) {
        const splash::FlatObject& fo = flats[fi];
        if (!fo.activeInHierarchy || !fo.object->active || !fo.object->decal) continue;
        const splash::DecalComponent& d = *fo.object->decal;
        const splash::DecalBuild b =
            splash::buildDecal(d, fo.worldPosition, fo.worldRotation, fo.lossyScale, decalSurfaces);
        DecalInfo& info = m_decalInfo[fo.object];
        info.triangles = b.coveredTriangles();
        for (const splash::DecalCoverage& c : b.covered)
            info.covered.push_back({flats[size_t(c.object)].object->name, c.triangles});
        for (int x : b.excludedHit)
            info.excluded.push_back({flats[size_t(x)].object->name, splash::decalExclusion(*flats[size_t(x)].object)});
        if (d.texture.empty() || fo.object->skin) continue;
        info.pieces = int(b.pieces.size());
        std::vector<Vertex>& bucket = decalBuckets[textureFor(d.texture)];
        const size_t firstTri = m_pick.positions.size() / 3;
        for (const splash::DecalPiece& p : b.pieces)
            for (const splash::DecalCorner& c : p.c) {
                bucket.push_back({c.world.x, c.world.y, -c.world.z, c.uv.x, c.uv.y, c.color.x, c.color.y, c.color.z});
                if (m_bakeWantAttrs) {
                    BakeAttr a;
                    a.wx = c.world.x, a.wy = c.world.y, a.wz = c.world.z;
                    decalAttrs[textureFor(d.texture)].push_back(a);
                }
                m_pick.positions.push_back(c.world);
                m_pickUv.push_back({c.uv.x, c.uv.y});
            }
        m_pick.ranges.push_back({(int)fi, firstTri, m_pick.positions.size() / 3 - firstTri});
        m_pickTexture.push_back(textureFor(d.texture));
    }

    // One batch per texture; the sky is drawn separately in screen space.
    // The semi-transparent ones go last, after the decals.
    std::map<BucketKey, size_t> bucketAt;
    std::map<std::tuple<unsigned, bool, bool>, size_t> shineAt;
    auto addBatches = [&](bool blended) {
        for (auto& [key, verts] : buckets) {
            if (verts.empty() || (key.first != splash::Blend::Opaque) != blended) continue;
            int start = (int)m_verts.size();
            bucketAt[key] = m_verts.size();
            m_verts.insert(m_verts.end(), verts.begin(), verts.end());
            if (m_bakeWantAttrs)
                m_bakeAttrs.insert(m_bakeAttrs.end(), attrBuckets[key].begin(), attrBuckets[key].end());
            m_batches.push_back({key.second, start, (int)verts.size(), false, key.first});
        }
    };
    addBatches(false);
    for (auto& [key, verts] : shineBuckets) {
        if (verts.empty()) continue;
        int start = (int)m_shineSrc.size();
        shineAt[key] = m_shineSrc.size();
        m_shineSrc.insert(m_shineSrc.end(), verts.begin(), verts.end());
        m_shineBatches.push_back({std::get<0>(key), std::get<1>(key), std::get<2>(key), start, (int)verts.size()});
    }
    for (auto& [tex, verts] : decalBuckets) {
        if (verts.empty()) continue;
        int start = (int)m_verts.size();
        m_verts.insert(m_verts.end(), verts.begin(), verts.end());
        if (m_bakeWantAttrs) m_bakeAttrs.insert(m_bakeAttrs.end(), decalAttrs[tex].begin(), decalAttrs[tex].end());
        m_batches.push_back({tex, start, (int)verts.size(), true});
    }
    addBatches(true);

    for (const FacedPart& p : facedParts) {
        FacingRun run{p.placed, bucketAt[p.bucket] + p.first, 0, p.pickFirst, {}, {}, {}, {}};
        for (size_t i = 0; i < p.count; i++) {
            const Vertex& v = m_verts[run.vert + i];
            run.verts.push_back({v.px, v.py, -v.pz});
        }
        if (p.shine) {
            run.shine = shineAt[*p.shine] + p.shineFirst;
            for (size_t i = 0; i < p.count; i++) {  // one per vertex
                const ShineVert& v = m_shineSrc[run.shine + i];
                run.shineVerts.push_back({v.px, v.py, -v.pz});
                run.shineNormals.push_back({v.nx, v.ny, -v.nz});
            }
        }
        const auto from = m_pick.positions.begin() + std::ptrdiff_t(p.pickFirst);
        run.picks.assign(from, from + std::ptrdiff_t(p.pickCount));
        m_facing.push_back(std::move(run));
    }

    // Frame the scene bounds from the current eye direction so any scene fits.
    splash::Bounds bounds;
    bool any = false;
    for (const Batch& b : m_batches) {
        for (int i = b.start; i < b.start + b.count; ++i) {
            Vec3 gp{m_verts[(size_t)i].px, m_verts[(size_t)i].py, m_verts[(size_t)i].pz};
            if (!any) {
                bounds = splash::Bounds({gp.x, gp.y, gp.z}, {0, 0, 0});
                any = true;
            } else {
                bounds.encapsulate({gp.x, gp.y, gp.z});
            }
        }
    }
    m_haveSceneBounds = any;
    if (any) m_sceneBounds = bounds;
    // Frame once per loaded scene; edits must not move the camera.
    if (any && m_framedLoad != m_doc->loadId()) {
        m_framedLoad = m_doc->loadId();
        Vec3 center{bounds.center.x, bounds.center.y, bounds.center.z};
        float radius = std::sqrt(splash::sqrMagnitude(bounds.extents));
        radius = std::max(radius, 1.0f);
        // Keep the old courtyard's eye direction. The distance is a fixed
        // multiple of the bounding radius: it crops a large flat floor the way
        // the original tuned camera did, while scaling to frame other scenes.
        Vec3 dir = normalize(Vec3{7.6f, 5.2f, 9.2f} - Vec3{-0.9f, 0.9f, -2.0f});
        float dist = radius * 1.15f;
        m_target = center;
        m_eye = center + dir * dist;
    }

    // Cycling textures no object draws any more.
    for (auto it = m_cycling.begin(); it != m_cycling.end();) {
        if (it->second.used) {
            ++it;
            continue;
        }
        if (it->second.id) {
            m_texSize.erase(it->second.id);
            glDeleteTextures(1, &it->second.id);
        }
        it = m_cycling.erase(it);
    }
    m_built = true;
}

void Ps1View::turnFacing() {
    if (m_facing.empty()) return;
    const splash::Quat cam = cameraRotation();
    if (m_facingFor && m_facingFor->x == cam.x && m_facingFor->y == cam.y && m_facingFor->z == cam.z &&
        m_facingFor->w == cam.w)
        return;
    m_facingFor = cam;
    for (const FacingRun& run : m_facing) {
        const splash::Quat to = splash::facedObject(run.placed, cam).worldRotation, was = run.placed.worldRotation;
        const splash::Quat back{-was.x, -was.y, -was.z, was.w};
        const splash::Vec3 at = run.placed.localToWorld.position();
        auto turned = [&](splash::Vec3 v) { return splash::rotate(to, splash::rotate(back, v)); };
        for (size_t i = 0; i < run.verts.size(); i++) {
            const splash::Vec3 p = at + turned(run.verts[i] - at);
            Vertex& v = m_verts[run.vert + i];
            v.px = p.x, v.py = p.y, v.pz = -p.z;
        }
        for (size_t i = 0; i < run.shineVerts.size(); i++) {
            const splash::Vec3 p = at + turned(run.shineVerts[i] - at), n = turned(run.shineNormals[i]);
            ShineVert& v = m_shineSrc[run.shine + i];
            v.px = p.x, v.py = p.y, v.pz = -p.z, v.nx = n.x, v.ny = n.y, v.nz = -n.z;
        }
        for (size_t i = 0; i < run.picks.size(); i++) m_pick.positions[run.pick + i] = at + turned(run.picks[i] - at);
    }
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferData(GL_ARRAY_BUFFER, m_verts.size() * sizeof(Vertex), m_verts.data(), GL_DYNAMIC_DRAW);
}

}  // namespace viewport
