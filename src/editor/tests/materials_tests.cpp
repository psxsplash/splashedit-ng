#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

namespace {

using roomtest::readAll;

}  // namespace

// couldBe4bpp over every material: true only when each textured material's
// texture reads and fits 16 colours, and together they shrink at 4 bpp.
void testMaterials4bpp() {
    const fs::path dir = g_outDir / "materials4bpp";
    fs::remove_all(dir);
    fs::create_directories(dir);
    auto png = [&](const char* name, int colours) {
        splash::Image img;
        img.width = img.height = 32;
        img.pixels.resize(32 * 32);
        for (size_t i = 0; i < img.pixels.size(); i++)
            img.pixels[i] = splash::Image::Px{float(i % size_t(colours)) / float(colours), 0.25f, 0.5f, 1};
        splash::savePng(img, dir / name);
    };
    png("two.png", 2);
    png("four.png", 4);
    png("many.png", 64);
    splash::Mesh quad;
    quad.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}};
    quad.normals.assign(4, {0, 0, 1});
    quad.submeshes = {{0, 1, 2}, {1, 3, 2}};
    splash::saveMesh(quad, dir / "quad.mesh");

    auto mesh = [](std::vector<std::string> textures) {
        splash::Object o = named("M");
        o.mesh.emplace();
        o.mesh->mesh = "quad.mesh";
        o.mesh->bitDepth = splash::BitDepth::Bpp16;
        for (const std::string& t : textures) o.mesh->materials.push_back({t, {1, 1, 1, 1}, {}});
        return o;
    };
    splash::Scene s;
    s.objects.push_back(mesh({"two.png", "four.png"}));   // 0: both fit
    s.objects.push_back(mesh({"two.png", "many.png"}));   // 1: the second has 64 colours
    s.objects.push_back(mesh({"two.png", "gone.png"}));   // 2: the second is missing
    s.objects.push_back(mesh({"two.png", ""}));           // 3: one textured, one plain
    s.objects.push_back(mesh({"", ""}));                  // 4: none textured
    s.objects.push_back(mesh({"many.png", "two.png"}));   // 5: the first fails
    editor::Document d;
    d.reset(s, dir);
    const editor::MeshInfo* mi = d.mesh("quad.mesh");
    CHECK(mi && mi->status == editor::AssetStatus::Ok && mi->submeshes == 2 && mi->triangles == 2);
    CHECK(d.texture("many.png") && d.texture("many.png")->colors15 > 16);
    CHECK(d.couldBe4bpp(*d.object({0})->mesh));
    CHECK(!d.couldBe4bpp(*d.object({1})->mesh));
    CHECK(!d.couldBe4bpp(*d.object({2})->mesh));
    CHECK(d.couldBe4bpp(*d.object({3})->mesh));
    CHECK(!d.couldBe4bpp(*d.object({4})->mesh));
    CHECK(!d.couldBe4bpp(*d.object({5})->mesh));
    CHECK(d.hasWarning(*d.object({0})));
    d.edit({0}, [](splash::Object& ob) { ob.mesh->bitDepth = splash::BitDepth::Bpp4; });
    CHECK(!d.couldBe4bpp(*d.object({0})->mesh));

    // meshTextureBytes: a texture used twice counts once, and a palette group
    // takes one CLUT for all its members.
    const editor::TextureInfo* two = d.texture("two.png");
    const editor::TextureInfo* four = d.texture("four.png");
    CHECK(two && four && two->clutBytes8 == 8 && four->clutBytes8 == 8 && four->clutBytes4 == 8);
    CHECK(two->vramBytes8 > two->clutBytes8 && two->clutBytesAt(splash::BitDepth::Bpp16) == 0);
    using BD = splash::BitDepth;
    splash::MeshComponent g = *d.object({0})->mesh;
    g.bitDepth = BD::Bpp8;
    CHECK(d.meshTextureBytes(g) == two->vramBytes8 + four->vramBytes8);
    for (splash::Material& mat : g.materials) mat.paletteGroup = "walls";
    CHECK(d.meshTextureBytes(g) == two->vramBytes8 + four->vramBytes8 - 8);
    CHECK(d.meshTextureBytes(g, BD::Bpp4) == two->vramBytes4 + four->vramBytes4 - 8);
    CHECK(d.meshTextureBytes(g, BD::Bpp16) == two->vramBytes16 + four->vramBytes16);
    g.materials[1].paletteGroup = "floor";
    CHECK(d.meshTextureBytes(g) == two->vramBytes8 + four->vramBytes8);
    g.materials[1].paletteGroup = "walls";
    g.materials[1].bitDepth = BD::Bpp4;  // another depth: its own CLUT
    CHECK(d.meshTextureBytes(g) == two->vramBytes8 + four->vramBytes4);
    g.materials[1] = g.materials[0];
    CHECK(d.meshTextureBytes(g) == two->vramBytes8);
    g.materials.push_back({"gone.png", {1, 1, 1, 1}, {}});
    CHECK(d.meshTextureBytes(g) == two->vramBytes8);
    // Members of different palette sizes: the group's CLUT is the largest one.
    const editor::TextureInfo* many = d.texture("many.png");
    CHECK(many && many->clutBytes8 > two->clutBytes8);
    g.materials[1].texture = "many.png";
    CHECK(d.meshTextureBytes(g) == two->vramBytes8 + many->vramBytes8 - two->clutBytes8);
}

