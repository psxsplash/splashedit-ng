#include "compactmesh.hh"
#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

namespace {

// A flat n x n m floor of 1 m quads, 2 triangles each, the texture once on every quad.
void writeFloor(const fs::path& file, int n) {
    std::string positions, normals, uvs, indices;
    const auto add = [](std::string& s, const std::string& v) { s += (s.empty() ? "" : ",") + v; };
    int v = 0;
    for (int z = 0; z < n; z++)
        for (int x = 0; x < n; x++, v += 4) {
            for (int c = 0; c < 4; c++) {
                add(positions, std::to_string(x + (c & 1) - n / 2) + ",0," + std::to_string(z + (c >> 1) - n / 2));
                add(normals, "0,1,0");
                add(uvs, std::to_string(c & 1) + "," + std::to_string(c >> 1));
            }
            for (int k : {0, 2, 1, 1, 2, 3}) add(indices, std::to_string(v + k));
        }
    std::ofstream(file) << R"({"format": "splashedit-ng/mesh", "version": 1, "positions": [)" << positions
                        << R"(], "normals": [)" << normals << R"(], "uv": [)" << uvs << R"(], "submeshes": [[)"
                        << indices << "]]}";
}

splash::Object floorObject(const char* name, const char* mesh) {
    splash::Object o = named(name);
    splash::MeshComponent mc;
    mc.mesh = mesh;
    mc.materials.push_back({"t.png", {1, 1, 1, 1}, {}});
    mc.dynamicLighting = splash::DynamicLighting::Off;
    o.mesh = mc;
    return o;
}

std::vector<uint8_t> readAll(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {(std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()};
}

uint32_t objectFlags(const std::vector<uint8_t>& pack, size_t object) {
    uint32_t flags = 0;
    std::memcpy(&flags, &pack[object + 56], 4);
    return flags;
}

std::vector<uint8_t> withoutNormals(std::vector<uint8_t> tris) {
    for (size_t t = 0; t < tris.size(); t += splash::kTriBytes)
        std::fill_n(tris.begin() + ptrdiff_t(t) + 18, 6, uint8_t(0));
    return tris;
}

}  // namespace

// Tri records come back from a compact mesh as they went in.
TEST(CompactMesh, roundTrip) {
    // 500 triangles over 40 positions, 5 colours, 9 UV sets and 2 materials.
    std::vector<uint8_t> tris;
    uint32_t seed = 1;
    const auto next = [&seed](uint32_t n) {
        return (seed = seed * 1103515245u + 12345u) >> 16 & 0x7fff ? (seed >> 16 & 0x7fff) % n : 0;
    };
    for (int i = 0; i < 500; i++) {
        std::vector<uint8_t> t(splash::kTriBytes, 0);
        for (size_t c = 0; c < 3; c++) {
            const uint32_t p = next(40), colour = next(5);
            for (size_t b = 0; b < 6; b++) t[6 * c + b] = uint8_t(p * (b + 7) + 200 * b);
            for (size_t b = 0; b < 3; b++) t[24 + 4 * c + b] = uint8_t(255 - colour * (b + 1));
        }
        for (size_t b = 18; b < 24; b++) t[b] = uint8_t(next(256));
        const uint32_t face = next(9), material = face % 2;
        for (size_t b = 36; b < 42; b++) t[b] = uint8_t(face * 13 + b);
        for (size_t b = 44; b < 52; b++) t[b] = uint8_t(material * 91 + b);
        tris.insert(tris.end(), t.begin(), t.end());
    }
    for (bool normals : {false, true}) {
        const std::vector<uint8_t> mesh = splash::compactMesh(tris.data(), 500, normals);
        CHECK(mesh.size() > 12 + 500 * 8 &&
              mesh.size() <= 12 + 500 * 8 + 200 * 8 + 9 * 8 + 2 * 8 + 5 * 4 + (normals ? 500 * 6 : 0));
        CHECK(splash::expandCompactMesh(mesh.data(), mesh.size()) == (normals ? tris : withoutNormals(tris)));
        // Cut short, or with an index past its table: nothing, not a read past the end.
        CHECK(splash::expandCompactMesh(mesh.data(), mesh.size() - 1).empty());
        for (size_t at : {size_t(12), size_t(12 + 6), size_t(12 + 500 * 8 + 6)}) {
            std::vector<uint8_t> bad = mesh;
            bad[at] = bad[at + 1] = 0xff;
            CHECK(splash::expandCompactMesh(bad.data(), bad.size()).empty());
        }
    }
    // A normal for each corner sits in the bytes that are 0 above: a compact mesh would lose it.
    for (size_t b : {27, 31, 35, 42, 43}) {
        std::vector<uint8_t> smooth = tris;
        smooth[splash::kTriBytes * 499 + b] = 1;
        CHECK(splash::compactMesh(smooth.data(), 500, true).empty());
    }
    // Nothing shared: the records are smaller, so there is no compact mesh.
    CHECK(splash::compactMesh(tris.data(), 1, false).empty());
    CHECK(splash::compactMesh(tris.data(), 0, false).empty());
}

// A scene over the limit has compact meshes in its pack, with the triangles the
// plain one has; one under it is the pack it always was.
TEST(CompactMesh, exported) {
    const fs::path dir = g_outDir / "compactmesh";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "out", ec);
    writeFloor(dir / "large.mesh", 35);
    writeFloor(dir / "small.mesh", 6);
    splash::Image img;
    img.width = img.height = 16;
    img.pixels.assign(256, splash::Image::Px{1, 1, 1, 1});
    splash::savePng(img, dir / "t.png");

