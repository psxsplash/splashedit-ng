#include "test_helpers.hh"

using namespace edtest;

// World streaming planner: a mesh wider than a region is cut so each region
// holds one part, a small one lands whole, and the regions are laid out the
// way psxsplash reads them.
void testWorldStreamPlan() {
    namespace st = splash::stream;
    // A: a 40 x 40 grid of tiny triangles over 0..40960 fp12 (10 units square).
    // B: one small prop near a corner.
    std::vector<st::Candidate> in(2);
    in[0].object = 0;
    in[0].bounds = {0, 0, 40960, 40960};
    for (int z = 0; z < 40; z++)
        for (int x = 0; x < 40; x++) in[0].tris.push_back({x * 1024, z * 1024, x * 1024 + 1000, z * 1024 + 1000});
    in[1].object = 1;
    in[1].bounds = {100, 100, 300, 300};
    for (int i = 0; i < 12; i++) in[1].tris.push_back({100, 100, 300, 300});

    st::Plan p = st::plan(in, 4096);
    CHECK(p.regions.size() > 1);
    CHECK(p.loadRadius == 5120 && p.unloadRadius == 7680);
    CHECK(p.slotCount >= 2 && p.slotCount <= st::kMaxSlots);
    std::vector<int> seenA(in[0].tris.size(), 0);
    int partsA = 0, partsB = 0;
    uint32_t sector = 0;
    uint32_t maxBytes = 0;
    for (const st::Region& r : p.regions) {
        CHECK(r.firstSector == sector);
        CHECK(r.byteSize % st::kSector == 0 && r.byteSize >= r.triBytes && r.byteSize - r.triBytes < st::kSector);
        sector += r.byteSize / st::kSector;
        maxBytes = std::max(maxBytes, r.byteSize);
        uint32_t bytes = 0;
        for (const st::Piece& pc : r.pieces) {
            (pc.candidate == 0 ? partsA : partsB)++;
            for (int t : pc.tris) {
                const st::Box& b = in[size_t(pc.candidate)].tris[size_t(t)];
                CHECK(b.minX >= r.bounds.minX && b.maxX <= r.bounds.maxX && b.minZ >= r.bounds.minZ &&
                      b.maxZ <= r.bounds.maxZ);
                if (pc.candidate == 0) seenA[size_t(t)]++;
            }
            bytes += uint32_t(pc.tris.size()) * st::kBytesPerTri;
        }
        CHECK(bytes == r.triBytes);
    }
    CHECK(p.slotBytes == maxBytes);
    CHECK(partsA == int(p.regions.size()));  // the grid covers every region
    CHECK(partsB == 1);
    CHECK(std::all_of(seenA.begin(), seenA.end(), [](int n) { return n == 1; }));
    CHECK(p.drawTris > 0 && p.drawTris < in[0].tris.size() + in[1].tris.size());

    // A draw distance covering the whole world: every region is in reach, so
    // the slot count is the region count plus the one being read.
    st::Plan all = st::plan(in, 1 << 20);
    CHECK(all.slotCount == std::min(int(all.regions.size()) + 1, st::kMaxSlots));
    CHECK(st::plan({}, 4096).regions.empty());
}

// A streamed world wider than the draw distance with fog off: the draw
// distance is a hard edge, said so with the fog that hides it. The courtyard
// floor 25 times larger (tests/boot/walk.sh's world); the stock courtyard fits
// inside the draw distance and gets no such warning, nor does the walk world
// with the suggested fog on, whose far wall is then inside the table.
void testStreamFarPopIn() {
    namespace fs = std::filesystem;
    CHECK(splash::fogDensityWithin(8192) == 3 && 20000 / 3 <= 8192 && 20000 / 2 > 8192);
    CHECK(splash::fogDensityWithin(20000) == 1 && splash::fogDensityWithin(2000) == 10);
    CHECK(splash::fogDensityWithin(100) == 10 && splash::fogDensityWithin(0) == 10);
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    splash::Scene scene = splash::loadScene(project / "courtyard.scene");
    scene.settings.streamWorld = true;
    scene.settings.fog.enabled = false;
    scene.settings.edgeFade = false;  // the edge fade alone also removes the warning: below
    splash::ExportOptions dry;
    dry.dryRun = true;
    const fs::path out = g_outDir / "farpop" / "scene.splashpack";
    auto popWarning = [](const splash::ExportResult& r) -> const splash::StreamWarning* {
        for (const splash::StreamWarning& w : r.stats.streamWarnings)
            if (w.kind == splash::StreamProblem::FarPopIn) return &w;
        return nullptr;
    };
    splash::ExportResult small = splash::exportSplashpack(scene, project, out, dry);
    CHECK(small.ok() && small.stats.streamRegions >= 1 && !popWarning(small));

    for (splash::Object& o : scene.objects)
        for (splash::Object& c : o.children)
            if (c.name == "Floor") c.transform.scale = {25, 1, 25};
    splash::ExportResult walk = splash::exportSplashpack(scene, project, out, dry);
    CHECK(walk.ok() && walk.stats.orderingTableSize == splash::kStreamDrawDistance + 1);
    const splash::StreamWarning* w = popWarning(walk);
    CHECK(w != nullptr);
    if (w) {
        CHECK(w->title == "Far scenery pops in");
        // 8193 depth units at gteScaling 100; density 3 ends at 6666.
        CHECK(w->body.find("(200.0 m from the camera)") != std::string::npos);
        CHECK(w->body.find("density 3 fades it out by 162.8 m") != std::string::npos);
        CHECK(std::any_of(walk.warnings.begin(), walk.warnings.end(),
                          [](const std::string& s) { return s.find("Far scenery pops in. ") != std::string::npos; }));
    }
    {
        // With the edge fade on the edge is no longer hard: no warning.
        splash::Scene faded = scene;
        faded.settings.edgeFade = true;
        splash::ExportResult r = splash::exportSplashpack(faded, project, out, dry);
        CHECK(r.ok() && !popWarning(r));
    }

    // The fix: fog on at the density the warning names.
    scene.settings.fog.enabled = true;
    scene.settings.fog.density = splash::fogDensityWithin(walk.stats.orderingTableSize);
    CHECK(scene.settings.fog.density == 3);
    splash::ExportResult fogged = splash::exportSplashpack(scene, project, out, dry);
    CHECK(fogged.ok() && !popWarning(fogged));
    CHECK(20000 / scene.settings.fog.density <= int(fogged.stats.orderingTableSize));
}

