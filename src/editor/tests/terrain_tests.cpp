#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

// A terrain object for the tests: `res` cells over size x size m, heights from `h(x, z)` (local metres).
static splash::Object terrainObject(const char* name, int res, float size, float (*h)(float, float), int layers = 2) {
    splash::Object o;
    o.name = name;
    splash::TerrainComponent& t = o.terrain.emplace();
    t.data = std::string("terrain/") + name + ".terrain";
    t.sizeX = t.sizeZ = size;
    splash::initTerrain(t, res);
    for (int z = 0; z <= res; z++)
        for (int x = 0; x <= res; x++)
            t.heights[size_t(z) * size_t(res + 1) + size_t(x)] =
                h(-size / 2 + size * float(x) / float(res), -size / 2 + size * float(z) / float(res));
    o.mesh.emplace().materials.resize(size_t(layers));
    o.collider.emplace().kind = splash::ColliderKind::Static;
    return o;
}

void testTerrain() {
    namespace fs = std::filesystem;
    auto flat = [](float, float) { return 0.f; };
    auto slope = [](float x, float) { return 0.5f * x; };
    auto hills = [](float x, float z) {
        return 2.5f * std::sin(x * 0.25f) * std::cos(z * 0.2f) + 1.5f * std::sin(x * 0.1f + z * 0.15f);
    };
    auto near = [](float a, float b, float e = 1e-4f) { return std::fabs(a - b) <= e; };

    // Mesh from the grid: (N+1)^2 vertices, 2 N^2 triangles, a submesh per layer kept even when empty.
    {
        splash::Object o = terrainObject("T", 4, 8, flat);
        splash::Mesh m = splash::buildTerrainMesh(*o.terrain, 2);
        CHECK(m.positions.size() == 25 && m.normals.size() == 25 && m.uv.size() == 25);
        CHECK(m.submeshes.size() == 2 && m.submeshes[0].size() == 4 * 4 * 6 && m.submeshes[1].empty());
        CHECK(near(m.positions[0].x, -4) && near(m.positions[24].x, 4) && near(m.positions[24].z, 4));
        CHECK(near(m.normals[12].y, 1));
        CHECK(near(m.uv[4].x, 1) && near(m.uv[2].x, 0.5f));  // tileCells 4: one repeat over 4 cells
        o.terrain->cellLayers[5] = 1;
        m = splash::buildTerrainMesh(*o.terrain, 2);
        CHECK(m.submeshes[0].size() == 15 * 6 && m.submeshes[1].size() == 6);
        // A layer past the materials falls to the last one.
        o.terrain->cellLayers[6] = 3;
        CHECK(splash::buildTerrainMesh(*o.terrain, 2).submeshes[1].size() == 12);
        // Every triangle faces up (clockwise from above, Unity's front face).
        for (const auto& sm : m.submeshes)
            for (size_t i = 0; i + 2 < sm.size(); i += 3) {
                const splash::Vec3 a = m.positions[size_t(sm[i])], b = m.positions[size_t(sm[i + 1])],
                                   c = m.positions[size_t(sm[i + 2])];
                CHECK(splash::cross(b - a, c - a).y > 0);
            }
    }
    // Normals on a 0.5 slope along X: (-0.5, 1, 0) normalised.
    {
        splash::Object o = terrainObject("S", 4, 8, slope);
        splash::Mesh m = splash::buildTerrainMesh(*o.terrain, 1);
        const splash::Vec3 want = splash::normalized({-0.5f, 1, 0});
        CHECK(near(m.normals[12].x, want.x) && near(m.normals[12].y, want.y) && near(m.normals[12].z, 0));
        CHECK(near(m.normals[0].x, want.x));  // one-sided at the edge, same on a plane
        CHECK(near(splash::terrainHeightAt(*o.terrain, 1.5f, 0.3f), 0.75f));
    }
    // Each cell splits along its flatter diagonal.
    {
        splash::Object o = terrainObject("D", 1, 1, flat, 1);
        o.terrain->heights = {0, 0, 0, 1};  // a b c d: a-d differs by 1, b-c by 0 -> split b-c
        splash::Mesh m = splash::buildTerrainMesh(*o.terrain, 1);
        CHECK((m.submeshes[0] == std::vector<int>{0, 2, 1, 1, 2, 3}));
        o.terrain->heights = {1, 0, 0, 1};  // b-c differs by 0, a-d by 0, tie at (0,0): split a-d
        CHECK((splash::buildTerrainMesh(*o.terrain, 1).submeshes[0] == std::vector<int>{0, 2, 3, 0, 3, 1}));
        o.terrain->heights = {0, 1, 0, 0};  // b-c differs by 1: split a-d
        CHECK((splash::buildTerrainMesh(*o.terrain, 1).submeshes[0] == std::vector<int>{0, 2, 3, 0, 3, 1}));
    }
    // The data file round-trips; other files are refused.
    {
        const fs::path dir = g_outDir / "terrain-file";
        fs::remove_all(dir);
        splash::Object o = terrainObject("F", 3, 6, hills);
        o.terrain->cellLayers[4] = 2;
        splash::saveTerrainData(*o.terrain, dir / "a" / "f.terrain");
        CHECK(fs::file_size(dir / "a" / "f.terrain") == 12 + 16 * 4 + 9);
        splash::TerrainComponent back;
        splash::loadTerrainData(back, dir / "a" / "f.terrain");
        CHECK(back.resolution == 3 && back.heights == o.terrain->heights && back.cellLayers == o.terrain->cellLayers);
        { std::ofstream(dir / "bad.terrain") << "not a terrain"; }
        bool threw = false;
        try {
            splash::loadTerrainData(back, dir / "bad.terrain");
        } catch (const std::exception&) {
            threw = true;
        }
        CHECK(threw && back.resolution == 3);
        // The scene keeps the settings, not the grid; loadTerrains fills it from the file.
        splash::Scene sc;
        sc.objects.push_back(o);
        sc.objects[0].terrain->data = "a/f.terrain";
        sc.objects[0].terrain->tileCells = 3;
        splash::saveScene(sc, dir / "t.scene");
        splash::Scene re = splash::loadScene(dir / "t.scene");
        CHECK(re.objects[0].terrain && re.objects[0].terrain->tileCells == 3 && re.objects[0].terrain->sizeX == 6 &&
              !splash::terrainLoaded(*re.objects[0].terrain));
        CHECK(splash::loadTerrains(re, dir).empty() && re.objects[0].terrain->heights == o.terrain->heights);
        re.objects[0].terrain->data = "missing.terrain";
        re.objects[0].terrain->resolution = 0;
        CHECK(splash::loadTerrains(re, dir).size() == 1);
    }
    // Resampling: a plane stays the plane; layers go to the nearest cell centre.
    {
        splash::Object o = terrainObject("R", 4, 8, slope);
        for (int z = 0; z < 4; z++)
            for (int x = 2; x < 4; x++) o.terrain->cellLayers[size_t(z * 4 + x)] = 1;
        splash::resampleTerrain(*o.terrain, 8);
        CHECK(o.terrain->resolution == 8 && o.terrain->heights.size() == 81 && o.terrain->cellLayers.size() == 64);
        bool plane = true;
        for (int x = 0; x <= 8; x++)
            plane = plane && near(o.terrain->heights[size_t(5 * 9 + x)], 0.5f * (-4 + float(x)));
        CHECK(plane);
        CHECK(o.terrain->cellLayers[0] == 0 && o.terrain->cellLayers[3] == 0 && o.terrain->cellLayers[4] == 1 &&
              o.terrain->cellLayers[63] == 1);
        splash::resampleTerrain(*o.terrain, 1000);
        CHECK(o.terrain->resolution == splash::kTerrainMaxResolution);
    }
    // Brushes, on a 10 x 10 m grid of 1 m cells.
    {
        using splash::TerrainTool;
        splash::Object o = terrainObject("B", 10, 10, flat);
        splash::TerrainComponent& t = *o.terrain;
        auto at = [&](int x, int z) { return t.heights[size_t(z) * 11 + size_t(x)]; };
        splash::TerrainBrush b;
        b.radius = 2;
        b.falloff = 0;
        b.strength = 1;
        b.tool = TerrainTool::Raise;
        CHECK(splash::applyTerrainBrush(t, 0, 0, b, 0.5f));
        CHECK(near(at(5, 5), 0.5f) && near(at(6, 5), 0.5f) && near(at(6, 6), 0.5f) && near(at(7, 5), 0) &&
              near(at(0, 0), 0));
        b.tool = TerrainTool::Lower;
        splash::applyTerrainBrush(t, 0, 0, b, 0.25f);
        CHECK(near(at(5, 5), 0.25f) && near(at(7, 5), 0));
        // Falloff: full strength inside radius*(1-falloff), less towards the edge.
        b.falloff = 1;
        CHECK(near(splash::terrainBrushWeight(b, 0), 1) && splash::terrainBrushWeight(b, 1) < 1 &&
              splash::terrainBrushWeight(b, 1) > 0 && splash::terrainBrushWeight(b, 2) == 0);
        b.falloff = 0;
        b.tool = TerrainTool::Flatten;
        b.target = 0;
        b.strength = 2;
        splash::applyTerrainBrush(t, 0, 0, b, 0.5f);  // k = 1: all the way
        CHECK(near(at(5, 5), 0) && near(at(6, 6), 0));
        t.heights[5 * 11 + 5] = 5;
        b.tool = TerrainTool::Smooth;
        b.radius = 0.5f;  // the centre vertex only
        splash::applyTerrainBrush(t, 0, 0, b, 0.5f);
        CHECK(near(at(5, 5), 1));  // (5 + 4 * 0) / 5
        b.tool = TerrainTool::Paint;
        b.layer = 1;
        b.radius = 1.6f;
        CHECK(splash::applyTerrainBrush(t, 0, 0, b, 0.1f));
        int painted = 0;
        for (uint8_t l : t.cellLayers) painted += l;
        CHECK(painted == 12);  // cell centres within 1.6 m of the middle: 4 at 0.71 m, 8 at 1.58 m
        CHECK(!splash::applyTerrainBrush(t, 0, 0, b, 0.1f));  // nothing left to change
    }
    // Ray against the height field, and through an object's transform.
    {
        splash::Object o = terrainObject("H", 16, 16, hills);
        std::optional<splash::Vec3> hit = splash::terrainRayHit(*o.terrain, {1.3f, 20, -2.1f}, {0, -1, 0});
        CHECK(hit && near(hit->y, splash::terrainHeightAt(*o.terrain, 1.3f, -2.1f), 1e-3f));
        CHECK(!splash::terrainRayHit(*o.terrain, {30, 20, 0}, {0, -1, 0}));
        CHECK(!splash::terrainRayHit(*o.terrain, {0, 20, 0}, {0, 1, 0}));
        hit = splash::terrainRayHit(*o.terrain, {-20, 10, 0.5f}, {1, -0.4f, 0});
        CHECK(hit && near(hit->y, splash::terrainHeightAt(*o.terrain, hit->x, hit->z), 1e-3f));
        editor::Document doc;
        splash::Scene sc;
        sc.objects.push_back(o);
        sc.objects[0].transform.position = {100, 5, 0};
        doc.reset(sc);
        std::optional<splash::Vec3> w = editor::terrainHit(doc, {0}, {101.3f, 30, -2.1f}, {0, -1, 0});
        CHECK(w && near(w->y, 5 + splash::terrainHeightAt(*o.terrain, 1.3f, -2.1f), 1e-3f));
    }
    // A stroke is one undo step; Flatten holds the height where it started.
    {
        editor::Document doc;
        splash::Scene sc;
        sc.objects.push_back(terrainObject("U", 10, 10, slope));
        doc.reset(sc);
        const std::vector<float> before = doc.scene().objects[0].terrain->heights;
        editor::TerrainStroke st;
        splash::TerrainBrush b;
        b.tool = splash::TerrainTool::Flatten;
        b.radius = 3;
        b.falloff = 0;
        b.strength = 10;
        editor::beginTerrainStroke(st, doc, {0}, b, {2, 1, 0});  // ground at x=2 is 1 m
        CHECK(near(st.brush.target, 1));
        CHECK(editor::stepTerrainStroke(st, doc, {2, 1, 0}, 0.05f));
        CHECK(editor::stepTerrainStroke(st, doc, {0, 0, 0}, 0.05f));  // moved: still flattens to 1
        CHECK(editor::stepTerrainStroke(st, doc, {-1, -0.5f, 0}, 0.1f));
        editor::endTerrainStroke(st, doc);
        CHECK(doc.historySize() == 1 && st.steps == 3);
        CHECK(near(doc.scene().objects[0].terrain->heights[5 * 11 + 5], 1,
                   0.01f));  // the centre was 0, now at the target
        // A second stroke is a second step.
        b.tool = splash::TerrainTool::Raise;
        editor::beginTerrainStroke(st, doc, {0}, b, {0, 1, 0});
        CHECK(editor::stepTerrainStroke(st, doc, {0, 1, 0}, 0.1f));
        editor::endTerrainStroke(st, doc);
        CHECK(doc.historySize() == 2);
        CHECK(doc.undo() && doc.undo());
        CHECK(doc.scene().objects[0].terrain->heights == before);
        // Resolution: one step, undone exactly.
        // A grid the console draws takes multiples of 16, a mesh any count to 64.
        CHECK(editor::setTerrainResolution(doc, {0}, 28));
        CHECK(doc.scene().objects[0].terrain->resolution == 32 && doc.historySize() == 1);
        CHECK(!editor::setTerrainResolution(doc, {0}, 35));
        CHECK(editor::setTerrainResolution(doc, {0}, 1000) && doc.scene().objects[0].terrain->resolution == 256);
        CHECK(editor::setTerrainResolution(doc, {0}, 2) && doc.scene().objects[0].terrain->resolution == 16);
        CHECK(doc.edit({0}, [](splash::Object& ob) { ob.terrain->asMesh = true; }));
        CHECK(editor::setTerrainResolution(doc, {0}, 21) && doc.scene().objects[0].terrain->resolution == 21);
        CHECK(editor::setTerrainResolution(doc, {0}, 100) && doc.scene().objects[0].terrain->resolution == 64);
        for (int i = 0; i < 5; i++) CHECK(doc.undo());
        {
            splash::TerrainComponent t;
            const int want[][2] = {{1, 1}, {2, 2}, {3, 4}, {5, 4}, {6, 8}, {11, 8}, {12, 16}, {200, 16}};
            for (const auto& w : want) CHECK(editor::terrainTileCells(t, w[0]) == w[1]);
            t.asMesh = true;
            CHECK(editor::terrainTileCells(t, 3) == 3 && editor::terrainTileCells(t, 300) == 256);
        }
        CHECK(doc.undo() && doc.scene().objects[0].terrain->heights == before);
        CHECK(editor::terrainGridLine(21996, 800) == "21 KB of RAM, and about 1600 triangles a frame at most" &&
              editor::terrainGridLine(-1, 0).empty());
        CHECK(editor::terrainInfoLine(2048, 4) == "2048 triangles, 4 regions when streamed");
    }
    // Add component: a flat grid, its layers in a mesh, a static collider.
    {
        splash::Object o;
        o.name = "My Ground";
        CHECK(editor::addComponent(o, editor::ComponentKind::Terrain));
        CHECK(o.terrain && o.terrain->data == "terrain/My_Ground.terrain" && o.terrain->resolution == 32);
        CHECK(o.mesh && o.mesh->materials.size() == 1 && o.collider &&
              o.collider->kind == splash::ColliderKind::Static);
        splash::Object m;
        m.mesh.emplace().mesh = "meshes/a.mesh";
        CHECK(!editor::cannotAdd(m, editor::ComponentKind::Terrain).empty());
        CHECK(editor::removeComponent(o, editor::ComponentKind::Mesh) && !o.terrain);
    }
    // Duplicate and paste give the copy its own file, written at once; cut then paste keeps it.
    {
        const fs::path proj = g_outDir / "terrain-copies";
        fs::remove_all(proj);
        fs::create_directories(proj);
        editor::Document doc;
        splash::Scene sc;
        sc.objects.push_back(terrainObject("G", 4, 8, hills));
        doc.reset(sc, proj, "game");
        CHECK(doc.save() == std::nullopt && fs::exists(proj / "terrain/G.terrain"));
        // An in-memory edit not saved yet travels with the copy.
        CHECK(doc.edit({0}, [](splash::Object& ob) { ob.terrain->heights[0] = 9; }));
        std::optional<editor::ObjectPath> dup = doc.duplicateObject({0});
        CHECK(dup && doc.object(*dup)->terrain->data == "terrain/G_2.terrain");
        CHECK(fs::exists(proj / "terrain/G_2.terrain") && doc.object(*dup)->terrain->heights[0] == 9);
        splash::TerrainComponent onDisk;
        splash::loadTerrainData(onDisk, proj / "terrain/G_2.terrain");
        CHECK(onDisk.heights == doc.object(*dup)->terrain->heights);
        const size_t steps = doc.historySize();
        CHECK(doc.undo() && doc.scene().objects.size() == 1 &&
              fs::exists(proj / "terrain/G_2.terrain"));  // left unreferenced
        CHECK(doc.historySize() == steps);
        std::optional<editor::ObjectPath> pasted = doc.pasteObjects(doc.copyObject({0}), editor::ObjectPath{0});
        CHECK(pasted && doc.object(*pasted)->terrain->data == "terrain/G_3.terrain");  // _2 is taken on disk
        CHECK(doc.object(*pasted)->terrain->heights == doc.object({0})->terrain->heights);
        const std::string cut = doc.cutObject(*pasted);
        std::optional<editor::ObjectPath> back = doc.pasteObjects(cut, editor::ObjectPath{0});
        CHECK(back && doc.object(*back)->terrain->data == "terrain/G_3.terrain");
    }
    // Export as a mesh: an ordinary static mesh, walked on by the nav bake (regions whose
    // planes follow the hills) and cut by world streaming.
    {
        const fs::path dir = g_outDir / "terrain-export";
        fs::remove_all(dir);
        splash::Scene sc;
        sc.objects.push_back(terrainObject("Ground", 16, 40, hills));
        sc.objects[0].terrain->asMesh = true;
        splash::Object pl;
        pl.name = "Player";
        pl.player.emplace();
        pl.transform.position = {0, splash::terrainHeightAt(*sc.objects[0].terrain, 0, 0), 0};
        sc.objects.push_back(pl);
        sc.settings.streamWorld = true;
        sc.settings.gteScaling = 10;  // 40 m = 16384 units: several regions
        splash::ExportOptions dry;
        dry.dryRun = true;
        splash::ExportResult r = splash::exportSplashpack(sc, dir, dir / "t.splashpack", dry);
        CHECK(r.ok());
        CHECK(r.stats.triangles == 2 * 16 * 16 && r.stats.terrains.empty());
        for (const auto& info : r.stats.navInfo) CHECK(!info.terrain);
        CHECK(r.stats.navRegions > 1 && r.stats.streamRegions > 1 && r.stats.streamedObjects >= 1);
        // The regions' corners against the ground: unsplit, this terrain's 8
        // regions sat 3.26 m off at worst, 0.93 m on average; cut, 64 regions
        // at 1.12 m and 0.33 m.
        float worst = 0, sum = 0;
        int n = 0;
        for (const auto& poly : r.stats.navOutlines)
            for (const splash::Vec3& v : poly) {
                const float d = std::fabs(v.y - splash::terrainHeightAt(*sc.objects[0].terrain, v.x, v.z));
                worst = std::max(worst, d), sum += d, n++;
            }
        CHECK(worst < 2.0f && sum / float(std::max(n, 1)) < 0.5f);
        // Without its mesh component the terrain has no layers: an error.
        sc.objects[0].mesh.reset();
        CHECK(!splash::exportSplashpack(sc, dir, dir / "t.splashpack", dry).ok());
    }
}

