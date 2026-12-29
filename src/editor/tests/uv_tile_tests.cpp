#include "test_helpers.hh"
#include "uvtile.hh"

using namespace edtest;

namespace fs = std::filesystem;

// splashedit-ng#474: one 4 m quad whose UVs run 0..4 (the texture repeats 4
// times each way) exports as the 32 pieces a 4 x 4 grid of 1 m quads with
// UVs 0..1 makes, each covering its own 1 m cell of the quad; the mesh row
// counts what is exported.
void testUvTileQuad() {
    const fs::path dir = g_outDir / "uvtile";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "out", ec);
    {
        std::ofstream m(dir / "quad.mesh");
        m << R"({"format": "splashedit-ng/mesh", "version": 1, "positions": [-2,0,-2, -2,0,2, 2,0,-2, 2,0,2],
                "normals": [0,1,0, 0,1,0, 0,1,0, 0,1,0], "uv": [0,0, 0,4, 4,0, 4,4], "submeshes": [[0,1,2, 2,1,3]]})";
    }
    splash::Image img;
    img.width = img.height = 16;
    img.pixels.assign(256, splash::Image::Px{1, 1, 1, 1});
    splash::savePng(img, dir / "t.png");

    splash::Scene scene;
    splash::Object quad = named("Quad");
    splash::MeshComponent mc;
    mc.mesh = "quad.mesh";
    mc.materials.push_back({"t.png", {1, 1, 1, 1}, {}});
    mc.vertexColors = splash::VertexColorMode::Flat;
    quad.mesh = mc;
    scene.objects.push_back(quad);
    splash::saveScene(scene, dir / "s.scene");

    splash::ExportResult r = splash::exportSplashpack(scene, dir, dir / "out" / "scene.splashpack");
    CHECK(r.ok());
    CHECK(r.stats.triangles == 32);
    std::ifstream in(dir / "out" / "scene.splashpack", std::ios::binary);
    const std::vector<uint8_t> pack((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    // The one game object record follows the 156-byte header (no Lua files):
    // meshOffset at +0, polyCount at +52; then 52-byte Tris.
    CHECK(pack.size() > 156 + 92);
    if (pack.size() <= 156 + 92) return;
    uint32_t at = 0;
    uint16_t count = 0;
    std::memcpy(&at, &pack[156], 4);
    std::memcpy(&count, &pack[156 + 52], 2);
    CHECK(count == 32 && at + size_t(count) * 52 <= pack.size());
    if (count != 32 || at + size_t(count) * 52 > pack.size()) return;
    const float gte = scene.settings.gteScaling;
    const int cell = splash::toPsxCoord(1.0f, gte), lo = splash::toPsxCoord(-2.0f, gte);
    std::set<std::pair<int, int>> cells;
    double area = 0;
    bool fits = true, uvIn = true;
    for (size_t t = 0; t < count; t++) {
        int16_t v[9];
        std::memcpy(v, &pack[at + t * 52], sizeof v);
        int mnx = v[0], mxx = v[0], mnz = v[2], mxz = v[2];
        for (int k = 1; k < 3; k++) {
            mnx = std::min(mnx, int(v[k * 3])), mxx = std::max(mxx, int(v[k * 3]));
            mnz = std::min(mnz, int(v[k * 3 + 2])), mxz = std::max(mxz, int(v[k * 3 + 2]));
        }
        // Each piece lies in one 1 m cell (one copy of the texture), up to the fixed-point rounding.
        const int cx = (mnx - lo + 1) / cell, cz = (mnz - lo + 1) / cell;
        fits &= mxx <= lo + (cx + 1) * cell + 1 && mxz <= lo + (cz + 1) * cell + 1;
        cells.insert({cx, cz});
        area += 0.5 * std::fabs(double(v[3] - v[0]) * (v[8] - v[2]) - double(v[5] - v[2]) * (v[6] - v[0]));
        for (int k = 0; k < 3; k++)
            uvIn &= pack[at + t * 52 + 36 + size_t(k) * 2] <= 15 && pack[at + t * 52 + 37 + size_t(k) * 2] <= 15;
    }
    CHECK(fits);
    CHECK(uvIn);
    CHECK(cells.size() == 16);
    // The pieces tile the quad once: no piece is the whole face drawn again.
    const double whole = double(4 * cell) * double(4 * cell);
    CHECK(std::fabs(area - whole) < whole * 0.01);

    // The scene tree and inspector count the exported triangles.
    editor::Document doc;
    CHECK(!doc.load(dir, dir / "s.scene"));
    const editor::MeshInfo* mi = doc.mesh("quad.mesh");
    CHECK(mi && mi->status == editor::AssetStatus::Ok && mi->triangles == 2);
    if (mi) {
        CHECK(editor::exportedTriangles(*mi, mc) == 32);
        splash::MeshComponent flat = mc;
        flat.materials[0].texture.clear();
        CHECK(editor::exportedTriangles(*mi, flat) == 2);  // untextured: nothing is cut
    }
}

TEST(UvTile, testUvTileQuad) { testUvTileQuad(); }