// Streaming on the courtyard: the scenery streams, the scripted Game Logic
// does not, a .geo file sits next to the pack, and turning it off removes it.
void testWorldStreamExport() {
    namespace fs = std::filesystem;
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    splash::Scene scene = splash::loadScene(project / "courtyard.scene");
    const fs::path dir = g_outDir / "stream";
    fs::create_directories(dir);
    scene.settings.streamWorld = true;
    splash::ExportResult on = splash::exportSplashpack(scene, project, dir / "scene.splashpack");
    CHECK(on.ok());
    const splash::ExportStats& s = on.stats;
    CHECK(s.streamRegions >= 1 && s.streamedObjects >= 1);
    CHECK(fs::exists(dir / "scene.geo") && fs::file_size(dir / "scene.geo") == s.geoFileBytes);
    CHECK(s.geoFileBytes % 2048 == 0 && s.geoFileBytes >= s.streamedTriBytes);
    CHECK(s.orderingTableSize <= splash::kStreamDrawDistance);
    // The courtyard is far smaller than the draw distance: streaming costs RAM.
    CHECK(std::any_of(s.streamWarnings.begin(), s.streamWarnings.end(),
                      [](const splash::StreamWarning& w) { return w.kind == splash::StreamProblem::NoSaving; }));
    CHECK(splash::ramBudget(s).used >= s.streamPoolBytes());

    scene.settings.streamWorld = false;
    splash::ExportResult off = splash::exportSplashpack(scene, project, dir / "scene.splashpack");
    CHECK(off.ok() && off.stats.streamRegions == 0 && off.stats.streamWarnings.empty());
    CHECK(!fs::exists(dir / "scene.geo"));
    CHECK(off.stats.splashpackBytes > on.stats.splashpackBytes);  // the triangles moved out

    // Settings round-trip through the scene file.
    scene.settings.streamWorld = true;
    splash::saveScene(scene, dir / "s.scene");
    CHECK(splash::loadScene(dir / "s.scene").settings.streamWorld);
}

