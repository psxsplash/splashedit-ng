#include <iterator>

#include "compactmesh.hh"
#include "editor/asset_browser.hh"
#include "editor/lod_edit.hh"
#include "lod.hh"
#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

namespace {

// n x n quads of 1 m facing -z, corners shared, the texture once over all of them.
splash::Mesh wall(int n) {
    splash::Mesh m;
    for (int y = 0; y <= n; y++)
        for (int x = 0; x <= n; x++) {
            m.positions.push_back({float(x), float(y), 0});
            m.normals.push_back({0, 0, -1});
            m.uv.push_back({float(x) / float(n), float(y) / float(n)});
        }
    std::vector<int> tris;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            const int a = y * (n + 1) + x, b = a + 1, c = a + n + 1, d = c + 1;
            for (int k : {a, c, b, b, c, d}) tris.push_back(k);
        }
    m.submeshes.push_back(tris);
    return m;
}

struct Project {
    fs::path dir;
    splash::Scene scene;

    // An object of 200 triangles with a version of 18, and a light and an agent after it.
    explicit Project(const char* name) : dir(g_outDir / name) {
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir / "models", ec);
        splash::saveMesh(wall(10), dir / "models/wall.mesh");
        splash::saveMesh(wall(3), dir / "models/far.mesh");
        // Half red, half black.
        splash::Image img;
        img.width = img.height = 16;
        img.pixels.assign(256, splash::Image::Px{0, 0, 0, 1});
        for (size_t i = 0; i < 128; i++) img.pixels[i].r = 1;
        splash::savePng(img, dir / "t.png");
        splash::Object o = named("Wall");
        splash::MeshComponent mc;
        mc.mesh = "models/wall.mesh";
        mc.materials.push_back({"t.png", {1, 1, 1, 1}, {}});
        mc.dynamicLighting = splash::DynamicLighting::Off;
        mc.vertexColors = splash::VertexColorMode::Flat;
        mc.flatColor = {128, 128, 128};
        o.mesh = mc;
        scene.objects.push_back(o);
        splash::Object guard = named("Guard");
        guard.agent = splash::AgentComponent{};
        scene.objects.push_back(guard);
    }
    splash::MeshComponent& mesh() { return *scene.objects[0].mesh; }
    splash::ExportResult exported() const { return splash::exportSplashpack(scene, dir, dir / "out.splashpack"); }
    std::vector<uint8_t> pack() const {
        std::ifstream in(dir / "out.splashpack", std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }
};

uint32_t word(const std::vector<uint8_t>& b, size_t at, int bytes) {
    uint32_t v = 0;
    for (int i = 0; i < bytes; i++) v |= uint32_t(b.at(at + size_t(i))) << (8 * i);
    return v;
}

bool has(const std::vector<std::string>& messages, const std::string& what) {
    return std::any_of(messages.begin(), messages.end(),
                       [&](const std::string& m) { return m.find(what) != std::string::npos; });
}

}  // namespace

TEST(Lod, sceneFile) {
    Project p("lod-file");
    p.mesh().lods = {{"models/far.mesh", 25, false, {}}, {"models/wall.mesh", 60, true, {}}};
    p.mesh().lodHideFrom = 90;
    splash::saveScene(p.scene, p.dir / "a.scene");
    std::ifstream in(p.dir / "a.scene");
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    // A key of a level this version does not know stays in the file.
    const size_t at = text.find("\"from\": 25");
    CHECK(at != std::string::npos);
    text.insert(at, "\"later\": 7, ");
    std::ofstream(p.dir / "b.scene") << text;
    const splash::Scene back = splash::loadScene(p.dir / "b.scene");
    const splash::MeshComponent& m = *back.objects[0].mesh;
    CHECK(m.lods.size() == 2 && m.lodHideFrom == 90);
    CHECK(m.lods[0].mesh == "models/far.mesh" && m.lods[0].from == 25 && !m.lods[0].untextured);
    CHECK(m.lods[1].mesh == "models/wall.mesh" && m.lods[1].from == 60 && m.lods[1].untextured);
    splash::saveScene(back, p.dir / "c.scene");
    std::ifstream again(p.dir / "c.scene");
    const std::string kept((std::istreambuf_iterator<char>(again)), std::istreambuf_iterator<char>());
    CHECK(kept.find("\"later\": 7") != std::string::npos);
    // Without levels neither key is written.
    p.mesh().lods.clear();
    p.mesh().lodHideFrom = 0;
    splash::saveScene(p.scene, p.dir / "d.scene");
    std::ifstream plain(p.dir / "d.scene");
    const std::string none((std::istreambuf_iterator<char>(plain)), std::istreambuf_iterator<char>());
    CHECK(none.find("lod") == std::string::npos);
}

