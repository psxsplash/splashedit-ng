#include "test_helpers.hh"

using namespace edtest;

// Where somebody can come to stand: not on furniture, unless it is a platform.
void testStandableRegions() {
    splash::NavMesh nav;
    auto box = [&](float x0, float z0, float x1, float z1, float y) {
        splash::NavRegion r;
        r.verts = {{x0, z0}, {x1, z0}, {x1, z1}, {x0, z1}};
        r.planeD = y;
        nav.regions.push_back(r);
        return nav.regions.size() - 1;
    };
    auto join = [&](size_t a, size_t b) {
        nav.regions[a].portalStart = int(nav.portals.size()), nav.regions[a].portalCount = 1;
        nav.portals.push_back({{}, {}, int(b), 0});
        nav.regions[b].portalStart = int(nav.portals.size()), nav.regions[b].portalCount = 1;
        nav.portals.push_back({{}, {}, int(a), 0});
    };
    const size_t floor = box(0, 0, 10, 10, 0), hall = box(10, 0, 21, 10, 0);
    join(floor, hall);
    const size_t table = box(2, -1.2f, 3, -0.8f, 0.8f);  // beside the first floor
    const size_t shelf = box(5, 10.8f, 7, 11, 2);        // beside it too
    const size_t cellar = box(40, 0, 41, 1, -3);         // small, but over and beside nothing
    const size_t gallery = box(0, 6, 10, 10, 3);         // over it, but no furniture that big
    const size_t loft = box(12, 2, 14, 4, 3);            // small, with the second floor under it
    const size_t bench = box(22, 2, 23, 2.4f, 0.8f);     // beside the second floor
    using Flags = std::vector<bool>;
    const splash::Mover mover{0.4f, 1.8f, 0.35f, 4, 1, 20};
    auto standable = [&](std::vector<splash::Vec3> from) { return splash::standableRegions(nav, from, mover); };
    const splash::Vec3 start{1, 0, 1};
    CHECK((standable({start}) == Flags{true, true, false, false, true, true, true, false}));
    // An agent put on the table, and nobody anywhere.
    CHECK(standable({start, {2.5f, 0.8f, -1}})[table]);
    CHECK((standable({}) == Flags(8, true)));
    // A platform can be jumped on, and a running jump off it ends on the table, not on the bench 14 m away.
    nav.regions[shelf].flags = 1;
    CHECK(standable({start})[shelf] && !standable({start})[table]);
    nav.regions[shelf].walkoffEdgeMask = 1;
    CHECK(!standable({start})[table] && !standable({start})[bench]);
    nav.regions[shelf].verts = {{5, -1}, {7, -1}, {7, -0.6f}, {5, -0.6f}};
    CHECK(standable({start})[table] && !standable({start})[bench]);
    // A table upstairs, over the first floor too.
    nav.regions[bench] = nav.regions[table];
    nav.regions[bench].verts = {{18, 1}, {19, 1}, {19, 1.4f}, {18, 1.4f}}, nav.regions[bench].planeD = 3.3f;
    CHECK(standable({start})[bench]);  // as a loft
    const size_t upstairs = box(15, 2, 21, 10, 2.5f);
    CHECK(!standable({start, {20, 2.5f, 9}})[bench]);
    (void)cellar, (void)gallery, (void)loft, (void)upstairs;

    // A step up is no furniture.
    nav.regions.clear(), nav.portals.clear();
    box(0, 0, 10, 10, 0), box(2, 2, 3, 3, 0.3f);
    CHECK((standable({start}) == Flags{true, true}));

    CHECK(splash::nearestFloor(nav.regions[1], {9, 9}) == 0.3f);
    nav.regions[0].planeA = 0.5f;
    CHECK(splash::nearestFloor(nav.regions[0], {4, 4}) == 2 && splash::nearestFloor(nav.regions[0], {14, 4}) == 5);
}

// A bookcase whose frame is static and whose books are not: the player walks into it.
void testWalkInFurniture() {
    struct Part {
        std::vector<splash::Vec3> p;
        std::vector<int> t;
        // A quad from corner `a` with sides u and v.
        void quad(splash::Vec3 a, splash::Vec3 u, splash::Vec3 v) {
            const int n = int(p.size());
            for (const splash::Vec3& c : {a, a + u, a + u + v, a + v}) p.push_back(c);
            for (int i : {0, 1, 2, 0, 2, 3}) t.push_back(n + i);
        }
    };
    Part floor, frame, books;
    floor.quad({-5, 0, -5}, {0, 0, 10}, {10, 0, 0});
    frame.quad({-1.5f, 0, 1}, {0, 2.4f, 0}, {0, 0, 1.4f});  // the sides,
    frame.quad({1.5f, 0, 1}, {0, 2.4f, 0}, {0, 0, 1.4f});
    frame.quad({-1.5f, 0, 2.4f}, {0, 2.4f, 0}, {3, 0, 0});     // the back,
    frame.quad({-1.5f, 0.1f, 1}, {0, 0, 1.4f}, {3, 0, 0});     // a base to step on
    frame.quad({-1.5f, 2.4f, 1}, {0, 0, 1.4f}, {3, 0, 0});     // and a top
    books.quad({-1.5f, 0.1f, 1.1f}, {0, 2.2f, 0}, {3, 0, 0});  // its front
    auto part = [](const Part& a, bool walkable) {
        splash::Bounds b;
        splash::Vec3 lo = a.p[0], hi = a.p[0];
        for (const splash::Vec3& v : a.p) lo = splash::vmin(lo, v), hi = splash::vmax(hi, v);
        b.setMinMax(lo, hi);
        return splash::NavInputObject{walkable, false, splash::Mat34::trs({0, 0, 0}, {0, 0, 0, 1}, {1, 1, 1}),
                                      &a.p,     a.t,   b};
    };
    const splash::Mover mover{0.4f, 1.8f, 0.35f, 4, 1, 20};
    auto find = [&](bool booksStatic, std::vector<bool> cover) {
        const std::vector<splash::NavInputObject> objects = {part(floor, true), part(frame, true),
                                                             part(books, booksStatic)};
        splash::NavBuildParams np;
        np.agentRadius = 0.4f;
        std::vector<std::string> errors;
        const splash::NavMesh nav = splash::buildNavRegions(objects, np, {0, 0, -3}, errors);
        CHECK(errors.empty() && !nav.regions.empty());
        return splash::walkInFurniture(
            objects, cover, nav, [&]() { return splash::reachedRegions(nav, {{0, 0, -3}}, mover); }, mover);
    };
    const std::vector<splash::WalkIn> in = find(false, {false, false, true});
    CHECK(in.size() == 1 && in[0].shell == 1 && in[0].cover == 2);
    CHECK(!in.empty() && in[0].at.z > 1.1f && in[0].at.z < 2.4f);
    // A plant is no front, and neither is what hangs in an arch.
    const Part all = books;
    for (splash::Vec3& v : books.p) v.x *= 0.5f;
    CHECK(find(false, {false, false, true}).empty());
    books = all;
    const Part shut = frame;
    frame.p.erase(frame.p.begin() + 8, frame.p.begin() + 12), frame.t.resize(frame.t.size() - 6);
    CHECK(find(false, {false, false, true}).empty());
    frame = shut;
    // Books with a collider keep the player out, and an alcove with nothing in front is one to walk into.
    CHECK(find(true, {false, false, false}).empty());
    CHECK(find(false, {false, false, false}).empty());
    CHECK(splash::walkInWarning("case", "books", 0) ==
          "The player can walk into 'case' through 'books', which has no collider. Give 'books' a Static collider.");
}