// Recast indexes compact spans with 24 bits: a 300 m plane at the default
// 0.05 m cells is 36M spans, which used to bake to no regions at all, with no
// error, so the player could not move. The bake now grows the cell size.
void testNavBigWorld() {
    std::vector<std::string> errors;
    splash::NavMesh small = bakePlane(20, errors);
    CHECK(errors.empty() && !small.regions.empty());
    CHECK(small.cellSize == splash::NavBuildParams{}.cellSize);  // small worlds bake as asked
    splash::NavMesh big = bakePlane(300, errors);
    CHECK(errors.empty());
    CHECK(!big.regions.empty());
    CHECK(big.cellSize > splash::NavBuildParams{}.cellSize);
    CHECK(double(big.extentX) / big.cellSize * (double(big.extentZ) / big.cellSize) <= 1.05 * splash::kNavSpanBudget);

    // Export: stats carry the bake, and a player with nothing to stand on warns.
    namespace fs = std::filesystem;
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    splash::Scene scene = splash::loadScene(project / "courtyard.scene");
    const fs::path dir = g_outDir / "nav";
    fs::create_directories(dir);
    splash::ExportResult ok = splash::exportSplashpack(scene, project, dir / "scene.splashpack");
    CHECK(ok.ok() && ok.stats.navWanted && ok.stats.navRegions > 0 && !splash::navCoarsened(ok.stats));
    // The viewport outlines every baked region, on the courtyard's ground.
    CHECK(ok.stats.navOutlines.size() == size_t(ok.stats.navRegions));
    for (const std::vector<splash::Vec3>& poly : ok.stats.navOutlines) {
        CHECK(poly.size() >= 3);
        for (const splash::Vec3& v : poly) CHECK(v.y > -1 && v.y < 3);
    }
    CHECK(std::none_of(ok.warnings.begin(), ok.warnings.end(),
                       [](const std::string& w) { return w == splash::navEmptyWarning(); }));
    std::function<void(std::vector<splash::Object>&)> strip = [&](std::vector<splash::Object>& objs) {
        for (splash::Object& o : objs) {
            o.collider.reset();
            strip(o.children);
        }
    };
    strip(scene.objects);
    splash::ExportResult none = splash::exportSplashpack(scene, project, dir / "scene.splashpack");
    CHECK(none.ok() && none.stats.navWanted && none.stats.navRegions == 0);
    CHECK(none.stats.navOutlines.empty());
    CHECK(std::any_of(none.warnings.begin(), none.warnings.end(),
                      [](const std::string& w) { return w == splash::navEmptyWarning(); }));
}

// Rooms from boxes: a nav region lying wholly inside room A at a doorway must
// stay in A even when its centroid is within the 0.5 margin of a smaller
// neighbouring room (the hallway beyond the door) or of an equal-sized room
// listed first. The margin only applies to a centroid that no box holds.
void testNavRoomsFromBoxes() {
    auto region = [](std::vector<splash::Vec2> v) {
        splash::NavRegion r;
        r.verts = std::move(v);
        return r;
    };
    // W x[-15,-5], A x[-5,5] z[-5,5], H1 x[-1,1] z[5,15]; all y 0..3.
    const std::vector<splash::Bounds> rooms = {splash::Bounds({-10, 1.5f, 0}, {10, 3, 10}),
                                               splash::Bounds({0, 1.5f, 0}, {10, 3, 10}),
                                               splash::Bounds({0, 1.5f, 10}, {2, 3, 10})};
    splash::NavMesh nav;
    // 0: strip in A just short of the A/H1 door (centroid z 4.85).
    nav.regions.push_back(region({{-0.55f, 4.75f}, {0.55f, 4.75f}, {0.45f, 4.95f}, {-0.45f, 4.95f}}));
    // 1: strip in A just east of the W/A door (centroid x -4.85).
    nav.regions.push_back(region({{-4.75f, 0.55f}, {-4.95f, 0.45f}, {-4.95f, -0.45f}, {-4.75f, -0.55f}}));
    // 2: in the hallway.
    nav.regions.push_back(region({{-0.45f, 5.35f}, {0.45f, 5.35f}, {0.45f, 12.65f}, {-0.45f, 12.65f}}));
    // 3: centroid on the shared A/H1 face (z 5): in both boxes, the smaller wins.
    nav.regions.push_back(region({{-0.4f, 4.9f}, {0.4f, 4.9f}, {0.4f, 5.1f}, {-0.4f, 5.1f}}));
    // 4: just past the hallway's far end (z 15.2): no box holds it, the margin does.
    nav.regions.push_back(region({{-0.4f, 15.1f}, {0.4f, 15.1f}, {0.4f, 15.3f}, {-0.4f, 15.3f}}));
    // 5: far from every room.
    nav.regions.push_back(region({{30, 30}, {31, 30}, {31, 31}, {30, 31}}));
    splash::assignRoomsFromBoxes(nav, rooms);
    CHECK(nav.regions[0].roomIndex == 1);
    CHECK(nav.regions[1].roomIndex == 1);
    CHECK(nav.regions[2].roomIndex == 2);
    CHECK(nav.regions[3].roomIndex == 2);
    CHECK(nav.regions[4].roomIndex == 2);
    CHECK(nav.regions[5].roomIndex == 0xFF);
}

