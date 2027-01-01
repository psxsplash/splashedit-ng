#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

// A w x h image whose pixel (x, y) is px(x, y), rows in the order splash::Image keeps them.
template <typename Px>
static splash::Image gridImage(int w, int h, Px px) {
    splash::Image img;
    img.width = w, img.height = h;
    img.pixels.resize(size_t(w) * h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) img.pixels[size_t(y) * w + x] = px(x, y);
    return img;
}

// Meter fixes (#194): every one-click fix's saving is the meters' change once
// it is applied to the document, measured by exporting the edited scene; undo
// puts the scene and the meters back. A texture shared by two meshes drops for
// both; render buffer overrides above the scene's need reset to Auto with
// what rendererBytes says they cost; the triangle list ranks meshes and its
// estimate is the simplifier's count.
void testMeterFixes() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "meter_fixes";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "textures", ec);
    fs::create_directories(dir / "meshes", ec);
    auto image = [](int w, int h, auto px) { return gridImage(w, h, px); };
    // a: a 128x128 gradient (many colours), b: 64x64 in 10 colours.
    splash::savePng(image(128, 128, [](int x, int y) { return splash::Image::Px{x / 127.f, y / 127.f, 0.4f, 1}; }),
                    dir / "textures/a.png");
    splash::savePng(image(64, 64, [](int x, int) { return splash::Image::Px{float(x / 7) / 9.f, 0.2f, 0.7f, 1}; }),
                    dir / "textures/b.png");
    // A 16 x 16 quad grid (512 triangles) with UVs.
    splash::Mesh grid;
    const int n = 16;
    for (int z = 0; z <= n; z++)
        for (int x = 0; x <= n; x++) {
            grid.positions.push_back({x * 0.1f, 0, z * 0.1f});
            grid.normals.push_back({0, 1, 0});
            grid.uv.push_back({float(x) / n, float(z) / n});
        }
    grid.submeshes.emplace_back();
    for (int z = 0; z < n; z++)
        for (int x = 0; x < n; x++) {
            const int a = z * (n + 1) + x, b = a + 1, c = a + n + 2, d = a + n + 1;
            for (int i : {a, d, c, a, c, b}) grid.submeshes[0].push_back(i);
        }
    splash::saveMesh(grid, dir / "meshes/grid.mesh");
    auto meshObj = [](const char* name, const char* tex, splash::BitDepth depth) {
        splash::Object o;
        o.name = name;
        splash::MeshComponent mc;
        mc.mesh = "meshes/grid.mesh";
        mc.materials = {splash::Material{tex, {1, 1, 1, 1}, {}}};
        mc.bitDepth = depth;
        o.mesh = mc;
        return o;
    };
    splash::Scene sc;
    sc.objects = {meshObj("A1", "textures/a.png", splash::BitDepth::Bpp16),
                  meshObj("B", "textures/b.png", splash::BitDepth::Bpp8)};
    splash::Object group;
    group.name = "Group";
    group.children = {meshObj("A2", "textures/a.png", splash::BitDepth::Bpp16)};
    sc.objects.push_back(group);
    splash::Object off = meshObj("Off", "textures/b.png", splash::BitDepth::Bpp16);
    off.active = false;  // not exported: never a candidate
    sc.objects.push_back(off);
    sc.settings.orderingTableSize = 4000;
    sc.settings.bumpAllocatorSize = 400000;

    const splash::VramSettings vram = editor::loadVramSettings(dir);
    auto exportStats = [&](const splash::Scene& s) {
        splash::Scene c = s;
        splash::ExportOptions opt;
        opt.dryRun = true;
        opt.vram = vram;
        splash::ExportResult r = splash::exportSplashpack(c, dir, dir / "scene.splashpack", opt);
        CHECK(r.ok());
        return r.stats;
    };
    const splash::ExportStats base = exportStats(sc);
    int progressCalls = 0;
    const editor::MeterFixResult res = editor::findMeterFixes(sc, dir, vram, {}, [&](int, int) { progressCalls++; });
    CHECK(res.ok && progressCalls > 0);
    for (int m = 0; m < editor::kFixMeters; m++)
        CHECK(editor::meterUsed(editor::FixMeter(m), res.base) == editor::meterUsed(editor::FixMeter(m), base));

    int depthFixes = 0, resets = 0;
    for (const editor::MeterFix& f : res.fixes) {
        if (!f.oneClick()) continue;
        editor::Document d;
        d.reset(sc, dir, "s");
        CHECK(editor::applyFix(d, f));
        const splash::ExportStats after = exportStats(d.scene());
        for (int m = 0; m < editor::kFixMeters; m++) {
            const editor::FixMeter fm = editor::FixMeter(m);
            // The saving shown is the meter's change.
            CHECK(f.before[size_t(m)] == editor::meterUsed(fm, base));
            CHECK(f.after[size_t(m)] == editor::meterUsed(fm, after));
            CHECK(f.saving(fm) == (long long)editor::meterUsed(fm, base) - (long long)editor::meterUsed(fm, after));
        }
        CHECK(d.undo());
        const splash::ExportStats undone = exportStats(d.scene());
        for (int m = 0; m < editor::kFixMeters; m++)
            CHECK(editor::meterUsed(editor::FixMeter(m), undone) == editor::meterUsed(editor::FixMeter(m), base));
        CHECK(d.scene().objects[0].mesh->bitDepth == splash::BitDepth::Bpp16 &&
              d.scene().objects[2].children[0].mesh->bitDepth == splash::BitDepth::Bpp16 &&
              d.scene().objects[1].mesh->bitDepth == splash::BitDepth::Bpp8 &&
              d.scene().settings.orderingTableSize == 4000 && d.scene().settings.bumpAllocatorSize == 400000);
        if (f.kind == editor::MeterFix::Kind::TextureDepth) {
            depthFixes++;
            if (f.textures == std::vector<std::string>{"textures/a.png"})
                CHECK(f.objects == (std::vector<editor::ObjectPath>{{0}, {2, 0}}));  // both meshes on a.png
            if (f.textures == std::vector<std::string>{"textures/b.png"})
                CHECK(f.objects == std::vector<editor::ObjectPath>{{1}});
            CHECK(f.saving(editor::FixMeter::Vram) > 0);
        } else {
            resets++;
            CHECK(f.saving(editor::FixMeter::Vram) == 0);
            // Two tables of (size + 1) words, two bump allocators.
            if (f.kind == editor::MeterFix::Kind::ResetOrderingTable)
                CHECK(f.saving(editor::FixMeter::Ram) == 2LL * (4000 - (long long)base.orderingTableNeed) * 4);
            else
                CHECK(f.saving(editor::FixMeter::Ram) == 2LL * (400000 - (long long)base.bumpAllocatorAuto));
        }
    }
    // a.png 16 -> 8 and 16 -> 4, b.png 8 -> 4; both overrides.
    CHECK(depthFixes == 3);
    CHECK(resets == 2);
    const std::vector<const editor::MeterFix*> v = editor::fixesFor(res, editor::FixMeter::Vram);
    CHECK(v.size() == 3);
    for (size_t i = 1; i < v.size(); i++)
        CHECK(v[i - 1]->saving(editor::FixMeter::Vram) >= v[i]->saving(editor::FixMeter::Vram));
    // Measured, not guessed: a.png at 8 bpp joins b.png's 8 bpp atlas, while at
    // 4 bpp it opens a 4 bpp atlas of its own, so 16 -> 8 saves more here.
    CHECK(v.size() == 3 && v[0]->title == "a.png: 16 \xe2\x86\x92 8 bpp" &&
          v[1]->title == "a.png: 16 \xe2\x86\x92 4 bpp" &&
          v[0]->saving(editor::FixMeter::Vram) > v[1]->saving(editor::FixMeter::Vram));
    CHECK(editor::fixesFor(res, editor::FixMeter::Ram).size() >= 2);
    // Triangles: one mesh, three instances (the inactive one left out), simplified to half.
    const std::vector<const editor::MeterFix*> t = editor::fixesFor(res, editor::FixMeter::Tris);
    CHECK(t.size() == 1);
    if (t.size() == 1) {
        CHECK(t[0]->triangles == 512 && t[0]->objects.size() == 3 && !t[0]->oneClick());
        CHECK(t[0]->simplified > 0 && t[0]->simplified <= 256);
        splash::Mesh m = grid;
        CHECK(t[0]->simplified == splash::simplifyToTriangles(m, 256).after);
        CHECK(t[0]->saving(editor::FixMeter::Tris) == 3LL * (512 - t[0]->simplified));
        CHECK(base.trianglesInView == 3 * 512);
        editor::Document d;
        d.reset(sc, dir, "s");
        CHECK(!editor::applyFix(d, *t[0]));  // no one-click: it rewrites the model's files
    }
    // A stop request ends the search before any candidate is measured.
    const editor::MeterFixResult stopped = editor::findMeterFixes(sc, dir, vram, [] { return true; });
    CHECK(stopped.ok && stopped.fixes.empty());
    fs::remove_all(dir, ec);
}