// What the Navigation inspector shows per nav region (ExportStats::navInfo):
// one entry per outline, the centroid on the region's floor plane (the plane
// is linear, so its height at the vertex average is the average of the
// outline's heights), portals listed from both sides, and the room either a
// Room index or, with no Room objects, a connectivity island.
void testNavInfo() {
    using namespace roomtest;
    const fs::path dir = g_outDir / "navinfo";
    fs::remove_all(dir);
    fs::create_directories(dir);
    splash::ExportOptions dry;
    dry.dryRun = true;
    auto checkShape = [](const splash::ExportStats& s) {
        CHECK(s.navInfo.size() == size_t(s.navRegions));
        CHECK(s.navOutlines.size() == s.navInfo.size());
        size_t listed = 0;
        for (size_t i = 0; i < s.navInfo.size() && i < s.navOutlines.size(); i++) {
            const auto& info = s.navInfo[i];
            const auto& poly = s.navOutlines[i];
            CHECK(!poly.empty());
            if (poly.empty()) continue;
            double x = 0, y = 0, z = 0;
            for (const splash::Vec3& v : poly) x += v.x, y += v.y, z += v.z;
            x /= double(poly.size()), y /= double(poly.size()), z /= double(poly.size());
            CHECK(std::fabs(info.centroid.x - x) < 1e-4 && std::fabs(info.centroid.z - z) < 1e-4);
            CHECK(std::fabs(info.centroid.y - y) < 1e-4);
            CHECK(info.floorY == info.centroid.y);
            CHECK(info.surface >= 0 && info.surface <= 2);
            listed += info.portals.size();
            for (const auto& p : info.portals) {
                CHECK(p.neighbor >= 0 && size_t(p.neighbor) < s.navInfo.size() && size_t(p.neighbor) != i);
                if (p.neighbor < 0 || size_t(p.neighbor) >= s.navInfo.size()) continue;
                bool back = false;
                for (const auto& q : s.navInfo[size_t(p.neighbor)].portals) back = back || size_t(q.neighbor) == i;
                CHECK(back);
            }
        }
        CHECK(listed == size_t(s.navPortals));
    };

    // The courtyard has no Room objects: islands, one connected walkable area.
    const fs::path court = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    const splash::Scene cs = splash::loadScene(court / "courtyard.scene");
    const splash::ExportResult c = splash::exportSplashpack(cs, court, dir / "court.splashpack", dry);
    CHECK(c.ok());
    if (!c.ok()) return;
    CHECK(c.stats.navRegions > 1 && c.stats.navPortals > 0);
    CHECK(c.stats.navIslands);
    checkShape(c.stats);
    for (const auto& info : c.stats.navInfo) CHECK(info.room >= 0);

    // Two Rooms: every region's room is one of them, or none.
    const fs::path project = dir / "rooms";
    const splash::Scene rs = twoRooms(project);
    const splash::ExportResult r = splash::exportSplashpack(rs, project, project / "scene.splashpack", dry);
    CHECK(r.ok());
    if (!r.ok()) return;
    CHECK(r.stats.navRegions > 0);
    CHECK(!r.stats.navIslands);
    checkShape(r.stats);
    bool inRoom = false;
    for (const auto& info : r.stats.navInfo) {
        CHECK(info.room >= -1 && info.room < int(r.stats.rooms.size()));
        inRoom = inRoom || info.room >= 0;
    }
    CHECK(inRoom);

    // A ramp rising 0.3 per unit of X, its middle at x = 10: both scenes above
    // have flat floors, where the plane's slope terms are zero and a centroid
    // read off planeD alone would pass. The heights are checked against the
    // mesh, not the writer's plane. Recast puts the walkable surface on voxel
    // tops, a little above the triangles (cellHeight 0.025), so the region
    // sits a constant height over the ramp rather than on it.
    const fs::path rampDir = dir / "ramp";
    fs::create_directories(rampDir / "meshes");
    splash::Mesh ramp;
    const float k = 0.3f, ox = 10;
    ramp.positions = {{-3, -3 * k, -3}, {-3, -3 * k, 3}, {3, 3 * k, 3}, {3, 3 * k, -3}};
    ramp.normals.assign(4, {-k, 1, 0});
    ramp.submeshes = {{0, 1, 2, 0, 2, 3}};
    splash::saveMesh(ramp, rampDir / "meshes/ramp.mesh");
    splash::Scene ps;
    ps.objects.push_back(meshObject("Ramp", "meshes/ramp.mesh", {ox, 0, 0}, true));
    splash::Object rampNav;
    rampNav.name = "Nav";
    rampNav.transform.position = {ox, 0, 0};
    rampNav.navigation = splash::NavigationComponent{};
    rampNav.navigation->agentRadius = 0.3f;
    ps.objects.push_back(rampNav);
    const splash::ExportResult p = splash::exportSplashpack(ps, rampDir, rampDir / "scene.splashpack", dry);
    CHECK(p.ok());
    if (!p.ok()) return;
    CHECK(p.stats.navRegions > 0);
    checkShape(p.stats);
    // Height above the ramp at a point: the same small lift everywhere.
    auto lift = [&](const splash::Vec3& v) { return v.y - k * (v.x - ox); };
    bool sloped = false;
    for (size_t i = 0; i < p.stats.navInfo.size() && i < p.stats.navOutlines.size(); i++) {
        const auto& info = p.stats.navInfo[i];
        sloped = sloped || info.surface == 1;
        CHECK(info.centroid.x > ox - 3 && info.centroid.x < ox + 3);
        const float c = lift(info.centroid);
        CHECK(c > -1e-3f && c < 0.1f);
        for (const splash::Vec3& v : p.stats.navOutlines[i]) CHECK(std::fabs(lift(v) - c) < 1e-3f);
    }
    CHECK(sloped);
}