// The terrain table (psxsplash src/mesh/terrain.hh): the grid as the console draws it.
void testTerrainGrid() {
    using roomtest::rd16;
    using roomtest::rd32;
    auto hills = [](float x, float z) {
        return 2.5f * std::sin(x * 0.25f) * std::cos(z * 0.2f) + 0.3f * std::sin(x * 1.3f);
    };
    const fs::path dir = g_outDir / "terrain-grid";
    fs::remove_all(dir);
    fs::create_directories(dir);
    splash::Scene sc;
    sc.settings.gteScaling = 100;
    sc.settings.ambient = {0.5f, 0.4f, 0.3f};
    sc.objects.reserve(3);  // t below stays where it is
    sc.objects.push_back(terrainObject("Ground", 32, 48, hills));
    splash::TerrainComponent& t = *sc.objects[0].terrain;
    sc.objects[0].transform.position = {3, 1, -2};
    sc.objects[0].mesh->materials[1].color = {0.5f, 1, 0.25f, 1};
    for (int z = 0; z < 32; z++)
        for (int x = 0; x < 32; x++) t.cellLayers[size_t(z * 32 + x)] = (x / 5 + z / 3) & 1;
    splash::Object pl;
    pl.name = "Player";
    pl.player.emplace();
    pl.transform.position = {3, 1 + splash::terrainHeightAt(t, 0, 0), -2};
    sc.objects.push_back(pl);
    auto pack = [&](const char* name) {
        splash::ExportResult r = splash::exportSplashpack(sc, dir, dir / name);
        CHECK(r.ok());
        std::ifstream f(dir / name, std::ios::binary);
        return std::make_pair(r, std::string(std::istreambuf_iterator<char>(f), {}));
    };
    {
        const auto [r, b] = pack("a.splashpack");
        CHECK(r.stats.triangles == 0 && r.stats.terrains.size() == 1);
        if (r.stats.terrains.size() != 1) return;
        const splash::ExportStats::TerrainInfo& info = r.stats.terrains[0];
        CHECK(info.name == "Ground" && info.cells == 32 && info.quads == 992 && info.object == 0 &&
              r.stats.trianglesInView == 1984);
        CHECK(rd16(b, 2) == 36);
        {
            // The frame debugger's tag map reads the v36 header too.
            gpudump::TagScene tags;
            std::string err;
            CHECK(gpudump::parseTagScene(std::vector<uint8_t>(b.begin(), b.end()), tags, &err) && err.empty());
            CHECK(tags.objects.size() == rd16(b, 6) && !tags.objects.empty() && tags.objects[0].name == "Ground");
        }
        const size_t table = rd32(b, 180), rec = table + 4;
        CHECK(table && table % 4 == 0 && rd16(b, table) == 1);
        CHECK(uint8_t(b[rec + 2]) == 2 && uint8_t(b[rec + 3]) == 2);  // chunks
        // 48 m at 40.96 units a metre, centred: the corner at -983 and cells of 61.44.
        CHECK(std::abs(int32_t(rd32(b, rec + 4)) + 983) <= 1 &&
              std::abs(int32_t(rd32(b, rec + 12)) - int32_t(61.44 * 65536)) <= 1);
        CHECK(b[rec + 24] == 8 && b[rec + 25] == 2 && b[rec + 26] == 2 && b[rec + 27] == 12 &&
              rd16(b, rec + 28) == 800);  // 32 cells: the largest patches have quads of 8
        const size_t chunks = rd32(b, rec + 32), layers = rd32(b, rec + 36);
        CHECK(info.bytes == 40 + 2 * (40 + 1024) + 4 * (4 + 1044) && chunks % 4 == 0 && layers % 4 == 0);
        int wrongHeight = 0, wrongLayer = 0, wrongColour = 0;
        for (int cz = 0; cz < 2; cz++)
            for (int cx = 0; cx < 2; cx++) {
                const size_t c = rd32(b, chunks + size_t(cz * 2 + cx) * 4);
                CHECK(c % 4 == 0 && c + 1044 <= b.size());
                int lo = 32767, hi = -32768;
                for (int z = 0; z < 17; z++)
                    for (int x = 0; x < 17; x++) {
                        const int y = int16_t(rd16(b, c + 4 + size_t(z * 17 + x) * 2));
                        lo = std::min(lo, y), hi = std::max(hi, y);
                        const float m = t.heights[size_t((cz * 16 + z) * 33 + cx * 16 + x)];
                        wrongHeight += std::fabs(float(y) + m * 40.96f) > 0.51f;
                        // Its colour, the second layer's tinted (untextured layers carry their tint).
                        const size_t i = uint8_t(b[c + 4 + 578 + size_t(z * 17 + x)]);
                        const uint32_t c0 = rd32(b, rd32(b, layers + 4) + i * 4),
                                       c1 = rd32(b, rd32(b, layers + 44) + i * 4);
                        wrongColour += std::abs(int(c0 & 255) - int(2 * (c1 & 255))) > 1 ||
                                       ((c0 ^ c1) >> 8 & 255) != 0 || (c0 & 255) == 0;
                    }
                CHECK(int16_t(rd16(b, c)) == lo && int16_t(rd16(b, c + 2)) == hi);
                for (int z = 0; z < 16; z++)
                    for (int x = 0; x < 16; x++) {
                        const uint8_t n = uint8_t(b[c + 4 + 578 + 289 + size_t(z * 16 + x) / 2]);
                        wrongLayer +=
                            ((x & 1 ? n >> 4 : n & 15) != t.cellLayers[size_t((cz * 16 + z) * 32 + cx * 16 + x)]);
                    }
            }
        if (wrongHeight + wrongLayer + wrongColour)
            std::printf("terrain grid: %d heights, %d layers, %d colours wrong\n", wrongHeight, wrongLayer,
                        wrongColour);
        CHECK(wrongHeight == 0 && wrongLayer == 0 && wrongColour == 0);
        // All of the ground is walked on at the grid's height.
        CHECK(r.stats.navInfo.size() > 1);
        for (const auto& n : r.stats.navInfo) CHECK(n.terrain);
    }
    // A slab just over the ground is walked on, not the ground under it; a roof
    // the player fits under changes nothing.
    {
        sc.settings.gteScaling = 100;
        splash::Object slab;
        slab.name = "Slab";
        splash::Mesh m;
        m.positions = {{-4, 0, -4}, {4, 0, -4}, {4, 0, 4}, {-4, 0, 4}};
        m.normals.assign(4, {0, 1, 0});
        m.uv.assign(4, {0, 0});
        m.submeshes = {{0, 2, 1, 0, 3, 2}};
        splash::saveMesh(m, dir / "slab.mesh");
        slab.mesh.emplace().mesh = "slab.mesh";
        slab.mesh->materials.resize(1);
        slab.collider.emplace().kind = splash::ColliderKind::Static;
        for (float& h : t.heights) h = 0;
        slab.transform.position = {3, 1.2f, -2};
        sc.objects.push_back(slab);
        auto slabRegions = [&](float y) {
            sc.objects.back().transform.position.y = y;
            const auto [r, b] = pack("b.splashpack");
            int grid = 0, plane = 0, high = 0;
            for (const auto& n : r.stats.navInfo) {
                n.terrain ? grid++ : plane++;
                if (n.floorY <= y - 0.1f) continue;
                high++;
                CHECK(!n.terrain);
            }
            return std::array<int, 3>{grid, plane, high};
        };
        const std::array<int, 3> low = slabRegions(1.2f), roof = slabRegions(1 + 6.f);
        CHECK(low[0] > 0 && low[1] > 0 && low[2] > 0);
        CHECK(roof[0] > 0 && roof[1] == roof[2] && roof[2] > 0);
        sc.objects.pop_back();
    }
    // What a grid cannot do goes out as a mesh, with a warning saying why.
    {
        sc.objects.pop_back();  // no player, no nav bake
        auto meshed = [&](const char* why) {
            splash::ExportOptions dry;
            dry.dryRun = true;
            const splash::ExportResult r = splash::exportSplashpack(sc, dir, dir / "c.splashpack", dry);
            CHECK(r.ok() && r.stats.terrains.empty() && r.stats.triangles == 2048);
            return std::any_of(r.warnings.begin(), r.warnings.end(), [&](const std::string& w) {
                return w.rfind("Ground: exported as a mesh", 0) == 0 && w.find(why) != std::string::npos;
            });
        };
        t.tileCells = 5;
        CHECK(meshed("repeat every 5 cells"));
        t.tileCells = 4;
        sc.objects[0].transform.rotation = {0, 0.38268343f, 0, 0.92387953f};
        CHECK(meshed("rotated"));
        sc.objects[0].transform.rotation = {0, 0, 0, 1};
        sc.objects[0].mesh->materials[0].blend = splash::Blend::Add;
        CHECK(meshed("semi-transparent"));
        sc.objects[0].mesh->materials[0].blend = splash::Blend::Opaque;
        const auto size = [&](float x, float z) { t.sizeX = x, t.sizeZ = z; };
        size(800, 800);
        CHECK(meshed("770 m is the most"));
        size(300, 18);
        CHECK(meshed("over 16 times"));
        size(0.6f, 0.6f);
        CHECK(meshed("smaller than"));
        size(48, 48);
        t.heights[40] = 900;
        {
            splash::ExportOptions dry;
            dry.dryRun = true;
            const splash::ExportResult r = splash::exportSplashpack(sc, dir, dir / "c.splashpack", dry);
            CHECK(r.stats.terrains.size() == 1 &&
                  std::any_of(r.warnings.begin(), r.warnings.end(), [](const std::string& w) {
                      return w.find("goes 900 m") != std::string::npos &&
                             w.find("cut off flat at 800 m") != std::string::npos;
                  }));
        }
        t.heights[40] = 0;
        {
            splash::Scene five;
            for (int i = 0; i < 5; i++)
                five.objects.push_back(
                    terrainObject(("G" + std::to_string(i)).c_str(), 16, 16, [](float, float) { return 0.f; }));
            splash::ExportOptions dry;
            dry.dryRun = true;
            const splash::ExportResult r = splash::exportSplashpack(five, dir, dir / "d.splashpack", dry);
            CHECK(r.ok() && r.stats.terrains.size() == 4 && r.stats.triangles == 512);
            CHECK(r.stats.terrainMeshes.size() == 1 && r.stats.terrainMeshes[0].object == 4 &&
                  r.stats.terrainMeshes[0].why.find("4 terrains before it") != std::string::npos);
        }
        // Past 64 cells a side there is no mesh to fall back to.
        splash::resampleTerrain(t, 96);
        splash::ExportOptions dry;
        dry.dryRun = true;
        CHECK(splash::exportSplashpack(sc, dir, dir / "c.splashpack", dry).ok());
        t.asMesh = true;
        const splash::ExportResult r = splash::exportSplashpack(sc, dir, dir / "c.splashpack", dry);
        CHECK(!r.ok() && r.errors[0].find("96 cells a side is too many for a mesh") != std::string::npos);
    }
}

TEST(Terrain, testTerrain) { testTerrain(); }
TEST(Terrain, testTerrainGrid) { testTerrainGrid(); }