// A palette group at 4 bpp shares one 16-colour CLUT, so couldBe4bpp counts
// the union of the group's colours: this mesh's members and the textures
// already in that group at 4 bpp.
void testMaterials4bppGroup() {
    const fs::path dir = g_outDir / "materials4bppgroup";
    fs::remove_all(dir);
    fs::create_directories(dir);
    // Ten reds on exact 5-bit steps, from `first`; `holes` adds transparent texels.
    auto png = [&](const char* name, int first, bool holes) {
        splash::Image img;
        img.width = img.height = 32;
        img.pixels.resize(32 * 32);
        for (size_t i = 0; i < img.pixels.size(); i++)
            img.pixels[i] = splash::Image::Px{float(first + int(i % 10)) / 31.f, 8 / 31.f, 16 / 31.f, 1};
        if (holes)
            for (size_t i = 0; i < img.pixels.size(); i += 7) img.pixels[i].a = 0;
        splash::savePng(img, dir / name);
    };
    png("lo.png", 0, false);      // reds 0..9
    png("hi.png", 20, false);     // reds 20..29, disjoint from lo
    png("mid.png", 4, false);     // reds 4..13, shares 6 with lo
    png("hiholes.png", 20, true); // reds 20..29 plus transparent
    splash::Mesh quad;
    quad.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}};
    quad.normals.assign(4, {0, 0, 1});
    quad.submeshes = {{0, 1, 2}, {1, 3, 2}};
    splash::saveMesh(quad, dir / "quad.mesh");

    using BD = splash::BitDepth;
    auto mesh = [](BD depth, std::vector<std::pair<std::string, std::string>> mats) {
        splash::Object o = named("M");
        o.mesh.emplace();
        o.mesh->mesh = "quad.mesh";
        o.mesh->bitDepth = depth;
        for (const auto& [tex, group] : mats) {
            o.mesh->materials.push_back({tex, {1, 1, 1, 1}, {}});
            o.mesh->materials.back().paletteGroup = group;
        }
        return o;
    };

    // One mesh, its materials in one group or none.
    {
        splash::Scene s;
        s.objects.push_back(mesh(BD::Bpp16, {{"lo.png", "G"}, {"hi.png", "G"}}));   // 0: 20 colours in G
        s.objects.push_back(mesh(BD::Bpp16, {{"lo.png", ""}, {"hi.png", ""}}));     // 1: no group
        s.objects.push_back(mesh(BD::Bpp16, {{"lo.png", "G"}, {"mid.png", "G"}}));  // 2: 14 colours in G
        editor::Document d;
        d.reset(s, dir);
        for (const char* t : {"lo.png", "hi.png", "mid.png"})
            CHECK(d.texture(t) && d.texture(t)->colors15 == 10 && d.texture(t)->colorSet.size() == 10 && !d.texture(t)->holes);
        CHECK(!d.couldBe4bpp(*d.object({0})->mesh));  // (a)
        CHECK(d.couldBe4bpp(*d.object({1})->mesh));   // (b)
        CHECK(d.couldBe4bpp(*d.object({2})->mesh));   // (c)
    }
    // Another mesh already holds the group at 4 bpp: converting joins it.
    auto crossMesh = [&](const char* tex, const char* group) {
        splash::Scene s;
        s.objects.push_back(mesh(BD::Bpp4, {{"lo.png", "G"}}));
        s.objects.push_back(mesh(BD::Bpp16, {{tex, group}}));
        editor::Document d;
        d.reset(s, dir);
        CHECK(d.texture("lo.png") && d.texture("lo.png")->colorSet.size() == 10);
        return d.couldBe4bpp(*d.object({1})->mesh);
    };
    CHECK(!crossMesh("hi.png", "G"));  // (d)
    CHECK(crossMesh("hi.png", "H"));   // (e)
    CHECK(crossMesh("hiholes.png", "G"));  // (f): another cutout, another group
    {
        splash::Scene s;
        s.objects.push_back(mesh(BD::Bpp16, {{"hiholes.png", "G"}}));
        editor::Document d;
        d.reset(s, dir);
        const editor::TextureInfo* h = d.texture("hiholes.png");
        CHECK(h && h->holes && h->colors15 == 11 && h->colorSet.size() == 11);
    }
}

// hashSceneId matches Unity's HashSceneId: FNV-1a over the low byte of each
// UTF-16 unit. Expected values from a Python run of that formula on
// str.encode('utf-16-le').
void testSceneNetworkId() {
    CHECK(splash::hashSceneId("") == 0);
    CHECK(splash::hashSceneId("lobby") == 0x1c5a0ed3u);
    CHECK(splash::hashSceneId("\xc3\xa9t\xc3\xa9") == 0xa39e1b7bu);  // "été": one unit per letter
    CHECK(splash::hashSceneId("a\xf0\x9f\x98\x80") == 0x2cb0f1f9u);  // U+1F600: a surrogate pair
    editor::Document d;
    d.editSettings([](splash::SceneSettings& st) { st.networkId = "lobby"; });
    CHECK(d.scene().settings.networkId == "lobby");
    CHECK(d.undo());
    CHECK(d.scene().settings.networkId.empty());
}

// uvTextureSlot numbers a mesh's distinct textures in material order (an
// untextured material has none, a repeated image keeps its first number), the
// numbering the exporter compares uvOffsetMaterial against.
void testUvOffsetSlots() {
    splash::MeshComponent mc;
    auto mat = [](const char* t) {
        splash::Material m;
        m.texture = t;
        return m;
    };
    mc.materials = {mat(""), mat("a.png"), mat("b.png"), mat("a.png")};
    CHECK(splash::uvTextureSlot(mc, 0) == -1);
    CHECK(splash::uvTextureSlot(mc, 1) == 0);
    CHECK(splash::uvTextureSlot(mc, 2) == 1);
    CHECK(splash::uvTextureSlot(mc, 3) == 0);
    CHECK(splash::uvTextureSlot(mc, 4) == -1);
    CHECK((splash::uvOffsetMaterials(mc, 0) == std::vector<size_t>{1, 3}));
    CHECK((splash::uvOffsetMaterials(mc, 1) == std::vector<size_t>{2}));
    CHECK(splash::uvOffsetMaterials(mc, 2).empty());
    CHECK(splash::uvOffsetMaterials(mc, -1).empty());
    mc.materials = {mat(""), mat("")};
    CHECK(splash::uvOffsetMaterials(mc, 0).empty());
}