// The nav bake presets (SplashEdit's Indoor / Terrain / Multi-Level): the ten
// region fields each sets, which preset a settings block matches, and the
// per-region floor plane error the inspector warns about.
void testNavPresets() {
    struct Want {
        float cs, ch;
        int minA, mergeA;
        float simp, edge;
        splash::NavPartition part;
        float dist, err, plane;
    };
    const Want want[3] = {{0.05f, 0.025f, 8, 20, 1.3f, 12, splash::NavPartition::Watershed, 6, 0.025f, 0.15f},
                          {0.08f, 0.04f, 4, 6, 0.4f, 5, splash::NavPartition::Monotone, 4, 0.02f, 0.1f},
                          {0.05f, 0.02f, 6, 12, 0.8f, 8, splash::NavPartition::Layer, 5, 0.02f, 0.12f}};
    // Indoor is the struct's defaults.
    CHECK(splash::matchingNavPreset(splash::NavBakeSettings{}) == 0);
    for (int i = 0; i < 3; i++) {
        splash::NavBakeSettings n;
        n.maxStepHeight = 0.7f;
        n.walkableSlopeAngle = 30;
        // Start from another preset so every field has to be written.
        splash::applyNavPreset(n, splash::NavPreset((i + 1) % 3));
        splash::applyNavPreset(n, splash::NavPreset(i));
        const Want& w = want[i];
        CHECK(n.cellSize == w.cs && n.cellHeight == w.ch);
        CHECK(n.minRegionArea == w.minA && n.mergeRegionArea == w.mergeA);
        CHECK(n.maxSimplifyError == w.simp && n.maxEdgeLength == w.edge);
        CHECK(n.partition == w.part);
        CHECK(n.detailSampleDist == w.dist && n.detailMaxError == w.err && n.maxPlaneError == w.plane);
        CHECK(n.maxStepHeight == 0.7f && n.walkableSlopeAngle == 30);  // never touched
        CHECK(splash::matchingNavPreset(n) == i);
        // Any one field off makes it custom.
        for (int f = 0; f < 10; f++) {
            splash::NavBakeSettings m = n;
            switch (f) {
                case 0:
                    m.cellSize += 0.01f;
                    break;
                case 1:
                    m.cellHeight += 0.01f;
                    break;
                case 2:
                    m.minRegionArea += 1;
                    break;
                case 3:
                    m.mergeRegionArea += 1;
                    break;
                case 4:
                    m.maxSimplifyError += 0.1f;
                    break;
                case 5:
                    m.maxEdgeLength += 1;
                    break;
                case 6:
                    m.partition = splash::NavPartition((int(m.partition) + 1) % 3);
                    break;
                case 7:
                    m.detailSampleDist += 1;
                    break;
                case 8:
                    m.detailMaxError += 0.001f;
                    break;
                default:
                    m.maxPlaneError += 0.01f;
                    break;
            }
            CHECK(splash::matchingNavPreset(m) == -1);
        }
    }

    // Floor plane error: a flat floor fits its plane; a bumpy one, baked into
    // big regions, does not.
    using namespace roomtest;
    const fs::path dir = g_outDir / "navpresets";
    fs::remove_all(dir);
    fs::create_directories(dir / "meshes");
    splash::ExportOptions dry;
    dry.dryRun = true;
    auto grid = [](float amp) {
        splash::Mesh m;
        const int n = 24;
        const float step = 0.5f, half = n * step / 2;
        for (int z = 0; z <= n; z++)
            for (int x = 0; x <= n; x++) {
                const float px = x * step - half, pz = z * step - half;
                m.positions.push_back({px, amp * std::sin(px * 0.8f) * std::cos(pz * 0.8f), pz});
                m.normals.push_back({0, 1, 0});
            }
        std::vector<int> idx;
        for (int z = 0; z < n; z++)
            for (int x = 0; x < n; x++) {
                const int a = z * (n + 1) + x, b = a + 1, c = a + n + 1, d = c + 1;
                idx.insert(idx.end(), {a, c, d, a, d, b});
            }
        m.submeshes = {idx};
        return m;
    };
    auto bake = [&](const char* name, float amp, float planeErr) {
        splash::saveMesh(grid(amp), dir / "meshes" / (std::string(name) + ".mesh"));
        splash::Scene s;
        s.objects.push_back(meshObject("Ground", ("meshes/" + std::string(name) + ".mesh").c_str(), {0, 0, 0}, true));
        splash::Object nav;
        nav.name = "Nav";
        nav.transform.position = {0, 1, 0};
        nav.navigation = splash::NavigationComponent{};
        nav.navigation->agentRadius = 0.3f;
        nav.navigation->nav.mergeRegionArea = 400;  // big regions over the bumps
        nav.navigation->nav.maxPlaneError = planeErr;
        s.objects.push_back(nav);
        return splash::exportSplashpack(s, dir, dir / (std::string(name) + ".splashpack"), dry);
    };
    const splash::ExportResult flat = bake("flat", 0, 0.07f);
    CHECK(flat.ok());
    CHECK(flat.stats.navRegions > 0);
    CHECK(flat.stats.navMaxPlaneError == 0.07f);
    for (const auto& info : flat.stats.navInfo) CHECK(info.planeDeviation < 1e-3f);
    const splash::ExportResult bumpy = bake("bumpy", 0.4f, 0.15f);
    CHECK(bumpy.ok());
    CHECK(bumpy.stats.navRegions > 0);
    CHECK(bumpy.stats.navMaxPlaneError == 0.15f);
    float worst = 0;
    for (const auto& info : bumpy.stats.navInfo) worst = std::max(worst, info.planeDeviation);
    CHECK(worst > 0.05f);
}