TEST(Lod, table) {
    Project p("lod-table");
    const splash::ExportResult plain = p.exported();
    CHECK(plain.ok() && plain.stats.triangles == 200);
    p.mesh().lods = {{"models/far.mesh", 25, false, {}}, {"models/far.mesh", 50, true, {}}};
    p.mesh().lodHideFrom = 90;
    const splash::ExportResult r = p.exported();
    CHECK(r.ok() && r.stats.triangles == 200 + 2 * 18 && r.stats.gameObjects == plain.stats.gameObjects + 2);
    // Only one version is drawn at a time, and it is no larger than the first.
    CHECK(r.stats.trianglesInView == plain.stats.trianglesInView &&
          r.stats.bumpAllocatorSize == plain.stats.bumpAllocatorSize);
    // The engine draws them whole: the BVH is for what stands still and has one version.
    CHECK(plain.stats.bvhTriangleRefs == 200 && r.stats.bvhTriangleRefs == 0);
    // The agent's index is the one in the scene as given.
    CHECK(plain.stats.agents.size() == 1 && plain.stats.agents[0].flatIndex == 1);
    CHECK(r.stats.agents.size() == 1 && r.stats.agents[0].flatIndex == 1 &&
          r.stats.agents[0].gameObject == plain.stats.agents[0].gameObject + 2);

    const std::vector<uint8_t> b = p.pack();
    CHECK(b.size() > 188 && word(b, 2, 2) == 38);
    const size_t table = word(b, 184, 4), objects = 188;
    CHECK(table % 4 == 0 && table + 28 <= b.size() && word(b, table, 2) == 1);
    const size_t rec = table + 4;
    CHECK(word(b, rec, 2) == 0 && word(b, rec + 2, 2) == 1 && word(b, rec + 4, 2) == 2);
    CHECK(word(b, rec + 8, 1) == 3 && word(b, rec + 9, 1) == 1);
    const float gte = p.scene.settings.gteScaling;
    const auto units = [&](float metres) { return uint32_t(std::lround(metres / gte * 4096.f)); };
    CHECK(word(b, rec + 12, 2) == units(25) && word(b, rec + 14, 2) == units(50) && word(b, rec + 16, 2) == units(90));
    // The untextured one has the texture's average: half of full red, and a
    // texel is drawn twice as bright as a vertex colour of 128.
    const std::vector<uint8_t> full = splash::packTriangles(b, objects), far = splash::packTriangles(b, objects + 92),
                               flat = splash::packTriangles(b, objects + 2 * 92);
    CHECK(full.size() == 200 * 52 && far.size() == 18 * 52 && flat.size() == 18 * 52);
    CHECK(int(far[24]) == 128 && int(far[25]) == 128 && int(far[26]) == 128);
    CHECK(std::abs(int(flat[24]) - 128) <= 1 && flat[25] == 0 && flat[26] == 0);
}

TEST(Lod, problems) {
    Project p("lod-problems");
    p.mesh().lods = {{"models/far.mesh", 25, false, {}}, {"models/far.mesh", 20, false, {}}};
    CHECK(has(p.exported().errors, "Wall: level of detail 2 has to start farther away"));
    p.mesh().lods = {{"models/gone.mesh", 25, false, {}}};
    CHECK(has(p.exported().errors, "Wall: level of detail 1: ") && has(p.exported().errors, "gone.mesh"));
    p.mesh().lods = {{"", 25, false, {}}};
    CHECK(has(p.exported().errors, "Wall: level of detail 1 has no mesh"));
    p.mesh().lods = {{"models/far.mesh", 25, false, {}}};
    p.mesh().lodHideFrom = 25;
    CHECK(has(p.exported().errors, "Wall: it disappears before"));
    p.mesh().lodHideFrom = 0;
    p.mesh().lods.assign(4, {"models/far.mesh", 0, false, {}});
    for (size_t i = 0; i < 4; i++) p.mesh().lods[i].from = 10 * float(i + 1);
    CHECK(has(p.exported().errors, "Wall: at most 3 levels"));
    // A child of a parent that is off is not exported either.
    splash::Scene under = p.scene;
    splash::Object parent = named("Parent");
    parent.active = false;
    parent.children.push_back(under.objects[0]);
    under.objects[0] = parent;
    CHECK(splash::exportSplashpack(under, p.dir, p.dir / "under.splashpack").ok());
    // Off, the object is not in the game and neither are they.
    p.scene.objects[0].active = false;
    CHECK(p.exported().ok() && p.exported().stats.triangles == 0);
    p.scene.objects[0].active = true;
    p.mesh().lods.resize(1);
    splash::Object cam = named("Cam");
    cam.fixedCamera = splash::FixedCameraComponent{};
    cam.active = false;
    p.scene.objects.push_back(cam);
    CHECK(p.exported().warnings.empty() || !has(p.exported().warnings, "levels of detail"));
    CHECK(p.exported().stats.triangles == 218);
    p.scene.objects.back().active = true;
    CHECK(has(p.exported().warnings, "Wall: a scene with Fixed cameras has no levels of detail"));
}