// Mesh textures with texels under half alpha export cutout: the hole is VRAM
// word 0 (what the GPU skips); an image without one exports as before.
void testMeshAlpha() {
    namespace fs = std::filesystem;
    auto image = [](int w, int h, auto px) {
        splash::Image img;
        img.width = w, img.height = h;
        img.pixels.resize(size_t(w) * h);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) img.pixels[size_t(y) * w + x] = px(x, h - 1 - y);  // top row first
        return img;
    };
    // Top-left texel a hole, the next one opaque black, the rest a gradient.
    const splash::Image holed = image(16, 16, [](int x, int y) {
        if (x == 0 && y == 0) return splash::Image::Px{1, 1, 1, 0};
        if (x == 1 && y == 0) return splash::Image::Px{0, 0, 0, 1};
        return splash::Image::Px{float(x) / 15.f, float(y) / 15.f, 0.5f, 1};
    });
    const splash::Image opaque = image(16, 16, [](int x, int y) {
        return splash::Image::Px{float(x) / 15.f, float(y) / 15.f, 0.5f, x == 0 && y == 0 ? 0.5f : 1.f};  // 0.5 is not a hole
    });
    CHECK(splash::hasCutoutTexels(holed));
    CHECK(!splash::hasCutoutTexels(opaque));
    splash::Image almost = opaque;
    almost.pixels[7].a = 0.49f;
    CHECK(splash::hasCutoutTexels(almost));

    const fs::path dir = g_outDir / "meshalpha";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "out", ec);
    fs::copy_file(fs::path(SPLASHEDIT_SOURCE_DIR) / "examples/courtyard/meshes/crate.mesh", dir / "crate.mesh", ec);
    splash::savePng(holed, dir / "holed.png");
    splash::savePng(opaque, dir / "opaque.png");

    auto exportOne = [&](const char* tex, splash::BitDepth depth, splash::ExportStats::TexturePlacement& t, std::vector<uint16_t>& vram) {
        splash::Scene scene;
        splash::Object o = named("Quad");
        splash::MeshComponent m;
        m.mesh = "crate.mesh";
        m.materials.push_back({tex, {1, 1, 1, 1}, {}});
        m.bitDepth = depth;
        o.mesh = m;
        scene.objects.push_back(o);
        splash::ExportResult r = splash::exportSplashpack(scene, dir, dir / "out" / "scene.splashpack");
        CHECK(r.ok() && r.stats.textures.size() == 1);
        if (!r.ok() || r.stats.textures.size() != 1) return false;
        t = r.stats.textures[0];
        vram = vramFromFile(dir / "out" / "scene.vram");
        CHECK(!vram.empty());
        return !vram.empty();
    };
    splash::ExportStats::TexturePlacement t;
    std::vector<uint16_t> vram;
    auto at = [&](int x, int y) { return vram[size_t(y) * 1024 + x]; };

    if (exportOne("holed.png", splash::BitDepth::Bpp16, t, vram)) {
        CHECK(t.cutout);
        CHECK(at(t.x, t.y) == 0x0000);      // the hole
        CHECK(at(t.x + 1, t.y) == 0x8000);  // opaque black stays drawn
        int zeros = 0;
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++) zeros += at(t.x + x, t.y + y) == 0;
        CHECK(zeros == 1);
    }
    if (exportOne("holed.png", splash::BitDepth::Bpp8, t, vram)) {
        CHECK(t.cutout);
        CHECK(at(t.clutX, t.clutY) == 0);           // CLUT entry 0 is the transparent word
        CHECK((at(t.x, t.y) & 0xff) == 0);          // the hole's index
        CHECK(((at(t.x, t.y) >> 8) & 0xff) != 0);   // black is a real colour
        CHECK(at(t.clutX + ((at(t.x, t.y) >> 8) & 0xff), t.clutY) == 0x8000);
    }
    // No hole: byte for byte what convertTexture(img, depth, false) makes.
    for (splash::BitDepth depth : {splash::BitDepth::Bpp4, splash::BitDepth::Bpp8, splash::BitDepth::Bpp16}) {
        if (!exportOne("opaque.png", depth, t, vram)) continue;
        CHECK(!t.cutout);
        const splash::PsxTexture want = splash::convertTexture(splash::loadImage(dir / "opaque.png"), depth, false);
        bool same = true;
        for (int y = 0; y < want.height; y++)
            for (int x = 0; x < want.quantizedWidth; x++) same &= at(t.x + x, t.y + y) == want.word(x, y);
        for (size_t i = 0; i < want.palette.size(); i++) same &= at(t.clutX + int(i), t.clutY) == want.palette[i];
        CHECK(same);
        if (!same) std::fprintf(stderr, "mesh alpha: an opaque texture changed at %d bpp\n", int(depth));
    }
}

