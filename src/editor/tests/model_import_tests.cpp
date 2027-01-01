#include "test_helpers.hh"

using namespace edtest;

namespace {

// A w x h grid of unit quads in the XY plane with UVs (x / w, y / h): columns
// left of `split` in submesh 0, the rest in submesh 1. Shared vertices, or with
// `flat` three fresh ones per triangle, each triangle's normal tilted its own
// way (a faceted mesh, all normal seams). With `skin`, joint 0 left of `split`
// and joint 1 from it on, weight 1.
splash::Mesh simplifyGrid(int w, int h, int split, bool flat, bool skin) {
    splash::Mesh m;
    m.submeshes.resize(2);
    if (skin) m.skin = splash::MeshSkin{}, m.skin->joints.resize(2), m.skin->joints[1].parent = 0;
    auto vert = [&](int x, int y, splash::Vec3 n) {
        m.positions.push_back({float(x), float(y), 0});
        m.normals.push_back(n);
        m.uv.push_back({float(x) / float(w), float(y) / float(h)});
        if (skin)
            m.skin->vertexJoints.push_back({x < split ? 0 : 1, 0, 0, 0}), m.skin->vertexWeights.push_back({1, 0, 0, 0});
        return int(m.positions.size() - 1);
    };
    std::vector<int> shared;
    if (!flat)
        for (int y = 0; y <= h; y++)
            for (int x = 0; x <= w; x++) shared.push_back(vert(x, y, {0, 0, -1}));
    int t = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const int c[4][2] = {{x, y}, {x, y + 1}, {x + 1, y + 1}, {x + 1, y}};
            static const int halves[2][3] = {{0, 1, 2}, {0, 2, 3}};
            for (const int* tri : halves) {
                std::vector<int>& sm = m.submeshes[x < split ? 0 : 1];
                const splash::Vec3 n{0.05f * float(t % 5), 0.05f * float(t % 3), -1};
                for (int k = 0; k < 3; k++) {
                    const int* p = c[tri[k]];
                    sm.push_back(flat ? vert(p[0], p[1], n) : shared[size_t(p[1] * (w + 1) + p[0])]);
                }
                t++;
            }
        }
    return m;
}

// True when no triangle of `m` is a sliver (degenerateTriangle).
bool noSlivers(const splash::Mesh& m) {
    for (const std::vector<int>& sm : m.submeshes)
        for (size_t i = 0; i + 2 < sm.size(); i += 3)
            if (splash::degenerateTriangle(m.positions[size_t(sm[i])], m.positions[size_t(sm[i + 1])],
                                           m.positions[size_t(sm[i + 2])]))
                return false;
    return true;
}

void testSimplifyToTriangles() {
    CHECK(splash::degenerateTriangle({0, 0, 0}, {0.5f, 0, 0}, {1, 0, 0}) &&
          splash::degenerateTriangle({0, 0, 0}, {0, 0, 0}, {0, 1, 0}));
    CHECK(splash::degenerateTriangle({-0.9f, 0.1f, 0}, {-1.1f, 0.2f, 0}, {-1.3f, 0.3f, 0}));
    CHECK(!splash::degenerateTriangle({0, 0, 0}, {1, 0, 0}, {0, 0.001f, 0}));
    // Shared vertices, two submeshes: the target is met, every vertex is
    // used, the material boundary (x 20) and the open border stay put, and
    // each vertex keeps its own UV.
    splash::Mesh g = simplifyGrid(40, 40, 20, false, false);
    splash::SimplifyResult r = splash::simplifyToTriangles(g, 400);
    CHECK(r.before == 3200 && r.after <= 400 && r.after >= 100);
    CHECK(noSlivers(g));  // collapses on a flat grid leave corners on a line; those triangles go
    CHECK(g.submeshes.size() == 2 && !g.submeshes[0].empty() && !g.submeshes[1].empty());
    CHECK(int(g.submeshes[0].size() + g.submeshes[1].size()) == r.after * 3);
    std::set<int> used;
    bool sides = true, inRange = true;
    for (int s = 0; s < 2; s++)
        for (int i : g.submeshes[size_t(s)]) {
            inRange = inRange && i >= 0 && size_t(i) < g.positions.size();
            if (!inRange) break;
            used.insert(i);
            sides = sides && (s == 0 ? g.positions[size_t(i)].x <= 20 : g.positions[size_t(i)].x >= 20);
        }
    CHECK(inRange && used.size() == g.positions.size());
    CHECK(sides);
    bool uvs = g.uv.size() == g.positions.size() && g.normals.size() == g.positions.size();
    for (size_t i = 0; uvs && i < g.positions.size(); i++)
        uvs = near(g.uv[i].x, g.positions[i].x / 40) && near(g.uv[i].y, g.positions[i].y / 40);
    CHECK(uvs);
    int corners = 0;
    for (const splash::Vec3& p : g.positions) corners += (p.x == 0 || p.x == 40) && (p.y == 0 || p.y == 40);
    CHECK(corners == 4);

    // Skinned: a collapse removes vertices, so each survivor keeps its own
    // joint and weights.
    splash::Mesh sk = simplifyGrid(40, 40, 20, false, true);
    r = splash::simplifyToTriangles(sk, 400);
    bool joints = sk.skin && sk.skin->vertexJoints.size() == sk.positions.size() &&
                  sk.skin->vertexWeights.size() == sk.positions.size() && sk.skin->joints.size() == 2;
    for (size_t i = 0; joints && i < sk.positions.size(); i++)
        joints = sk.skin->vertexJoints[i][0] == (sk.positions[i].x < 20 ? 0 : 1) && sk.skin->vertexWeights[i][0] == 1;
    CHECK(r.after <= 400 && joints);

    // Faceted: every corner has its own normal. Normals are left out of the
    // weld (the caller recomputes them), so the seam-safe pass reaches the
    // target without the permissive one.
    splash::Mesh flat = simplifyGrid(40, 40, 20, true, false);
    CHECK(flat.positions.size() == 9600);
    r = splash::simplifyToTriangles(flat, 400);
    CHECK(r.after <= 400 && r.after >= 100 && flat.positions.size() < 1000);
    CHECK(noSlivers(flat));
    CHECK(!r.permissive);

    // A target at or above the count, or 0, leaves the mesh as it was.
    splash::Mesh same = simplifyGrid(4, 4, 2, true, false);
    r = splash::simplifyToTriangles(same, 32);
    CHECK(r.before == 32 && r.after == 32 && same.positions.size() == 96);
    r = splash::simplifyToTriangles(same, 0);
    CHECK(r.after == 32 && same.positions.size() == 96);
}