// The Triangles meter: the most triangles that can be in view in one frame,
// against the psxsplash docs' 1000-2000 visible triangles at 30 fps. Without
// streaming every triangle can be in view; with it, only the non-streamed
// ones plus the streamed ones within the draw distance (streamDrawTris).
void testTriangleBudget() {
    using namespace roomtest;
    const fs::path project = g_outDir / "tris-in-view";
    fs::remove_all(project);
    splash::Scene rooms = twoRooms(project);
    splash::ExportResult r = splash::exportSplashpack(rooms, project, project / "scene.splashpack");
    CHECK(r.ok() && r.stats.triangles > 0 && r.stats.streamRegions == 0);
    CHECK(r.stats.trianglesInView == uint64_t(r.stats.triangles));
    CHECK(splash::triangleBudget(r.stats).used == size_t(r.stats.triangles));
    CHECK(splash::triangleBudget(r.stats).capacity == splash::kVisibleTriangleGuide);

    // 40 floor quads 50 m apart along X, far past the draw distance, and one
    // that cannot stream (a dynamic collider keeps it loaded).
    splash::Scene world;
    for (int i = 0; i < 40; i++)
        world.objects.push_back(
            meshObject(("Tile " + std::to_string(i)).c_str(), "meshes/quad.mesh", {float(50 * i), 0, 0}, false));
    splash::Object kept = meshObject("Kept", "meshes/quad.mesh", {0, 0, 10}, false);
    kept.collider = splash::ColliderComponent{splash::ColliderKind::Dynamic, false, {}};
    world.objects.push_back(kept);
    world.settings.streamWorld = true;
    splash::ExportResult w = splash::exportSplashpack(world, project, project / "world.splashpack");
    CHECK(w.ok());
    const splash::ExportStats& s = w.stats;
    CHECK(s.triangles == 41 * 2 && s.streamRegions > 1 && s.streamedObjects == 40);
    CHECK(s.streamDrawTris > 0 && s.streamDrawTris < 80);
    CHECK(s.trianglesInView == 2 + s.streamDrawTris);
    CHECK(s.trianglesInView < uint64_t(s.triangles));

    // The bands the meter colours by: under 75% good, under 90% warn.
    splash::ExportStats b;
    b.trianglesInView = 1499;
    CHECK(std::string(splash::budgetBand(splash::triangleBudget(b).fraction())) == "good");
    b.trianglesInView = 1500;
    CHECK(std::string(splash::budgetBand(splash::triangleBudget(b).fraction())) == "warn");
    b.trianglesInView = 1799;
    CHECK(std::string(splash::budgetBand(splash::triangleBudget(b).fraction())) == "warn");
    b.trianglesInView = 1800;
    CHECK(std::string(splash::budgetBand(splash::triangleBudget(b).fraction())) == "bad");
}