// Per-material bit depth (#229): a material's own depth round-trips through
// the scene file (a material without one writes no key), an object drawing
// one image at two depths exports two textures with each material's
// triangles on its own, and a depth that is not 4, 8 or 16 fails to load.
void testMaterialDepth() {
    using namespace roomtest;
    const fs::path dir = g_outDir / "matdepth";
    fs::remove_all(dir);
    fs::create_directories(dir / "out");
    splash::Image img;
    img.width = img.height = 16;
    for (int i = 0; i < 16 * 16; i++) img.pixels.push_back({float(i % 16) / 15.f, float(i / 16) / 15.f, 0.5f, 1});
    splash::savePng(img, dir / "img.png");
    // Two one-triangle parts: part 0 at y 0, part 1 at y 0.5.
    splash::Mesh two;
    two.positions = {{0, 0, 0}, {1, 0, 0}, {0, 0, 1}, {0, 0.5f, 0}, {1, 0.5f, 0}, {0, 0.5f, 1}};
    two.normals.assign(6, {0, 1, 0});
    two.uv = {{0, 0}, {1, 0}, {0, 1}, {0, 0}, {1, 0}, {0, 1}};
    two.submeshes = {{0, 1, 2}, {3, 4, 5}};
    splash::saveMesh(two, dir / "two.mesh");

    splash::Scene s;
    splash::Object o = named("Two");
    splash::MeshComponent m;
    m.mesh = "two.mesh";
    m.bitDepth = splash::BitDepth::Bpp4;
    m.materials = {{"img.png", {1, 1, 1, 1}, {}}, {"img.png", {1, 1, 1, 1}, {}}};
    m.materials[0].bitDepth = splash::BitDepth::Bpp16;
    o.mesh = m;
    s.objects.push_back(o);
    CHECK(splash::materialDepth(m, m.materials[0]) == splash::BitDepth::Bpp16);
    CHECK(splash::materialDepth(m, m.materials[1]) == splash::BitDepth::Bpp4);

    // (i) Round trip: the key on the overriding material only, not in extra.
    splash::saveScene(s, dir / "a.scene");
    const std::string a = readAll(dir / "a.scene");
    size_t keys = 0;
    for (size_t at = a.find("\"bitDepth\""); at != std::string::npos; at = a.find("\"bitDepth\"", at + 1)) keys++;
    CHECK(keys == 2);  // the component's and material 0's
    const splash::Scene l = splash::loadScene(dir / "a.scene");
    CHECK(l.objects.size() == 1 && l.objects[0].mesh && l.objects[0].mesh->materials.size() == 2);
    if (l.objects.size() == 1 && l.objects[0].mesh && l.objects[0].mesh->materials.size() == 2) {
        const splash::MeshComponent& lm = *l.objects[0].mesh;
        CHECK(lm.bitDepth == splash::BitDepth::Bpp4);
        CHECK(lm.materials[0].bitDepth == splash::BitDepth::Bpp16 && lm.materials[0].extra.empty());
        CHECK(!lm.materials[1].bitDepth && lm.materials[1].extra.empty());
        splash::saveScene(l, dir / "b.scene");
        CHECK(readAll(dir / "b.scene") == a);
    }
    splash::Scene plain = s;
    plain.objects[0].mesh->materials[0].bitDepth.reset();
    splash::saveScene(plain, dir / "plain.scene");
    const std::string p = readAll(dir / "plain.scene");
    CHECK(p.find("\"bitDepth\"") != std::string::npos && p.find("\"bitDepth\"", p.find("\"bitDepth\"") + 1) == std::string::npos);

    // (ii) Export: two copies of img.png, 16 and 4 bpp, each part on its own.
    splash::ExportResult r = splash::exportSplashpack(s, dir, dir / "out" / "scene.splashpack");
    CHECK(r.ok());
    CHECK(r.stats.textures.size() == 2);
    std::multiset<int> depths;
    for (const auto& t : r.stats.textures) depths.insert(t.bitDepth);
    CHECK((depths == std::multiset<int>{4, 16}));
    if (r.ok()) {
        const std::string b = readAll(dir / "out" / "scene.splashpack");
        const size_t obj = 156 + 8 * size_t(rd16(b, 4));
        const size_t tris = size_t(rd32(b, obj));
        CHECK(rd16(b, 6) == 1 && rd16(b, obj + 52) == 2);
        int seen = 0;
        for (size_t i = 0; i < 2 && tris + 52 * (i + 1) <= b.size(); i++) {
            const size_t t = tris + 52 * i;
            const int mode = (rd16(b, t + 44) >> 7) & 3;  // 0 = 4 bpp, 2 = 16 bpp
            const bool part0 = rdi16(b, t + 2) == 0;     // vertex 0's y
            CHECK(mode == (part0 ? 2 : 0));
            seen |= part0 ? 1 : 2;
        }
        CHECK(seen == 3);
    }

    // (iii) A depth that is not 4, 8 or 16.
    std::string bad = a;
    const size_t at16 = bad.find("\"bitDepth\": 16");
    CHECK(at16 != std::string::npos);
    if (at16 != std::string::npos) {
        bad.replace(at16, 14, "\"bitDepth\": 7");
        std::ofstream(dir / "bad.scene", std::ios::binary) << bad;
        std::string err;
        try {
            splash::loadScene(dir / "bad.scene");
        } catch (const std::exception& e) {
            err = e.what();
        }
        CHECK(err.find("bitDepth must be 4, 8 or 16") != std::string::npos);
    }
}