// Texture depth fixes (#194) for the other carriers of a bit depth: plain UI
// images and sprite sheets. packVram keeps one copy per file and depth (and
// cutout) across meshes, UI images and sheets, so every carrier sharing a copy
// is in the one fix: a mesh and a UI image on one texture, a sheet and a
// hidden canvas's image on another. A sheet-backed image follows its sheet,
// the loading canvas goes in the loader pack and a 4 bpp sheet has nowhere to
// drop: none of them is a target. Each saving is the meters' change once the
// fix is applied through the document, and one Ctrl+Z puts every carrier back.
void testMeterFixCarriers() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "meter_fix_carriers";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "textures", ec);
    fs::create_directories(dir / "meshes", ec);
    auto image = [](int w, int h, auto px) { return gridImage(w, h, px); };
    // 256x256 each: one atlas of its own at any depth, so every drop frees one.
    splash::savePng(image(256, 256, [](int x, int y) { return splash::Image::Px{x / 255.f, y / 255.f, 0.3f, 1}; }),
                    dir / "textures/u.png");
    splash::savePng(image(256, 256, [](int x, int y) { return splash::Image::Px{0.5f, x / 255.f, y / 255.f, 1}; }),
                    dir / "textures/s.png");
    splash::savePng(image(256, 256, [](int x, int) { return splash::Image::Px{float(x / 32) / 7.f, 0.4f, 0.6f, 1}; }),
                    dir / "textures/m.png");
    splash::savePng(image(64, 64, [](int x, int) { return splash::Image::Px{float(x / 16) / 3.f, 0.1f, 0.9f, 1}; }),
                    dir / "textures/t.png");
    splash::Mesh quad;
    quad.positions = {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}};
    quad.normals = {{0, 1, 0}, {0, 1, 0}, {0, 1, 0}, {0, 1, 0}};
    quad.uv = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    quad.submeshes = {{0, 2, 1, 0, 3, 2}};
    splash::saveMesh(quad, dir / "meshes/quad.mesh");

    splash::Scene sc;
    splash::Object o;
    o.name = "M";
    splash::MeshComponent mc;
    mc.mesh = "meshes/quad.mesh";
    mc.materials = {splash::Material{"textures/m.png", {1, 1, 1, 1}, {}}};
    mc.bitDepth = splash::BitDepth::Bpp8;
    o.mesh = mc;
    sc.objects = {o};
    splash::SpriteSheet s;
    s.name = "S";
    s.texture = "textures/s.png";
    s.bitDepth = splash::BitDepth::Bpp16;
    s.cellW = s.cellH = 32;
    splash::SpriteSheet t;
    t.name = "T";
    t.texture = "textures/t.png";  // at the default 4 bpp: no lower depth
    sc.spriteSheets = {s, t};
    auto img = [](const char* name, const char* tex, splash::BitDepth d, bool cutout) {
        splash::UIElement e;
        e.type = splash::UIElementType::Image;
        e.name = name;
        e.texture = tex;
        e.bitDepth = d;
        e.cutout = cutout;
        return e;
    };
    splash::UICanvas hud;
    hud.name = "HUD";
    splash::UIElement box;
    box.name = "Box";
    splash::UIElement cell = img("Cell", "", splash::BitDepth::Bpp8, true);
    cell.sheet = "S";  // shows the sheet's texture at the sheet's depth
    // m.png without cutout, as the mesh's opaque texture converts: one copy for both.
    hud.elements = {img("U", "textures/u.png", splash::BitDepth::Bpp16, true), box, cell,
                    img("Shared", "textures/m.png", splash::BitDepth::Bpp8, false)};
    splash::UICanvas loading;
    loading.name = "Loading";
    loading.elements = {img("L", "textures/u.png", splash::BitDepth::Bpp16, true)};
    splash::UICanvas hidden;
    hidden.name = "Hidden";
    hidden.visible = false;  // exported all the same
    hidden.elements = {img("H", "textures/s.png", splash::BitDepth::Bpp16, true)};
    sc.canvases = {hud, loading, hidden};
    sc.settings.loadingCanvas = "Loading";

    const splash::VramSettings vram = editor::loadVramSettings(dir);
    auto exportStats = [&](const splash::Scene& sIn) {
        splash::Scene c = sIn;
        splash::ExportOptions opt;
        opt.dryRun = true;
        opt.vram = vram;
        splash::ExportResult r = splash::exportSplashpack(c, dir, dir / "scene.splashpack", opt);
        CHECK(r.ok());
        for (const std::string& e : r.errors) std::printf("  export: %s\n", e.c_str());
        return r.stats;
    };
    auto depths = [](const splash::Scene& x) {
        return std::vector<splash::BitDepth>{x.objects[0].mesh->bitDepth,        x.canvases[0].elements[0].bitDepth,
                                             x.canvases[0].elements[2].bitDepth, x.canvases[0].elements[3].bitDepth,
                                             x.canvases[1].elements[0].bitDepth, x.canvases[2].elements[0].bitDepth,
                                             x.spriteSheets[0].bitDepth,         x.spriteSheets[1].bitDepth};
    };
    const std::vector<splash::BitDepth> was = depths(sc);
    const splash::ExportStats base = exportStats(sc);
    const editor::MeterFixResult res = editor::findMeterFixes(sc, dir, vram);
    CHECK(res.ok);
    using Images = std::vector<std::pair<int, int>>;
    const std::string dot = " \xc2\xb7 ";
    int u = 0, sheet = 0, shared = 0;
    for (const editor::MeterFix& f : res.fixes) {
        if (f.kind != editor::MeterFix::Kind::TextureDepth) continue;  // the quad's simplify fix
        CHECK(f.saving(editor::FixMeter::Vram) > 0);
        CHECK(f.textures.size() == 1);
        const std::string tex = f.textures.empty() ? "" : f.textures[0];
        if (tex == "textures/u.png") {
            u++;  // the HUD's image; the loading canvas's on the same file is not in this pack
            CHECK(f.objects.empty() && f.uiImages == (Images{{0, 0}}) && f.sheets.empty() &&
                  f.from == splash::BitDepth::Bpp16);
            CHECK(f.detail.rfind("1 UI image" + dot, 0) == 0);
        } else if (tex == "textures/s.png") {
            sheet++;  // the sheet and the hidden canvas's image on its file; not the sheet-backed image
            CHECK(f.objects.empty() && f.uiImages == (Images{{2, 0}}) && f.sheets == std::vector<int>{0} &&
                  f.from == splash::BitDepth::Bpp16);
            CHECK(f.detail.rfind("1 UI image" + dot + "1 sprite sheet" + dot, 0) == 0);
        } else if (tex == "textures/m.png") {
            shared++;  // the mesh and the UI image share one copy: one fix for both
            CHECK(f.objects == std::vector<editor::ObjectPath>{{0}} && f.uiImages == (Images{{0, 3}}) &&
                  f.sheets.empty() && f.from == splash::BitDepth::Bpp8 && f.to == splash::BitDepth::Bpp4);
            CHECK(f.detail.rfind("1 object" + dot + "1 UI image" + dot, 0) == 0 &&
                  f.title == "m.png: 8 \xe2\x86\x92 4 bpp");
            // Dropping the mesh alone keeps the 8 bpp copy for the image and adds a 4 bpp one: no saving.
            editor::MeterFix meshOnly = f;
            meshOnly.uiImages.clear();
            splash::Scene alone = sc;
            editor::applyFix(alone, meshOnly);
            CHECK(editor::meterUsed(editor::FixMeter::Vram, exportStats(alone)) >=
                  editor::meterUsed(editor::FixMeter::Vram, base));
        } else {
            CHECK(false);  // t.png's sheet is at 4 bpp already
        }
        std::printf("  %s: %s saves %lld vram bytes\n", f.title.c_str(), f.detail.c_str(),
                    f.saving(editor::FixMeter::Vram));

        // The saving shown is the meters' change, through the document and through a scene copy alike.
        editor::Document d;
        d.reset(sc, dir, "s");
        CHECK(editor::applyFix(d, f));
        CHECK(d.historySize() == 1);  // one undo step for every carrier
        const splash::ExportStats after = exportStats(d.scene());
        splash::Scene copy = sc;
        editor::applyFix(copy, f);
        CHECK(depths(copy) == depths(d.scene()));
        for (int m = 0; m < editor::kFixMeters; m++) {
            const editor::FixMeter fm = editor::FixMeter(m);
            CHECK(f.before[size_t(m)] == editor::meterUsed(fm, base));
            CHECK(f.after[size_t(m)] == editor::meterUsed(fm, after));
            CHECK(f.saving(fm) == (long long)editor::meterUsed(fm, base) - (long long)editor::meterUsed(fm, after));
        }
        for (const editor::ObjectPath& p : f.objects) CHECK(d.scene().objects[size_t(p[0])].mesh->bitDepth == f.to);
        for (const auto& [c, e] : f.uiImages) CHECK(d.scene().canvases[size_t(c)].elements[size_t(e)].bitDepth == f.to);
        for (int i : f.sheets) CHECK(d.scene().spriteSheets[size_t(i)].bitDepth == f.to);
        // Untouched: the sheet-backed image, the loading canvas and the 4 bpp sheet.
        CHECK(depths(d.scene())[2] == was[2] && depths(d.scene())[4] == was[4] && depths(d.scene())[7] == was[7]);
        CHECK(!editor::applyFix(d, f));  // done already: no step
        CHECK(d.historySize() == 1);
        CHECK(d.undo() && !d.canUndo());
        CHECK(depths(d.scene()) == was);
        CHECK(d.scene().canvases[0].elements[0].bitDepth == splash::BitDepth::Bpp16 &&
              d.scene().canvases[0].elements[3].bitDepth == splash::BitDepth::Bpp8 &&
              d.scene().canvases[2].elements[0].bitDepth == splash::BitDepth::Bpp16 &&
              d.scene().spriteSheets[0].bitDepth == splash::BitDepth::Bpp16 &&
              d.scene().objects[0].mesh->bitDepth == splash::BitDepth::Bpp8);
        const splash::ExportStats undone = exportStats(d.scene());
        for (int m = 0; m < editor::kFixMeters; m++)
            CHECK(editor::meterUsed(editor::FixMeter(m), undone) == editor::meterUsed(editor::FixMeter(m), base));
        CHECK(d.redo() && depths(d.scene()) == depths(copy));
    }
    // u.png and s.png 16 -> 8 and 16 -> 4, m.png 8 -> 4.
    CHECK(u == 2 && sheet == 2 && shared == 1);
    // The cap counts these carriers' candidates too.
    const editor::MeterFixResult capped = editor::findMeterFixes(sc, dir, vram, {}, {}, 2);
    CHECK(std::count_if(capped.fixes.begin(), capped.fixes.end(),
                        [](const editor::MeterFix& f) { return f.kind == editor::MeterFix::Kind::TextureDepth; }) == 2);
    fs::remove_all(dir, ec);
}