    splash::Scene scene;
    scene.objects.push_back(floorObject("Large", "large.mesh"));
    const splash::ExportResult plain = splash::exportSplashpack(scene, dir, dir / "out" / "plain.splashpack");
    CHECK(plain.ok() && plain.stats.triangles == 2450 && plain.stats.compactMeshes == 0);
    CHECK(plain.stats.meshBytes == 2450 * 52 && plain.stats.triBytes == 2450 * 52 &&
          plain.stats.meshBytes <= splash::kCompactAboveBytes);
    const std::vector<uint8_t> p = readAll(dir / "out" / "plain.splashpack");
    CHECK(p.size() > 156 + 92 && p[2] == 27);

    // 72 more triangles, a shiny one of the same and one lit at run time.
    scene.objects.push_back(floorObject("Small", "small.mesh"));
    scene.objects.push_back(floorObject("Shiny", "small.mesh"));
    scene.objects.back().mesh->materials[0].shine.texture = "t.png";
    scene.objects.push_back(floorObject("Lit", "small.mesh"));
    scene.objects.back().mesh->dynamicLighting = splash::DynamicLighting::On;
    scene.objects.push_back(named("Lamp"));
    scene.objects.back().light = splash::LightComponent{};
    scene.objects.back().light->runtime = true;
    const splash::ExportResult r = splash::exportSplashpack(scene, dir, dir / "out" / "compact.splashpack");
    CHECK(r.ok() && r.stats.triangles == 2450 + 3 * 72 && r.stats.compactMeshes == 3);
    CHECK(r.stats.triBytes == (2450 + 3 * 72) * 52 && r.stats.meshBytes < r.stats.triBytes / 3);
    const std::vector<uint8_t> c = readAll(dir / "out" / "compact.splashpack");
    const size_t objects = 184;
    CHECK(c.size() > objects + 4 * 92 && c[2] == splash::kCompactMeshVersion);
    if (p.size() <= 156 + 92 || c.size() <= objects + 4 * 92) return;

    gpudump::TagScene tags;
    std::string err;
    CHECK(gpudump::parseTagScene(c, tags, &err) && tags.objects.size() == 4);
    if (tags.objects.size() != 4) return;
    std::map<std::string, size_t> at;
    for (size_t i = 0; i < 4; i++) at[tags.objects[i].name] = objects + 92 * i;
    CHECK(at.size() == 4);
    for (const auto& [name, object] : at)
        CHECK(((objectFlags(c, object) & splash::kCompactMeshFlag) != 0) == (name != "Shiny"));
    CHECK(splash::packTriangles(p, 156).size() == 2450 * 52);
    CHECK(splash::packTriangles(c, at["Large"]) == withoutNormals(splash::packTriangles(p, 156)));
    const std::vector<uint8_t> shiny = splash::packTriangles(c, at["Shiny"]), lit = splash::packTriangles(c, at["Lit"]);
    CHECK(shiny.size() == 72 * 52 && shiny != withoutNormals(shiny));
    CHECK(lit.size() == 72 * 52 && lit != withoutNormals(lit));
    CHECK(splash::packTriangles(c, at["Small"]).size() == 72 * 52);
}