// Exports the two-room scene and reads the room block back the way psxsplash
// does. The block is found through ExportStats::roomBlockOffset; the nav
// block right before it is found by its size from the header counts, which
// also cross-checks that offset.
void testRoomsExport() {
    using namespace roomtest;
    const fs::path project = g_outDir / "rooms";
    fs::remove_all(project);
    splash::Scene scene = twoRooms(project);
    splash::ExportResult r = splash::exportSplashpack(scene, project, project / "scene.splashpack");
    for (const std::string& e : r.errors) std::fprintf(stderr, "rooms export: %s\n", e.c_str());
    CHECK(r.ok());
    if (!r.ok()) return;
    const std::string b = readAll(project / "scene.splashpack");
    const float gte = scene.settings.gteScaling;

    const size_t roomCount = rd16(b, 78), portalCount = rd16(b, 80), triRefCount = rd16(b, 82), cellCount = rd16(b, 86),
                 portalRefCount = rd16(b, 106);
    CHECK(roomCount == 3 && portalCount == 1);
    CHECK(r.stats.rooms.size() == 2 && r.stats.roomPortals == 1);
    const size_t off = r.stats.roomBlockOffset;
    CHECK(off > 0 && off % 4 == 0);
    const size_t portalsAt = off + 36 * roomCount, refsAt = portalsAt + 40 * portalCount,
                 cellsAt = refsAt + 4 * triRefCount, prefsAt = cellsAt + 28 * cellCount,
                 end = prefsAt + 4 * portalRefCount;
    CHECK(end <= b.size());
    if (end > b.size()) return;

    struct Room {
        int32_t mn[3], mx[3];
        size_t firstRef, refCount, firstCell, cellCount, portalRefCount, firstPortalRef;
    };
    std::vector<Room> rooms(roomCount);
    size_t sumRefs = 0, sumCells = 0, sumPrefs = 0;
    for (size_t i = 0; i < roomCount; i++) {
        const size_t at = off + 36 * i;
        Room& rm = rooms[i];
        for (int k = 0; k < 3; k++) {
            rm.mn[k] = rd32(b, at + 4 * size_t(k));
            rm.mx[k] = rd32(b, at + 12 + 4 * size_t(k));
        }
        rm.firstRef = rd16(b, at + 24);
        rm.refCount = rd16(b, at + 26);
        rm.firstCell = rd16(b, at + 28);
        rm.cellCount = uint8_t(b[at + 30]);
        rm.portalRefCount = uint8_t(b[at + 31]);
        rm.firstPortalRef = rd16(b, at + 32);
        CHECK(rd16(b, at + 34) == 0);
        CHECK(rm.firstRef == sumRefs && rm.firstCell == sumCells && rm.firstPortalRef == sumPrefs);
        sumRefs += rm.refCount;
        sumCells += rm.cellCount;
        sumPrefs += rm.portalRefCount;
        CHECK(rm.mn[0] <= rm.mx[0] && rm.mn[1] <= rm.mx[1] && rm.mn[2] <= rm.mx[2]);
    }
    // Header counts are the record counts.
    CHECK(sumRefs == triRefCount && sumCells == cellCount && sumPrefs == portalRefCount);

    // Pack objects (92 bytes: offset, position, 3x3 i32 rotation, polyCount):
    // identify them by their stored position.
    const size_t objCount = rd16(b, 6);
    const size_t luaCount = rd16(b, 4);
    auto objX = [&](size_t i) { return rd32(b, 156 + 8 * luaCount + 92 * i + 4); };
    auto objZ = [&](size_t i) { return rd32(b, 156 + 8 * luaCount + 92 * i + 12); };
    auto polyCount = [&](size_t i) { return size_t(rd16(b, 156 + 8 * luaCount + 92 * i + 52)); };
    int straddle = -1, outside = -1;
    for (size_t i = 0; i < objCount; i++) {
        if (objX(i) == 0 && objZ(i) == 0) straddle = int(i);
        if (objX(i) == splash::toWorldFixed12(50 / gte) && objZ(i) == splash::toWorldFixed12(50 / gte))
            outside = int(i);
    }
    CHECK(objCount == 4 && straddle >= 0 && outside >= 0);

    std::vector<std::set<std::pair<int, int>>> inRoom(roomCount);
    for (size_t i = 0; i < roomCount; i++)
        for (size_t k = 0; k < rooms[i].refCount; k++) {
            const size_t at = refsAt + 4 * (rooms[i].firstRef + k);
            inRoom[i].insert({rd16(b, at), rd16(b, at + 2)});
            CHECK(rd16(b, at) < objCount && rd16(b, at + 2) < polyCount(rd16(b, at)));
        }

    // The catch-all is last: huge box, no portals, exactly the outside quad.
    const Room& ca = rooms.back();
    CHECK(ca.mn[0] == splash::toWorldFixed12(-1000 / gte) && ca.mx[2] == splash::toWorldFixed12(1000 / gte));
    CHECK(ca.portalRefCount == 0);
    CHECK(inRoom.back().size() == polyCount(size_t(outside)) && ca.refCount == polyCount(size_t(outside)));
    for (const auto& ref : inRoom.back()) CHECK(ref.first == outside);
    CHECK(r.stats.roomCatchAllTris == int(polyCount(size_t(outside))));

    // Every exported triangle is drawn by some room (the BVH is not used).
    size_t missing = 0;
    for (size_t o = 0; o < objCount; o++)
        for (size_t t = 0; t < polyCount(o); t++) {
            bool found = false;
            for (const auto& set : inRoom) found = found || set.count({int(o), int(t)});
            if (!found) missing++;
        }
    CHECK(missing == 0);

    // The straddling triangle is in both rooms (portal boundary duplication).
    CHECK(inRoom[0].count({straddle, 0}) && inRoom[1].count({straddle, 0}));

    // Each room's cells partition exactly its tri-ref range, in order.
    for (size_t i = 0; i < roomCount; i++) {
        const Room& rm = rooms[i];
        CHECK(rm.cellCount >= 1 && rm.cellCount <= 8);
        size_t next = rm.firstRef;
        for (size_t c = 0; c < rm.cellCount; c++) {
            const size_t at = cellsAt + 28 * (rm.firstCell + c);
            CHECK(rd16(b, at + 24) == next);
            CHECK(rd16(b, at + 26) > 0);
            for (int k = 0; k < 3; k++) CHECK(rd32(b, at + 4 * size_t(k)) <= rd32(b, at + 12 + 4 * size_t(k)));
            next += rd16(b, at + 26);
        }
        CHECK(next == rm.firstRef + rm.refCount);
    }

    // The portal joins A and B and its normal points from A to B. The room
    // boxes and the normal are both stored with Y negated, so the dot product
    // in pack space equals the world one.
    CHECK(rd16(b, portalsAt) == 0 && rd16(b, portalsAt + 2) == 1);
    const int16_t nx = rdi16(b, portalsAt + 20), ny = rdi16(b, portalsAt + 22), nz = rdi16(b, portalsAt + 24);
    double ab[3];
    for (int k = 0; k < 3; k++)
        ab[k] = (double(rooms[1].mn[k]) + rooms[1].mx[k]) / 2 - (double(rooms[0].mn[k]) + rooms[0].mx[k]) / 2;
    CHECK(nx * ab[0] + ny * ab[1] + nz * ab[2] > 0);
    CHECK(nx == 4096);
    const int16_t rx = rdi16(b, portalsAt + 28), rz = rdi16(b, portalsAt + 32);
    CHECK(rx == 0 && rz == -4096);  // right was flipped along with the normal (from +Z)
    CHECK(rdi16(b, portalsAt + 16) == splash::roundToInt(1 / gte * 4096) &&
          rdi16(b, portalsAt + 18) == splash::roundToInt(1 / gte * 4096));

    // Portal refs are symmetric: room r lists (p, other) iff other lists (p, r).
    std::set<std::tuple<int, int, int>> prefs;  // room, portal, other
    for (size_t i = 0; i < roomCount; i++)
        for (size_t k = 0; k < rooms[i].portalRefCount; k++) {
            const size_t at = prefsAt + 4 * (rooms[i].firstPortalRef + k);
            prefs.insert({int(i), rd16(b, at), rd16(b, at + 2)});
        }
    CHECK(prefs.size() == 2);
    for (const auto& [room, p, other] : prefs) {
        CHECK(prefs.count({other, p, room}));
        const int a = rd16(b, portalsAt + 40 * size_t(p)), bb = rd16(b, portalsAt + 40 * size_t(p) + 2);
        CHECK((a == room && bb == other) || (a == other && bb == room));
    }

    // Nav regions (just before the room block) carry the room their centroid
    // is in, from the room boxes 0.5 m larger per side.
    const size_t navRegions = rd16(b, 44), navPortals = rd16(b, 46);
    CHECK(navRegions > 0);
    const size_t navAt = off - (8 + 84 * navRegions + 20 * navPortals);
    CHECK(rd16(b, navAt) == navRegions && rd16(b, navAt + 2) == navPortals);
    const int32_t margin = splash::toWorldFixed12(0.5f / gte);
    std::set<int> seenRooms;
    for (size_t i = 0; i < navRegions; i++) {
        const size_t at = navAt + 8 + 84 * i;
        const size_t nv = uint8_t(b[at + 79]);
        CHECK(nv >= 3 && nv <= 8);
        double cx = 0, cz = 0;
        for (size_t v = 0; v < nv; v++) {
            cx += rd32(b, at + 4 * v);
            cz += rd32(b, at + 32 + 4 * v);
        }
        cx /= double(nv);
        cz /= double(nv);
        int want = 0xFF;
        for (int rm = 0; rm < 2 && want == 0xFF; rm++)
            if (cx >= rooms[size_t(rm)].mn[0] - margin && cx <= rooms[size_t(rm)].mx[0] + margin &&
                cz >= rooms[size_t(rm)].mn[2] - margin && cz <= rooms[size_t(rm)].mx[2] + margin)
                want = rm;
        CHECK(uint8_t(b[at + 81]) == want);
        seenRooms.insert(uint8_t(b[at + 81]));
    }
    CHECK(seenRooms.count(0) && seenRooms.count(1));

    // Without Room objects there is no room block and nav falls back to islands.
    std::erase_if(scene.objects, [](const splash::Object& o) { return o.room || o.portal; });
    splash::ExportResult plain = splash::exportSplashpack(scene, project, project / "plain.splashpack");
    CHECK(plain.ok() && plain.stats.rooms.empty() && plain.stats.roomBlockOffset == 0);
    const std::string pb = readAll(project / "plain.splashpack");
    CHECK(rd16(pb, 78) == 0 && rd16(pb, 80) == 0 && rd16(pb, 82) == 0 && rd16(pb, 86) == 0 && rd16(pb, 106) == 0);
}