// A texture depth fix on objects with per-material overrides (#229): only
// the materials at the fix's depth move, an override that then equals the
// object's depth is cleared, and an object at another depth keeps its own.
void testMeterFixMaterialDepth() {
    using splash::BitDepth;
    splash::Scene s;
    auto add = [&](BitDepth obj, std::vector<std::optional<BitDepth>> mats) {
        splash::Object o = named("O");
        splash::MeshComponent m;
        m.bitDepth = obj;
        for (const auto& d : mats) {
            m.materials.push_back({"t.png", {1, 1, 1, 1}, {}});
            m.materials.back().bitDepth = d;
        }
        o.mesh = m;
        s.objects.push_back(o);
    };
    add(BitDepth::Bpp8, {std::nullopt, BitDepth::Bpp16, BitDepth::Bpp4});
    add(BitDepth::Bpp16, {std::nullopt, BitDepth::Bpp8});
    add(BitDepth::Bpp4, {BitDepth::Bpp8});
    editor::MeterFix fix;
    fix.from = BitDepth::Bpp8;
    fix.to = BitDepth::Bpp4;
    fix.objects = {{0}, {1}, {2}};
    editor::applyFix(s, fix);
    const splash::MeshComponent& a = *s.objects[0].mesh;
    CHECK(a.bitDepth == BitDepth::Bpp4);
    CHECK(!a.materials[0].bitDepth && a.materials[1].bitDepth == BitDepth::Bpp16 && !a.materials[2].bitDepth);
    const splash::MeshComponent& b = *s.objects[1].mesh;
    CHECK(b.bitDepth == BitDepth::Bpp16);
    CHECK(!b.materials[0].bitDepth && b.materials[1].bitDepth == BitDepth::Bpp4);
    const splash::MeshComponent& c = *s.objects[2].mesh;
    CHECK(c.bitDepth == BitDepth::Bpp4 && !c.materials[0].bitDepth);
    // Only fix.objects are touched.
    s.objects.push_back(s.objects[1]);
    s.objects[3].mesh->materials[0].bitDepth = BitDepth::Bpp8;
    fix.objects = {{0}};
    editor::applyFix(s, fix);
    CHECK(s.objects[3].mesh->materials[0].bitDepth == BitDepth::Bpp8);
}