// Nav walk-off zones (PSXNavWalkoffZone): a boundary edge whose midpoint, on
// its region's floor plane, lies inside a zone's world box gets its
// walkoffEdgeMask bit; the export counts the edges per zone, skips zones on
// inactive objects, and the scene file keeps the size.
void testNavWalkoff() {
    using namespace roomtest;
    // Bake level: a 6 m plane, its walkable edge at x ~ +2.7 (agent radius 0.3).
    {
        std::vector<std::string> errors;
        splash::NavMesh base = bakePlane(6, errors);
        CHECK(errors.empty() && !base.regions.empty());
        auto midOf = [](const splash::NavRegion& r, size_t j) {
            const splash::Vec2 a = r.verts[j], b = r.verts[(j + 1) % r.verts.size()];
            return splash::Vec2{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
        };
        // A slab over x in [2, 4], the whole depth: exactly the boundary edges
        // whose midpoint is past x = 2 (the +X side) open.
        splash::NavMesh nav = base;
        const splash::Bounds slab({3, 0, 0}, {2, 2, 20});
        splash::applyWalkoffZones(nav, {slab});
        int opened = 0, expected = 0;
        for (const splash::NavRegion& r : nav.regions) {
            uint8_t want = 0;
            for (size_t j = 0; j < r.verts.size(); j++)
                if ((r.boundaryEdgeMask >> j & 1) && midOf(r, j).x > 2) want |= uint8_t(1 << j);
            CHECK(r.walkoffEdgeMask == want);
            CHECK((r.walkoffEdgeMask & ~r.boundaryEdgeMask) == 0);
            expected += std::popcount(want);
            opened += std::popcount(r.walkoffEdgeMask);
        }
        CHECK(expected > 0 && opened == expected);
        CHECK(nav.walkoffEdgesPerZone.size() == 1 && nav.walkoffEdgesPerZone[0] == expected);
        // The same box twice: every edge counts for the first only.
        splash::NavMesh twice = base;
        splash::applyWalkoffZones(twice, {slab, slab});
        CHECK(twice.walkoffEdgesPerZone.size() == 2 && twice.walkoffEdgesPerZone[0] == expected &&
              twice.walkoffEdgesPerZone[1] == 0);
        // Above the floor (y 1..3): the midpoints are on the plane, nothing opens.
        splash::NavMesh high = base;
        splash::applyWalkoffZones(high, {splash::Bounds({3, 2, 0}, {2, 2, 20})});
        for (const splash::NavRegion& r : high.regions) CHECK(r.walkoffEdgeMask == 0);
        CHECK(high.walkoffEdgesPerZone.size() == 1 && high.walkoffEdgesPerZone[0] == 0);
        // Through buildNavRegions' trailing parameter.
        static std::vector<splash::Vec3> pos;
        pos = {{-3, 0, -3}, {-3, 0, 3}, {3, 0, 3}, {3, 0, -3}};
        splash::NavInputObject in{true,
                                  false,
                                  splash::Mat34::trs({0, 0, 0}, splash::Quat{0, 0, 0, 1}, {1, 1, 1}),
                                  &pos,
                                  {0, 1, 2, 0, 2, 3},
                                  splash::Bounds({0, 0, 0}, {6, 0, 6})};
        splash::NavMesh built = splash::buildNavRegions({in}, splash::NavBuildParams{}, {0, 0, 0}, errors, {}, {slab});
        CHECK(built.walkoffEdgesPerZone.size() == 1 && built.walkoffEdgesPerZone[0] == expected);

        // The written nav table carries the mask: header 8 bytes, then
        // 84-byte regions whose last byte is walkoffEdgeMask.
        splash::BinWriter w;
        splash::writeNavRegions(w, nav, 100.f);
        const std::vector<uint8_t>& b = w.data();
        CHECK(b.size() >= 8 + 84 * nav.regions.size());
        bool anyWritten = false;
        for (size_t i = 0; i < nav.regions.size() && 8 + 84 * (i + 1) <= b.size(); i++) {
            CHECK(b[8 + 84 * i + 83] == nav.regions[i].walkoffEdgeMask);
            CHECK(b[8 + 84 * i + 82] == nav.regions[i].flags);
            anyWritten = anyWritten || b[8 + 84 * i + 83] != 0;
        }
        CHECK(anyWritten);
    }

    // Export level.
    const fs::path project = g_outDir / "walkoff";
    fs::remove_all(project);
    fs::create_directories(project / "meshes");
    splash::Mesh quad;
    quad.positions = {{-3, 0, -3}, {-3, 0, 3}, {3, 0, 3}, {3, 0, -3}};
    quad.normals.assign(4, {0, 1, 0});
    quad.submeshes = {{0, 1, 2, 0, 2, 3}};
    splash::saveMesh(quad, project / "meshes/quad.mesh");
    auto sceneWith = [&](splash::Vec3 zonePos, splash::Vec3 zoneSize, bool active, bool parentOff) {
        splash::Scene s;
        s.objects.push_back(meshObject("Floor", "meshes/quad.mesh", {0, 0, 0}, true));
        splash::Object nav;
        nav.name = "Nav";
        nav.navigation = splash::NavigationComponent{};
        nav.navigation->agentRadius = 0.3f;
        s.objects.push_back(nav);
        splash::Object zone;
        zone.name = "Ledge";
        zone.active = active;
        zone.transform.position = zonePos;
        zone.walkoff = splash::WalkoffComponent{};
        zone.walkoff->size = zoneSize;
        if (parentOff) {
            splash::Object parent;
            parent.name = "Group";
            parent.active = false;
            parent.children.push_back(zone);
            s.objects.push_back(parent);
        } else {
            s.objects.push_back(zone);
        }
        return s;
    };
    splash::ExportOptions dry;
    dry.dryRun = true;
    auto masks = [](const splash::ExportStats& s) {
        int n = 0;
        for (const auto& info : s.navInfo) n += std::popcount(unsigned(info.walkoffEdges));
        return n;
    };
    // (a) Straddling the +X edge.
    const splash::ExportResult on = splash::exportSplashpack(sceneWith({3, 0, 0}, {2, 2, 20}, true, false), project,
                                                             project / "on.splashpack", dry);
    CHECK(on.ok());
    CHECK(on.stats.walkoffZones.size() == 1);
    if (on.stats.walkoffZones.size() == 1) {
        CHECK(on.stats.walkoffZones[0].object == "Ledge" && on.stats.walkoffZones[0].flatIndex == 2);
        CHECK(on.stats.walkoffZones[0].edges > 0 && on.stats.walkoffZones[0].edges == masks(on.stats));
    }
    // (b) Away from the floor.
    const splash::ExportResult off = splash::exportSplashpack(sceneWith({20, 0, 0}, {2, 2, 20}, true, false), project,
                                                              project / "off.splashpack", dry);
    CHECK(off.ok() && off.stats.walkoffZones.size() == 1 && off.stats.walkoffZones[0].edges == 0 &&
          masks(off.stats) == 0);
    // (c) On an inactive object, or under an inactive parent: ignored.
    const splash::ExportResult inactive = splash::exportSplashpack(sceneWith({3, 0, 0}, {2, 2, 20}, false, false),
                                                                   project, project / "inactive.splashpack", dry);
    CHECK(inactive.ok() && inactive.stats.walkoffZones.empty() && masks(inactive.stats) == 0);
    const splash::ExportResult hidden = splash::exportSplashpack(sceneWith({3, 0, 0}, {2, 2, 20}, true, true), project,
                                                                 project / "hidden.splashpack", dry);
    CHECK(hidden.ok() && hidden.stats.walkoffZones.empty() && masks(hidden.stats) == 0);
    CHECK(on.stats.navRegions == inactive.stats.navRegions);

    // (d) The scene file keeps the size and unknown keys.
    splash::Scene saved = sceneWith({3, 0, 0}, {1.5f, 2.5f, 3.5f}, true, false);
    saved.objects[2].walkoff->extra.push_back({"note", "\"cliff\""});
    splash::saveScene(saved, project / "w.scene");
    const splash::Scene loaded = splash::loadScene(project / "w.scene");
    CHECK(loaded.objects.size() == 3 && loaded.objects[2].walkoff);
    if (loaded.objects.size() == 3 && loaded.objects[2].walkoff) {
        CHECK(loaded.objects[2].walkoff->size == (splash::Vec3{1.5f, 2.5f, 3.5f}));
        CHECK(loaded.objects[2].walkoff->extra.size() == 1 && loaded.objects[2].walkoff->extra[0].first == "note");
        CHECK(!loaded.objects[0].walkoff && !loaded.objects[1].walkoff);
    }
    // Defaults: Unity's (1, 2, 0.5).
    splash::Object fresh;
    CHECK(editor::addComponent(fresh, editor::ComponentKind::Walkoff) && fresh.walkoff &&
          fresh.walkoff->size == (splash::Vec3{1, 2, 0.5f}));
    CHECK(std::string(editor::info(editor::ComponentKind::Walkoff).label) == "Nav walk-off zone");
    CHECK(editor::removeComponent(fresh, editor::ComponentKind::Walkoff) && !fresh.walkoff);
}

// The Agent component (PSXAgent): the 28-byte SPLASHPACKAgentV2 record and
// waypoints for a known agent, its warnings, the scene file round trip, the
// catalog, undo, and which objects the export makes agents of.
void testAgent() {
    namespace fs = std::filesystem;
    // (a) Record bytes, worked out by hand from docs/splashpack-format.md 2.7 at gte 100:
    // speed 3 m/s -> 3/30/100*4096 = 4.096 -> 4 and 2 sixteenths (byte 25); stop 0.75 -> 30.72 -> 31; vision 10 ->
    // 409.6 -> 410; fov 120 -> cos 60 deg * 4096 = 2048; hearing 2.5 -> 102.4 -> 102; waypoint (1, 2, -3) -> (40.96,
    // -81.92, -122.88) -> (41, -82, -123), Y negated.
    splash::AgentComponent a;
    a.moveSpeed = 3;
    a.stopDistance = 0.75f;
    a.visionRange = 10;
    a.fov = 120;
    a.hearingRange = 2.5f;
    a.alertTimeout = 45;
    a.visionRegionDepth = 4;
    a.waypoints = {{1, 2, -3}};
    a.stateClips[1] = 0;  // Patrol
    a.stateClips[3] = 2;  // Flee
    a.stateClips[5] = 7;  // Wander: past a 3-clip skin, so none
    const splash::AgentRecord r = splash::agentRecord(a, 0x1234, 3, 100.f);
    const std::array<uint8_t, 28> want = {0x34, 0x12, 0x0F, 0x01, 4,  0, 31,   0,    0x9A, 0x01,
                                          0x00, 0x08, 102,  0,    45, 0, 0xFF, 0x00, 0xFF, 0x02,
                                          0xFF, 0xFF, 0xFF, 0xFF, 4,  2, 0,    0};
    CHECK(r.bytes == want);
    auto speed = [](float v, int whole, int sixteenths) {
        const splash::PackSpeed p = splash::packSpeed(v, 100.f);
        return p.whole == whole && p.sixteenths == sixteenths;
    };
    CHECK(speed(1, 1, 6) && speed(2, 3, -4) && speed(0.3f, 0, 7) && speed(0, 0, 0) && speed(1e9f, 65535, 0));
    CHECK(r.waypoints.size() == 1 && r.waypoints[0] == (std::array<int32_t, 3>{41, -82, -123}));
    // No skin: every clip none. Vision off, no hearing, no waypoints: only the enabled bit.
    a.vision = false;
    a.hearingRange = 0;
    a.waypoints.clear();
    const splash::AgentRecord bare = splash::agentRecord(a, 0, 0, 100.f);
    CHECK(bare.bytes[2] == 0x01 && bare.bytes[3] == 0 && bare.waypoints.empty());
    CHECK(std::all_of(bare.bytes.begin() + 16, bare.bytes.begin() + 24, [](uint8_t b) { return b == 0xFF; }));
    // Vision on but range 0 is no vision; disabled at load clears bit 0; fov 360 sees all around.
    a.vision = true;
    a.visionRange = 0;
    a.startEnabled = false;
    a.fov = 360;
    const splash::AgentRecord off = splash::agentRecord(a, 0, 0, 100.f);
    CHECK(off.bytes[2] == 0x00 && off.bytes[10] == 0x00 && off.bytes[11] == 0xF0);  // -4096
    // Nine waypoints: eight written.
    a.waypoints.assign(9, {0, 0, 0});
    const splash::AgentRecord nine = splash::agentRecord(a, 0, 0, 100.f);
    CHECK(nine.bytes[3] == 8 && nine.waypoints.size() == 8 && (nine.bytes[2] & 0x08));
    CHECK(splash::agentBytes(a) == 28 + 12 * 8);

    // (b) Warnings.
    splash::Object o;
    o.name = "Guard";
    CHECK(splash::agentWarnings(o).empty());
    a.stateClips.fill(-1);
    o.agent = a;  // 9 waypoints, fov 360
    o.agent->stateClips[0] = 0;
    std::vector<std::string> w = splash::agentWarnings(o);
    CHECK(w.size() == 2 && w[0].find("Guard: agent has 9 waypoints") == 0 &&
          w[1].find("state Idle") != std::string::npos && w[1].find("no skin") != std::string::npos);
    o.agent->fov = 0;
    o.skin = splash::SkinComponent{};
    o.skin->clips = {"a.anim"};
    o.agent->waypoints.clear();
    w = splash::agentWarnings(o);
    CHECK(w.size() == 1 && w[0].find("field of view") != std::string::npos);  // clip 0 of 1 is fine
    o.agent->stateClips[0] = 1;
    o.agent->fov = 361;
    w = splash::agentWarnings(o);
    CHECK(w.size() == 2 && w[1].find("plays clip 2 of a skin with 1") != std::string::npos);
    // A held state (Patrol) on a clip that plays once is warned about, given the
    // loaded clips; a looping clip, or a state that ends (Attack), is not.
    o.agent->fov = 90;
    o.agent->stateClips.fill(-1);
    o.agent->stateClips[1] = 0;  // Patrol
    o.skin->clips = {"swing.anim", "walk.anim"};
    std::vector<splash::AgentClipLoop> clipsIn{{"Swing", false}, {"Walk", true}};
    CHECK(splash::agentWarnings(o).empty());  // without the loaded clips the loop flag is unknown
    w = splash::agentWarnings(o, clipsIn);
    CHECK(w.size() == 1 &&
          w[0] == "Guard: agent state Patrol plays clip Swing, which plays once; it stops on its last frame");
    clipsIn[0].loop = true;
    CHECK(splash::agentWarnings(o, clipsIn).empty());
    clipsIn[0].loop = false;
    o.agent->stateClips[1] = 1;  // Patrol on Walk, which loops
    CHECK(splash::agentWarnings(o, clipsIn).empty());
    o.agent->stateClips.fill(-1);
    o.agent->stateClips[4] = 0;  // Attack on Swing, which plays once
    CHECK(splash::agentWarnings(o, clipsIn).empty());
    for (int s = 0; s < splash::kAgentStates; s++) {  // the held set is the inspector card's
        o.agent->stateClips.fill(-1);
        o.agent->stateClips[size_t(s)] = 0;
        CHECK(splash::agentWarnings(o, clipsIn).size() == ((s <= 3 || s == 5) ? 1u : 0u));
    }

    // (c) The scene file keeps every field and unknown keys.
    const fs::path project = g_outDir / "agent";
    fs::remove_all(project);
    fs::create_directories(project);
    splash::Scene s;
    splash::Object guard;
    guard.name = "Guard";
    guard.agent = splash::AgentComponent{};
    splash::AgentComponent& g = *guard.agent;
    g.startEnabled = false;
    g.moveSpeed = 1.25f;
    g.stopDistance = 0.3f;
    g.vision = false;
    g.visionRange = 12.5f;
    g.fov = 75;
    g.visionRegionDepth = 5;
    g.hearingRange = 4;
    g.alertTimeout = 300;
    g.waypoints = {{1, 0.5f, -2}, {-4, 0, 3.25f}};
    g.stateClips[2] = 3;
    g.stateClips[7] = 0;
    g.extra.push_back({"note", "\"hi\""});
    s.objects.push_back(guard);
    splash::Object plain;
    plain.name = "Plain";
    s.objects.push_back(plain);
    splash::saveScene(s, project / "a.scene");
    const splash::Scene loaded = splash::loadScene(project / "a.scene");
    CHECK(loaded.objects.size() == 2 && loaded.objects[0].agent && !loaded.objects[1].agent);
    if (loaded.objects.size() == 2 && loaded.objects[0].agent) {
        const splash::AgentComponent& l = *loaded.objects[0].agent;
        CHECK(!l.startEnabled && l.moveSpeed == 1.25f && l.stopDistance == 0.3f && !l.vision &&
              l.visionRange == 12.5f && l.fov == 75 && l.visionRegionDepth == 5 && l.hearingRange == 4 &&
              l.alertTimeout == 300);
        CHECK(l.waypoints == g.waypoints && l.stateClips == g.stateClips);
        CHECK(l.extra.size() == 1 && l.extra[0].first == "note");
    }
    // Saving again writes the same bytes.
    splash::saveScene(loaded, project / "b.scene");
    CHECK(fileBytes(project / "a.scene") == fileBytes(project / "b.scene"));

    // (d) Catalog defaults and undo.
    splash::Object fresh;
    CHECK(editor::addComponent(fresh, editor::ComponentKind::Agent) && fresh.agent && fresh.agent->startEnabled &&
          fresh.agent->moveSpeed == 2 && fresh.agent->stopDistance == 0.5f && fresh.agent->vision &&
          fresh.agent->visionRange == 8 && fresh.agent->fov == 90 && fresh.agent->visionRegionDepth == 2 &&
          fresh.agent->hearingRange == 0 && fresh.agent->alertTimeout == 90 && fresh.agent->waypoints.empty() &&
          fresh.agent->stateClips[0] == -1);
    CHECK(editor::hasComponent(fresh, editor::ComponentKind::Agent));
    CHECK(std::string(editor::info(editor::ComponentKind::Agent).label) == "Agent (NPC)");
    CHECK(editor::removeComponent(fresh, editor::ComponentKind::Agent) && !fresh.agent);
    {
        editor::Document doc;
        doc.reset(s, project, "a");
        doc.edit({0}, [](splash::Object& ob) { ob.agent->waypoints.push_back({9, 9, 9}); });
        CHECK(doc.object({0})->agent->waypoints.size() == 3);
        CHECK(doc.undo() && doc.object({0})->agent->waypoints.size() == 2);
        CHECK(doc.redo() && doc.object({0})->agent->waypoints.size() == 3);
    }

    // (e) Export: active objects only, in scene order, mesh-less agents become game objects.
    splash::Scene ex;
    splash::Object ghost = guard, offAgent = guard, keeper;
    ghost.name = "Ghost";
    offAgent.name = "Off";
    offAgent.active = false;
    keeper.name = "Keeper";
    keeper.agent = splash::AgentComponent{};
    ex.objects = {plain, ghost, offAgent, keeper};
    splash::ExportOptions dry;
    dry.dryRun = true;
    const splash::ExportResult res = splash::exportSplashpack(ex, project, project / "e.splashpack", dry);
    CHECK(res.ok() && res.stats.gameObjects == 2 && res.stats.agents.size() == 2);
    if (res.stats.agents.size() == 2) {
        CHECK(res.stats.agents[0].object == "Ghost" && res.stats.agents[0].gameObject == 0 &&
              res.stats.agents[0].flatIndex == 1 && res.stats.agents[0].waypoints == 2 &&
              res.stats.agents[0].bytes == 52);
        CHECK(res.stats.agents[1].object == "Keeper" && res.stats.agents[1].gameObject == 1 &&
              res.stats.agents[1].bytes == 28);
    }
    // No nav regions: warned.
    CHECK(std::any_of(res.warnings.begin(), res.warnings.end(), [](const std::string& m) {
        return m.find("can't move: the scene has no nav regions") != std::string::npos;
    }));
}

// A platform's edges are walk-offs, but not the one with a wall behind it that
// leaves no room to stand there.
void testPlatformWalls() {
    static std::vector<splash::Vec3> cube;
    static const std::vector<int> tris = {0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6, 0, 4, 5, 0, 5, 1,
                                          1, 5, 6, 1, 6, 2, 2, 6, 7, 2, 7, 3, 3, 7, 4, 3, 4, 0};
    cube = {{-0.5f, 0.5f, -0.5f},  {-0.5f, 0.5f, 0.5f},  {0.5f, 0.5f, 0.5f},  {0.5f, 0.5f, -0.5f},
            {-0.5f, -0.5f, -0.5f}, {-0.5f, -0.5f, 0.5f}, {0.5f, -0.5f, 0.5f}, {0.5f, -0.5f, -0.5f}};
    auto box = [](splash::Vec3 pos, splash::Vec3 size, bool platform) {
        return splash::NavInputObject{true,  platform, splash::Mat34::trs(pos, splash::Quat{0, 0, 0, 1}, size),
                                      &cube, tris,     splash::Bounds({0, 0, 0}, {1, 1, 1})};
    };
    // The wall's face is `gap` metres behind the block's.
    auto wayOff = [&](float gap, float wallHeight) {
        std::vector<std::string> errors;
        const splash::NavMesh nav =
            splash::buildNavRegions({box({0, -0.05f, 0}, {20, 0.1f, 20}, false), box({0, 0.4f, 0}, {4, 0.8f, 4}, true),
                                     box({0, wallHeight / 2, 2.1f + gap}, {8, wallHeight, 0.2f}, false)},
                                    splash::NavBuildParams{}, {0, 0, -5}, errors);
        CHECK(errors.empty());
        bool front = false, back = false;
        int platforms = 0;
        for (const splash::NavRegion& r : nav.regions) {
            if (!(r.flags & 1)) continue;
            platforms++;
            for (size_t j = 0; j < r.verts.size(); j++) {
                if (!(r.walkoffEdgeMask >> j & 1)) continue;
                const float z = (r.verts[j].y + r.verts[(j + 1) % r.verts.size()].y) * 0.5f;
                front = front || z < -1.2f;
                back = back || z > 1.2f;
            }
        }
        CHECK(platforms > 0 && front);
        return back;
    };
    CHECK(!wayOff(0.4f, 3));
    CHECK(wayOff(2.5f, 3));
    CHECK(wayOff(0.4f, 0.9f));  // low enough to step onto
}

// A platform that a track moves is no part of the floor's bake: its top comes
// after the floor's regions, and v40 names them.
void testMovingPlatform() {
    namespace fs = std::filesystem;
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    const fs::path dir = g_outDir / "moving-platform";
    fs::remove_all(dir);
    fs::create_directories(dir);
    auto packOf = [&](const splash::Scene& scene, splash::ExportResult& r) {
        r = splash::exportSplashpack(scene, project, dir / "scene.splashpack");
        std::ifstream in(dir / "scene.splashpack", std::ios::binary);
        return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    auto u16 = [](const std::vector<uint8_t>& b, size_t at) { return at + 1 < b.size() ? b[at] | b[at + 1] << 8 : -1; };
    splash::Scene scene = splash::loadScene(project / "courtyard.scene");
    splash::ExportResult r;
    std::vector<uint8_t> b = packOf(scene, r);
    CHECK(r.ok() && u16(b, 2) < 40);
    const int regionsBefore = r.stats.navRegions;

    splash::Object* crate = nullptr;
    for (splash::Object& o : scene.objects)
        for (splash::Object& c : o.children)
            if (c.name == "Crate") crate = &c;
    CHECK(crate);
    if (!crate) return;
    splash::Object lift = *crate;
    lift.name = "Lift";
    lift.transform.position = {3, 0.1f, -3};
    lift.transform.scale = {3, 0.2f, 3};
    lift.collider->kind = splash::ColliderKind::Static;
    lift.collider->platform = true;
    scene.objects.push_back(lift);
    splash::ExportResult still;
    b = packOf(scene, still);
    CHECK(still.ok() && u16(b, 2) < 40);

    splash::CutsceneTrack t;
    t.type = splash::TrackType::ObjectPosition;
    t.target = "Lift";
    splash::Keyframe k;
    t.keyframes = {k, k};
    t.keyframes[1].frame = 30;
    splash::Animation a;
    a.name = "up";
    a.durationFrames = 30;
    a.tracks = {t};
    scene.animations.push_back(a);
    b = packOf(scene, r);
    CHECK(r.ok() && u16(b, 2) == 40);
    // The floor is as it was without the Lift, and its one region is the last.
    CHECK(r.stats.navRegions == regionsBefore + 1);
    const size_t table = size_t(u16(b, 192) | u16(b, 194) << 16);
    CHECK(table % 4 == 0 && u16(b, table) == 1);
    CHECK(u16(b, table + 6) == regionsBefore && u16(b, table + 8) == 1);

    CHECK(r.stats.colliders == still.stats.colliders);  // no higher than a step

    // A tall one has sides, and a second object of its name is part of the floor's bake.
    scene.objects.back().transform.scale = {3, 2, 3};
    scene.objects.push_back(scene.objects.back());
    scene.objects.back().transform.position = {3, 0.1f, 3};
    b = packOf(scene, r);
    CHECK(r.ok() && r.stats.colliders == still.stats.colliders + 1);
    CHECK(u16(b, size_t(u16(b, 192) | u16(b, 194) << 16)) == 1);
    scene.objects.pop_back();

    // Too small to stand on.
    scene.objects.back().transform.scale = {0.5f, 0.2f, 0.5f};
    b = packOf(scene, r);
    CHECK(r.ok() && u16(b, 2) < 40);
    CHECK(std::any_of(r.warnings.begin(), r.warnings.end(), [](const std::string& w) {
        return w.find("'Lift' is a platform that moves") != std::string::npos;
    }));
}

TEST(Nav, testMovingPlatform) { testMovingPlatform(); }
TEST(Nav, testStandableRegions) { testStandableRegions(); }
TEST(Nav, testWalkInFurniture) { testWalkInFurniture(); }
TEST(Nav, testNavInfo) { testNavInfo(); }
TEST(Nav, testPlatformWalls) { testPlatformWalls(); }
TEST(Nav, testNavPresets) { testNavPresets(); }
TEST(Nav, testNavWalkoff) { testNavWalkoff(); }
TEST(Nav, testAgent) { testAgent(); }
