#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

namespace {

// A triangle facing -Z, so a directional light with the default rotation
// (forward +Z) hits it square on.
splash::Mesh facingTri() {
    splash::Mesh m;
    m.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    m.normals.assign(3, {0, 0, -1});
    m.submeshes = {{0, 1, 2}};
    return m;
}

splash::Scene triScene(splash::VertexColorMode mode) {
    splash::Scene s;
    splash::Object o = named("Tri");
    o.mesh.emplace();
    o.mesh->mesh = "tri.mesh";
    o.mesh->vertexColors = mode;
    o.mesh->flatColor = {64, 128, 192};
    splash::Material mat;
    o.mesh->materials.push_back(mat);
    s.objects.push_back(o);
    return s;
}

std::vector<splash::Vec3> colours(const splash::Scene& s, const splash::Mesh& m) {
    const std::vector<splash::FlatObject> flats = splash::flatten(s);
    return splash::exportVertexColors(flats, flats[0], m, s.settings.ambient);
}

bool near(const splash::Vec3& c, float r, float g, float b) {
    return std::fabs(c.x - r) < 1e-6f && std::fabs(c.y - g) < 1e-6f && std::fabs(c.z - b) < 1e-6f;
}

}  // namespace

// The scene's Ambient colour (#470): every Baked vertex starts from it before
// the lights are added, the sum is still clamped to 0.8 a channel, and the
// other colour modes ignore it.
void testAmbientBake() {
    const splash::Mesh m = facingTri();
    splash::Scene s = triScene(splash::VertexColorMode::Baked);
    for (const splash::Vec3& c : colours(s, m)) CHECK(near(c, 0, 0, 0));  // no lights, no ambient: black
    s.settings.ambient = {0.2f, 0.3f, 0.4f};
    for (const splash::Vec3& c : colours(s, m)) CHECK(near(c, 0.2f, 0.3f, 0.4f));

    // A sun at 0.5 square on adds 0.5; the blue sum (0.9) is clamped.
    splash::Object sun = named("Sun");
    splash::LightComponent l;
    l.kind = splash::LightKind::Directional;
    l.color = {1, 1, 1};
    l.intensity = 0.5f;
    sun.light = l;
    s.objects.push_back(sun);
    for (const splash::Vec3& c : colours(s, m)) CHECK(near(c, 0.7f, 0.8f, 0.8f));
    s.settings.ambient = {0, 0, 0};
    for (const splash::Vec3& c : colours(s, m)) CHECK(near(c, 0.5f, 0.5f, 0.5f));

    // Flat ignores it.
    splash::Scene f = triScene(splash::VertexColorMode::Flat);
    f.settings.ambient = {0.5f, 0.5f, 0.5f};
    for (const splash::Vec3& c : colours(f, m)) CHECK(near(c, 64 / 255.f, 128 / 255.f, 192 / 255.f));
}

// Black ambient exports byte-identically to a scene saved before the setting;
// a colour changes the pack.
void testAmbientExport() {
    const fs::path dir = g_outDir / "ambient";
    fs::remove_all(dir);
    fs::create_directories(dir);
    splash::saveMesh(facingTri(), dir / "tri.mesh");
    splash::Scene s = triScene(splash::VertexColorMode::Baked);
    CHECK(splash::exportSplashpack(s, dir, dir / "black.splashpack").ok());
    s.settings.ambient = {0.25f, 0.25f, 0.25f};
    CHECK(splash::exportSplashpack(s, dir, dir / "grey.splashpack").ok());
    CHECK(roomtest::readAll(dir / "black.splashpack") != roomtest::readAll(dir / "grey.splashpack"));
}

// Saved only when not black, read back exactly, an explicit black is not kept
// as an unknown key, one undo step per edit.
void testAmbientSave() {
    const fs::path dir = g_outDir / "ambientsave";
    fs::remove_all(dir);
    fs::create_directories(dir);
    editor::Document d;
    d.reset(sample(), dir, "amb");
    CHECK(!d.save());
    CHECK(fileBytes(dir / "amb.scene").find("ambient") == std::string::npos);
    d.editSettings([](splash::SceneSettings& s) { s.ambient = {0.25f, 0.5f, 0.75f}; }, "ambcol");
    d.endMerge();
    CHECK(d.historySize() == 1);
    CHECK(!d.save());
    CHECK(fileBytes(dir / "amb.scene").find("\"ambient\"") != std::string::npos);
    editor::Document r;
    CHECK(!r.load(dir, "amb.scene"));
    CHECK((r.scene().settings.ambient == std::array<float, 3>{0.25f, 0.5f, 0.75f}));
    CHECK(d.undo() && (d.scene().settings.ambient == std::array<float, 3>{0, 0, 0}));

    std::string text = fileBytes(dir / "amb.scene");
    const size_t at = text.find("\"ambient\"");
    const size_t end = text.find(']', at);
    text.replace(at, end + 1 - at, "\"ambient\": [0, 0, 0]");
    { std::ofstream(dir / "black.scene", std::ios::binary) << text; }
    splash::Scene b = splash::loadScene(dir / "black.scene");
    CHECK((b.settings.ambient == std::array<float, 3>{0, 0, 0}));
    splash::saveScene(b, dir / "black2.scene");
    CHECK(fileBytes(dir / "black2.scene").find("ambient") == std::string::npos);
}

// A fixed camera bake goes stale when the ambient colour changes; black adds
// nothing to the hash, so bakes made before the setting stay current.
void testAmbientBakeHash() {
    splash::Scene s = triScene(splash::VertexColorMode::Baked);
    splash::Object cam = named("Cam");
    cam.fixedCamera.emplace();
    s.objects.insert(s.objects.begin(), cam);
    auto hashOf = [&]() {
        const std::vector<splash::FlatObject> flats = splash::flatten(s);
        return splash::bakeHash(s, flats, flats[0], {}, [](const std::string&) { return 0u; });
    };
    const uint32_t black = hashOf();
    s.settings.ambient = {0.1f, 0.1f, 0.1f};
    const uint32_t grey = hashOf();
    CHECK(black != grey);
    s.settings.ambient = {0, 0, 0};
    CHECK(hashOf() == black);
}

TEST(Ambient, testAmbientBake) { testAmbientBake(); }
TEST(Ambient, testAmbientExport) { testAmbientExport(); }
TEST(Ambient, testAmbientSave) { testAmbientSave(); }
TEST(Ambient, testAmbientBakeHash) { testAmbientBakeHash(); }