// A level can be any mesh: the buffers and the meter take the largest version.
TEST(Lod, largerLevel) {
    Project p("lod-larger");
    p.scene.settings.fog.enabled = p.scene.settings.edgeFade = false;  // 40 bytes a triangle
    const splash::ExportResult plain = p.exported();
    splash::saveMesh(wall(20), p.dir / "models/large.mesh");
    p.mesh().lods = {{"models/large.mesh", 25, false, {}}};
    const splash::ExportResult r = p.exported();
    CHECK(r.ok() && r.stats.triangles == 1000 && r.stats.trianglesInView == 800 && plain.stats.trianglesInView == 200);
    CHECK(r.stats.bumpAllocatorNeed == plain.stats.bumpAllocatorNeed + 600 * 40);
    CHECK(has(r.warnings, "Wall: level of detail 1 has 800 triangles, more than the 200 drawn nearer"));
    // 0x7fff world units are as far as the engine looks.
    p.scene.settings.gteScaling = 10;
    CHECK(!has(p.exported().warnings, "levels of detail reach"));
    p.mesh().lods[0].from = 100;
    CHECK(has(p.exported().warnings, "Wall: levels of detail reach 79 m"));
}

// A decal goes when all it lies on is hidden.
TEST(Lod, decal) {
    Project p("lod-decal");
    p.mesh().lodHideFrom = 90;
    splash::Object poster = named("Poster");
    poster.decal = splash::DecalComponent{};
    poster.decal->texture = "t.png";
    poster.transform.position = {5, 5, 0};
    poster.transform.rotation = {0, 1, 0, 0};  // out of the wall, which faces -z
    p.scene.objects.push_back(poster);
    CHECK(p.exported().ok());
    const auto records = [&] {
        const std::vector<uint8_t> b = p.pack();
        std::vector<std::array<uint32_t, 4>> out;  // object, count, hideLast, first distance
        if (word(b, 2, 2) != 38) return out;
        const size_t table = word(b, 184, 4);
        for (size_t i = 0; i < word(b, table, 2); i++) {
            const size_t r = table + 4 + 24 * i;
            out.push_back({word(b, r, 2), word(b, r + 8, 1), word(b, r + 9, 1), word(b, r + 12, 2)});
        }
        return out;
    };
    const uint32_t far = uint32_t(std::lround(90 / p.scene.settings.gteScaling * 4096.f));
    CHECK(records() == (std::vector<std::array<uint32_t, 4>>{{0, 1, 1, far}, {2, 1, 1, far}}));
    p.mesh().lodHideFrom = 0;
    CHECK(p.exported().ok() && records().empty());
}

// A Hidden object hides its versions through the engine, which looks at the
// object alone: its versions load as not hidden. A spawn pool has no levels.
TEST(Lod, hiddenAndPooled) {
    Project p("lod-hidden");
    p.mesh().lods = {{"models/far.mesh", 25, false, {}}};
    p.mesh().hidden = true;
    CHECK(p.exported().ok());
    const std::vector<uint8_t> b = p.pack();
    CHECK(b.size() > 188 + 2 * 92 && word(b, 2, 2) == 38);
    if (b.size() <= 188 + 2 * 92) return;
    CHECK((word(b, 188 + 56, 4) & 0x40) != 0 && (word(b, 188 + 92 + 56, 4) & 0x40) == 0);
    p.mesh().hidden = false;
    p.scene.objects[0].spawnPool = 3;
    const splash::ExportResult r = p.exported();
    CHECK(r.ok() && has(r.warnings, "a spawn pool has no levels of detail"));
    CHECK(word(p.pack(), 2, 2) == 35);
}

// The colours painted on an object are on its versions too.
TEST(Lod, paint) {
    const splash::Mesh base = wall(10), far = wall(5);
    std::vector<std::array<uint8_t, 3>> paint;
    for (const splash::Vec3& v : base.positions) paint.push_back({uint8_t(v.x * 10), uint8_t(v.y * 10), 7});
    const auto carried = splash::lodPaint(paint, base, far);
    CHECK(carried.size() == far.positions.size());
    for (size_t i = 0; i < carried.size(); i++) {
        const splash::Vec3 v = far.positions[i];
        CHECK(carried[i] == (std::array<uint8_t, 3>{uint8_t(v.x * 10), uint8_t(v.y * 10), 7}));
    }
    CHECK(splash::lodPaint({}, base, far).empty());
    // Two corners at one place: the one facing the same way.
    splash::Mesh corner;
    corner.positions = {{0, 0, 0}, {0, 0, 0}};
    corner.normals = {{0, 1, 0}, {1, 0, 0}};
    CHECK(splash::lodPaint({{1, 1, 1}, {2, 2, 2}}, corner, corner) ==
          (std::vector<std::array<uint8_t, 3>>{{1, 1, 1}, {2, 2, 2}}));
}

