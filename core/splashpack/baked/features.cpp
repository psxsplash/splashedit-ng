#include "splashpack/baked/stages.hh"

namespace splash {

namespace splashpack_detail {

namespace baked_export {

std::optional<ExportResult> buildNavigation(BakedExport& bk) {
    auto& res = bk.res;
    auto& flat = bk.flat;
    auto& exporters = bk.exporters;
    auto& agents = bk.agents;
    auto& playerObj = bk.playerObj;
    auto& navObj = bk.navObj;
    auto& navSpawn = bk.navSpawn;
    auto& playerPos = bk.playerPos;
    auto& playerHeight = bk.playerHeight;
    auto& playerRadius = bk.playerRadius;
    const auto& sceneObjects = bk.sceneObjects;
    auto& roomObjs = bk.roomObjs;
    auto& nav = bk.nav;
    ExportStats& st = res.stats;
    // Nav regions. Agent size comes from the player (or its defaults); the
    // navigation settings override everything when present.
    NavBuildParams np;
    np.agentRadius = playerRadius;
    np.agentHeight = playerHeight;
    const NavBakeSettings* bake = nullptr;
    if (navObj) {
        np.agentRadius = navObj->object->navigation->agentRadius;
        np.agentHeight = navObj->object->navigation->agentHeight;
        bake = &navObj->object->navigation->nav;
    } else if (playerObj) {
        bake = &playerObj->object->player->nav;
    }
    if (bake) {
        np.maxStepHeight = bake->maxStepHeight;
        np.walkableSlopeAngle = bake->walkableSlopeAngle;
        np.cellSize = bake->cellSize;
        np.cellHeight = bake->cellHeight;
        np.minRegionArea = bake->minRegionArea;
        np.mergeRegionArea = bake->mergeRegionArea;
        np.maxSimplifyError = bake->maxSimplifyError;
        np.maxEdgeLength = bake->maxEdgeLength;
        np.partition = bake->partition;
        np.detailSampleDist = bake->detailSampleDist;
        np.detailMaxError = bake->detailMaxError;
        np.maxPlaneError = bake->maxPlaneError;
    }
    std::vector<NavInputObject> navIn;
    // Over the scene's objects; parts cut out for streaming share their mesh.
    for (size_t oi = 0; oi < sceneObjects; oi++) {
        const ExpObject& e = exporters[oi];
        if (e.obj->spawnPool > 0) continue;  // its copies are not there when the scene loads
        NavInputObject n{e.obj->collider && e.obj->collider->kind == ColliderKind::Static,
                         e.obj->collider && e.obj->collider->platform,
                         e.flat->localToWorld,
                         &e.mesh->positions,
                         {},
                         e.mesh->bounds()};
        for (const auto& sm : e.mesh->submeshes) n.triangles.insert(n.triangles.end(), sm.begin(), sm.end());
        // Walkable terrain rolls inside one Recast region: split them to fit.
        if (n.walkable && e.obj->terrain) np.splitByPlaneError = true;
        navIn.push_back(std::move(n));
    }
    // Walk-off zones: active objects only, like trigger boxes.
    std::vector<Bounds> walkoffBoxes;
    for (size_t i = 0; i < flat.size(); i++) {
        const FlatObject& fo = flat[i];
        if (!fo.activeInHierarchy || !fo.object->active || !fo.object->walkoff) continue;
        Vec3 lo, hi;
        walkoffWorldBox(fo, &lo, &hi);
        Bounds b;
        b.setMinMax(lo, hi);
        walkoffBoxes.push_back(b);
        st.walkoffZones.push_back({fo.object->name, int(i), 0});
    }
    nav = buildNavRegions(navIn, np, playerObj ? playerPos : navObj ? navSpawn : playerPos, res.errors,
                                  roomBoxes(roomObjs), walkoffBoxes);
    for (size_t z = 0; z < st.walkoffZones.size() && z < nav.walkoffEdgesPerZone.size(); z++)
        st.walkoffZones[z].edges = nav.walkoffEdgesPerZone[z];
    if (!res.ok()) return res;
    if (nav.regions.size() > 65535 || nav.portals.size() > 65535) {
        res.errors.push_back("too many nav regions or portals");
        return res;
    }
    st.navWanted = playerObj || navObj;
    st.navRegions = int(nav.regions.size());
    st.navCellSizeAsked = np.cellSize;
    st.navMaxPlaneError = np.maxPlaneError;
    st.navCellSize = nav.cellSize;
    st.navExtentX = nav.extentX;
    st.navExtentZ = nav.extentZ;
    for (const NavRegion& r : nav.regions) {
        std::vector<Vec3>& o = st.navOutlines.emplace_back();
        for (const Vec2& v : r.verts) o.push_back({v.x, r.planeA * v.x + r.planeB * v.y + r.planeD, v.y});
        ExportStats::NavRegionInfo& info = st.navInfo.emplace_back();
        float cx = 0, cz = 0;
        for (const Vec2& v : r.verts) {
            cx += v.x;
            cz += v.y;
        }
        if (!r.verts.empty()) {
            cx /= float(r.verts.size());
            cz /= float(r.verts.size());
        }
        info.centroid = {cx, r.planeA * cx + r.planeB * cz + r.planeD, cz};
        info.floorY = info.centroid.y;
        info.planeA = r.planeA;
        info.planeB = r.planeB;
        info.planeD = r.planeD;
        info.room = r.roomIndex == 0xFF ? -1 : int(r.roomIndex);
        info.surface = int(r.surfaceType);
        info.platform = (r.flags & 1) != 0;
        info.walkoffEdges = r.walkoffEdgeMask;
        info.planeDeviation = r.maxPlaneDeviation;
        for (int p = r.portalStart; p < r.portalStart + r.portalCount; p++) {
            const NavPortal& np2 = nav.portals[size_t(p)];
            info.portals.push_back({np2.neighborRegion, np2.heightDelta,
                                    {np2.a.x, r.planeA * np2.a.x + r.planeB * np2.a.y + r.planeD, np2.a.y},
                                    {np2.b.x, r.planeA * np2.b.x + r.planeB * np2.b.y + r.planeD, np2.b.y}});
        }
    }
    st.navPortals = int(nav.portals.size());
    st.navIslands = roomBoxes(roomObjs).empty();
    if (st.navWanted && nav.regions.empty())
        res.warnings.push_back(navEmptyWarning());
    if (!agents.empty() && nav.regions.empty())
        res.warnings.push_back(agentNoNavWarning(agents.size() == 1 ? agents[0]->object->name : std::string()));
    return std::nullopt;
}

void collectShadows(BakedExport& bk) {
    auto& res = bk.res;
    const auto& gte = bk.gte;
    auto& exporters = bk.exporters;
    auto& shadows = bk.shadows;
    auto& hasShadows = bk.hasShadows;
    ExportStats& st = res.stats;
    // Blob shadows (v28), in game object order. A streamed object cut into
    // parts keeps one blob, on its first part.
    {
        std::set<const FlatObject*> seen;
        std::string dropped;
        const Object* lastDropped = nullptr;
        for (size_t oi = 0; oi < exporters.size(); oi++) {
            const ExpObject& e = exporters[oi];
            const bool pooled = e.obj->spawnPool > 0;  // a blob for every copy
            if (e.mc->shadow != ShadowMode::Blob || (!seen.insert(e.flat).second && !pooled)) continue;
            if (shadows.size() == size_t(shadow::kMaxSceneShadows)) {
                if (lastDropped != e.obj) dropped += (dropped.empty() ? "" : ", ") + e.obj->name;
                lastDropped = e.obj;
                continue;
            }
            const float size = std::clamp(e.mc->shadowSize, shadow::kMinSize, shadow::kMaxSize);
            shadows.push_back({uint16_t(oi), shadow::darknessByte(e.mc->shadowDarkness),
                               uint16_t(clampv(roundToInt(size / gte * 4096.f), 1, 65535))});
            // On a scene with nav, a blob off it lies flat under the object.
            // A static collider stands in a hole of the nav it cuts, on the
            // ground, where that is right.
            const bool staticProp = e.obj->collider && e.obj->collider->kind == ColliderKind::Static;
            if (!st.navOutlines.empty() && !staticProp && !pooled) {
                const Bounds lb = e.pieceBounds ? *e.pieceBounds : e.mesh->bounds();
                float bottom = 0, top = 0;
                for (int c = 0; c < 8; c++) {
                    const float y = e.flat->localToWorld.point(lb.center + Vec3{c & 1 ? lb.extents.x : -lb.extents.x,
                                                                                c & 2 ? lb.extents.y : -lb.extents.y,
                                                                                c & 4 ? lb.extents.z : -lb.extents.z}).y;
                    bottom = c == 0 ? y : std::min(bottom, y);
                    top = c == 0 ? y : std::max(top, y);
                }
                if (shadow::blobFor(e.flat->localToWorld.position(), bottom, top, size, e.mc->shadowDarkness,
                                    st.navOutlines, st.navInfo).region < 0)
                    res.warnings.push_back(e.obj->name +
                                           ": its Blob shadow has no navigation floor under it where the scene starts, so "
                                           "it lies flat under the object's bounds until the object moves over the floor");
            }
        }
        if (!dropped.empty())
            res.warnings.push_back("the scene has more blob shadows than the PS1 draws (" +
                                   std::to_string(shadow::kMaxSceneShadows) + "); left out: " + dropped);
    }
    hasShadows = !shadows.empty();
    st.shadows = int(shadows.size());
}

void collectShine(BakedExport& bk) {
    auto& res = bk.res;
    auto& exporters = bk.exporters;
    auto& shiny = bk.shiny;
    auto& hasShine = bk.hasShine;
    ExportStats& st = res.stats;
    // Shine (v30): the objects whose triangles shine, in game object order;
    // psxsplash keeps the first kMaxSceneShines (MAX_SCENE_SHINES).
    constexpr size_t kMaxSceneShines = 64;
    {
        std::string dropped;
        const Object* lastDropped = nullptr;
        for (size_t oi = 0; oi < exporters.size(); oi++) {
            ExpObject& e = exporters[oi];
            if (!e.shineTexture) continue;
            const bool any = std::any_of(e.tris.begin(), e.tris.end(), [](const PsxTri& t) { return t.shine; });
            if (!any) continue;
            if (shiny.size() == kMaxSceneShines) {
                if (lastDropped != e.obj) dropped += (dropped.empty() ? "" : ", ") + e.obj->name;
                lastDropped = e.obj;
                e.shineTexture = nullptr;
                continue;
            }
            shiny.push_back(oi);
        }
        if (!dropped.empty())
            res.warnings.push_back("the scene has more shiny objects than the PS1 draws (" + std::to_string(kMaxSceneShines) +
                                   "); left out: " + dropped);
    }
    hasShine = !shiny.empty();
    st.shinyObjects = int(shiny.size());
}

std::optional<ExportResult> collectParticles(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& res = bk.res;
    const auto& gte = bk.gte;
    auto& flat = bk.flat;
    auto& exporters = bk.exporters;
    auto& spriteTextures = bk.spriteTextures;
    auto& emitters = bk.emitters;
    auto& hasParticles = bk.hasParticles;
    ExportStats& st = res.stats;
    // Particle emitters (v32), active objects in flatten order. Each draws
    // from a sprite sheet, so they need the sprite table's indices; an
    // emitter on a mesh object follows its game object.
    {
        auto gnum = [](float v) {
            char b[32];
            std::snprintf(b, sizeof b, "%g", double(v));
            return std::string(b);
        };
        std::set<std::string> names;
        for (const FlatObject& fo : flat) {
            if (!fo.activeInHierarchy || !fo.object->active || !fo.object->particles) continue;
            const ParticleEmitterComponent& pe = *fo.object->particles;
            const std::string where = fo.object->name + ": Particle Emitter";
            const auto& ss = scene.spriteSheets;
            const auto sit = std::find_if(ss.begin(), ss.end(), [&](const SpriteSheet& s) { return s.name == pe.sheet; });
            if (pe.sheet.empty()) {
                res.errors.push_back(where + " has no sprite sheet: pick the sheet its particles are cut from");
                continue;
            }
            if (sit == ss.end()) {
                res.errors.push_back(where + ": no sprite sheet named '" + pe.sheet + "'");
                continue;
            }
            const size_t si = size_t(sit - ss.begin());
            uint8_t anim = particles::kNoAnim;
            if (!pe.anim.empty()) {
                size_t global = 0;
                for (size_t i = 0; i < si; i++) global += ss[i].anims.size();
                const auto ait = std::find_if(sit->anims.begin(), sit->anims.end(), [&](const SpriteAnim& a) { return a.name == pe.anim; });
                if (ait == sit->anims.end()) {
                    res.errors.push_back(where + ": sprite sheet '" + pe.sheet + "' has no animation named '" + pe.anim + "'");
                    continue;
                }
                anim = uint8_t(global + size_t(ait - sit->anims.begin()));
            } else if (spriteTextures[si] && sit->cellW > 0 && sit->cellH > 0) {
                const int cells = (spriteTextures[si]->width / sit->cellW) * (spriteTextures[si]->height / sit->cellH);
                if (pe.cell >= cells)
                    res.errors.push_back(where + ": cell " + std::to_string(pe.cell) + " is outside sprite sheet '" + pe.sheet +
                                         "' (" + std::to_string(cells) + " cells)");
            }
            if (pe.maxParticles > particles::kMaxPerEmitter)
                res.errors.push_back(where + ": " + std::to_string(pe.maxParticles) + " particles, psxsplash holds at most " +
                                     std::to_string(particles::kMaxPerEmitter) + " per emitter");
            if (!names.insert(fo.object->name).second)
                res.warnings.push_back("two particle emitters are on objects named '" + fo.object->name +
                                       "': Particles.Find and the Blocks reach only the first");
            const auto ex = std::find_if(exporters.begin(), exporters.end(), [&](const ExpObject& e) { return e.obj == fo.object; });
            const uint16_t go = ex == exporters.end() ? particles::kNoObject : uint16_t(ex - exporters.begin());
            emitters.push_back(particles::particleRecord(fo.object->name, pe, fo.localToWorld, gte, uint8_t(si), anim, go));
            const particles::Record& r = emitters.back();
            if (double(pe.rate) * pe.lifetime > double(r.maxParticles) + 0.5 && pe.loop)
                res.warnings.push_back(where + ": " + gnum(pe.rate) + " a second for " + gnum(pe.lifetime) +
                                       " s needs " + std::to_string(int(std::ceil(double(pe.rate) * pe.lifetime))) +
                                       " particles but the pool holds " + std::to_string(r.maxParticles) +
                                       ": the rest are not spawned (raise Max particles)");
        }
        if (emitters.size() > size_t(particles::kMaxEmitters))
            res.errors.push_back(std::to_string(emitters.size()) + " particle emitters, psxsplash holds at most " +
                                 std::to_string(particles::kMaxEmitters) + ": remove some");
    }
    if (!res.ok()) return res;
    hasParticles = !emitters.empty();
    st.particleEmitters = int(emitters.size());
    for (const particles::Record& r : emitters) st.particleMax += r.maxParticles;
    st.particlePoolBytes = particles::poolBytes(uint32_t(emitters.size()), uint32_t(st.particleMax));
    st.particleBumpBytes = uint32_t(st.particleMax) * particles::kBumpBytes;
    return std::nullopt;
}

void sizeBumpAllocator(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& res = bk.res;
    auto& exporters = bk.exporters;
    auto& canvases = bk.canvases;
    auto& backgrounds = bk.backgrounds;
    auto& vram = bk.vram;
    auto& luaFiles = bk.luaFiles;
    auto& streamed = bk.streamed;
    auto& shadows = bk.shadows;
    ExportStats& st = res.stats;
    st.bumpAllocatorNeed = bumpAllocatorNeed(scene, exporters, streamed, st.streamDrawTris, canvases, vram) +
                           uint32_t(shadows.size()) * shadow::kBumpBytes + st.particleBumpBytes + clutCycleBumpBytes(vram);
    {
        auto screenTrack = [](const std::vector<CutsceneTrack>& tracks) {
            return std::any_of(tracks.begin(), tracks.end(), [](const CutsceneTrack& t) {
                return t.type == TrackType::ScreenFade || t.type == TrackType::ScreenFadeColor ||
                       t.type == TrackType::Letterbox || t.type == TrackType::Shake || t.type == TrackType::Trail;
            });
        };
        bool screenTracks = false;
        for (const Cutscene& c : scene.cutscenes) screenTracks = screenTracks || screenTrack(c.tracks);
        for (const Animation& a : scene.animations) screenTracks = screenTracks || screenTrack(a.tracks);
        const bool lua = !luaFiles.empty();
        st.bumpAllocatorNeed += screenLayersBumpBytes(scene, lua, screenTracks);
        // Palette cycling's uploads sit between two MaskControls, the second only
        // while a trail forces the mask bit (psxsplash Renderer::emitPaletteUploads).
        if (clutCycleBumpBytes(vram) > 0) st.bumpAllocatorNeed += kFragMaskControl + (lua || screenTracks ? kFragMaskControl : 0);
    }
    // A background showing adds a sprite (20 bytes as a fragment) and a TPage
    // (8) per image column and layer tile, every frame.
    {
        size_t most = 0;
        for (const BgOut& b : backgrounds) most = std::max(most, b.image.size() + b.layers.size());
        st.bumpAllocatorNeed += uint32_t(most * 28);
    }
    // A terrain's quads: in the fog or the edge fade each is two triangles with
    // a fog pass, and near the camera some are split.
    const bool fades = scene.settings.fog.enabled || scene.settings.edgeFade;
    int terrainQuads = 0;
    for (const ExpObject& e : exporters)
        if (e.heightmap) terrainQuads += e.heightmap->quadBudget;
    if (terrainQuads) st.bumpAllocatorNeed += uint32_t(terrainQuads) * (fades ? 2 * (kFragTexturedTri + kFragGouraudTri) : 52) + 8192;
    st.trianglesInView = st.streamDrawTris + uint64_t(terrainQuads) * 2;
    {
        uint64_t streamTotal = 0, streamShiny = 0;
        for (size_t i = 0; i < exporters.size(); i++) {
            uint64_t shiny = 0;
            if (exporters[i].shineTexture)
                for (const PsxTri& t : exporters[i].tris) shiny += t.shine;
            st.shineTriangles += shiny;
            if (streamed[i]) {
                streamTotal += exporters[i].tris.size();
                streamShiny += shiny;
            } else {
                st.trianglesInView += exporters[i].tris.size() + shiny;
            }
        }
        if (streamTotal > 0) st.trianglesInView += (st.streamDrawTris * streamShiny + streamTotal - 1) / streamTotal;
    }
    st.bumpAllocatorSize = scene.settings.bumpAllocatorSize > 0 ? (uint32_t(scene.settings.bumpAllocatorSize) + 3) & ~3u
                                                                 : st.bumpAllocatorNeed;
}

}  // namespace baked_export

}  // namespace splashpack_detail

}  // namespace splash