// importModel with targetTriangles: the sidecar keeps it (and only when set),
// the baked and node meshes are simplified with recomputed normals, and a
// target seams cannot reach is a warning naming the count reached.
void testImportTargetTriangles() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = g_outDir / "importtarget";
    fs::remove_all(dir, ec);
    fs::path proj = dir / "game";
    fs::create_directories(proj / "models", ec);

    // The sidecar.
    fs::path model = proj / "models" / "grid.obj";
    splash::ImportSettings s;
    s.sourceTriangles = 99;  // not written without a target
    splash::saveImportSettings(model, s);
    std::string text;
    {
        std::ifstream in(splash::importSettingsPath(model));
        text.assign(std::istreambuf_iterator<char>(in), {});
    }
    CHECK(text.find("Triangles") == std::string::npos);
    CHECK(splash::loadImportSettings(model).targetTriangles == 0 && splash::loadImportSettings(model).extra.empty());
    s.targetTriangles = 800;
    s.sourceTriangles = 3200;
    splash::saveImportSettings(model, s);
    splash::ImportSettings back = splash::loadImportSettings(model);
    CHECK(back.targetTriangles == 800 && back.sourceTriangles == 3200 && back.extra.empty());
    for (const char* bad :
         {R"({"targetTriangles": -5})", R"({"targetTriangles": 12.5})", R"({"targetTriangles": "many"})"}) {
        std::ofstream(splash::importSettingsPath(model)) << bad;
        bool threw = false;
        try {
            splash::loadImportSettings(model);
        } catch (const std::exception& e) {
            threw = std::string(e.what()).find("target triangles") != std::string::npos;
        }
        CHECK(threw);
    }
    fs::remove(splash::importSettingsPath(model), ec);

    // A 40 x 40 grid (3200 triangles) with UVs.
    {
        std::ofstream o(dir / "grid.obj");
        for (int y = 0; y <= 40; y++)
            for (int x = 0; x <= 40; x++)
                o << "v " << x * 0.1 << " " << y * 0.1 << " 0\nvt " << x / 40.0 << " " << y / 40.0 << "\n";
        o << "vn 0 0 1\n";
        for (int y = 0; y < 40; y++)
            for (int x = 0; x < 40; x++) {
                const int a = y * 41 + x + 1, b = a + 1, c = a + 42, d = a + 41;
                o << "f " << a << "/" << a << "/1 " << b << "/" << b << "/1 " << c << "/" << c << "/1\n";
                o << "f " << a << "/" << a << "/1 " << c << "/" << c << "/1 " << d << "/" << d << "/1\n";
            }
    }
    splash::ImportedModel all = splash::importModel(dir / "grid.obj", proj);
    CHECK(all.triangles == 3200 && all.sourceTriangles == 3200);
    splash::ImportSettings t;
    t.targetTriangles = 800;
    splash::ImportedModel some = splash::importModel(dir / "grid.obj", proj, t);
    CHECK(some.sourceTriangles == 3200 && some.triangles <= 800 && some.triangles >= 200);
    auto tris = [](const splash::Mesh& m) {
        size_t n = 0;
        for (const auto& sm : m.submeshes) n += sm.size() / 3;
        return n;
    };
    const splash::Mesh baked = splash::loadMesh(proj / some.mesh);
    CHECK(int(tris(baked)) == some.triangles && noSlivers(baked));
    bool normals = !baked.normals.empty();
    for (const splash::Vec3& n : baked.normals) normals = normals && near(std::fabs(n.z), 1);
    CHECK(normals);
    bool nodes = false;
    for (const splash::ImportedNode& n : some.nodes)
        if (!n.mesh.empty()) nodes = tris(splash::loadMesh(proj / n.mesh)) <= 800;
    CHECK(nodes);
    CHECK(std::any_of(some.warnings.begin(), some.warnings.end(),
                      [](const std::string& w) { return w.find("recomputed normals") != std::string::npos; }));
    CHECK(std::none_of(some.warnings.begin(), some.warnings.end(),
                       [](const std::string& w) { return w.find("not the target") != std::string::npos; }));

    // Recomputed normals ignore a sliver: a flat quad with a zero-area
    // triangle along one edge still faces one way at every corner.
    std::ofstream(dir / "sliver.obj") << "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nv 0.5 0 0\nf 1 2 3\nf 1 3 4\nf 1 5 2\n";
    splash::ImportSettings rn;
    rn.normals = splash::Normals::Recompute;
    splash::ImportedModel sliver = splash::importModel(dir / "sliver.obj", proj, rn);
    const splash::Mesh sm = splash::loadMesh(proj / sliver.mesh);
    bool facing = sm.normals.size() == sm.positions.size() && !sm.normals.empty();
    for (const splash::Vec3& n : sm.normals) facing = facing && near(std::fabs(n.z), 1);
    CHECK(sliver.triangles == 3 && facing);

    // Every triangle its own UV island: nothing can collapse without tearing
    // the texture, so the import says how far it got.
    {
        std::ofstream o(dir / "islands.obj");
        for (int y = 0; y <= 20; y++)
            for (int x = 0; x <= 20; x++) o << "v " << x << " " << y << " 0\n";
        int vt = 0;
        for (int y = 0; y < 20; y++)
            for (int x = 0; x < 20; x++) {
                const int a = y * 21 + x + 1, b = a + 1, c = a + 22, d = a + 21;
                for (const std::array<int, 3>& f : {std::array<int, 3>{a, b, c}, std::array<int, 3>{a, c, d}}) {
                    const double u = (vt / 3 % 40) / 40.0, v = (vt / 3 / 40) / 40.0;
                    o << "vt " << u << " " << v << "\nvt " << u + 0.02 << " " << v << "\nvt " << u << " " << v + 0.02
                      << "\n";
                    o << "f " << f[0] << "/" << vt + 1 << " " << f[1] << "/" << vt + 2 << " " << f[2] << "/" << vt + 3
                      << "\n";
                    vt += 3;
                }
            }
    }
    t.targetTriangles = 100;
    splash::ImportedModel stuck = splash::importModel(dir / "islands.obj", proj, t);
    const std::string want = "simplified to " + std::to_string(stuck.triangles) + " triangles, not the target 100";
    CHECK(stuck.sourceTriangles == 800 && stuck.triangles > 100);
    CHECK(std::any_of(stuck.warnings.begin(), stuck.warnings.end(),
                      [&](const std::string& w) { return w.find(want) != std::string::npos; }));

    // 50 separate 4 x 4 grids (32 triangles each) to 40 triangles: whole
    // parts collapse away, and the import counts them.
    {
        std::ofstream o(dir / "parts.obj");
        for (int i = 0; i < 50; i++)
            for (int y = 0; y < 5; y++)
                for (int x = 0; x < 5; x++) o << "v " << (i % 10) * 6 + x << " " << (i / 10) * 6 + y << " 0\n";
        for (int i = 0; i < 50; i++)
            for (int y = 0; y < 4; y++)
                for (int x = 0; x < 4; x++) {
                    const int a = i * 25 + y * 5 + x + 1, b = a + 1, c = a + 6, d = a + 5;
                    o << "f " << a << " " << b << " " << c << "\nf " << a << " " << c << " " << d << "\n";
                }
    }
    t.targetTriangles = 40;
    splash::ImportedModel parts = splash::importModel(dir / "parts.obj", proj, t);
    CHECK(parts.sourceTriangles == 1600 && parts.triangles <= 40);
    CHECK(std::any_of(parts.warnings.begin(), parts.warnings.end(), [](const std::string& w) {
        return w.find("small parts were removed whole") != std::string::npos;
    }));
    t.targetTriangles = 800;
    parts = splash::importModel(dir / "parts.obj", proj, t);
    CHECK(std::none_of(parts.warnings.begin(), parts.warnings.end(),
                       [](const std::string& w) { return w.find("removed whole") != std::string::npos; }));

    // The editor's reimport records the count before simplifying in the
    // sidecar, for the inspector's Triangles row.
    editor::Document doc;
    doc.reset(splash::Scene{}, proj, "game");
    editor::PlacedModel p = editor::placeModel(doc, dir / "grid.obj", std::nullopt, {0}, {0, 0, 0});
    const fs::path placed = proj / "models" / "grid.obj";
    CHECK(p.error.empty() && splash::loadImportSettings(placed).sourceTriangles == 0);
    splash::ImportSettings ps = splash::loadImportSettings(placed);
    ps.targetTriangles = 500;
    splash::saveImportSettings(placed, ps);
    editor::Reimported re = editor::reimportModel(doc, placed);
    CHECK(re.error.empty() && re.model.triangles <= 500);
    splash::ImportSettings after = splash::loadImportSettings(placed);
    CHECK(after.targetTriangles == 500 && after.sourceTriangles == 3200);
}