TEST(Lod, makeSimpler) {
    Project p("lod-make");
    editor::Document doc;
    doc.reset(p.scene, p.dir, "a");
    CHECK(editor::lodBlocker(doc, {0}).empty() && !editor::lodBlocker(doc, {1}).empty());
    CHECK(editor::lodDistance(doc, {0}) == 40);  // 10 m wide
    CHECK(editor::addSimplerLevel(doc, {0}).empty());
    const splash::MeshComponent* m = &*doc.object({0})->mesh;
    CHECK(m->lods.size() == 1);
    if (m->lods.size() != 1) return;
    CHECK(m->lods[0].from == 40 && m->lods[0].mesh.rfind("lods/wall_", 0) == 0);
    const editor::MeshInfo* first = doc.mesh(m->lods[0].mesh);
    CHECK(first && first->status == editor::AssetStatus::Ok && first->triangles <= 100 && first->triangles > 0);
    // Undone and made again: the same file, not a second one.
    const std::string made = m->lods[0].mesh;
    CHECK(doc.undo() && doc.object({0})->mesh->lods.empty());
    CHECK(editor::addSimplerLevel(doc, {0}).empty() && doc.object({0})->mesh->lods[0].mesh == made);
    // Another mesh with that name is left alone.
    { std::ofstream(p.dir / made) << "{}"; }
    CHECK(doc.undo());
    CHECK(editor::addSimplerLevel(doc, {0}).empty());
    const std::string second = doc.object({0})->mesh->lods[0].mesh;
    CHECK(second != made && second.find("_2.mesh") != std::string::npos && fs::file_size(p.dir / made) == 2);
    CHECK(!fs::exists(p.dir / (made + ".part")));
    // Past where the object was hidden: hidden twice as far now.
    doc.edit({0}, [](splash::Object& o) { o.mesh->lodHideFrom = 50; });
    const std::string why = editor::addSimplerLevel(doc, {0});
    if (why.empty()) {
        m = &*doc.object({0})->mesh;
        CHECK(m->lods.size() == 2 && m->lods[1].from == 80 && m->lodHideFrom == 160);
        CHECK(doc.mesh(m->lods[1].mesh)->triangles < doc.mesh(m->lods[0].mesh)->triangles);
    }

    // Every quad with its own texture edges: nothing to take away.
    splash::Mesh seams = wall(6);
    splash::Mesh split;
    split.submeshes.emplace_back();
    for (size_t i = 0; i < seams.submeshes[0].size(); i++) {
        const size_t v = size_t(seams.submeshes[0][i]);
        split.submeshes[0].push_back(int(i));
        split.positions.push_back(seams.positions[v]);
        split.normals.push_back(seams.normals[v]);
        split.uv.push_back({float(i % 6) / 6, float(i % 5) / 5});
    }
    splash::saveMesh(split, p.dir / "models/split.mesh");
    const editor::SimplerMesh refused = editor::makeSimplerMesh(p.dir, "models/split.mesh", 36);
    CHECK(refused.mesh.empty() && refused.error.find("texture seams") != std::string::npos);
    CHECK(!editor::makeSimplerMesh(p.dir, "models/gone.mesh", 36).error.empty());
}

// Renames, moves and missing files know a level's mesh.
TEST(Lod, references) {
    Project p("lod-references");
    p.mesh().lods = {{"models/far.mesh", 25, false, {}}};
    const std::vector<editor::AssetRef> refs = editor::sceneReferences(p.scene, "a.scene");
    CHECK(std::any_of(refs.begin(), refs.end(), [](const editor::AssetRef& r) {
        return r.asset == "models/far.mesh" && r.field == "Level of detail" && r.object == "Wall";
    }));
    CHECK(editor::updateReferences(p.scene, {{"models/far.mesh", "lods/far.mesh"}}, nullptr) == 1);
    CHECK(p.mesh().lods[0].mesh == "lods/far.mesh");
    editor::Document doc;
    doc.reset(p.scene, p.dir, "a");
    CHECK(doc.hasWarning(*doc.object({0})));
    p.mesh().lods[0].mesh = "models/far.mesh";
    p.mesh().bitDepth = splash::BitDepth::Bpp4;
    doc.reset(p.scene, p.dir, "a");
    CHECK(!doc.hasWarning(*doc.object({0})));
}