// An object that is off, or under an off parent, is off in the hierarchy
// (Unity's activeInHierarchy): flatten says so, the export leaves it out
// (its broken components unchecked), its lights neither bake nor ship, and a
// cutscene track naming it says it is switched off. Start active off still
// exports the object.
void testActiveInHierarchyExport() {
    using namespace roomtest;
    const fs::path project = g_outDir / "hieractive";
    fs::remove_all(project);
    fs::create_directories(project / "meshes");
    splash::Mesh quad;
    quad.positions = {{-2, 0, -2}, {-2, 0, 2}, {2, 0, 2}, {2, 0, -2}};
    quad.normals.assign(4, {0, 1, 0});
    quad.submeshes = {{0, 1, 2, 0, 2, 3}};
    splash::saveMesh(quad, project / "meshes/quad.mesh");

    splash::Scene base;
    base.objects.push_back(meshObject("Ground", "meshes/quad.mesh", {0, 0, 0}, false));
    base.objects.push_back(meshObject("OnSibling", "meshes/quad.mesh", {6, 0, 0}, false));
    splash::Object offParent = meshObject("OffParent", "meshes/quad.mesh", {-6, 0, 0}, false);
    offParent.active = false;
    offParent.children.push_back(meshObject("HiddenKid", "meshes/quad.mesh", {0, 1, 0}, false));
    base.objects.push_back(offParent);
    splash::Object selfOff = meshObject("SelfOff", "meshes/quad.mesh", {0, 0, 6}, false);
    selfOff.active = false;
    base.objects.push_back(selfOff);
    splash::Object sleeper = meshObject("Sleeper", "meshes/quad.mesh", {0, 0, -6}, false);
    sleeper.startActive = false;
    base.objects.push_back(sleeper);

    // (vi) flatten: off itself, under an off parent, and an on sibling.
    {
        const std::vector<splash::FlatObject> flat = splash::flatten(base);
        auto inHierarchy = [&](const std::string& n) {
            for (const splash::FlatObject& fo : flat)
                if (fo.object->name == n) return int(fo.activeInHierarchy);
            return -1;
        };
        CHECK(inHierarchy("OffParent") == 0);
        CHECK(inHierarchy("HiddenKid") == 0);  // its own flag is on
        CHECK(inHierarchy("SelfOff") == 0);
        CHECK(inHierarchy("OnSibling") == 1);
        CHECK(inHierarchy("Ground") == 1 && inHierarchy("Sleeper") == 1);
    }

    // (i)-(iii) What the pack holds.
    splash::ExportResult r = splash::exportSplashpack(base, project, project / "base.splashpack");
    for (const std::string& e : r.errors) std::fprintf(stderr, "hieractive export: %s\n", e.c_str());
    CHECK(r.ok());
    CHECK(r.stats.gameObjects == 3);  // Ground, OnSibling, Sleeper
    const std::string b = readAll(project / "base.splashpack");
    CHECK(b.find("OnSibling") != std::string::npos && b.find("Sleeper") != std::string::npos);
    CHECK(b.find("HiddenKid") == std::string::npos);  // child of an off parent
    CHECK(b.find("OffParent") == std::string::npos);
    CHECK(b.find("SelfOff") == std::string::npos);
    // An off object's components are not checked: a mesh file that does not
    // exist is never loaded, so it is no error.
    {
        splash::Scene broken = base;
        broken.objects[3].mesh->mesh = "meshes/missing.mesh";              // SelfOff
        broken.objects[2].children[0].mesh->mesh = "meshes/missing.mesh";  // HiddenKid
        CHECK(splash::exportSplashpack(broken, project, project / "broken.splashpack").ok());
    }

    // (iv) Lights on an off object or under an off parent change nothing.
    auto lamp = [](const char* name, splash::LightKind kind, bool runtime) {
        splash::Object o = named(name);
        o.transform.position = {0, 1, 0};
        splash::LightComponent l;
        l.kind = kind;
        l.color = {1, 0.2f, 0.2f};
        l.intensity = 2;
        l.runtime = runtime;
        o.light = l;
        return o;
    };
    splash::Scene lit = base;
    splash::Object offLamp = lamp("OffLamp", splash::LightKind::Point, false);
    offLamp.active = false;
    lit.objects.push_back(offLamp);
    splash::Object offSun = lamp("OffSun", splash::LightKind::Directional, false);
    offSun.active = false;
    lit.objects.push_back(offSun);
    splash::Object offRuntime = lamp("OffRuntime", splash::LightKind::Point, true);
    offRuntime.active = false;
    lit.objects.push_back(offRuntime);
    lit.objects[2].children.push_back(lamp("KidLamp", splash::LightKind::Point, false));       // under OffParent
    lit.objects[2].children.push_back(lamp("KidSun", splash::LightKind::Directional, false));  // under OffParent
    splash::ExportResult rl = splash::exportSplashpack(lit, project, project / "lit.splashpack");
    CHECK(rl.ok());
    CHECK(readAll(project / "lit.splashpack") == b);
    {
        const std::vector<splash::FlatObject> fb = splash::flatten(base), fl = splash::flatten(lit);
        CHECK(splash::exportVertexColors(fl, fl[0], quad, lit.settings.ambient) ==
              splash::exportVertexColors(fb, fb[0], quad, base.settings.ambient));
    }
    // The same lamp switched on does change the pack: the comparison can fail.
    splash::Scene onLit = base;
    onLit.objects.push_back(lamp("OnLamp", splash::LightKind::Point, false));
    CHECK(splash::exportSplashpack(onLit, project, project / "onlit.splashpack").ok());
    CHECK(readAll(project / "onlit.splashpack") != b);

    // (v) A cutscene track naming an off object says why it is missing.
    auto withTrack = [&](const char* target) {
        splash::Scene s = base;
        splash::Cutscene cs;
        cs.name = "intro";
        splash::CutsceneTrack t;
        t.type = splash::TrackType::ObjectPosition;
        t.target = target;
        t.keyframes.push_back(splash::Keyframe{});
        cs.tracks.push_back(t);
        s.cutscenes.push_back(cs);
        return splash::exportSplashpack(s, project, project / "cs.splashpack");
    };
    auto hasError = [](const splash::ExportResult& res, const std::string& text) {
        return std::any_of(res.errors.begin(), res.errors.end(),
                           [&](const std::string& e) { return e.find(text) != std::string::npos; });
    };
    const splash::ExportResult cOff = withTrack("SelfOff");
    CHECK(!cOff.ok() && hasError(cOff, "'SelfOff' is switched off (or under an off parent), so it is not exported"));
    const splash::ExportResult cKid = withTrack("HiddenKid");
    CHECK(!cKid.ok() && hasError(cKid, "'HiddenKid' is switched off (or under an off parent), so it is not exported"));
    const splash::ExportResult cNone = withTrack("Nobody");
    CHECK(!cNone.ok() && hasError(cNone, "no exported object named 'Nobody'"));
    CHECK(withTrack("Sleeper").ok());
}