void testImportSettings() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = g_outDir / "importsettings";
    fs::remove_all(dir, ec);
    fs::path proj = dir / "game", outside = dir / "downloads";
    fs::create_directories(proj / "models", ec);
    fs::create_directories(outside, ec);

    // The sidecar: defaults without one, every field and an unknown key kept.
    fs::path model = proj / "models" / "crate.fbx";
    CHECK(splash::importSettingsPath(model) == proj / "models" / "crate.fbx.import.json");
    splash::ImportSettings d = splash::loadImportSettings(model);
    CHECK(d.scale == 1 && d.up == splash::UpAxis::File && d.normals == splash::Normals::Import &&
          d.smoothingAngle == 60 && !d.mergeMeshes && d.bitDepth == splash::MeshComponent{}.bitDepth &&
          d.lighting == splash::MeshComponent{}.dynamicLighting && d.source.empty());
    std::ofstream(splash::importSettingsPath(model)) << R"({"scale": 0.5, "up": "z", "later": [1, 2]})";
    splash::ImportSettings s = splash::loadImportSettings(model);
    CHECK(s.scale == 0.5f && s.up == splash::UpAxis::ZUp && s.extra.size() == 1 && s.extra[0].first == "later");
    s.normals = splash::Normals::Recompute;
    s.smoothingAngle = 30;
    s.mergeMeshes = true;
    s.bitDepth = splash::BitDepth::Bpp4;
    s.lighting = splash::DynamicLighting::Off;
    s.source = "/somewhere/crate.fbx";
    splash::saveImportSettings(model, s);
    splash::ImportSettings back = splash::loadImportSettings(model);
    CHECK(back.scale == 0.5f && back.up == splash::UpAxis::ZUp && back.normals == splash::Normals::Recompute &&
          back.smoothingAngle == 30 && back.mergeMeshes && back.bitDepth == splash::BitDepth::Bpp4 &&
          back.lighting == splash::DynamicLighting::Off && back.source == "/somewhere/crate.fbx");
    CHECK(back.extra.size() == 1 && back.extra[0].first == "later" && back.extra[0].second == "[1,2]");
    std::ofstream(splash::importSettingsPath(model)) << R"({"up": "sideways"})";
    bool threw = false;
    try {
        splash::loadImportSettings(model);
    } catch (const std::exception& e) {
        threw = std::string(e.what()).find("crate.fbx.import.json") != std::string::npos;
    }
    CHECK(threw);
    fs::remove(splash::importSettingsPath(model), ec);

    // modelObject: the settings' bit depth and lighting on every mesh
    // component; merged, one object drawing the baked mesh.
    splash::ImportedModel two;
    two.mesh = "meshes/two/two.mesh";
    two.materials.resize(1);
    two.nodes.resize(2);
    two.nodes[0].name = "P";
    two.nodes[0].mesh = "meshes/two/P.mesh";
    two.nodes[0].materials.resize(1);
    two.nodes[1].name = "Q";
    two.nodes[1].parent = 0;
    two.nodes[1].mesh = "meshes/two/Q.mesh";
    two.nodes[1].materials.resize(1);
    splash::ImportSettings ms;
    ms.bitDepth = splash::BitDepth::Bpp16;
    ms.lighting = splash::DynamicLighting::Smooth;
    splash::Object tree = editor::modelObject(two, "two", ms);
    CHECK(!tree.mesh && tree.children.size() == 1 && tree.children[0].children.size() == 1);
    CHECK(tree.children.size() == 1 && tree.children[0].mesh &&
          tree.children[0].mesh->bitDepth == splash::BitDepth::Bpp16 &&
          tree.children[0].mesh->dynamicLighting == splash::DynamicLighting::Smooth);
    CHECK(tree.children.size() == 1 && tree.children[0].children.size() == 1 && tree.children[0].children[0].mesh &&
          tree.children[0].children[0].mesh->bitDepth == splash::BitDepth::Bpp16);
    ms.mergeMeshes = true;
    splash::Object merged = editor::modelObject(two, "two", ms);
    CHECK(merged.children.empty() && merged.mesh && merged.mesh->mesh == "meshes/two/two.mesh" &&
          merged.mesh->bitDepth == splash::BitDepth::Bpp16 &&
          merged.mesh->dynamicLighting == splash::DynamicLighting::Smooth);

    // placeModel writes the sidecar: defaults, and where the file came from.
    std::ofstream(outside / "robot.gltf") << robotGltf(0.5f);
    editor::Document doc;
    doc.reset(splash::Scene{}, proj, "game");
    editor::PlacedModel p = editor::placeModel(doc, outside / "robot.gltf", std::nullopt, {0}, {0, 0, 0});
    const fs::path robot = proj / "models" / "robot.gltf";
    CHECK(p.error.empty() && fs::is_regular_file(splash::importSettingsPath(robot)));
    splash::ImportSettings rs = splash::loadImportSettings(robot);
    CHECK(rs.scale == 1 && !rs.mergeMeshes &&
          rs.source ==
              std::string(reinterpret_cast<const char*>(fs::absolute(outside / "robot.gltf").u8string().c_str())));
    // A model already in the project has no source.
    fs::create_directories(proj / "art", ec);
    std::ofstream(proj / "art" / "tri.obj") << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    p = editor::placeModel(doc, proj / "art" / "tri.obj", std::nullopt, {1}, {0, 0, 0});
    CHECK(p.error.empty() && fs::is_regular_file(splash::importSettingsPath(proj / "art" / "tri.obj")) &&
          splash::loadImportSettings(proj / "art" / "tri.obj").source.empty());
    // The mesh paths lead back to the model.
    CHECK(editor::modelOfMesh(proj, "meshes/robot/robot.mesh") == robot);
    CHECK(editor::modelOfMesh(proj, "meshes/robot/Arm.mesh") == robot);
    CHECK(editor::modelOfMesh(proj, "meshes/robot.mesh").empty() &&
          editor::modelOfMesh(proj, "models/other.mesh").empty());

    // Reimport with scale 2: same paths, node translations doubled, the baked
    // mesh doubled on disk, one undo step for the scene change.
    const splash::Object* body = doc.object({0, 0});
    const splash::Object* arm = doc.object({0, 0, 0});
    CHECK(body && arm && near(body->transform.position.x, -1) && near(arm->transform.position.y, 1));
    CHECK(body && body->mesh && body->mesh->materials.size() == 1 && near(body->mesh->materials[0].color[0], 0.5f));
    const float bakedY = splash::loadMesh(proj / "meshes" / "robot" / "robot.mesh").positions[5].y;
    rs.scale = 2;
    splash::saveImportSettings(robot, rs);
    size_t steps = doc.historySize();
    unsigned assets = doc.assetsId();
    editor::Reimported re = editor::reimportModel(doc, robot);
    body = doc.object({0, 0});
    arm = doc.object({0, 0, 0});
    CHECK(re.error.empty() && re.objects == 1 && doc.historySize() == steps + 1 && doc.assetsId() != assets);
    CHECK(body && body->mesh && body->mesh->mesh == "meshes/robot/Body.mesh" && near(body->transform.position.x, -2));
    CHECK(arm && arm->mesh && arm->mesh->mesh == "meshes/robot/Arm.mesh" && near(arm->transform.position.x, -1) &&
          near(arm->transform.position.y, 2) && near(arm->transform.position.z, 4));
    CHECK(near(splash::loadMesh(proj / "meshes" / "robot" / "robot.mesh").positions[5].y, 2 * bakedY));
    CHECK(near(splash::loadMesh(proj / "meshes" / "robot" / "Arm.mesh").positions[2].y, 2));
    CHECK(doc.undo() && doc.object({0, 0}) && near(doc.object({0, 0})->transform.position.x, -1));
    CHECK(doc.redo());

    // Merge meshes turned on: the instance becomes one object drawing the
    // baked mesh with the settings' bit depth; off again, the tree is back.
    rs.mergeMeshes = true;
    rs.bitDepth = splash::BitDepth::Bpp4;
    splash::saveImportSettings(robot, rs);
    steps = doc.historySize();
    re = editor::reimportModel(doc, robot, false);
    const splash::Object* top = doc.object({0});
    CHECK(re.error.empty() && doc.historySize() == steps + 1);
    CHECK(top && top->name == "robot" && top->children.empty() && top->mesh &&
          top->mesh->mesh == "meshes/robot/robot.mesh" && top->mesh->bitDepth == splash::BitDepth::Bpp4);
    rs.mergeMeshes = false;
    splash::saveImportSettings(robot, rs);
    re = editor::reimportModel(doc, robot, true);
    top = doc.object({0});
    CHECK(top && !top->mesh && top->children.size() == 1 && doc.object({0, 0, 0}) &&
          doc.object({0, 0, 0})->name == "Arm" && doc.object({0, 0, 0})->mesh->bitDepth == splash::BitDepth::Bpp4 &&
          near(doc.object({0, 0, 0})->transform.position.y, 2));
    // Without wasMerged nothing is restructured, even when the setting differs.
    rs.mergeMeshes = true;
    splash::saveImportSettings(robot, rs);
    re = editor::reimportModel(doc, robot);
    CHECK(re.error.empty() && doc.object({0}) && !doc.object({0})->mesh && doc.object({0})->children.size() == 1);
    rs.mergeMeshes = false;
    splash::saveImportSettings(robot, rs);

    // Recomputed normals are written to the same paths and reach the views.
    rs.normals = splash::Normals::Recompute;
    splash::saveImportSettings(robot, rs);
    assets = doc.assetsId();
    re = editor::reimportModel(doc, robot);
    CHECK(re.error.empty() && doc.assetsId() != assets && doc.object({0, 0})->mesh->mesh == "meshes/robot/Body.mesh");

    // The watcher: the first poll only notes; a touched model is reported once.
    editor::ModelWatcher watch;
    CHECK(watch.poll(proj).empty());
    CHECK(watch.poll(proj).empty());
    fs::last_write_time(robot, fs::last_write_time(robot) + std::chrono::seconds(5));
    std::vector<fs::path> hits = watch.poll(proj);
    CHECK(hits.size() == 1 && hits[0] == robot);
    CHECK(watch.poll(proj).empty());
    // The source changes outside the project (a second triangle, a new
    // colour): copied over the model, which is reported; reimported, the
    // references stay and the triangle count and materials follow.
    const fs::path src = outside / "robot.gltf";
    std::ofstream(src) << robotGltf(0.25f, true);
    fs::last_write_time(src, fs::last_write_time(src) + std::chrono::seconds(10));
    hits = watch.poll(proj);
    CHECK(hits.size() == 1 && hits[0] == robot);
    {
        std::ifstream a(robot, std::ios::binary), b(src, std::ios::binary);
        std::string sa((std::istreambuf_iterator<char>(a)), {}), sb((std::istreambuf_iterator<char>(b)), {});
        CHECK(sa == sb);
    }
    CHECK(watch.poll(proj).empty());
    for (const fs::path& h : hits) re = editor::reimportModel(doc, h);
    body = doc.object({0, 0});
    CHECK(re.error.empty() && re.model.triangles == 4);
    CHECK(body && body->mesh && body->mesh->mesh == "meshes/robot/Body.mesh" && body->mesh->materials.size() == 1 &&
          near(body->mesh->materials[0].color[0], 0.25f));
    const editor::MeshInfo* mi = doc.mesh("meshes/robot/Body.mesh");
    CHECK(mi && mi->status == editor::AssetStatus::Ok && mi->triangles == 2);
    // Saving the sidecar alone is not a change of the model.
    splash::saveImportSettings(robot, rs);
    CHECK(watch.poll(proj).empty());
}

}  // namespace