// Palette groups (#215): textures in one group (same name, depth and cutout)
// convert onto one palette built from all of them and share one CLUT; the
// export writes that CLUT once and every member's triangles carry it.
void testPaletteGroup() {
    namespace fs = std::filesystem;
    using roomtest::rd16;
    using roomtest::rd32;
    using splash::BitDepth;
    std::error_code ec;
    const fs::path root = g_outDir / "palgroup";
    fs::remove_all(root, ec);
    fs::create_directories(root / "textures", ec);
    fs::create_directories(root / "meshes", ec);
    auto image = [](auto px) {
        splash::Image img;
        img.width = img.height = 64;
        img.pixels.resize(64 * 64);
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++) img.pixels[size_t(y) * 64 + x] = px(x / 63.f, y / 63.f);
        return img;
    };
    // Disjoint colour sets (A has no blue, B has blue >= 0.3), each over 256
    // 15-bit colours, so the joint palette is a real k-means and not the
    // union of exact colours.
    splash::savePng(image([](float u, float v) { return splash::Image::Px{u, v * 0.5f, 0, 1}; }),
                    root / "textures/a.png");
    splash::savePng(image([](float u, float v) { return splash::Image::Px{0, 0.5f + v * 0.5f, 0.3f + u * 0.7f, 1}; }),
                    root / "textures/b.png");
    splash::savePng(image([](float u, float v) { return splash::Image::Px{v, u, 1 - u, 1}; }), root / "textures/c.png");
    // As the exporter reads them (8-bit channels).
    const splash::Image imgA = splash::loadImage(root / "textures/a.png"),
                        imgB = splash::loadImage(root / "textures/b.png"),
                        imgC = splash::loadImage(root / "textures/c.png");
    splash::Mesh quad;
    quad.positions = {{-1, 0, -1}, {-1, 0, 1}, {1, 0, 1}, {1, 0, -1}};
    quad.normals.assign(4, {0, 1, 0});
    quad.uv = {{0, 0}, {0, 1}, {1, 1}, {1, 0}};
    quad.submeshes = {{0, 1, 2}, {0, 2, 3}};
    splash::saveMesh(quad, root / "meshes/quad.mesh");
    // A quad per object; with two materials each triangle gets its own.
    auto object = [](const char* name, std::vector<splash::Material> mats, BitDepth d, float x) {
        splash::Object o = named(name);
        o.transform.position = {x, 0, 4};
        splash::MeshComponent mc;
        mc.mesh = "meshes/quad.mesh";
        mc.bitDepth = d;
        mc.materials = std::move(mats);
        o.mesh = mc;
        return o;
    };
    auto mat = [](const char* tex, const char* group) {
        splash::Material m{tex, {1, 1, 1, 1}, {}};
        m.paletteGroup = group;
        return m;
    };
    auto grouped = [&](const char* group) {
        splash::Scene s;
        s.objects.push_back(object("A", {mat("textures/a.png", group)}, BitDepth::Bpp8, -2));
        s.objects.push_back(object("B", {mat("textures/b.png", group)}, BitDepth::Bpp8, 2));
        return s;
    };
    struct Out {
        bool ok = false;
        size_t cluts = 0, vramCluts = 0, clutBytes = 0;
        std::vector<std::vector<uint32_t>> clutWords;  // per object, per triangle: clutY << 6 | clutX
    };
    auto exportScene = [&](const splash::Scene& s, const char* name) {
        Out o;
        const fs::path out = root / (std::string(name) + ".splashpack");
        splash::ExportResult r = splash::exportSplashpack(s, root, out);
        o.ok = r.ok();
        if (!o.ok) return o;
        const std::string b = fileBytes(out), v = fileBytes(fs::path(out).replace_extension(".vram"));
        o.cluts = rd16(b, 10);
        o.vramCluts = rd16(v, 4);
        o.clutBytes = r.stats.clutBytes;
        // The header is 156 bytes, 160 from v28 (a shadow table).
        const size_t header = rd16(b, 2) >= 28 ? 160 : 156, nlua = rd16(b, 4), ngo = rd16(b, 6);
        for (size_t i = 0; i < ngo; i++) {
            const size_t at = header + 8 * nlua + 92 * i, mesh = uint32_t(rd32(b, at));
            std::vector<uint32_t> words;
            for (size_t t = 0; t < rd16(b, at + 52); t++)
                words.push_back(uint32_t(rd16(b, mesh + 52 * t + 48)) << 6 | rd16(b, mesh + 52 * t + 46));
            o.clutWords.push_back(words);
        }
        return o;
    };

    // The core: one palette over both, equal on both textures, one CLUT.
    auto load = [&](const std::string& p) -> const splash::Image& {
        return p == "textures/a.png" ? imgA : p == "textures/b.png" ? imgB : imgC;
    };
    const splash::Scene g = grouped("walls");
    const splash::PaletteGroup pg = splash::paletteGroup(g, "walls", BitDepth::Bpp8, false, load);
    CHECK(pg.members == std::vector<std::string>({"textures/a.png", "textures/b.png"}) && pg.palette.size() == 256);
    CHECK(splash::paletteGroup(g, "walls", BitDepth::Bpp4, false, load).members.empty());
    splash::PsxTexture ta = splash::convertTexture(imgA, BitDepth::Bpp8, false, pg.palette);
    splash::PsxTexture tb = splash::convertTexture(imgB, BitDepth::Bpp8, false, pg.palette);
    ta.source = "textures/a.png", tb.source = "textures/b.png";
    ta.paletteGroup = tb.paletteGroup = "walls";
    CHECK(ta.palette == tb.palette && ta.palette == pg.palette);
    {
        std::vector<splash::PsxTexture*> all{&ta, &tb};
        std::vector<std::string> errors;
        const splash::VramLayout layout = splash::packVram(all, splash::VramSettings{}, errors);
        CHECK(errors.empty() && layout.cluts.size() == 1);
        CHECK(ta.clutPackingX == tb.clutPackingX && ta.clutPackingY == tb.clutPackingY);
    }
    // Joint palette quality. Alone, A converts to mean deltaE 1.04 and B to
    // 0.87; on the 256 entries they share (each is about 1000 15-bit colours,
    // none in common) they measure 1.33 and 1.35. Bound 1.6: the measured
    // worst plus under 20 %, and still under the 1.72 testQuantizer's
    // 256 x 256 gradient gets with a palette of its own.
    const double dA = splash::measureTexture(imgA, ta).deltaE, dB = splash::measureTexture(imgB, tb).deltaE;
    CHECK(dA < 1.6 && dB < 1.6);

    // The export: one CLUT, written once, and every triangle of both objects
    // on it.
    Out shared = exportScene(g, "grouped");
    CHECK(shared.ok && shared.cluts == 1 && shared.vramCluts == 1 && shared.clutBytes == pg.palette.size() * 2);
    CHECK(shared.clutWords.size() == 2 && shared.clutWords[0].size() == 2 && shared.clutWords[1].size() == 2);
    std::set<uint32_t> words;
    for (const auto& o : shared.clutWords) words.insert(o.begin(), o.end());
    CHECK(words.size() == 1);
    // Ungrouped, the same scene: a CLUT each.
    Out own = exportScene(grouped(""), "ungrouped");
    const size_t ownBytes = (splash::convertTexture(imgA, BitDepth::Bpp8).palette.size() +
                             splash::convertTexture(imgB, BitDepth::Bpp8).palette.size()) *
                            2;
    CHECK(own.ok && own.cluts == 2 && own.vramCluts == 2 && own.clutBytes == ownBytes);
    // One image ungrouped and in the group on one object: two textures, the
    // grouped triangle on the group's CLUT with B's.
    splash::Scene both = grouped("walls");
    both.objects[0].mesh->materials = {mat("textures/a.png", ""), mat("textures/a.png", "walls")};
    Out mixed = exportScene(both, "mixed");
    CHECK(mixed.ok && mixed.cluts == 2 && mixed.clutWords.size() == 2 && mixed.clutWords[0].size() == 2);
    if (mixed.ok && mixed.clutWords.size() == 2 && mixed.clutWords[0].size() == 2)
        CHECK(mixed.clutWords[0][1] == mixed.clutWords[1][0] && mixed.clutWords[0][0] != mixed.clutWords[0][1]);
    // A 4 bpp texture in the same named group gets a palette of its own.
    splash::Scene deep = grouped("walls");
    deep.objects.push_back(object("C", {mat("textures/c.png", "walls")}, BitDepth::Bpp4, 6));
    CHECK(splash::paletteGroup(deep, "walls", BitDepth::Bpp4, false, load).members ==
          std::vector<std::string>({"textures/c.png"}));
    Out two = exportScene(deep, "depths");
    CHECK(two.ok && two.cluts == 2 && two.clutBytes == (pg.palette.size() + 16) * 2 && two.clutWords.size() == 3);
    if (two.ok && two.clutWords.size() == 3) CHECK(two.clutWords[2][0] != two.clutWords[0][0]);

    // Scene file: the group round-trips, and an ungrouped material has no key.
    splash::Scene saved = grouped("walls");
    saved.objects[1].mesh->materials[0].paletteGroup.clear();
    splash::saveScene(saved, root / "palgroup.scene");
    const std::string text = fileBytes(root / "palgroup.scene");
    size_t keys = 0;
    for (size_t at = text.find("\"paletteGroup\""); at != std::string::npos; at = text.find("\"paletteGroup\"", at + 1))
        keys++;
    CHECK(keys == 1);
    const splash::Scene back = splash::loadScene(root / "palgroup.scene");
    CHECK(back.objects.size() == 2 && back.objects[0].mesh->materials[0].paletteGroup == "walls" &&
          back.objects[1].mesh->materials[0].paletteGroup.empty());
}