// What the room block cannot carry is an export error, never a clamp.
// The BVH boxes the viewport draws (ExportStats::bvhBoxes): one per node,
// breadth first. buildBvh gives an inner node exactly two children, so in
// breadth-first order the k-th inner node's children are nodes 2k+1 and 2k+2.
void testBvhBoxes() {
    using namespace roomtest;
    const fs::path src = SPLASHEDIT_SOURCE_DIR;
    const fs::path project = src / "examples" / "courtyard";
    const splash::Scene scene = splash::loadScene(project / "courtyard.scene");
    const fs::path dir = g_outDir / "bvh";
    fs::remove_all(dir);
    fs::create_directories(dir);
    splash::ExportOptions dry;
    dry.dryRun = true;
    const splash::ExportResult d = splash::exportSplashpack(scene, project, dir / "scene.splashpack", dry);
    const splash::ExportResult r = splash::exportSplashpack(scene, project, dir / "scene.splashpack");
    CHECK(d.ok() && r.ok());
    if (!d.ok() || !r.ok()) return;
    const std::string b = readAll(dir / "scene.splashpack");
    const auto& boxes = r.stats.bvhBoxes;
    // The header's bvhNodeCount, and the dry run (the editor's live export) agrees.
    CHECK(boxes.size() == rd16(b, 32));
    CHECK(boxes.size() > 3);
    CHECK(d.stats.bvhBoxes.size() == boxes.size() && d.stats.bvhDepth == r.stats.bvhDepth);
    if (boxes.empty()) return;
    CHECK(boxes[0].depth == 0);
    int deepest = 0, leaves = 0, inner = 0;
    long leafTris = 0;
    const float eps = 1e-3f;
    auto inside = [eps](const splash::ExportStats::BvhBox& in, const splash::ExportStats::BvhBox& out) {
        return in.lo.x >= out.lo.x - eps && in.lo.y >= out.lo.y - eps && in.lo.z >= out.lo.z - eps &&
               in.hi.x <= out.hi.x + eps && in.hi.y <= out.hi.y + eps && in.hi.z <= out.hi.z + eps;
    };
    for (size_t i = 0; i < boxes.size(); i++) {
        const auto& n = boxes[i];
        deepest = std::max(deepest, n.depth);
        CHECK(n.lo.x <= n.hi.x && n.lo.y <= n.hi.y && n.lo.z <= n.hi.z);
        if (n.leaf) {
            leaves++;
            leafTris += n.tris;
            CHECK(n.tris > 0);
            continue;
        }
        CHECK(n.tris == 0);
        const size_t c0 = 2 * size_t(inner) + 1, c1 = c0 + 1;
        inner++;
        CHECK(c1 < boxes.size());
        if (c1 >= boxes.size()) continue;
        for (size_t c : {c0, c1}) {
            CHECK(boxes[c].depth == n.depth + 1);
            CHECK(inside(boxes[c], n));
        }
    }
    CHECK(r.stats.bvhDepth == deepest);
    CHECK(deepest > 0);
    CHECK(leaves == inner + 1);
    CHECK(leafTris == long(r.stats.bvhTriangleRefs));
    CHECK(rd16(b, 34) == r.stats.bvhTriangleRefs);
    // The root holds every triangle of the scene.
    CHECK(r.stats.bvhTriangleRefs == uint32_t(r.stats.triangles));

    // No geometry: no boxes, depth 0.
    splash::Scene empty;
    empty.settings = scene.settings;
    const splash::ExportResult e = splash::exportSplashpack(empty, project, dir / "empty.splashpack", dry);
    CHECK(e.stats.bvhBoxes.empty() && e.stats.bvhDepth == 0);
}

TEST(World, testWorldStreamPlan) { testWorldStreamPlan(); }
TEST(World, testWorldStreamExport) { testWorldStreamExport(); }
TEST(World, testStreamFarPopIn) { testStreamFarPopIn(); }
TEST(World, testTriangleBudget) { testTriangleBudget(); }
TEST(World, testNavBigWorld) { testNavBigWorld(); }
TEST(World, testNavRoomsFromBoxes) { testNavRoomsFromBoxes(); }
TEST(World, testRoomsExport) { testRoomsExport(); }
TEST(World, testActiveInHierarchyExport) { testActiveInHierarchyExport(); }
TEST(World, testBvhBoxes) { testBvhBoxes(); }