// Every warning of a model's last import is kept for the inspector, by the
// model's project path, and a reimport replaces them.
void testImportWarnings() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = g_outDir / "importwarnings";
    fs::remove_all(dir, ec);
    fs::path proj = dir / "game";
    fs::create_directories(proj, ec);
    const fs::path rig = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "skinimport" / "rig.gltf";
    editor::Document doc;
    doc.reset(splash::Scene{}, proj, "game");
    CHECK(doc.importWarnings("models/rig.gltf").empty());

    editor::PlacedModel p = editor::placeModel(doc, rig, std::nullopt, {0}, {0, 0, 0});
    CHECK(p.error.empty());
    // rig.gltf: blended weights and cubic-spline keys, at least.
    CHECK(p.model.warnings.size() >= 2);
    const std::vector<std::string>& kept = doc.importWarnings("models/rig.gltf");
    CHECK(kept == p.model.warnings);
    CHECK(doc.importWarnings(proj / "models" / "rig.gltf") == p.model.warnings);  // absolute works too
    CHECK(doc.importWarnings("models/other.gltf").empty());
    bool blended = false, cubic = false;
    for (const std::string& w : kept) {
        editor::ImportWarning e = editor::explainImportWarning(w);
        CHECK(!e.problem.empty());
        if (w.find("the heaviest joint wins") != std::string::npos) {
            blended = true;
            CHECK(e.fix == "Weight-paint to single bones for exact deformation");
            CHECK(e.problem.find("weight-paint") == std::string::npos);
        }
        if (w.find("cubic-spline") != std::string::npos) {
            cubic = true;
            CHECK(e.fix == "Bake the animation to linear keys for its exact curve");
        }
    }
    CHECK(blended && cubic);

    // The skin limits say what to change.
    editor::ImportWarning j = editor::explainImportWarning(
        "the skeleton has 70 joints, psxsplash draws at most 64: delete helper bones (IK targets, poles, twist bones) "
        "in the modelling tool");
    CHECK(j.problem == "the skeleton has 70 joints, psxsplash draws at most 64" &&
          j.fix.find("at most 64 joints") != std::string::npos);
    editor::ImportWarning c = editor::explainImportWarning(
        "40 animations, a skin plays at most 32: the first 32 go on the skin component, swap in others by hand");
    CHECK(c.problem == "40 animations, a skin plays at most 32" &&
          c.fix.find("at most 32 animations") != std::string::npos);
    editor::ImportWarning t =
        editor::explainImportWarning("texture models/x.png was not found, the material is left untextured");
    CHECK(t.problem == "texture models/x.png was not found, the material is left untextured" && !t.fix.empty());
    editor::ImportWarning u = editor::explainImportWarning("something new: and odd");
    CHECK(u.problem == "something new: and odd" && u.fix.empty());

    // Reimport: the same warnings again, not added to the old ones.
    editor::Reimported re = editor::reimportModel(doc, proj / "models" / "rig.gltf");
    CHECK(re.error.empty() && doc.importWarnings("models/rig.gltf") == re.model.warnings &&
          re.model.warnings.size() == p.model.warnings.size());
    // The model fixed (a plain one in its place, read from the copy): none left.
    splash::ImportSettings st = splash::loadImportSettings(proj / "models" / "rig.gltf");
    st.source.clear();
    splash::saveImportSettings(proj / "models" / "rig.gltf", st);
    std::ofstream(proj / "models" / "rig.gltf", std::ios::binary | std::ios::trunc) << robotGltf(1);
    re = editor::reimportModel(doc, proj / "models" / "rig.gltf");
    CHECK(re.error.empty() && re.model.warnings.empty() && doc.importWarnings("models/rig.gltf").empty());
    // Broken again: back.
    fs::copy_file(rig, proj / "models" / "rig.gltf", fs::copy_options::overwrite_existing, ec);
    re = editor::reimportModel(doc, proj / "models" / "rig.gltf");
    CHECK(re.error.empty() && doc.importWarnings("models/rig.gltf") == re.model.warnings &&
          re.model.warnings.size() >= 2);

    // Kept through loading another scene of the project, dropped with the project.
    doc.reset(splash::Scene{}, proj, "other");
    CHECK(doc.importWarnings("models/rig.gltf").size() >= 2);
    doc.reset(splash::Scene{}, dir / "elsewhere", "game");
    CHECK(doc.importWarnings("models/rig.gltf").empty());
}

