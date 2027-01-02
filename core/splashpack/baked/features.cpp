#include "splashpack/baked/stages.hh"

namespace splash {

namespace splashpack_detail {

namespace baked_export {

namespace {

// The terrain's ground at world (x, z), metres; nothing beside it.
std::optional<float> terrainFloor(const ExpObject& e, float gte, float x, float z) {
    const HeightmapOut& h = *e.heightmap;
    const Vec3 at = e.flat->worldPosition;
    const double unit = gte / 4096.0;
    const double gx = ((x - at.x) / unit - h.originX) * 65536.0 / h.cellX,
                 gz = ((z - at.z) / unit - h.originZ) * 65536.0 / h.cellZ;
    if (!(gx >= 0) || !(gz >= 0) || gx > h.cells || gz > h.cells) return std::nullopt;
    const int cx = std::min(int(gx), h.cells - 1), cz = std::min(int(gz), h.cells - 1);
    const double fx = gx - cx, fz = gz - cz;
    auto y = [&](int i, int k) { return double(h.heights[size_t((cz + k) * (h.cells + 1) + cx + i)]); };
    const double y16 = (y(0, 0) * (1 - fx) + y(1, 0) * fx) * (1 - fz) + (y(0, 1) * (1 - fx) + y(1, 1) * fx) * fz;
    return at.y - float(y16 * unit);
}

// Flags the regions whose floor is a terrain drawn from its grid, so the engine
// reads their floor from the grid. A region with anything else to walk on just
// over the terrain (a slab, a rug, a ramp's foot) keeps its plane. What is an
// agent's height above the ground is a roof, unless the plane is nearer to it.
void flagTerrainRegions(BakedExport& bk, const std::vector<NavInputObject>& navIn,
                        const std::vector<const ExpObject*>& from, float agentHeight) {
    const float roof = agentHeight * 0.9f;
    std::vector<const ExpObject*> terrains;
    struct Tri {
        Vec3 a, b, c;
    };
    std::vector<Tri> others;
    for (size_t i = 0; i < navIn.size(); i++) {
        if (!navIn[i].walkable) continue;
        if (from[i]->heightmap) {
            terrains.push_back(from[i]);
            continue;
        }
        const NavInputObject& n = navIn[i];
        for (size_t t = 0; t + 2 < n.triangles.size(); t += 3) {
            auto at = [&](size_t k) { return n.localToWorld.point((*n.positions)[size_t(n.triangles[t + k])]); };
            others.push_back({at(0), at(1), at(2)});
        }
    }
    if (terrains.empty()) return;
    for (NavRegion& r : bk.nav.regions) {
        if (r.verts.size() < 3) continue;
        Vec2 lo = r.verts[0], hi = lo, mid{0, 0};
        for (const Vec2& v : r.verts) {
            lo = {std::min(lo.x, v.x), std::min(lo.y, v.y)}, hi = {std::max(hi.x, v.x), std::max(hi.y, v.y)};
            mid = {mid.x + v.x / float(r.verts.size()), mid.y + v.y / float(r.verts.size())};
        }
        // The corners and a 12 x 12 grid, drawn a little towards the middle:
        // a corner may touch what stands next to the region.
        std::vector<Vec2> points{mid};
        auto add = [&](Vec2 p) { points.push_back({p.x + (mid.x - p.x) * 0.02f, p.y + (mid.y - p.y) * 0.02f}); };
        for (const Vec2& v : r.verts) add(v);
        for (int i = 0; i < 144; i++) {
            const Vec2 p{lo.x + (hi.x - lo.x) * (float(i % 12) + 0.5f) / 12,
                         lo.y + (hi.y - lo.y) * (float(i / 12) + 0.5f) / 12};
            bool in = true;
            for (size_t k = 0; k < r.verts.size() && in; k++) {
                const Vec2 &a = r.verts[k], &b = r.verts[(k + 1) % r.verts.size()];
                const float side = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
                const float inside = (b.x - a.x) * (mid.y - a.y) - (b.y - a.y) * (mid.x - a.x);
                in = side * inside >= 0;
            }
            if (in) add(p);
        }
        std::vector<const Tri*> near;
        for (const Tri& t : others)
            if (std::min({t.a.x, t.b.x, t.c.x}) <= hi.x && std::max({t.a.x, t.b.x, t.c.x}) >= lo.x &&
                std::min({t.a.z, t.b.z, t.c.z}) <= hi.y && std::max({t.a.z, t.b.z, t.c.z}) >= lo.y)
                near.push_back(&t);
        bool onTerrain = true;
        for (const Vec2& p : points) {
            const float plane = r.planeA * p.x + r.planeB * p.y + r.planeD;
            std::optional<float> ground;
            for (const ExpObject* e : terrains)
                if (const auto y = terrainFloor(*e, bk.gte, p.x, p.y);
                    y && (!ground || std::fabs(*y - plane) < std::fabs(*ground - plane)))
                    ground = y;
            const float gap = ground ? std::fabs(*ground - plane) : 0;
            onTerrain = ground && gap <= roof;
            for (size_t k = 0; k < near.size() && onTerrain; k++) {
                const Tri& t = *near[k];
                const float d = (t.b.x - t.a.x) * (t.c.z - t.a.z) - (t.b.z - t.a.z) * (t.c.x - t.a.x);
                if (std::fabs(d) < 1e-9f) continue;
                const float u = ((p.x - t.a.x) * (t.c.z - t.a.z) - (p.y - t.a.z) * (t.c.x - t.a.x)) / d;
                const float v = ((t.b.x - t.a.x) * (p.y - t.a.z) - (t.b.z - t.a.z) * (p.x - t.a.x)) / d;
                if (u < 0 || v < 0 || u + v > 1) continue;
                const float y = t.a.y + u * (t.b.y - t.a.y) + v * (t.c.y - t.a.y), over = y - *ground;
                onTerrain = (over <= 0.01f || over > roof) && std::fabs(y - plane) > gap;
            }
            if (!onTerrain) break;
        }
        if (onTerrain) r.flags |= kNavFlagTerrain;
    }
}

}  // namespace

std::optional<ExportResult> buildNavMesh(BakedExport& bk) {
    auto& res = bk.res;
    auto& flat = bk.flat;
    auto& exporters = bk.exporters;
    auto& playerObj = bk.playerObj;
    auto& navObj = bk.navObj;
    auto& navSpawn = bk.navSpawn;
    auto& playerPos = bk.playerPos;
    auto& playerHeight = bk.playerHeight;
    auto& playerRadius = bk.playerRadius;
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
    std::vector<const ExpObject*> navFrom;
    // A platform that moves is no part of the ground: its top is baked on its own.
    std::vector<NavInputObject> movingIn;
    std::vector<const ExpObject*> movingFrom;
    std::set<std::string> moved;  // the engine moves the first object of a name
    auto movedBy = [&](const std::vector<CutsceneTrack>& tracks) {
        for (const CutsceneTrack& t : tracks)
            if (t.type == TrackType::ObjectPosition) moved.insert(t.target);
    };
    for (const Cutscene& c : bk.scene.cutscenes) movedBy(c.tracks);
    for (const Animation& a : bk.scene.animations) movedBy(a.tracks);
    for (const ExpObject& e : exporters) {
        if (e.obj->spawnPool > 0) continue;  // its copies are not there when the scene loads
        NavInputObject n{e.obj->collider && e.obj->collider->kind == ColliderKind::Static,
                         e.obj->collider && e.obj->collider->platform,
                         e.flat->localToWorld,
                         &e.mesh->positions,
                         {},
                         e.mesh->bounds()};
        for (const auto& sm : e.mesh->submeshes) n.triangles.insert(n.triangles.end(), sm.begin(), sm.end());
        if (moved.erase(e.obj->name) && n.walkable && n.platform) {
            movingIn.push_back(std::move(n));
            movingFrom.push_back(&e);
            continue;
        }
        // Walkable terrain rolls inside one Recast region: split them to fit.
        if (n.walkable && e.obj->terrain) np.splitByPlaneError = true;
        navIn.push_back(std::move(n));
        navFrom.push_back(&e);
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
    nav = buildNavRegions(navIn, np,
                          playerObj ? playerPos
                          : navObj  ? navSpawn
                                    : playerPos,
                          res.errors, {}, walkoffBoxes);
    for (size_t z = 0; z < st.walkoffZones.size() && z < nav.walkoffEdgesPerZone.size(); z++)
        st.walkoffZones[z].edges = nav.walkoffEdgesPerZone[z];
    if (!res.ok()) return res;
    flagTerrainRegions(bk, navIn, navFrom, np.agentHeight);
    for (size_t i = 0; i < movingIn.size(); i++) {
        const std::string& name = movingFrom[i]->obj->name;
        if (bk.movingPlatforms.size() == kMaxMovingPlatforms) {
            res.warnings.push_back("more than " + std::to_string(kMaxMovingPlatforms) +
                                   " platforms move: nobody can stand on '" + name + "'");
            continue;
        }
        std::vector<std::string> ignored;  // a top too small for the player has no regions, which is an error there
        NavMesh top = buildNavRegions({movingIn[i]}, np, movingFrom[i]->flat->worldPosition, ignored);
        if (top.regions.empty()) {
            res.warnings.push_back("'" + name +
                                   "' is a platform that moves, but its top is too small to stand on: it has to be "
                                   "wider than twice the player's radius");
            continue;
        }
        BakedExport::MovingPlatform& p = bk.movingPlatforms.emplace_back();
        p.object = movingFrom[i]->obj;
        p.firstRegion = nav.regions.size();
        p.regionCount = top.regions.size();
        Vec3 lo, hi;
        worldBox(movingFrom[i]->flat->localToWorld, movingFrom[i]->mesh->bounds(), &lo, &hi);
        hi.y -= np.maxStepHeight;
        p.hasSides = hi.y > lo.y;
        if (p.hasSides) p.sides.setMinMax(lo, hi);
        appendPlatform(nav, std::move(top));
    }
    if (playerObj)
        bk.navStarts.push_back(playerObj->worldPosition);
    else if (navObj)
        bk.navStarts.push_back(navSpawn);
    for (const FlatObject& fo : flat)
        if (fo.activeInHierarchy && fo.object->active && fo.object->agent) bk.navStarts.push_back(fo.worldPosition);
    bk.mover = {np.agentRadius, np.agentHeight, np.maxStepHeight, std::max(bk.moveSpeed, bk.sprintSpeed),
                bk.jumpHeight,  bk.gravity};
    // Everything a bake would take in stands still.
    const std::vector<bool> still = bakedObjects(bk.scene, flat, {});
    std::vector<bool> cover;
    for (const ExpObject* e : navFrom)
        cover.push_back(still[size_t(e->flat - flat.data())] &&
                        (!e->obj->collider || e->obj->collider->kind == ColliderKind::None));
    std::vector<WalkIn> open;
    if (playerObj)
        open = walkInFurniture(
            navIn, cover, nav, [&]() { return reachedRegions(nav, {bk.navStarts.front()}, bk.mover); }, bk.mover);
    if (!open.empty())
        res.warnings.push_back(
            walkInWarning(navFrom[open[0].shell]->obj->name, navFrom[open[0].cover]->obj->name, open.size() - 1));
    st.navCellSizeAsked = np.cellSize;
    st.navMaxPlaneError = np.maxPlaneError;
    return std::nullopt;
}

std::optional<ExportResult> buildNavigation(BakedExport& bk) {
    auto& res = bk.res;
    auto& agents = bk.agents;
    auto& roomObjs = bk.roomObjs;
    auto& nav = bk.nav;
    ExportStats& st = res.stats;
    if (const std::vector<Bounds> boxes = roomBoxes(roomObjs); !boxes.empty()) {
        assignRoomsFromBoxes(nav, boxes);
        // It can go to another room: on it, the engine asks where the camera is.
        for (const BakedExport::MovingPlatform& p : bk.movingPlatforms)
            for (size_t i = 0; i < p.regionCount; i++) nav.regions[p.firstRegion + i].roomIndex = 0xFF;
    }
    if (nav.regions.size() > 65535 || nav.portals.size() > 65535) {
        res.errors.push_back("too many nav regions or portals");
        return res;
    }
    st.navWanted = bk.playerObj || bk.navObj;
    st.navRegions = int(nav.regions.size());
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
        info.terrain = (r.flags & kNavFlagTerrain) != 0;
        info.walkoffEdges = r.walkoffEdgeMask;
        info.planeDeviation = r.maxPlaneDeviation;
        for (int p = r.portalStart; p < r.portalStart + r.portalCount; p++) {
            const NavPortal& np2 = nav.portals[size_t(p)];
            info.portals.push_back({np2.neighborRegion,
                                    np2.heightDelta,
                                    {np2.a.x, r.planeA * np2.a.x + r.planeB * np2.a.y + r.planeD, np2.a.y},
                                    {np2.b.x, r.planeA * np2.b.x + r.planeB * np2.b.y + r.planeD, np2.b.y}});
        }
    }
    st.navPortals = int(nav.portals.size());
    st.navIslands = roomBoxes(roomObjs).empty();
    if (st.navWanted && nav.regions.empty()) res.warnings.push_back(navEmptyWarning());
    if (!agents.empty() && nav.regions.empty())
        res.warnings.push_back(agentNoNavWarning(agents.size() == 1 ? agents[0]->object->name : std::string()));
    return std::nullopt;
}

static_assert(shadow::kMaxLamps == kMaxSceneLights);
// Whether every edge is run along both ways equally often, so that a ray
// leaves the mesh as often as it enters it. On the console's corners, and per
// bone: a joint that opens as the character moves is not closed.
// Light goes through the holes of a cutout texture, so it is not closed either.
static bool closedMesh(const ExpObject& e) {
    using Corner = std::array<int, 4>;
    std::map<std::pair<Corner, Corner>, int> edges;
    for (size_t t = 0; t < e.tris.size(); t++) {
        if (e.tris[t].decal) return false;  // it may lie on another mesh
        if (const int ti = e.tris[t].textureIndex; ti >= 0 && e.finalTextures[size_t(ti)]->cutout) return false;
        Corner c[3];
        for (size_t k = 0; k < 3; k++) {
            const PsxVert& v = e.tris[t].v[k];
            c[k] = {v.vx, v.vy, v.vz, 3 * t + k < e.triBones.size() ? e.triBones[3 * t + k] : 0};
        }
        for (int k = 0; k < 3; k++) {
            const Corner &a = c[k], &b = c[(k + 1) % 3];
            if (a < b)
                edges[{a, b}]++;
            else if (b < a)
                edges[{b, a}]--;
        }
    }
    return std::all_of(edges.begin(), edges.end(), [](const auto& edge) { return edge.second == 0; });
}

void collectShadows(BakedExport& bk) {
    auto& res = bk.res;
    const auto& gte = bk.gte;
    auto& exporters = bk.exporters;
    auto& shadows = bk.shadows;
    auto& hasShadows = bk.hasShadows;
    ExportStats& st = res.stats;
    // Shadows (v28), in game object order. A streamed object cut into parts
    // keeps one shadow, on its first part.
    {
        std::set<const FlatObject*> seen;
        std::map<const FlatObject*, int> parts;
        for (const ExpObject& e : exporters) parts[e.flat]++;
        std::string dropped;
        const Object* lastDropped = nullptr;
        for (size_t oi = 0; oi < exporters.size(); oi++) {
            const ExpObject& e = exporters[oi];
            const bool pooled = e.obj->spawnPool > 0;  // a shadow for every copy
            if (e.mc->shadow == ShadowMode::Off || (!seen.insert(e.flat).second && !pooled)) continue;
            if (shadows.size() == size_t(shadow::kMaxSceneShadows)) {
                if (lastDropped != e.obj) dropped += (dropped.empty() ? "" : ", ") + e.obj->name;
                lastDropped = e.obj;
                continue;
            }
            // The parts' silhouettes would overlap and darken twice.
            bool silhouette = e.mc->shadow == ShadowMode::Silhouette;
            if (silhouette && !pooled && parts[e.flat] > 1) {
                silhouette = false;
                res.warnings.push_back(
                    e.obj->name +
                    ": world streaming cuts it into parts, so it gets a Blob shadow instead of a Silhouette");
            }
            const auto [toWorld, lb] = drawnBounds(e);
            Vec3 lo, hi;
            for (int c = 0; c < 8; c++) {
                const Vec3 p = toWorld.point(lb.center + Vec3{c & 1 ? lb.extents.x : -lb.extents.x,
                                                              c & 2 ? lb.extents.y : -lb.extents.y,
                                                              c & 4 ? lb.extents.z : -lb.extents.z});
                lo = c == 0 ? p : vmin(lo, p);
                hi = c == 0 ? p : vmax(hi, p);
            }
            const float bottom = lo.y, top = hi.y;
            const float size = silhouette ? shadow::silhouetteEdgeFade(hi.x - lo.x, hi.z - lo.z)
                                          : std::clamp(e.mc->shadowSize, shadow::kMinSize, shadow::kMaxSize);
            const uint8_t mode = !silhouette     ? shadow::kModeBlob
                                 : closedMesh(e) ? shadow::kModeSilhouetteClosed
                                                 : shadow::kModeSilhouette;
            shadows.push_back({uint16_t(oi), mode, shadow::darknessByte(e.mc->shadowDarkness),
                               uint16_t(clampv(roundToInt(size / gte * 4096.f), 1, 65535)),
                               silhouette ? shadow::silhouetteBumpBytes(
                                                e.tris.size(), bk.vram.fogMaskClut4 >= 0 || bk.vram.fogMaskClut8 >= 0)
                                          : shadow::kBumpBytes});
            // On a scene with nav, a shadow off it lies flat under the object.
            // A static collider stands in a hole of the nav it cuts, on the
            // ground, where that is right.
            // Without nav it lies at the bottom of the bounds, which for a Full mesh is a ball's.
            if (st.navOutlines.empty() && facingOf(*e.obj) == Facing::Full)
                res.warnings.push_back(e.obj->name +
                                       ": it faces the camera (Full) and the scene has no navigation floor, so its "
                                       "shadow lies under the ball it turns in, which can be below the ground");
            const bool staticProp = e.obj->collider && e.obj->collider->kind == ColliderKind::Static;
            if (!st.navOutlines.empty() && !staticProp && !pooled) {
                if (shadow::floorUnder(e.flat->localToWorld.position(), bottom, top, st.navOutlines, st.navInfo)
                        .region < 0)
                    res.warnings.push_back(
                        e.obj->name + ": its " + (silhouette ? "Silhouette" : "Blob") +
                        " shadow has no navigation floor under it where the scene starts, so "
                        "it lies flat under the object's bounds until the object moves over the floor");
            }
        }
        if (!dropped.empty())
            res.warnings.push_back("the scene has more shadows than the PS1 draws (" +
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
            res.warnings.push_back("the scene has more shiny objects than the PS1 draws (" +
                                   std::to_string(kMaxSceneShines) + "); left out: " + dropped);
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
            const auto sit =
                std::find_if(ss.begin(), ss.end(), [&](const SpriteSheet& s) { return s.name == pe.sheet; });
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
                const auto ait = std::find_if(sit->anims.begin(), sit->anims.end(),
                                              [&](const SpriteAnim& a) { return a.name == pe.anim; });
                if (ait == sit->anims.end()) {
                    res.errors.push_back(where + ": sprite sheet '" + pe.sheet + "' has no animation named '" +
                                         pe.anim + "'");
                    continue;
                }
                anim = uint8_t(global + size_t(ait - sit->anims.begin()));
            } else if (spriteTextures[si] && sit->cellW > 0 && sit->cellH > 0) {
                const int cells = (spriteTextures[si]->width / sit->cellW) * (spriteTextures[si]->height / sit->cellH);
                if (pe.cell >= cells)
                    res.errors.push_back(where + ": cell " + std::to_string(pe.cell) + " is outside sprite sheet '" +
                                         pe.sheet + "' (" + std::to_string(cells) + " cells)");
            }
            if (pe.maxParticles > particles::kMaxPerEmitter)
                res.errors.push_back(where + ": " + std::to_string(pe.maxParticles) +
                                     " particles, psxsplash holds at most " +
                                     std::to_string(particles::kMaxPerEmitter) + " per emitter");
            if (!names.insert(fo.object->name).second)
                res.warnings.push_back("two particle emitters are on objects named '" + fo.object->name +
                                       "': Particles.Find and the Blocks reach only the first");
            const auto ex = std::find_if(exporters.begin(), exporters.end(),
                                         [&](const ExpObject& e) { return e.obj == fo.object; });
            const uint16_t go = ex == exporters.end() ? particles::kNoObject : uint16_t(ex - exporters.begin());
            emitters.push_back(
                particles::particleRecord(fo.object->name, pe, fo.localToWorld, gte, uint8_t(si), anim, go));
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
    const auto font = [&](const std::string& name) -> const FontSheet* {
        const auto it = bk.fontIndex.find(name);
        return it == bk.fontIndex.end() ? nullptr : &bk.fontSheets[size_t(it->second - 1)];
    };
    const BumpNeed drawn = bumpAllocatorNeed(scene, exporters, streamed, st.streamDrawTris, canvases, vram, font);
    // What is drawn after the world, see bumpAllocatorAuto. Particles and the
    // palette uploads check for room, but only for their own: what they take
    // is gone for the sprites, text and effects after them.
    // Silhouettes leave the eighth the engine keeps free alone, so they are not part of it.
    uint64_t after = drawn.ui + st.particleBumpBytes + clutCycleBumpBytes(vram), silhouettes = 0;
    for (const ShadowOut& so : shadows) (so.mode == shadow::kModeBlob ? after : silhouettes) += so.bumpBytes;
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
        after += screenLayersBumpBytes(scene, lua, screenTracks);
        // Palette cycling's uploads sit between two MaskControls, the second only
        // while a trail forces the mask bit (psxsplash Renderer::emitPaletteUploads).
        if (clutCycleBumpBytes(vram) > 0) after += kFragMaskControl + (lua || screenTracks ? kFragMaskControl : 0);
    }
    // A background showing adds a sprite (20 bytes as a fragment) and a TPage
    // (8) per image column and layer tile, every frame.
    {
        size_t most = 0;
        for (const BgOut& b : backgrounds) most = std::max(most, b.image.size() + b.layers.size());
        after += most * 28;
    }
    // A terrain's quads: in the fog or the edge fade a textured one has a
    // second quad over it, any other is two triangles with a fog pass, and near
    // the camera some are split.
    const bool fades = scene.settings.fog.enabled || scene.settings.edgeFade;
    int terrainQuads = 0;
    uint32_t terrainBytes = 0;
    for (const ExpObject& e : exporters)
        if (e.heightmap) {
            const bool masked =
                std::any_of(e.heightmap->layer.begin(), e.heightmap->layer.end(), [&](const HeightmapOut::Layer& l) {
                    return l.texture >= 0 && foggedByMask(*e.finalTextures[size_t(l.texture)], vram);
                });
            terrainQuads += e.heightmap->maxQuads;
            const bool plain = std::any_of(e.heightmap->layer.begin(), e.heightmap->layer.end(),
                                           [](const HeightmapOut::Layer& l) { return l.texture < 0; });
            terrainBytes += uint32_t(e.heightmap->maxQuads) * (!fades   ? 52
                                                               : masked ? 4 * kFragTexturedTri
                                                               : plain  ? 2 * (kFragTexturedTri + kFragGouraudTri)
                                                                        : 88);
        }
    // It stops at the last eighth of the buffer (Renderer::renderTerrainPatch).
    // maxQuads is what a view can show, so Auto keeps room for all of it.
    const uint64_t terrain = terrainQuads ? (uint64_t(terrainBytes) + 8192) / 7 * 8 : 0;
    const uint64_t need = drawn.world + silhouettes + terrain + after;
    st.bumpAllocatorNeed = uint32_t(std::min<uint64_t>((need + 3) & ~uint64_t(3), UINT32_MAX));
    st.bumpAllocatorAuto = bumpAllocatorAuto(need, drawn.world, after);
    st.trianglesInView = st.streamDrawTris + uint64_t(terrainQuads) * 2;
    {
        uint64_t streamTotal = 0, streamShiny = 0;
        st.trianglesInView += sumDrawn(exporters, [&](size_t i) -> uint64_t {
            uint64_t shiny = 0;
            if (exporters[i].shineTexture)
                for (const PsxTri& t : exporters[i].tris) shiny += t.shine;
            if (!isLodVersion(*exporters[i].obj)) st.shineTriangles += shiny;
            if (streamed[i]) {
                streamTotal += exporters[i].tris.size();
                streamShiny += shiny;
                return 0;
            }
            return exporters[i].tris.size() + shiny;
        });
        if (streamTotal > 0) st.trianglesInView += (st.streamDrawTris * streamShiny + streamTotal - 1) / streamTotal;
    }
    st.bumpAllocatorSize = scene.settings.bumpAllocatorSize > 0 ? (uint32_t(scene.settings.bumpAllocatorSize) + 3) & ~3u
                                                                : st.bumpAllocatorAuto;
}

}  // namespace baked_export

}  // namespace splashpack_detail

}  // namespace splash