// Palette sidecars (<image>.palette.json): each palette file reader on a small fixture, the .bin
// writer, the sidecar's errors, cycle resolution, conversion onto a fixed palette, and the exact
// bytes the export writes for a cycled CLUT (pad bit 0, clutOffset, the record after the table).
void testPaletteSidecar() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "palsidecar";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "out", ec);
    auto put = [&](const char* name, const std::string& bytes) {
        std::ofstream o(dir / name, std::ios::binary);
        o.write(bytes.data(), std::streamsize(bytes.size()));
    };
    // What an 8-bit colour becomes: 5-bit channels, black kept drawn as 0x8000.
    auto word = [](int r, int g, int b) {
        auto c5 = [](int c) { return uint16_t(std::lround(c / 255.0 * 31.0)); };
        uint16_t w = uint16_t((c5(b) << 10) | (c5(g) << 5) | c5(r));
        return w ? w : uint16_t(0x8000);
    };
    auto throws = [](auto fn) {
        try {
            fn();
        } catch (const std::exception&) {
            return true;
        }
        return false;
    };
    const int rgb[4][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {0, 0, 0}};
    std::vector<uint16_t> four;
    for (auto& c : rgb) four.push_back(word(c[0], c[1], c[2]));

    // .act: 768 bytes, and 772 with a big-endian colour count trailer.
    std::string act(768, '\0');
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 3; k++) act[size_t(i * 3 + k)] = char(rgb[i][k]);
    put("p.act", act);
    std::vector<uint16_t> a = splash::readPaletteFile(dir / "p.act");
    CHECK(a.size() == 256 && std::equal(four.begin(), four.end(), a.begin()) && a[4] == 0x8000);
    put("p4.act", act + std::string("\x00\x04\xff\xff", 4));
    CHECK(splash::readPaletteFile(dir / "p4.act") == four);
    put("short.act", act.substr(0, 700));
    CHECK(throws([&] { splash::readPaletteFile(dir / "short.act"); }));
    // JASC .pal, CRLF line ends.
    put("p.pal", "JASC-PAL\r\n0100\r\n4\r\n255 0 0\r\n0 255 0\r\n0 0 255\r\n0 0 0\r\n");
    CHECK(splash::readPaletteFile(dir / "p.pal") == four);
    put("bad.pal", "JASC-PAL\n0100\n5\n255 0 0\n");
    CHECK(throws([&] { splash::readPaletteFile(dir / "bad.pal"); }));
    put("nothdr.pal", "RIFF....");
    CHECK(throws([&] { splash::readPaletteFile(dir / "nothdr.pal"); }));
    // GIMP .gpl with its header lines, a comment and names.
    put("p.gpl", "GIMP Palette\nName: test\nColumns: 4\n#\n255   0   0\tRed\n  0 255   0\tGreen\n  0   0 255\n  0   0   0 Black\n");
    CHECK(splash::readPaletteFile(dir / "p.gpl") == four);
    put("bad.gpl", "GIMP Palette\n255 0\n");
    CHECK(throws([&] { splash::readPaletteFile(dir / "bad.gpl"); }));
    // Raw .bin: words verbatim, STP bits and the transparent word included; the writer round trips.
    const std::vector<uint16_t> raw = {0x0000, 0x8000, 0x7fff, 0x801f, 0x1234};
    splash::writePaletteBin(dir / "p.bin", raw);
    CHECK(fs::file_size(dir / "p.bin", ec) == 10);
    CHECK(splash::readPaletteFile(dir / "p.bin") == raw);
    put("odd.bin", std::string("\x01\x02\x03", 3));
    CHECK(throws([&] { splash::readPaletteFile(dir / "odd.bin"); }));
    put("big.bin", std::string(514, '\x01'));
    CHECK(throws([&] { splash::readPaletteFile(dir / "big.bin"); }));
    // PNG strip, one pixel high; a transparent pixel is the transparent word.
    splash::Image strip;
    strip.width = 5, strip.height = 1;
    strip.pixels = {{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}, {0, 0, 0, 1}, {1, 1, 1, 0}};
    splash::savePng(strip, dir / "p.png");
    std::vector<uint16_t> fromPng = four;
    fromPng.push_back(0);
    CHECK(splash::readPaletteFile(dir / "p.png") == fromPng);
    strip.height = 2, strip.width = 2;
    strip.pixels.resize(4);
    splash::savePng(strip, dir / "tall.png");
    CHECK(throws([&] { splash::readPaletteFile(dir / "tall.png"); }));
    put("p.xyz", "x");
    CHECK(throws([&] { splash::readPaletteFile(dir / "p.xyz"); }));

    // Sidecar parsing.
    const fs::path sc = dir / "t.png.palette.json";
    CHECK(splash::paletteSidecarPath(dir / "t.png") == sc);
    splash::PaletteSidecar side = splash::parsePaletteSidecar(
        R"({"version":1,"source":"file","file":"p.gpl","entries":{"2":"#ffffff","3":{"color":"#ff0000","stp":true}},)"
        R"("cycles":[{"first":0,"count":3,"stepSeconds":0.25},{"first":3,"count":2,"stepSeconds":1,"direction":-1}]})",
        sc);
    CHECK(side.fromFile && side.file == dir / "p.gpl");
    CHECK(side.entries.size() == 2 && side.entries[2] == 0x7fff && side.entries[3] == (word(255, 0, 0) | 0x8000));
    CHECK(side.cycles.size() == 2 && side.cycles[0].direction == 1 && side.cycles[1].direction == -1);
    for (const char* bad : {R"({"source":"quantize"})", R"({"version":2})", R"({"version":1,"source":"x"})",
                            R"({"version":1,"source":"file"})", R"({"version":1,"entries":{"300":"#000000"}})",
                            R"({"version":1,"entries":{"a":"#000000"}})", R"({"version":1,"entries":{"1":"#00000"}})",
                            R"({"version":1,"entries":{"1":{"color":"#000000","stp":1}}})",
                            R"({"version":1,"cycles":[{"first":0,"count":2}]})", R"({"version":1,"cycles":{}})", "[1]",
                            "{not json"})
        CHECK(throws([&] { splash::parsePaletteSidecar(bad, sc); }));

    // Cycle resolution: 1/7680 s units, the engine's checks.
    auto spec = [](int first, int count, double s, int dir = 1) { return splash::PaletteCycleSpec{first, count, s, dir}; };
    std::vector<splash::ClutCycle> cy = splash::resolveCycles({spec(0, 18, 0.25), spec(18, 2, 1.0 / 30, -1)}, 20);
    CHECK(cy.size() == 2 && cy[0].first == 0 && cy[0].count == 18 && cy[0].period == 1920 && cy[0].direction == 1);
    CHECK(cy[1].period == 256 && cy[1].direction == -1);
    CHECK(splash::resolveCycles({spec(0, 2, 65535 / 7680.0)}, 4)[0].period == 65535);
    CHECK(splash::resolveCycles({spec(0, 2, 1e-6)}, 4)[0].period == 1);
    CHECK(throws([&] { splash::resolveCycles({spec(0, 2, 8.6)}, 4); }));
    CHECK(throws([&] { splash::resolveCycles({spec(0, 2, 0)}, 4); }));
    CHECK(throws([&] { splash::resolveCycles({spec(3, 2, 1)}, 4); }));  // past the palette
    CHECK(throws([&] { splash::resolveCycles({spec(0, 1, 1)}, 4); }));
    CHECK(throws([&] { splash::resolveCycles({spec(0, 2, 1, 0)}, 4); }));
    CHECK(throws([&] { splash::resolveCycles({spec(0, 3, 1), spec(2, 2, 1)}, 8); }));  // overlap
    CHECK(splash::resolveCycles({spec(0, 2, 1), spec(2, 2, 1)}, 4).size() == 2);      // touching is fine
    std::vector<splash::PaletteCycleSpec> nine;
    for (int i = 0; i < 9; i++) nine.push_back(spec(i * 2, 2, 1));
    CHECK(throws([&] { splash::resolveCycles(nine, 32); }));

    // A 16x16 image in the four colours, quadrant by quadrant.
    splash::Image img;
    img.width = 16, img.height = 16;
    img.pixels.resize(256);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            const int* c = rgb[(x / 8) + 2 * (y / 8)];
            img.pixels[size_t(y) * 16 + x] = {c[0] / 255.f, c[1] / 255.f, c[2] / 255.f, 1};
        }
    // Fixed palette, reversed: every texel takes its own colour's entry, no dithering.
    std::vector<uint16_t> rev(four.rbegin(), four.rend());
    splash::PsxTexture f = splash::convertTexture(img, splash::BitDepth::Bpp4, false, &rev);
    CHECK(f.palette.size() == 4 && f.palette == rev);
    bool exact = true;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int idx = (f.word(x / 4, 15 - y) >> ((x % 4) * 4)) & 15;  // word rows are top first
            exact &= idx == 3 - ((x / 8) + 2 * (y / 8));
        }
    CHECK(exact);
    std::vector<uint16_t> seventeen(17, 0x7fff);
    CHECK(throws([&] { splash::convertTexture(img, splash::BitDepth::Bpp4, false, &seventeen); }));
    // With cutout, entry 0 is forced transparent and never stands for an opaque texel.
    splash::PsxTexture fc = splash::convertTexture(img, splash::BitDepth::Bpp4, true, &four);
    CHECK(fc.palette[0] == 0);
    bool noZero = true;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) noZero &= ((fc.word(x / 4, y) >> ((x % 4) * 4)) & 15) != 0;
    CHECK(noZero);

    // Export: crate mesh with the image; the same scene with and without the sidecar.
    fs::copy_file(fs::path(SPLASHEDIT_SOURCE_DIR) / "examples/courtyard/meshes/crate.mesh", dir / "crate.mesh", ec);
    splash::savePng(img, dir / "t.png");
    auto exportScene = [&](splash::ExportResult& r, std::vector<uint8_t>& pack) {
        splash::Scene scene;
        splash::Object o = named("Quad");
        splash::MeshComponent m;
        m.mesh = "crate.mesh";
        m.materials.push_back({"t.png", {1, 1, 1, 1}, {}});
        m.bitDepth = splash::BitDepth::Bpp4;
        o.mesh = m;
        scene.objects.push_back(o);
        r = splash::exportSplashpack(scene, dir, dir / "out" / "scene.splashpack");
        std::ifstream in(dir / "out" / "scene.splashpack", std::ios::binary);
        pack.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    auto find = [](const std::vector<uint8_t>& hay, const std::vector<uint8_t>& needle) {
        std::vector<size_t> at;
        for (size_t i = 0; i + needle.size() <= hay.size(); i++)
            if (std::equal(needle.begin(), needle.end(), hay.begin() + long(i))) at.push_back(i);
        return at;
    };
    auto le = [](std::vector<uint8_t>& v, uint32_t x, int n) {
        for (int i = 0; i < n; i++) v.push_back(uint8_t(x >> (8 * i)));
    };
    splash::ExportResult plain, cycled;
    std::vector<uint8_t> plainPack, pack;
    exportScene(plain, plainPack);
    CHECK(plain.ok() && plain.stats.textures.size() == 1);
    put("t.png.palette.json",
        R"({"version":1,"source":"file","file":"p.gpl","entries":{"2":"#ffffff"},)"
        R"("cycles":[{"first":0,"count":2,"stepSeconds":0.25},{"first":2,"count":2,"stepSeconds":0.5,"direction":-1}]})");
    exportScene(cycled, pack);
    CHECK(cycled.ok() && cycled.stats.textures.size() == 1);
    if (plain.ok() && cycled.ok() && cycled.stats.textures.size() == 1) {
        const auto& t = cycled.stats.textures[0];
        CHECK(t.clutLength == 4);
        // The CLUT in the .vram: the .gpl's colours, entry 2 overridden.
        std::vector<uint16_t> vram = vramFromFile(dir / "out" / "scene.vram");
        const uint16_t want[4] = {four[0], four[1], 0x7fff, four[3]};
        bool clutOk = !vram.empty();
        for (int i = 0; i < 4 && clutOk; i++) clutOk &= vram[size_t(t.clutY) * 1024 + t.clutX + i] == want[i];
        CHECK(clutOk);
        // The record: header {4, 2 ranges}, the 4 words, then the ranges; exactly once, 4-aligned.
        std::vector<uint8_t> rec;
        le(rec, 4, 2), le(rec, 2, 1), le(rec, 0, 1);
        for (uint16_t w : want) le(rec, w, 2);
        for (uint32_t v : {0u, 2u}) le(rec, v, 1);
        le(rec, 1920, 2), le(rec, 1, 1), le(rec, 0, 1);
        for (uint32_t v : {2u, 2u}) le(rec, v, 1);
        le(rec, 3840, 2), le(rec, 0xff, 1), le(rec, 0, 1);
        std::vector<size_t> recAt = find(pack, rec);
        CHECK(recAt.size() == 1 && recAt[0] % 4 == 0);
        // The CLUT table entry points at it with pad bit 0 set.
        std::vector<uint8_t> entry;
        le(entry, recAt.empty() ? 0 : uint32_t(recAt[0]), 4);
        le(entry, uint32_t(t.clutX / 16), 2), le(entry, uint32_t(t.clutY), 2), le(entry, 4, 2), le(entry, 1, 2);
        CHECK(find(pack, entry).size() == 1);
        // Without the sidecar: the same entry with offset 0 and pad 0, and no record.
        std::vector<uint8_t> plainEntry;
        const auto& pt = plain.stats.textures[0];
        le(plainEntry, 0, 4);
        le(plainEntry, uint32_t(pt.clutX / 16), 2), le(plainEntry, uint32_t(pt.clutY), 2);
        le(plainEntry, uint32_t(pt.clutLength), 2), le(plainEntry, 0, 2);
        CHECK(find(plainPack, plainEntry).size() == 1);
        // The record is all the pack grew by (it is 4-aligned and 24 bytes long).
        CHECK(pack.size() == plainPack.size() + 24);
        // Bump: one 16-byte upload head, the span 0..3 (2 words), the flush word
        // and the MaskControl after the uploads (no Lua, so no trail's second).
        CHECK(cycled.stats.bumpAllocatorNeed == plain.stats.bumpAllocatorNeed + 16 + 4 * 3 + 8);
    }
    // A sidecar the export cannot use stops it, naming the file.
    put("t.png.palette.json", R"({"version":1,"cycles":[{"first":2,"count":9,"stepSeconds":1}]})");
    splash::ExportResult bad;
    std::vector<uint8_t> badPack;
    exportScene(bad, badPack);
    bool named_ = false;
    for (const std::string& e : bad.errors) named_ |= e.find("t.png.palette.json") != std::string::npos;
    CHECK(!bad.ok() && named_);
    // A 16 bpp texture has no palette to cycle.
    put("t.png.palette.json", R"({"version":1})");
    CHECK(throws([&] { splash::convertTextureWithSidecar(img, splash::BitDepth::Bpp16, false, dir / "t.png"); }));
}