// update() until the queue is empty or 30 s pass; applies each Ready outcome
// with `apply` before the next update, as the editor does once a frame.
template <typename F>
static std::vector<editor::ModelImports::Outcome> drainImports(editor::ModelImports& q, editor::Document& doc,
                                                               F apply) {
    std::vector<editor::ModelImports::Outcome> all;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (q.busy() && std::chrono::steady_clock::now() < until) {
        for (editor::ModelImports::Outcome& o : q.update(doc)) {
            if (o.kind == editor::ModelImports::Outcome::Ready) apply(o);
            all.push_back(std::move(o));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return all;
}

void testModelImports() {
    namespace fs = std::filesystem;
    using Outcome = editor::ModelImports::Outcome;
    std::error_code ec;
    fs::path dir = g_outDir / "modelimports";
    fs::remove_all(dir, ec);
    fs::path proj = dir / "game", outside = dir / "downloads";
    fs::create_directories(proj, ec);
    fs::create_directories(outside, ec);
    const ScopedTmpdir scopedTmp(dir / "tmp");
    std::ofstream(outside / "robot.gltf") << robotGltf(0.5f);
    std::ofstream(outside / "crate.gltf") << robotGltf(0.75f);
    std::ofstream(outside / "tri.obj") << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    std::ofstream(outside / "junk.glb") << "not a model";
    const std::set<std::string> tempsBefore = importTemps();

    splash::Scene sc;
    sc.objects.push_back(named("A"));
    editor::Document doc;
    doc.reset(sc, proj, "game");
    auto request = [&](const fs::path& file) {
        editor::ModelImports::Request r;
        r.file = file;
        r.to.at = splash::Vec3{1, 2, 3};
        r.loadId = doc.loadId();
        return r;
    };
    auto place = [&](Outcome& o) {
        const editor::ObjectPath at{int(doc.scene().objects.size())};
        editor::PlacedModel p = editor::applyPlace(doc, o.staged, std::nullopt, at, *o.request.to.at);
        CHECK(p.error.empty());
    };

    // Two in a row: the first starts on the first update and runs on a worker
    // while the scene and the project are untouched; both land in order.
    editor::ModelImports q;
    CHECK(!q.busy() && q.stage() == editor::ModelImports::Stage::Idle && !q.current());
    q.add(request(outside / "robot.gltf"));
    q.add(request(outside / "tri.obj"));
    CHECK(q.busy() && q.size() == 2 && !q.current());
    std::vector<Outcome> first = q.update(doc);
    CHECK(first.empty() && q.stage() == editor::ModelImports::Stage::Import);
    CHECK(q.current() && q.current()->file == outside / "robot.gltf");
    CHECK(doc.historySize() == 0 && !fs::exists(proj / "models" / "robot.gltf") &&
          !fs::exists(proj / "meshes" / "robot" / "robot.mesh"));
    std::vector<std::string> order;
    bool untouchedWhenReady = true;
    std::vector<Outcome> got = drainImports(q, doc, [&](Outcome& o) {
        // Ready but not applied: nothing is in the project yet.
        untouchedWhenReady = untouchedWhenReady && !fs::exists(proj / "models" / o.request.file.filename());
        order.push_back(o.request.file.filename().string());
        place(o);
    });
    CHECK(got.size() == 2 && got[0].kind == Outcome::Ready && got[1].kind == Outcome::Ready);
    CHECK((order == std::vector<std::string>{"robot.gltf", "tri.obj"}));
    CHECK(untouchedWhenReady);
    CHECK(!q.busy());
    CHECK(doc.scene().objects.size() == 3 && doc.historySize() == 2);
    CHECK(doc.object({1}) && doc.object({1})->name == "robot" && doc.object({2}) && doc.object({2})->name == "tri");
    CHECK(fs::exists(proj / "models" / "robot.gltf") && fs::exists(proj / "meshes" / "robot" / "Body.mesh"));
    CHECK(fs::exists(proj / "models" / "tri.obj") && fs::exists(proj / "meshes" / "tri" / "tri.mesh"));
    CHECK(fs::exists(proj / "models" / "robot.gltf.import.json"));
    // Applying removed the temporary folders.
    CHECK(importTemps() == tempsBefore);

    // Cancel while it runs: nothing is adopted, written or placed, and the
    // temporary folder goes once the worker is done with it.
    q.add(request(outside / "crate.gltf"));
    q.update(doc);
    CHECK(q.current() && q.stage() == editor::ModelImports::Stage::Import);
    q.cancel();
    bool appliedCancelled = false;
    got = drainImports(q, doc, [&](Outcome&) { appliedCancelled = true; });
    CHECK(got.size() == 1 && got[0].kind == Outcome::Cancelled && !appliedCancelled);
    CHECK(doc.scene().objects.size() == 3 && doc.historySize() == 2);
    CHECK(!fs::exists(proj / "models" / "crate.gltf") && !fs::exists(proj / "models" / "crate") &&
          !fs::exists(proj / "meshes" / "crate" / "crate.mesh"));
    bool tempsGone = false;
    for (int i = 0; i < 1000 && !tempsGone; ++i) {
        tempsGone = importTemps() == tempsBefore;
        if (!tempsGone) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(tempsGone);

    // A file that is not a model fails, adopting nothing; the next one still runs.
    q.add(request(outside / "junk.glb"));
    q.add(request(outside / "crate.gltf"));
    got = drainImports(q, doc, place);
    CHECK(got.size() == 2 && got[0].kind == Outcome::Failed && !got[0].error.empty() && got[1].kind == Outcome::Ready);
    CHECK(!fs::exists(proj / "models" / "junk.glb"));
    CHECK(doc.scene().objects.size() == 4 && doc.object({3}) && doc.object({3})->name == "crate");

    // Asked for in a scene that is no longer open: dropped, never started.
    editor::ModelImports::Request stale = request(outside / "tri.obj");
    stale.loadId = doc.loadId() + 1;
    q.add(stale);
    got = q.update(doc);
    CHECK(got.size() == 1 && got[0].kind == Outcome::Dropped && !q.busy());

    // Reimport: asked twice before it starts, it runs once. Cancelled, the
    // meshes on disk and the scene stay as they were; applied, the objects
    // take the new materials as one undo step.
    std::ofstream(outside / "robot.gltf", std::ios::trunc) << robotGltf(0.25f, true);
    const fs::path bodyMesh = proj / "meshes" / "robot" / "Body.mesh";
    const std::string bodyBefore = fileBytes(bodyMesh);
    const unsigned historyBefore = unsigned(doc.historySize());
    const std::vector<splash::Material> matsBefore = doc.object({1, 0})->mesh->materials;
    editor::ModelImports::Request re;
    re.reimport = proj / "models" / "robot.gltf";
    re.loadId = doc.loadId();
    q.add(re);
    re.wasMerged = false;
    q.add(re);
    CHECK(q.size() == 1);
    q.update(doc);
    CHECK(q.current() && q.current()->reimport == re.reimport && q.current()->wasMerged == std::optional<bool>(false));
    q.cancel();
    got = drainImports(q, doc, [](Outcome&) {});
    CHECK(got.size() == 1 && got[0].kind == Outcome::Cancelled);
    CHECK(!bodyBefore.empty() && fileBytes(bodyMesh) == bodyBefore);
    CHECK(doc.historySize() == historyBefore && doc.object({1, 0})->mesh->materials[0].color == matsBefore[0].color);
    q.add(re);
    got = drainImports(q, doc, [&](Outcome& o) {
        editor::Reimported r = editor::applyReimport(doc, o.staged, o.request.wasMerged);
        CHECK(r.error.empty() && r.objects == 1);
    });
    CHECK(got.size() == 1 && got[0].kind == Outcome::Ready);
    CHECK(doc.historySize() == historyBefore + 1 &&
          !(doc.object({1, 0})->mesh->materials[0].color == matsBefore[0].color));
    CHECK(fileBytes(bodyMesh) != bodyBefore);
    for (int i = 0; i < 1000 && importTemps() != tempsBefore; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(importTemps() == tempsBefore);
}

TEST(ModelImport, testImportSettings) { testImportSettings(); }
TEST(ModelImport, testSimplifyToTriangles) { testSimplifyToTriangles(); }
TEST(ModelImport, testImportTargetTriangles) { testImportTargetTriangles(); }
TEST(ModelImport, testModelImports) { testModelImports(); }
TEST(ModelImport, testImportWarnings) { testImportWarnings(); }