// The Triangles meter's simplify fix (#194): one click sets the model's
// import settings' Triangles to what halves the mesh and imports it again;
// undo puts every file the import wrote back byte for byte (the sidecar too)
// and the meter where it was, redo does it again. The saving listed is the
// meter's change.
void testMeterFixSimplify() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = g_outDir / "meter_simplify", proj = dir / "game";
    fs::remove_all(dir, ec);
    fs::create_directories(proj / "models", ec);
    // n x n quads (2 n^2 triangles), one UV island, at `x0` along X.
    auto grid = [](std::ostream& o, int n, double x0, int base) {
        for (int y = 0; y <= n; y++)
            for (int x = 0; x <= n; x++)
                o << "v " << x0 + x * 0.1 << " " << y * 0.1 << " 0\nvt " << double(x) / n << " " << double(y) / n
                  << "\n";
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++) {
                const int a = base + y * (n + 1) + x + 1, b = a + 1, c = a + n + 2, d = a + n + 1;
                o << "f " << a << "/" << a << " " << b << "/" << b << " " << c << "/" << c << "\n";
                o << "f " << a << "/" << a << " " << c << "/" << c << " " << d << "/" << d << "\n";
            }
        return (n + 1) * (n + 1);
    };
    {
        std::ofstream o(dir / "sheet.obj");
        grid(o, 32, 0, 0);  // 2048 triangles
    }
    {
        std::ofstream o(dir / "pair.obj");
        o << "o Big\n";
        const int used = grid(o, 30, 0, 0);  // 1800
        o << "o Small\n";
        grid(o, 13, 5, used);  // 338
    }
    auto tree = [&] {
        std::map<std::string, std::string> files;
        for (fs::recursive_directory_iterator it(proj, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file()) {
                std::ifstream in(it->path(), std::ios::binary);
                files[it->path().lexically_relative(proj).generic_string()].assign(std::istreambuf_iterator<char>(in),
                                                                                   {});
            }
        return files;
    };
    editor::Document doc;
    doc.reset(splash::Scene{}, proj, "game");
    CHECK(editor::placeModel(doc, dir / "sheet.obj", std::nullopt, {0}, {0, 0, 0}).error.empty());
    CHECK(editor::placeModel(doc, dir / "pair.obj", std::nullopt, {1}, {4, 0, 0}).error.empty());
    // A second sheet: the saving counts every instance.
    {
        splash::Scene sc = doc.scene();
        if (sc.objects.size() == 2) {
            splash::Object twin = sc.objects[0];
            twin.name = "Sheet 2";
            twin.transform.position = {0, 0, 3};
            sc.objects.push_back(twin);
        }
        doc.reset(sc, proj, "game");
    }
    const fs::path sheet = proj / "models" / "sheet.obj", pair = proj / "models" / "pair.obj";
    const splash::VramSettings vram = editor::loadVramSettings(proj);
    auto tris = [&]() -> long long {
        splash::Scene c = doc.scene();
        splash::ExportOptions opt;
        opt.dryRun = true;
        opt.vram = vram;
        splash::ExportResult r;
        r.errors = splash::resolvePrefabs(c, proj);
        if (r.ok()) r = splash::exportSplashpack(c, proj, proj / "scene.splashpack", opt);
        CHECK(r.ok());
        return (long long)editor::meterUsed(editor::FixMeter::Tris, r.stats);
    };
    const long long base = tris();
    const editor::MeterFixResult res = editor::findMeterFixes(doc.scene(), proj, vram);
    CHECK(res.ok);
    const std::vector<const editor::MeterFix*> t = editor::fixesFor(res, editor::FixMeter::Tris);
    for (const editor::MeterFix* f : t)
        std::fprintf(stderr, "  simplify fix: %s | %s | model %s target %d saves %lld%s\n", f->title.c_str(),
                     f->detail.c_str(), f->model.c_str(), f->target, f->saving(editor::FixMeter::Tris),
                     f->approximate ? " (approximate)" : "");
    auto find = [&](const std::string& mesh) -> const editor::MeterFix* {
        for (const editor::MeterFix* f : t)
            if (f->mesh == mesh) return f;
        return nullptr;
    };
    const editor::MeterFix* one = nullptr;
    for (const editor::MeterFix* f : t)
        if (f->mesh.rfind("meshes/sheet", 0) == 0) one = f;
    CHECK(one != nullptr);
    if (!one) return;
    CHECK(one->oneClick() && one->model == "models/sheet.obj" && one->target == 1024 && !one->approximate);
    CHECK(one->triangles == 2048 && one->simplified > 0 && one->simplified <= 1024 &&
          one->title.find(" x 2") != std::string::npos);
    CHECK(one->before[int(editor::FixMeter::Tris)] == size_t(base));

    // Apply: the sidecar gets the target, the mesh what was listed, and the
    // meter moves by the saving shown.
    const std::map<std::string, std::string> was = tree();
    const editor::MeterFix fix = *one;
    std::string error;
    const size_t steps = doc.historySize();
    CHECK(editor::applyFix(doc, fix, &error) && error.empty());
    CHECK(doc.historySize() == steps + 1);
    CHECK(splash::loadImportSettings(sheet).targetTriangles == 1024 &&
          splash::loadImportSettings(sheet).sourceTriangles == 2048);
    const long long applied = tris();
    std::fprintf(stderr, "  sheet: meter %lld -> %lld (moved %lld), listed saving %lld\n", base, applied,
                 base - applied, fix.saving(editor::FixMeter::Tris));
    CHECK(base - applied == fix.saving(editor::FixMeter::Tris));
    {
        int n = 0;
        for (const auto& sm : splash::loadMesh(proj / fix.mesh).submeshes) n += int(sm.size() / 3);
        CHECK(n == fix.simplified);
    }
    const std::map<std::string, std::string> now = tree();
    CHECK(now != was);
    CHECK(!editor::applyFix(doc, fix));  // the target is there already: nothing to do

    // Undo: every file as it was, byte for byte, and the meter back.
    CHECK(doc.undo());
    CHECK(tree() == was);
    CHECK(splash::loadImportSettings(sheet).targetTriangles == 0);
    CHECK(tris() == base);
    // Redo: the simplified files again.
    CHECK(doc.redo());
    CHECK(tree() == now);
    CHECK(tris() == applied);
    CHECK(doc.undo() && tree() == was && tris() == base);

    // Two meshes in one model: the target that halves one brings the other
    // down in proportion, and the saving counts both.
    const editor::MeterFix* big = find("meshes/pair/Big.mesh");
    CHECK(big != nullptr);
    if (big) {
        CHECK(big->oneClick() && big->model == "models/pair.obj" && big->triangles == 1800);
        // floor(target x 1800 / 2138) is 900 from target 1069 on.
        CHECK(big->target == 1069 && big->detail.find("1 other mesh") != std::string::npos);
        const editor::MeterFix fx = *big;
        CHECK(editor::applyFix(doc, fx));
        const long long a = tris();
        std::fprintf(stderr, "  pair: meter %lld -> %lld (moved %lld), listed saving %lld\n", base, a, base - a,
                     fx.saving(editor::FixMeter::Tris));
        CHECK(base - a == fx.saving(editor::FixMeter::Tris));
        CHECK(doc.undo() && tree() == was && tris() == base && splash::loadImportSettings(pair).targetTriangles == 0);
    }

    // Simplified already: the next import starts from the file again, so the
    // count is an estimate, said so.
    {
        splash::ImportSettings s = splash::loadImportSettings(sheet);
        s.targetTriangles = 1500;
        splash::saveImportSettings(sheet, s);
        CHECK(editor::reimportModel(doc, sheet).error.empty());
        const editor::MeterFixResult again = editor::findMeterFixes(doc.scene(), proj, vram);
        const editor::MeterFix* f = nullptr;
        for (const editor::MeterFix* x : editor::fixesFor(again, editor::FixMeter::Tris))
            if (x->mesh == fix.mesh) f = x;
        CHECK(f && f->oneClick() && f->approximate && f->detail.rfind("Keeps about ", 0) == 0 &&
              f->target == f->triangles / 2);
        if (f) {
            const long long b = tris();
            const editor::MeterFix fx = *f;
            CHECK(editor::applyFix(doc, fx));
            std::fprintf(stderr, "  sheet simplified already: meter %lld -> %lld (moved %lld), listed about %lld\n", b,
                         tris(), b - tris(), fx.saving(editor::FixMeter::Tris));
            CHECK(doc.undo() && splash::loadImportSettings(sheet).targetTriangles == 1500 && tris() == b);
        }
    }

    // Not from a model, or skinned: listed, Select only, the reason given.
    {
        splash::Mesh m = splash::loadMesh(proj / fix.mesh);
        splash::saveMesh(m, proj / "loose.mesh");
        splash::Scene sc = doc.scene();
        splash::Object loose;
        loose.name = "Loose";
        splash::MeshComponent mc;
        mc.mesh = "loose.mesh";
        mc.materials = {splash::Material{}};
        loose.mesh = mc;
        for (int k = 0; k < 3; k++) sc.objects.push_back(loose);
        editor::Document d2;
        d2.reset(sc, proj, "game");
        const editor::MeterFixResult r2 = editor::findMeterFixes(d2.scene(), proj, vram);
        const editor::MeterFix* f = nullptr;
        for (const editor::MeterFix* x : editor::fixesFor(r2, editor::FixMeter::Tris))
            if (x->mesh == "loose.mesh") f = x;
        CHECK(f && !f->oneClick() && f->detail.find("not from an imported model") != std::string::npos);
        if (f) CHECK(!editor::applyFix(d2, *f, &error) && !error.empty());
    }
    fs::remove_all(dir, ec);
}

TEST(MeterFixes, testMeterFixes) { testMeterFixes(); }
TEST(MeterFixes, testMeterFixCarriers) { testMeterFixCarriers(); }
TEST(MeterFixes, testMeterFixMaterialDepth) { testMeterFixMaterialDepth(); }
TEST(MeterFixes, testPaletteGroup) { testPaletteGroup(); }
TEST(MeterFixes, testMeterFixSimplify) { testMeterFixSimplify(); }