// The Palette section's pieces without UI (editor/palette_edit.hh): the sidecar written back, a
// range from a drag, the engine's refusals, step timing, the palette at a time t and the undo step.
void testPaletteEdit() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "paledit";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);

    // Written and read back: the same words, file text and cycles. Every 5-bit level survives the hex.
    splash::PaletteSidecar s;
    s.fromFile = true;
    s.fileText = "../palettes/p.gpl";
    s.entries[3] = splash::packVram(20, 12, 5, false);
    s.entries[4] = splash::packVram(31, 0, 7, true);  // STP spelled out
    s.entries[5] = 0x8000;                            // black, STP implied
    s.cycles = {{1, 2, 0.1, 1}, {8, 4, 0.25, -1}};
    const fs::path sc = dir / "t.png.palette.json";
    splash::PaletteSidecar back = splash::parsePaletteSidecar(splash::paletteSidecarJson(s), sc);
    CHECK(back.fromFile && back.fileText == s.fileText && back.file == dir / "../palettes/p.gpl");
    CHECK(back.entries == s.entries);
    CHECK(back.cycles.size() == 2 && back.cycles[1].first == 8 && back.cycles[1].count == 4 && back.cycles[1].stepSeconds == 0.25 &&
          back.cycles[1].direction == -1);
    bool levels = true;
    for (uint16_t v = 0; v < 32; v++) {
        splash::PaletteSidecar one;
        one.entries[0] = splash::packVram(v, uint16_t(31 - v), v, false);
        if (!(one.entries[0] & 0x7fff)) one.entries[0] = 0x8000;
        levels &= splash::parsePaletteSidecar(splash::paletteSidecarJson(one), sc).entries == one.entries;
    }
    CHECK(levels);
    CHECK(splash::paletteSidecarJson(splash::PaletteSidecar()).find("\"source\": \"quantize\"") != std::string::npos);

    // A drag either way round; a click is one entry.
    splash::PaletteCycleSpec d = editor::cycleFromDrag(9, 4, 0.2);
    CHECK(d.first == 4 && d.count == 6 && d.stepSeconds == 0.2 && d.direction == 1);
    CHECK(editor::cycleFromDrag(7, 7, 0.1).count == 1);

    // Refusals, as the engine's parseRecord refuses.
    const std::vector<splash::PaletteCycleSpec> have = {{4, 4, 0.1, 1}};
    CHECK(editor::cycleProblem(have, {8, 4, 0.1, 1}, 16).empty());  // touching, not overlapping
    CHECK(editor::cycleProblem(have, {6, 4, 0.1, 1}, 16).find("overlap the cycle on 4-7") != std::string::npos);
    CHECK(editor::cycleProblem(have, {2, 3, 0.1, 1}, 16).find("overlap") != std::string::npos);
    CHECK(editor::cycleProblem(have, {5, 6, 0.1, 1}, 16, 0).empty());  // the cycle itself, edited
    CHECK(editor::cycleProblem(have, {9, 1, 0.1, 1}, 16).find("at least two") != std::string::npos);
    CHECK(editor::cycleProblem(have, {12, 8, 0.1, 1}, 16).find("past the palette") != std::string::npos);
    CHECK(!editor::cycleProblem(have, {8, 2, 0, 1}, 16).empty());
    CHECK(!editor::cycleProblem(have, {8, 2, 9.0, 1}, 16).empty());
    CHECK(!editor::cycleProblem(have, {8, 2, 0.1, 0}, 16).empty());
    std::vector<splash::PaletteCycleSpec> eight;
    for (int i = 0; i < 8; i++) eight.push_back({i * 2, 2, 0.1, 1});
    CHECK(editor::cycleProblem(eight, {20, 2, 0.1, 1}, 32).find("at most 8") != std::string::npos);
    // Whatever cycleProblem lets through, the export takes.
    std::vector<splash::PaletteCycleSpec> ok = have;
    ok.push_back({8, 4, 0.1, 1});
    CHECK(splash::resolveCycles(ok, 16).size() == 2);

    // Step readout: the stored period and what it plays at.
    editor::CycleTiming t = editor::cycleTiming(0.1);
    CHECK(t.period == 768 && std::abs(t.stepsPerSecond - 10.0) < 1e-9);
    CHECK(editor::cycleTiming(1.0 / 60).period == 128 && std::abs(editor::cycleTiming(1.0 / 60).stepsPerSecond - 60.0) < 1e-9);
    CHECK(editor::cycleTiming(0.00001).period == 1);
    CHECK(editor::cycleTiming(8.53).period == 65510 && editor::cycleTiming(8.6).period == 0 && editor::cycleTiming(0).period == 0);

    // The palette at time t: step = floor(t * 7680 / period) % count; +1 shows base[first + (i + s) % count].
    std::vector<uint16_t> base;
    for (uint16_t i = 0; i < 8; i++) base.push_back(uint16_t(0x100 + i));
    splash::ClutCycle fwd{2, 4, 768, 1}, rev{2, 4, 768, -1};
    CHECK(splash::clutCycleStepAt(fwd, 0) == 0 && splash::clutCycleStepAt(fwd, 0.0999) == 0);
    CHECK(splash::clutCycleStepAt(fwd, 0.1001) == 1 && splash::clutCycleStepAt(fwd, 0.35) == 3 && splash::clutCycleStepAt(fwd, 0.41) == 0);
    std::vector<uint16_t> p1 = splash::cycledPalette(base, {fwd}, 0.15);
    CHECK(p1[0] == base[0] && p1[1] == base[1] && p1[2] == base[3] && p1[3] == base[4] && p1[4] == base[5] && p1[5] == base[2] &&
          p1[6] == base[6]);
    std::vector<uint16_t> r1 = splash::cycledPalette(base, {rev}, 0.15);
    CHECK(r1[2] == base[5] && r1[3] == base[2] && r1[4] == base[3] && r1[5] == base[4]);
    CHECK(splash::cycledPalette(base, {fwd}, 0.45) == base);

    // A preview frame: each texel's index through the palette at that time.
    std::vector<uint16_t> pal(8, 0x8000);
    pal[2] = splash::packVram(31, 0, 0, false);
    pal[3] = splash::packVram(0, 31, 0, false);
    pal[7] = 0;  // see-through
    const std::vector<uint8_t> idx = {2, 3, 7};
    std::vector<uint8_t> f0 = editor::paletteFrameAt(idx, pal, {{2, 2, 0.1, 1}}, 0.05);
    std::vector<uint8_t> f1 = editor::paletteFrameAt(idx, pal, {{2, 2, 0.1, 1}}, 0.15);
    CHECK(f0.size() == 12 && f0[0] == 255 && f0[1] == 0 && f0[5] == 255 && f0[11] == 0);
    CHECK(f1[0] == 0 && f1[1] == 255 && f1[4] == 255 && f1[5] == 0 && f1[11] == 0);
    // A refused set of cycles shows the palette standing still.
    CHECK(editor::paletteFrameAt(idx, pal, {{2, 2, 0.1, 1}, {3, 2, 0.1, 1}}, 0.15) == editor::palettedRgba(idx, pal));
    CHECK(editor::paletteWithEntries(pal, s)[3] == s.entries[3] && editor::paletteWithEntries(pal, s)[2] == pal[2]);

    // The undo step: written, merged while a drag goes on, undone to no file, redone.
    editor::Document doc;
    doc.reset(splash::Scene{}, dir, "game");
    const fs::path image = dir / "t.png";
    CHECK(!editor::loadPaletteSidecar(image).exists);
    splash::PaletteSidecar a;
    a.cycles = {{0, 4, 0.1, 1}};
    CHECK(editor::setPaletteSidecar(doc, image, a, "step"));
    a.cycles[0].stepSeconds = 0.2;
    CHECK(editor::setPaletteSidecar(doc, image, a, "step"));
    CHECK(doc.historySize() == 1);
    editor::PaletteSidecarState st = editor::loadPaletteSidecar(image);
    CHECK(st.exists && st.error.empty() && st.side.cycles.size() == 1 && st.side.cycles[0].stepSeconds == 0.2);
    doc.endMerge();
    a.entries[1] = 0x7fff;
    CHECK(editor::setPaletteSidecar(doc, image, a));
    CHECK(doc.historySize() == 2);
    CHECK(editor::setPaletteSidecar(doc, image, a) && doc.historySize() == 2);  // no change, no step
    CHECK(doc.undo() && editor::loadPaletteSidecar(image).side.entries.empty());
    CHECK(doc.undo() && !fs::exists(splash::paletteSidecarPath(image)));
    CHECK(doc.redo() && editor::loadPaletteSidecar(image).side.cycles[0].stepSeconds == 0.2);
    // Back to nothing: the file goes, as one more step.
    CHECK(editor::setPaletteSidecar(doc, image, splash::PaletteSidecar()) && !fs::exists(splash::paletteSidecarPath(image)));
    CHECK(doc.undo() && fs::exists(splash::paletteSidecarPath(image)));
    // A broken file says why and reads as no sidecar.
    {
        std::ofstream o(splash::paletteSidecarPath(image), std::ios::binary);
        o << "{\"version\": 2}";
    }
    st = editor::loadPaletteSidecar(image);
    CHECK(st.exists && st.error.find("version must be 1") != std::string::npos && editor::paletteSidecarIsDefault(st.side));

    // The two halves the editor uses are the export's conversion.
    splash::Image img;
    img.width = 8;
    img.height = 2;
    for (int i = 0; i < 16; i++) img.pixels.push_back({float(i % 4) / 3.f, float(i / 4) / 3.f, 0.5f, 1.f});
    {
        std::ofstream o(splash::paletteSidecarPath(image), std::ios::binary);
        o << R"({"version":1,"entries":{"1":"#ff0000"},"cycles":[{"first":0,"count":3,"stepSeconds":0.1}]})";
    }
    splash::PsxTexture whole = splash::convertTextureWithSidecar(img, splash::BitDepth::Bpp4, false, image);
    splash::PaletteSidecar side = editor::loadPaletteSidecar(image).side;
    splash::PsxTexture halves = splash::convertTextureForSidecar(img, splash::BitDepth::Bpp4, false, side, splash::paletteSidecarPath(image));
    splash::applyPaletteSidecar(halves, side, splash::paletteSidecarPath(image));
    CHECK(halves.palette == whole.palette && halves.imageData == whole.imageData && halves.cycles.size() == 1 &&
          whole.cycles.size() == 1 && halves.cycles[0].period == whole.cycles[0].period);
}

TEST(Materials, testMeshAlpha) { testMeshAlpha(); }
TEST(Materials, testMaterialDepth) { testMaterialDepth(); }
TEST(Materials, testPaletteSidecar) { testPaletteSidecar(); }
TEST(Materials, testPaletteEdit) { testPaletteEdit(); }
TEST(Materials, testMaterials4bpp) { testMaterials4bpp(); }
TEST(Materials, testMaterials4bppGroup) { testMaterials4bppGroup(); }
TEST(Materials, testUvOffsetSlots) { testUvOffsetSlots(); }
TEST(Materials, testSceneNetworkId) { testSceneNetworkId(); }
