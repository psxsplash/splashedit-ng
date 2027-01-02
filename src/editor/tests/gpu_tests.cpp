#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

// ---- UI image preview: which texel each pixel shows (splashedit-ng#331).

// The texel (u << 8 | v) at each pixel of a w x h image drawn from a tw x th
// texture as psxsplash#135 draws a scaled one: two gouraud triangles over the
// rect, UVs from 0 to tw (th) below 2x, else to tw - 1 (th - 1), through the
// gpu_raster model. Texel (u, v) is the 15-bit word v * 128 + u + 1 at 512,0.
std::vector<int> uiImageGpuTexels(int tw, int th, int w, int h) {
    std::vector<uint32_t> f = {0xa0000000, gpdXY(512, 0), gpdXY(tw, th)};
    for (int i = 0; i < tw * th; i += 2) {
        auto word = [&](int k) { return k < tw * th ? uint32_t((k / tw) * 128 + k % tw + 1) : 0u; };
        f.push_back(word(i) | word(i + 1) << 16);
    }
    const uint32_t uR = w < 2 * tw ? tw : tw - 1, vB = h < 2 * th ? th : th - 1, page = 0x108u << 16;  // 15-bit, x 512
    auto vtx = [&](uint32_t cmd, int x, int y, uint32_t u, uint32_t v, uint32_t extra) {
        f.insert(f.end(), {cmd | 0x808080, gpdXY(x, y), extra | v << 8 | u});
    };
    vtx(0x35000000, 0, 0, 0, 0, 0), vtx(0, w, 0, uR, 0, page), vtx(0, 0, h, 0, vB, 0);  // raw: texels as they are
    vtx(0x35000000, w, 0, uR, 0, 0), vtx(0, w, h, uR, vB, page), vtx(0, 0, h, 0, vB, 0);
    gpuraster::Options o;
    o.dither = false;
    const gpuraster::Gpu g = gpdRender(f, {}, o);
    std::vector<int> out;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const int k = (g.at(x, y) & 0x7fff) - 1;
            out.push_back(k < 0 ? -1 : (k % 128) << 8 | k / 128);
        }
    return out;
}

void testUiImageTexels() {
    using namespace editor::uic;
    const Screen s;
    // A texture whose every texel is its own colour: (u, v) is red u & 31, green 16 + u / 32, blue v.
    auto texture = [](const char* name, int tw, int th) {
        splash::Image img;
        img.width = tw;
        img.height = th;
        for (int v = th - 1; v >= 0; v--)  // splash::Image rows run bottom-up
            for (int u = 0; u < tw; u++) img.pixels.push_back({(u & 31) / 31.f, (16 + u / 32) / 31.f, v / 31.f, 1});
        splash::savePng(img, g_outDir / name);
    };
    // The texel (u << 8 | v) at each pixel of the preview of `name` drawn at w x h, -1 for none.
    auto preview = [&](const char* name, int w, int h) {
        splash::Scene sc;
        sc.canvases.resize(1);
        splash::UIElement im = uiBox("im", 16, 40, w, h);
        im.type = splash::UIElementType::Image;
        im.texture = name;
        im.bitDepth = splash::BitDepth::Bpp16;
        im.color = {0.5f, 0.5f, 0.5f};  // tint 128: the texels as they are
        sc.canvases[0].elements.push_back(im);
        Assets assets;
        assets.refresh(g_outDir, 0);
        const std::vector<uint32_t> px = render(sc, {true}, s, assets, 0);
        auto c5 = [](uint32_t p, int sh) { return int((p >> sh) & 0xff) >> 3; };
        std::vector<int> out;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const uint32_t p = px[size_t(40 + y) * size_t(s.w) + size_t(16 + x)];
                out.push_back(p ? (c5(p, 0) | (c5(p, 8) - 16) << 5) << 8 | c5(p, 16) : -1);
            }
        return out;
    };
    // Measured in pcsx-redux from psxsplash#135 (scene uiimg.scene, a 128x13
    // one-texel checkerboard at 1:1, 2x and 1.5x): how many pixels each texel
    // takes, per column (u) and per row (v), the same in every row and column.
    struct Case {
        int w, h;
        const char *uRuns, *vRuns;
    };
    const std::string one(128, '1'), twos = std::string(64, '2') + "3" + std::string(62, '2') + "1", halves = [] {
        std::string r;
        for (int i = 0; i < 64; i++) r += "12";
        return r;
    }();
    const Case cases[] = {{128, 13, one.c_str(), "1111111111111"},
                          {256, 26, twos.c_str(), "2222223222221"},
                          {192, 19, halves.c_str(), "1212121121212"}};
    texture("uitexels.png", 128, 13);
    for (const Case& c : cases) {
        std::vector<int> want;
        auto expand = [](const char* runs) {
            std::vector<int> seq;
            for (int k = 0; runs[k]; k++) seq.insert(seq.end(), size_t(runs[k] - '0'), k);
            return seq;
        };
        const std::vector<int> us = expand(c.uRuns), vs = expand(c.vRuns);
        CHECK(int(us.size()) == c.w && int(vs.size()) == c.h);
        for (int y = 0; y < c.h; y++)
            for (int x = 0; x < c.w; x++) want.push_back(us[size_t(x)] << 8 | vs[size_t(y)]);
        const std::vector<int> got = preview("uitexels.png", c.w, c.h);
        int bad = 0;
        for (size_t i = 0; i < got.size(); i++) bad += got[i] != want[i];
        if (bad)
            std::fprintf(stderr, "uiimage %dx%d: %d of %zu pixels show another texel\n", c.w, c.h, bad, got.size());
        CHECK(bad == 0);
        CHECK(uiImageGpuTexels(128, 13, c.w, c.h) == want);  // the model agrees with redux
    }
    // Neither square nor a whole scale: 5x3 at 7x4, against the model.
    texture("uitexels53.png", 5, 3);
    const std::vector<int> got = preview("uitexels53.png", 7, 4), model = uiImageGpuTexels(5, 3, 7, 4);
    CHECK(got == model && model.front() == 0 && model.back() == (4 << 8 | 2));
}

void testGpuDumpParse() {
    namespace fs = std::filesystem;
    // A polygon that starts in one GP0 packet and ends in the next, a GP1 word between them.
    const std::vector<uint8_t> bytes = gpdBytes({
        gpdPacket(6, {2}),                                         // GPUVersion
        gpdPacket(0x12, {0x00006968}),                             // Comment "hi"
        gpdPacket(1, {0x00000000}),                                // reset
        gpdPacket(5, {}),                                          // TraceBegin
        gpdPacket(0, {0x200000ff, gpdXY(10, 20)}),                 // flat triangle, first two words
        gpdPacket(1, {0x05000000 | 256u << 10}),                   // display start 0,256
        gpdPacket(0, {gpdXY(30, 40), gpdXY(-5, 60), 0xe1000005}),  // the rest, then E1
        gpdPacket(2, {0, 0}),                                      // VSync
    });
    gpudump::Dump d;
    std::string err;
    CHECK(gpudump::parse(bytes, d, &err));
    CHECK(d.packets.size() == 8 && d.version == 2 && d.comment == "hi" && !d.truncated);
    const gpudump::CommandList list = gpudump::decode(d);
    CHECK(list.commands.size() == 5);  // reset, display start, triangle, E1, vsync
    CHECK(list.drawn.size() == 1 && list.frames == 1 && !list.incomplete);
    if (list.commands.size() == 5 && list.drawn.size() == 1) {
        const gpudump::Command& gp1 = list.commands[1];
        CHECK(gp1.kind == gpudump::Kind::Gp1 && gp1.state.displayY() == 256 && gp1.live);
        const gpudump::Command& tri = list.commands[size_t(list.drawn[0])];
        CHECK(list.drawn[0] == 2 && tri.kind == gpudump::Kind::Polygon && !tri.quad() && !tri.textured() && tri.live);
        CHECK(tri.words.size() == 4 && tri.vertices.size() == 3);
        CHECK(tri.vertices[2].x == -5 && tri.vertices[2].y == 60 && tri.vertices[0].r == 0xff);
        // Its words: two in the first GP0 packet, two in the second, a GP1 packet between.
        CHECK(tri.firstWord == 12 && tri.lastWord == 18);
        CHECK(gpudump::typeName(tri) == "tri-flat");
        CHECK(list.commands[3].kind == gpudump::Kind::DrawMode && list.commands[3].state.pageX() == 5 * 64);
        CHECK(list.commands[4].kind == gpudump::Kind::VSync);
    }
    // Saved back byte for byte.
    fs::create_directories(g_outDir);
    const fs::path file = g_outDir / "frame.gpd";
    CHECK(gpudump::save(file, d, &err));
    gpudump::Dump again;
    CHECK(gpudump::load(file, again, &err) && again.words == d.words);
    // Not a dump; a last packet cut short; a command cut short.
    std::vector<uint8_t> bad = bytes;
    bad[3] = 'X';
    CHECK(!gpudump::parse(bad, d, &err) && !err.empty());
    std::vector<uint8_t> cut(bytes.begin(), bytes.end() - 4);
    CHECK(gpudump::parse(cut, d, &err) && d.truncated && d.packets.size() == 7);
    CHECK(gpudump::parse(gpdBytes({gpdPacket(0, {0x200000ff, gpdXY(1, 1)})}), d, &err) &&
          gpudump::decode(d).incomplete);
}

// psxsplash capture tags (gpudump::PrimTag): 2 GP0(00h) words after a mesh
// triangle's words name its object, triangle and ordering-table slot.
uint32_t gpdTag1(unsigned kind, unsigned obj, unsigned tri) {
    return 0x00a00000u | kind << 18 | (obj >> 10) << 16 | tri;
}

uint32_t gpdTag2(unsigned obj, unsigned slot) { return (obj & 0x3ffu) << 14 | slot; }

void testGpuTags() {
    namespace fs = std::filesystem;
    using gpudump::Kind;
    // A: gouraud-textured triangle, tagged (object 1500 needs the high bits in word 1).
    const std::vector<uint32_t> a = {0x340000ff, gpdXY(0, 0), 0x7c400010,   0x0000ff00, gpdXY(40, 0),
                                     0x00051120, 0x000000ff,  gpdXY(0, 40), 0x00003010};
    const std::vector<uint32_t> b = {0x200000ff, gpdXY(50, 50), gpdXY(60, 50), gpdXY(50, 60)};  // B: flat, untagged
    const std::vector<uint32_t> c = {0x3000ff00,   gpdXY(5, 5), 0x00ff0000,
                                     gpdXY(25, 5), 0x000000ff,  gpdXY(5, 25)};  // C: gouraud
    std::vector<uint32_t> tagged, plain;
    auto add = [](std::vector<uint32_t>& v, const std::vector<uint32_t>& w) { v.insert(v.end(), w.begin(), w.end()); };
    add(tagged, a), add(tagged, {gpdTag1(0, 1500, 7), gpdTag2(1500, 300)});
    add(tagged, b);
    add(tagged, c), add(tagged, {gpdTag1(1, 3, 65535), gpdTag2(3, 0x3fff)});
    add(plain, a), add(plain, b), add(plain, c);
    const gpudump::CommandList t = gpdFrame(tagged), p = gpdFrame(plain);
    // The tag words are no commands of their own: the same commands and primitives as without them.
    CHECK(t.commands.size() == p.commands.size() && t.drawn == p.drawn && t.drawn.size() == 3);
    CHECK(t.tagged == 2 && p.tagged == 0);
    if (t.drawn.size() == 3 && p.drawn.size() == 3) {
        const gpudump::Command& ta = t.commands[size_t(t.drawn[0])];
        const gpudump::Command& tb = t.commands[size_t(t.drawn[1])];
        const gpudump::Command& tc = t.commands[size_t(t.drawn[2])];
        CHECK(ta.tag.present && ta.tag.kind == gpudump::kTagMain && ta.tag.obj == 1500 && ta.tag.tri == 7 &&
              ta.tag.slot == 300);
        CHECK(ta.words.size() == 9 && ta.words == a);  // the tag is not in the polygon's words
        CHECK(!tb.tag.present);
        CHECK(tc.tag.present && tc.tag.kind == gpudump::kTagFog && tc.tag.obj == 3 && tc.tag.tri == 65535 &&
              tc.tag.slot == gpudump::kTagNoSlot);
        for (int i = 0; i < 3; ++i) CHECK(!p.commands[size_t(p.drawn[size_t(i)])].tag.present);
        CHECK(gpudump::tagText(ta.tag, nullptr) == "object (#1500), triangle 7, OT slot 300");
        CHECK(gpudump::tagText(tc.tag, nullptr) == "object (#3), triangle 65535, OT slot ?, fog pass");
        CHECK(gpudump::tagText(tb.tag, nullptr).empty());
    }
    // And they draw the same.
    CHECK(gpdRender(tagged).vram == gpdRender(plain).vram);
    // An untagged stream decodes as before: a plain NOP stays a NOP command.
    {
        const gpudump::CommandList n =
            gpdFrame({0x00000000, 0x200000ff, gpdXY(1, 1), gpdXY(9, 1), gpdXY(1, 9), 0x00123456});
        CHECK(n.commands.size() >= 3 && n.drawn.size() == 1 && n.tagged == 0);
        int nops = 0;
        for (const gpudump::Command& cmd : n.commands) nops += cmd.live && cmd.kind == Kind::Nop;
        CHECK(nops == 2);
    }
    // Broken pairs are left alone: word 1 then a fill (no word 2), a stray word 2, a tag after a
    // rectangle (not a mesh triangle), a second tag after a tagged triangle. Each word stays a NOP.
    {
        std::vector<uint32_t> s;
        add(s, b), add(s, {gpdTag1(0, 9, 9)}),
            add(s, {0x02000000, gpdXY(0, 100), gpdXY(16, 4)});                              // B, lone word 1, fill
        add(s, {gpdTag2(4, 4)});                                                            // stray word 2
        add(s, {0x60ffffff, gpdXY(70, 70), gpdXY(4, 4), gpdTag1(0, 5, 5), gpdTag2(5, 5)});  // rect + tag
        add(s, c), add(s, {gpdTag1(0, 2, 11), gpdTag2(2, 12), gpdTag1(0, 8, 8), gpdTag2(8, 8)});  // C + 2 tags
        add(s, b), add(s, {gpdTag1(0, 6, 6)});  // B + word 1 at the end
        const gpudump::CommandList l = gpdFrame(s);
        CHECK(l.drawn.size() == 5 && l.tagged == 1);
        int nops = 0;
        for (const gpudump::Command& cmd : l.commands) nops += cmd.live && cmd.kind == Kind::Nop;
        CHECK(nops == 7);
        if (l.drawn.size() == 5) {
            CHECK(!l.commands[size_t(l.drawn[0])].tag.present);
            CHECK(l.commands[size_t(l.drawn[1])].kind == Kind::Fill && !l.commands[size_t(l.drawn[1])].tag.present);
            CHECK(l.commands[size_t(l.drawn[2])].kind == Kind::Rect && !l.commands[size_t(l.drawn[2])].tag.present);
            const gpudump::PrimTag& tc = l.commands[size_t(l.drawn[3])].tag;
            CHECK(tc.present && tc.obj == 2 && tc.tri == 11 && tc.slot == 12);
            CHECK(!l.commands[size_t(l.drawn[4])].tag.present);
        }
    }
    // A pair split across GP0 packets still pairs; a GP1 word between them breaks it.
    {
        std::vector<uint32_t> first = b;
        first.push_back(gpdTag1(0, 1, 2));
        auto decodeWith = [&](std::vector<std::vector<uint32_t>> mid) {
            std::vector<std::vector<uint32_t>> pk = {gpdPacket(1, {0}), gpdPacket(5, {}), gpdPacket(0, first)};
            pk.insert(pk.end(), mid.begin(), mid.end());
            pk.push_back(gpdPacket(0, {gpdTag2(1, 3)}));
            gpudump::Dump d;
            std::string err;
            CHECK(gpudump::parse(gpdBytes(pk), d, &err));
            return gpudump::decode(d);
        };
        const gpudump::CommandList joined = decodeWith({}), broken = decodeWith({gpdPacket(1, {0x05000000})});
        CHECK(joined.tagged == 1 && joined.drawn.size() == 1 && joined.commands[size_t(joined.drawn[0])].tag.slot == 3);
        CHECK(broken.tagged == 0 && broken.drawn.size() == 1 && !broken.commands[size_t(broken.drawn[0])].tag.present);
    }

    // Names: the object table and name table of an exported pack.
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    const fs::path dir = g_outDir / "gputags";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const splash::Scene sc = splash::loadScene(project / "courtyard.scene");
    const splash::ExportResult r = splash::exportSplashpack(sc, project, dir / "scene_0.splashpack");
    CHECK(r.ok());
    gpudump::TagScene scene;
    std::string err;
    CHECK(gpudump::loadTagScene(dir / "scene_0.splashpack", scene, &err));
    CHECK(int(scene.objects.size()) == r.stats.gameObjects && scene.objects.size() >= 2);
    int tris = 0, floorObj = -1;
    for (size_t i = 0; i < scene.objects.size(); ++i) {
        tris += scene.objects[i].triangles;
        CHECK(scene.objects[i].looks.size() == scene.objects[i].triangles);
        if (scene.objects[i].name == "Floor") floorObj = int(i);
    }
    CHECK(tris == r.stats.triangles && floorObj >= 0);
    CHECK(!gpudump::parseTagScene({'S', 'P', 0}, scene, &err) && !err.empty());
    if (floorObj >= 0) {
        CHECK(gpudump::loadTagScene(dir / "scene_0.splashpack", scene, &err));
        const gpudump::TagScene::Object& fo = scene.objects[size_t(floorObj)];
        // A textured triangle with the floorObj's triangle 0 CLUT and page, tagged as it.
        const uint32_t look = fo.looks.empty() ? 0 : fo.looks[0];
        const std::vector<uint32_t> tri = {
            0x24808080, gpdXY(0, 0), (look & 0xffff0000u) | 0x0000, gpdXY(8, 0), (look & 0x19f) << 16, gpdXY(0, 8), 0};
        std::vector<uint32_t> s = tri;
        add(s, {gpdTag1(0, unsigned(floorObj), 0), gpdTag2(unsigned(floorObj), 40)});
        const gpudump::CommandList l = gpdFrame(s);
        CHECK(l.tagged == 1);
        CHECK(gpudump::matchTagScene(l, {scene}) == 0);
        if (l.tagged == 1)
            CHECK(gpudump::tagText(l.commands[size_t(l.drawn[0])].tag, &scene) ==
                  "object Floor (#" + std::to_string(floorObj) + "), triangle 0, OT slot 40");
        // Two equally good packs: no answer. A pack the triangle index does not fit: not that one.
        CHECK(gpudump::matchTagScene(l, {scene, scene}) == -1);
        gpudump::TagScene shortPack = scene;
        shortPack.objects[size_t(floorObj)].triangles = 0;
        shortPack.objects[size_t(floorObj)].looks.clear();
        CHECK(gpudump::matchTagScene(l, {shortPack}) == -1 && gpudump::matchTagScene(l, {shortPack, scene}) == 1);
        gpudump::TagScene few = scene;
        few.objects.resize(size_t(floorObj));
        CHECK(gpudump::matchTagScene(l, {few}) == -1);
    }
}

void testGpuDecode() {
    using gpudump::Kind;
    const std::vector<uint32_t> frame = {
        0x4800ff00,      gpdXY(0, 0),
        gpdXY(10, 0),    gpdXY(10, 10),
        0x55555555,  // flat polyline, 3 points
        0x58ff0000,      gpdXY(0, 0),
        0x0000ff00,      gpdXY(5, 5),
        0x000000ff,      gpdXY(9, 0),
        0x50005000,  // gouraud polyline
        0x40ffffff,      gpdXY(1, 2),
        gpdXY(3, 4),  // line
        0x60102030,      gpdXY(4, 4),
        gpdXY(20, 10),  // variable rect
        0x68000000,      gpdXY(1, 1),
        0x70000000,      gpdXY(2, 2),
        0x78000000,      gpdXY(3, 3),  // 1x1, 8x8, 16x16
        0xa0000000,      gpdXY(100, 0),
        gpdXY(3, 1),     0x00020001,
        0x00000003,  // 3 pixels: two data words
        0x2c808080,      gpdXY(0, 0),
        0x7d000000,      gpdXY(8, 0),
        0x00850008,      gpdXY(0, 8),
        0x0800,          gpdXY(8, 8),
        0x0808,  // textured quad
        0x7c808080,      gpdXY(0, 0),
        0x7d000000,  // textured rect16 after it
        0x02ffffff,      gpdXY(0x13, 7),
        gpdXY(0x3f1, 9),  // fill
        0x80000000,      gpdXY(1, 2),
        gpdXY(3, 4),     gpdXY(0, 0),  // VRAM copy, size 0 = max
        0xe2012345,      0xe5000000 | (0x7ffu - 9) << 11 | 12u,
        0xe6000003,
    };
    const gpudump::CommandList l = gpdFrame(frame);
    std::vector<int> d = l.drawn;
    CHECK(d.size() == 12);
    if (d.size() != 12) return;
    const auto& pl = l.commands[size_t(d[0])];
    CHECK(pl.kind == Kind::Line && pl.vertices.size() == 3 && pl.words.size() == 5 &&
          gpudump::typeName(pl) == "polyline");
    const auto& pg = l.commands[size_t(d[1])];
    CHECK(pg.kind == Kind::Line && pg.gouraud() && pg.vertices.size() == 3 && pg.vertices[1].g == 0xff &&
          pg.words.size() == 7);
    CHECK(l.commands[size_t(d[2])].vertices.size() == 2 && gpudump::typeName(l.commands[size_t(d[2])]) == "line");
    const auto& rv = l.commands[size_t(d[3])];
    CHECK(rv.kind == Kind::Rect && rv.width == 20 && rv.height == 10 && rv.vertices[0].r == 0x30);
    CHECK(l.commands[size_t(d[4])].width == 1 && l.commands[size_t(d[5])].width == 8 &&
          l.commands[size_t(d[6])].height == 16);
    const auto& up = l.commands[size_t(d[7])];
    CHECK(up.kind == Kind::CopyIn && up.width == 3 && up.height == 1 && up.words.size() == 5);
    const auto& quad = l.commands[size_t(d[8])];
    CHECK(quad.quad() && quad.textured() && quad.clut == 0x7d00 && quad.vertices[1].u == 8 && quad.vertices[3].v == 8);
    CHECK(quad.state.pageX() == 5 * 64 && quad.state.depth() == 1 && quad.state.blendMode() == 0);
    CHECK(gpudump::typeName(quad) == "quad-flat-tex");
    // The quad's page attribute stays for the rect after it.
    const auto& rt = l.commands[size_t(d[9])];
    CHECK(rt.kind == Kind::Rect && rt.textured() && rt.state.pageX() == 5 * 64 && rt.clutY() == 0x7d00 >> 6);
    const auto& fill = l.commands[size_t(d[10])];
    CHECK(fill.kind == Kind::Fill && fill.dstX == 0x10 && fill.dstY == 7 && fill.width == 0x400 && fill.height == 9);
    // A copy size of 0 is the maximum.
    const auto& copy = l.commands[size_t(d[11])];
    CHECK(copy.kind == Kind::CopyVram && copy.srcX == 1 && copy.dstY == 4 && copy.width == 1024 && copy.height == 512);
    const gpudump::GpuState& last = l.commands.back().state;
    CHECK(last.offsetX == 12 && last.offsetY == -10 && last.setMask && last.checkMask && last.texWindow == 0x12345);
}

// Silhouettes: the same record with mode 2, the sun in the table's second
// word, the render buffer sized for the caster's triangles, and the model
// (flattened onto the floor, along the mixed light). `blob`: the same scene
// exported with a Blob on the Crate, its shadow table at `table`.
static void testSilhouettes(const splash::Scene& base, const std::filesystem::path& project,
                            const std::filesystem::path& dir, const std::string& blob, uint32_t table) {
    using roomtest::rd16;
    using roomtest::rd32;
    namespace shadow = splash::shadow;
    splash::Scene sc = base;
    findNamed(sc, "Crate")->mesh->shadow = splash::ShadowMode::Silhouette;
    splash::saveScene(sc, dir / "silhouette.scene");
    splash::Scene back = splash::loadScene(dir / "silhouette.scene");
    CHECK(findNamed(back, "Crate")->mesh->shadow == splash::ShadowMode::Silhouette);
    // The strongest directional light, turned to shine along +X, 45 degrees down.
    splash::Object* sun = nullptr;
    for (splash::Object& o : sc.objects)
        if (o.light && o.light->kind == splash::LightKind::Directional &&
            (!sun || o.light->intensity > sun->light->intensity))
            sun = &o;
    CHECK(sun != nullptr);
    if (!sun) return;
    // Yaw 90 (forward +X), then pitch 45 down about its own X.
    const float h = std::sqrt(0.5f), c = std::cos(0.39269908f), s = std::sin(0.39269908f);
    sun->transform.rotation = {h * s, h * c, -h * s, h * c};
    const splash::ExportResult r = splash::exportSplashpack(sc, project, dir / "silhouette.splashpack");
    CHECK(r.ok() && r.stats.shadows == 1);
    const std::string b = fileBytes(dir / "silhouette.splashpack");
    CHECK(rd16(b, 2) == 28 && uint32_t(rd32(b, 156)) == table);
    CHECK(rd16(b, table) == 1 && int8_t(b[table + 2]) == 64 && int8_t(b[table + 3]) == 0);
    CHECK(rd16(b, table + 4) == rd16(blob, table + 4));
    // The Crate is closed; without one of its triangles it is not.
    CHECK(uint8_t(b[table + 6]) == shadow::kModeSilhouetteClosed);
    CHECK(uint8_t(b[table + 7]) == 153);
    // Half the footprint of the Crate, a 1 m box turned about Y.
    const splash::Quat q = findNamed(sc, "Crate")->transform.rotation;
    const float yaw = 2 * std::atan2(q.y, q.w), side = std::fabs(std::cos(yaw)) + std::fabs(std::sin(yaw));
    CHECK(std::abs(int(rd16(b, table + 8)) - int(std::lround(side / 2 / sc.settings.gteScaling * 4096.f))) <= 1);
    const size_t nlua = rd16(b, 4), at = 160 + 8 * nlua + 92 * size_t(rd16(b, table + 4));
    const size_t tris = rd16(b, at + 52);
    CHECK(tris >= 12);
    CHECK(uint32_t(rd32(b, 152)) == uint32_t(rd32(blob, 152)) - shadow::kBumpBytes + shadow::silhouetteBumpBytes(tris));

    {
        std::filesystem::create_directories(dir / "open");
        splash::Mesh open = splash::loadMesh(project / findNamed(sc, "Crate")->mesh->mesh);
        CHECK(!open.submeshes.empty() && open.submeshes[0].size() > 3);
        open.submeshes[0].resize(open.submeshes[0].size() - 3);
        std::filesystem::copy(
            project, dir / "open",
            std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
        splash::saveMesh(open, dir / "open" / findNamed(sc, "Crate")->mesh->mesh);
        const splash::ExportResult ro = splash::exportSplashpack(sc, dir / "open", dir / "open.splashpack");
        const std::string bo = fileBytes(dir / "open.splashpack");
        CHECK(ro.ok() && uint8_t(bo[uint32_t(rd32(bo, 156)) + 6]) == shadow::kModeSilhouette);
    }

    // With holes in its texture it is not closed either, and the console draws the
    // shadow through the fog mask CLUTs (header words at 58 and 66), with fog and the
    // edge fade off too. Without the shadow there are none then.
    {
        const std::filesystem::path holes = dir / "holes";
        std::filesystem::create_directories(holes);
        std::filesystem::copy(
            project, holes,
            std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
        const splash::Object& crate = *findNamed(sc, "Crate");
        const std::filesystem::path png = holes / crate.mesh->materials.at(0).texture;
        splash::Image img = splash::loadImage(png);
        for (size_t i = 0; i < img.pixels.size() / 2; i++) img.pixels[i].a = 0;
        splash::savePng(img, png);
        splash::Scene cut = sc;
        cut.settings.fog.enabled = cut.settings.edgeFade = false;
        const splash::ExportResult rh = splash::exportSplashpack(cut, holes, dir / "holes.splashpack");
        const std::string bh = fileBytes(dir / "holes.splashpack");
        CHECK(rh.ok() && uint8_t(bh[uint32_t(rd32(bh, 156)) + 6]) == shadow::kModeSilhouette);
        CHECK(rd16(bh, 58) != 0 || rd16(bh, 66) != 0);
        findNamed(cut, "Crate")->mesh->shadow = splash::ShadowMode::Blob;
        CHECK(splash::exportSplashpack(cut, holes, dir / "holes.splashpack").ok());
        const std::string bb = fileBytes(dir / "holes.splashpack");
        CHECK(rd16(bb, 58) == 0 && rd16(bb, 66) == 0);
        CHECK(shadow::silhouetteBumpBytes(10, true) == shadow::silhouetteBumpBytes(10) + 120);
    }

    // The words: straight down without a sun, clamped at the ends.
    CHECK(shadow::sunWord({}) == 0 && shadow::sunWord({0.5f, -2.f}) == uint16_t(32 | (uint8_t(-127) << 8)));
    CHECK(shadow::slopesAlong({1, 0, 0}).x == 0 && shadow::slopesAlong({4, -1, 2}).x == 2 &&
          shadow::slopesAlong({4, -1, 2}).z == 1);
    // The mix: the sun with no lamp in range, a strong near lamp's own
    // direction, and nothing jumping as the caster leaves the lamp's range.
    const shadow::Slopes sunS{0.5f, 0};
    CHECK(shadow::mixSlopes({20, 0, 0}, {{{0, 2, 0}, 10, 1}}, sunS).x == 0.5f);
    const shadow::Slopes nearLamp = shadow::mixSlopes({-1, 0, 0}, {{{0, 2, 0}, 100, 4}}, sunS);
    CHECK(std::fabs(nearLamp.x + 0.5f) < 1e-4f && std::fabs(nearLamp.z) < 1e-4f);
    float last = 0.5f;
    for (float x = -12; x <= 12; x += 0.05f) {
        const float v = shadow::mixSlopes({x, 0, 0}, {{{0, 2, 0}, 10, 1}}, sunS).x;
        CHECK(std::fabs(v - last) < 0.06f);
        last = v;
    }
    // On a floor rising 1 in 4 along X, with the light going +X: every point
    // lands on the floor's plane, moved along the light.
    std::vector<std::vector<splash::Vec3>> sq = {{{0, 0, 0}, {4, 1, 0}, {4, 1, 4}, {0, 0, 4}}};
    std::vector<splash::ExportStats::NavRegionInfo> in(1);
    in[0].planeA = 0.25f;
    in[0].walkoffEdges = 1;
    const shadow::Silhouette f = shadow::silhouetteFor({2, 0.5f, 2}, 0.5f, 1.5f, 0.5f, 100, sq, in, {}, sunS);
    CHECK(f.visible && f.darkness == 1.f && f.floor.region == 0);
    for (const splash::Vec3 p :
         {splash::Vec3{2, 1.5f, 2}, splash::Vec3{1.5f, 1.f, 2.5f}, splash::Vec3{2.5f, 0.625f, 1.f}}) {
        const splash::Vec3 q = f.flatten(p);
        CHECK(std::fabs(q.y - 0.25f * q.x) < 1e-5f && std::fabs((q.x - p.x) - 0.5f * (p.y - q.y)) < 1e-5f &&
              q.z == p.z);
    }
    CHECK(std::fabs(shadow::silhouetteFor({2, 0.5f, 0.25f}, 0.5f, 1.5f, 0.5f, 100, sq, in, {}, sunS).darkness - 0.5f) <
          1e-4f);
}

// ---- Blob shadows (core/shadow.hh): the mesh fields round-trip through the
// scene file, written only when not the default; a scene without a Blob
// exports v27 bytes whatever its shadow settings; with one it exports v28,
// the header 4 bytes longer and its shadowTableOffset at 156 pointing at
// {u16 count, u16 0, {u16 object, u8 mode, u8 darkness, u16 size, u16 fade}}.
void testShadows() {
    namespace fs = std::filesystem;
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    const fs::path dir = g_outDir / "shadows";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const splash::Scene base = splash::loadScene(project / "courtyard.scene");
    auto find = [](splash::Scene& sc, const std::string& name) { return findNamed(sc, name); };
    auto slurp = [](const fs::path& p) { return fileBytes(p); };
    using roomtest::rd16;
    using roomtest::rd32;

    // JSON: defaults leave no key; anything else round-trips.
    {
        splash::Scene sc = base;
        splash::Object* crate = find(sc, "Crate");
        CHECK(crate && crate->mesh && crate->mesh->shadow == splash::ShadowMode::Off);
        splash::saveScene(sc, dir / "plain.scene");
        CHECK(slurp(dir / "plain.scene").find("shadow") == std::string::npos);
        crate->mesh->shadow = splash::ShadowMode::Blob;
        crate->mesh->shadowSize = 0.75f;
        crate->mesh->shadowDarkness = 40;
        splash::saveScene(sc, dir / "blob.scene");
        const std::string text = slurp(dir / "blob.scene");
        CHECK(text.find("\"shadow\": \"blob\"") != std::string::npos);
        splash::Scene back = splash::loadScene(dir / "blob.scene");
        splash::Object* bc = find(back, "Crate");
        CHECK(bc && bc->mesh && bc->mesh->shadow == splash::ShadowMode::Blob && bc->mesh->shadowSize == 0.75f &&
              bc->mesh->shadowDarkness == 40);
        // Shadow keys are fields, not extras: saving again gives the same text.
        splash::saveScene(back, dir / "blob2.scene");
        CHECK(slurp(dir / "blob2.scene") == text);
        // Off with a size kept: "shadow" goes, the size stays.
        bc->mesh->shadow = splash::ShadowMode::Off;
        splash::saveScene(back, dir / "off.scene");
        const std::string off = slurp(dir / "off.scene");
        CHECK(off.find("\"shadow\":") == std::string::npos && off.find("\"shadowSize\": 0.75") != std::string::npos);
    }

    // Export: settings on an Off shadow change nothing; the pack stays v27.
    splash::Scene plain = base;
    CHECK(splash::exportSplashpack(plain, project, dir / "plain.splashpack").ok());
    const std::string a = slurp(dir / "plain.splashpack");
    CHECK(a.size() > 160 && rd16(a, 2) == 27);
    {
        splash::Scene sc = base;
        find(sc, "Crate")->mesh->shadowSize = 2.f;
        find(sc, "Crate")->mesh->shadowDarkness = 10;
        CHECK(splash::exportSplashpack(sc, project, dir / "offset.splashpack").ok());
        CHECK(slurp(dir / "offset.splashpack") == a);
    }
    // One Blob: v28.
    splash::Scene sc = base;
    find(sc, "Crate")->mesh->shadow = splash::ShadowMode::Blob;
    splash::ExportResult r = splash::exportSplashpack(sc, project, dir / "blob.splashpack");
    CHECK(r.ok() && r.stats.shadows == 1);
    const std::string b = slurp(dir / "blob.splashpack");
    CHECK(b.size() > 160 && rd16(b, 2) == 28);
    // The header matches but for the version, the table offsets (the tables
    // sit 4 bytes later, or for a 0 offset not at all) and the bump allocator
    // estimate, which grows by one blob.
    const std::set<size_t> offsets = {60, 68, 88, 96, 100, 108, 116, 120, 124, 128, 140, 144};
    for (size_t at = 4; at < 148; at += 4) {
        if (offsets.count(at)) {
            const uint32_t oa = uint32_t(rd32(a, at)), ob = uint32_t(rd32(b, at));
            // The memory card and stream tables come after the shadow table.
            CHECK((oa == 0 && ob == 0) || ob == oa + 4 || ((at == 120 || at == 124) && ob > oa + 4));
        } else {
            CHECK(a.compare(at, 4, b, at, 4) == 0);
        }
    }
    CHECK(a.compare(0, 2, b, 0, 2) == 0);
    CHECK(rd32(a, 148) == rd32(b, 148));
    CHECK(uint32_t(rd32(b, 152)) == uint32_t(rd32(a, 152)) + splash::shadow::kBumpBytes);
    // Lua metadata and game objects start 4 bytes later and are otherwise the
    // same apart from their data offsets.
    const size_t nlua = rd16(a, 4), ngo = rd16(a, 6);
    for (size_t i = 0; i < ngo; i++) {
        const size_t pa = 156 + 8 * nlua + 92 * i, pb = 160 + 8 * nlua + 92 * i;
        CHECK(a.compare(pa + 4, 88, b, pb + 4, 88) == 0);
    }
    const uint32_t table = uint32_t(rd32(b, 156));
    CHECK(table != 0 && table % 4 == 0 && table + 12 <= b.size());
    if (table == 0 || table + 12 > b.size()) return;
    CHECK(rd16(b, table) == 1 && rd16(b, table + 2) == 0);
    const size_t obj = rd16(b, table + 4);
    CHECK(uint8_t(b[table + 6]) == splash::shadow::kModeBlob);
    CHECK(uint8_t(b[table + 7]) == 153);  // 60 % of 255
    const float gte = sc.settings.gteScaling;
    CHECK(rd16(b, table + 8) == uint16_t(std::lround(0.5f / gte * 4096.f)));
    CHECK(rd16(b, table + 10) == uint16_t(std::lround(splash::shadow::kFadeHeight / gte * 4096.f)));
    // The record's object is the Crate: its position, at (0, 0.5, 1).
    CHECK(obj < ngo);
    if (obj < ngo) {
        const size_t at = 160 + 8 * nlua + 92 * obj;
        CHECK(rd32(b, at + 4) == splash::toWorldFixed12(0.f) &&
              rd32(b, at + 8) == splash::toWorldFixed12(-0.5f / gte) &&
              rd32(b, at + 12) == splash::toWorldFixed12(1.f / gte));
    }

    // The model: on the nav floor under the Crate, radius and darkness whole;
    // 1.25 m up, half of each; 2.5 m up, gone.
    const splash::ExportStats& st = r.stats;
    CHECK(!st.navOutlines.empty() && st.navInfo.size() == st.navOutlines.size());
    splash::shadow::Blob g = splash::shadow::blobFor({0.6f, 0.f, -1.f}, 0.f, 1.f, 0.5f, 60, st.navOutlines, st.navInfo);
    CHECK(g.region >= 0 && std::fabs(g.height) < 0.05f && std::fabs(g.radius - 0.5f * (1 - g.height / 2.5f)) < 1e-4f);
    const float floorY = g.centre.y;
    splash::shadow::Blob half = splash::shadow::blobFor({0.6f, 0.f, -1.f}, floorY + 1.25f, floorY + 2.25f, 0.5f, 60,
                                                        st.navOutlines, st.navInfo);
    CHECK(half.region == g.region && std::fabs(half.radius - 0.25f) < 1e-4f &&
          std::fabs(half.darkness - 153.f / 255.f * 0.5f) < 1e-3f);
    splash::shadow::Blob gone =
        splash::shadow::blobFor({0.6f, 0.f, -1.f}, floorY + 2.5f, floorY + 3.5f, 0.5f, 60, st.navOutlines, st.navInfo);
    CHECK(!gone.visible);
    // A walk-off edge fades the blob over its radius; other edges do not. A
    // 4 m square tilted along X (Y = 0.25 X), edge 0 (z = 0) walk-off.
    {
        std::vector<std::vector<splash::Vec3>> sq = {{{0, 0, 0}, {4, 1, 0}, {4, 1, 4}, {0, 0, 4}}};
        std::vector<splash::ExportStats::NavRegionInfo> in(1);
        in[0].planeA = 0.25f;
        in[0].walkoffEdges = 1;
        splash::shadow::Blob mid = splash::shadow::blobFor({2, 0.5f, 2}, 0.5f, 1.5f, 0.5f, 100, sq, in);
        CHECK(mid.region == 0 && mid.darkness == 1.f && std::fabs(mid.rim[0].y - (0.5f + 0.125f)) < 1e-5f &&
              std::fabs(mid.rim[4].y - (0.5f - 0.125f)) < 1e-5f);
        splash::shadow::Blob nearWalkoff = splash::shadow::blobFor({2, 0.5f, 0.25f}, 0.5f, 1.5f, 0.5f, 100, sq, in);
        CHECK(std::fabs(nearWalkoff.darkness - 0.5f) < 1e-4f);
        splash::shadow::Blob nearOther = splash::shadow::blobFor({0.25f, 0.0625f, 2}, 0.0625f, 1.f, 0.5f, 100, sq, in);
        CHECK(nearOther.region == 0 && nearOther.darkness == 1.f);
    }
    // Size from the footprint: the larger full extent, clamped, to 0.05 m.
    CHECK(std::fabs(splash::shadow::sizeForFootprint(0.6f, 0.44f) - 0.6f) < 1e-5f);
    CHECK(std::fabs(splash::shadow::sizeForFootprint(1.0f, 1.0f) - 1.0f) < 1e-5f);
    CHECK(std::fabs(splash::shadow::sizeForFootprint(0.73f, 0.2f) - 0.75f) < 1e-5f);
    CHECK(std::fabs(splash::shadow::sizeForFootprint(0.01f, 0.02f) - 0.25f) < 1e-5f);
    CHECK(std::fabs(splash::shadow::sizeForFootprint(20.f, 3.f) - 4.f) < 1e-5f);
    testSilhouettes(base, project, dir, b, table);
    // No nav: flat under the bounds, whole.
    splash::shadow::Blob flat = splash::shadow::blobFor({0, 0, 0}, 3.f, 4.f, 0.5f, 100, {}, {});
    CHECK(flat.region < 0 && flat.centre.y == 3.f && flat.radius == 0.5f && flat.darkness == 1.f && flat.visible);
    // On the bounds floor the rim stays on the footprint of the first object
    // whose top is within the tolerance of the caster's bottom (two fixed-point
    // units: 2 * 100 / 4096 m at gteScaling 100) and whose footprint holds the
    // centre. A 1.5 m blob at (0.2, 1, 1) on a 2 x 1.5 m table top at Y 1.
    {
        using splash::shadow::SupportBox;
        const float tol = splash::shadow::supportTolerance(100.f);
        CHECK(std::fabs(tol - 0.048828125f) < 1e-7f);
        const SupportBox table{-1, 1, 0.25f, 1.75f, 1.f};
        auto blob = [&](const std::vector<SupportBox>& boxes) {
            return splash::shadow::blobFor({0.2f, 1.3f, 1.f}, 1.f, 1.6f, 1.5f, 60, {}, {}, boxes, tol);
        };
        auto within = [](const splash::shadow::Blob& b, const SupportBox& s) {
            for (const splash::Vec3& p : b.rim)
                if (p.x < s.minX || p.x > s.maxX || p.z < s.minZ || p.z > s.maxZ || p.y != 1.f) return false;
            return true;
        };
        const splash::shadow::Blob free = blob({});
        CHECK(free.region < 0 && std::fabs(free.rim[0].x - 1.7f) < 1e-5f && std::fabs(free.rim[6].z + 0.5f) < 1e-5f);
        const splash::shadow::Blob on = blob({table});
        CHECK(within(on, table) && on.rim[0].x == 1.f && on.rim[6].z == 0.25f && on.rim[2].z == 1.75f &&
              on.radius == free.radius && on.darkness == free.darkness && on.centre.x == 0.2f && on.centre.z == 1.f);
        // A top just inside the tolerance still holds it; just outside, or a
        // footprint without the centre, does not; the first match wins.
        CHECK(within(blob({{-1, 1, 0.25f, 1.75f, 1.f + 0.048f}}), table));
        const splash::shadow::Blob high = blob({{-1, 1, 0.25f, 1.75f, 1.f + 0.05f}});
        CHECK(std::fabs(high.rim[0].x - 1.7f) < 1e-5f && std::fabs(high.rim[6].z + 0.5f) < 1e-5f);
        const splash::shadow::Blob aside = blob({{0.3f, 2, 0.25f, 1.75f, 1.f}});
        CHECK(std::fabs(aside.rim[0].x - 1.7f) < 1e-5f);
        const SupportBox small{-0.5f, 0.5f, 0.5f, 1.5f, 1.f};
        CHECK(within(blob({{-1, 1, 0.25f, 1.75f, 1.2f}, small, table}), small));
        // On a nav floor the rim follows the nav, not the boxes.
        std::vector<std::vector<splash::Vec3>> sq = {{{-2, 1, -1}, {2, 1, -1}, {2, 1, 3}, {-2, 1, 3}}};
        std::vector<splash::ExportStats::NavRegionInfo> in(1);
        in[0].planeD = 1.f;
        const splash::shadow::Blob navd =
            splash::shadow::blobFor({0.2f, 1.3f, 1.f}, 1.f, 1.6f, 1.5f, 60, sq, in, {table}, tol);
        CHECK(navd.region == 0 && std::fabs(navd.rim[0].x - 1.7f) < 1e-5f && std::fabs(navd.rim[6].z + 0.5f) < 1e-5f);
    }
}

// ---- Shine (psxsplash shinemath.hh, splashpack v30): a material's shine
// round-trips through the scene file, written only when it has a texture; a
// shiny Crate exports v30 (header 168, shineTableOffset at 164) with its
// Tris flagged 0x4, one record {object, tris, tpage, clut, u0 v0 w-1 h-1,
// strength 0..128, blend} and 3 normals per Tri; the reflection texture is
// packed with STP on every texel; the budgets count the overlay.
void testShine() {
    namespace fs = std::filesystem;
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    const fs::path dir = g_outDir / "shine";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const splash::Scene base = splash::loadScene(project / "courtyard.scene");
    auto find = [](splash::Scene& sc, const std::string& name) { return findNamed(sc, name); };
    auto slurp = [](const fs::path& p) { return fileBytes(p); };
    using roomtest::rd16;
    using roomtest::rd32;

    // JSON: no texture, no key; a shine round-trips, as a field.
    {
        splash::Scene sc = base;
        splash::Object* crate = find(sc, "Crate");
        CHECK(crate && crate->mesh && crate->mesh->materials.size() == 1 &&
              crate->mesh->materials[0].shine.texture.empty());
        CHECK(crate->mesh->materials[0].shine.strength == 0.5f &&
              crate->mesh->materials[0].shine.blend == splash::ShineBlend::Add);
        crate->mesh->materials[0].shine.strength = 0.8f;  // no texture: not written
        splash::saveScene(sc, dir / "plain.scene");
        CHECK(slurp(dir / "plain.scene").find("shine") == std::string::npos);
        crate->mesh->materials[0].shine = {"textures/brick.png", 0.25f, splash::ShineBlend::Half};
        splash::saveScene(sc, dir / "shine.scene");
        const std::string text = slurp(dir / "shine.scene");
        CHECK(text.find("\"shine\"") != std::string::npos && text.find("\"half\"") != std::string::npos);
        splash::Scene back = splash::loadScene(dir / "shine.scene");
        const splash::Shine& bs = find(back, "Crate")->mesh->materials[0].shine;
        CHECK(bs.texture == "textures/brick.png" && bs.strength == 0.25f && bs.blend == splash::ShineBlend::Half);
        splash::saveScene(back, dir / "shine2.scene");
        CHECK(slurp(dir / "shine2.scene") == text);
        // A bad blend is an error, a strength out of range is clamped.
        std::string bad = text;
        bad.replace(bad.find("\"half\""), 6, "\"glow\"");
        std::ofstream(dir / "bad.scene") << bad;
        bool threw = false;
        try {
            splash::loadScene(dir / "bad.scene");
        } catch (const std::exception&) {
            threw = true;
        }
        CHECK(threw);
        std::string big = text;
        big.replace(big.find("\"strength\": 0.25"), 16, "\"strength\": 7.0");
        std::ofstream(dir / "big.scene") << big;
        splash::Scene bigScene = splash::loadScene(dir / "big.scene");
        CHECK(find(bigScene, "Crate")->mesh->materials[0].shine.strength == 1.f);
    }

    // Export: without shine v27; a shiny Crate, v30.
    splash::Scene plain = base;
    splash::ExportResult ra = splash::exportSplashpack(plain, project, dir / "plain.splashpack");
    CHECK(ra.ok() && ra.stats.shineTriangles == 0 && ra.stats.shinyObjects == 0);
    const std::string a = slurp(dir / "plain.splashpack");
    CHECK(a.size() > 160 && rd16(a, 2) == 27);
    splash::Scene sc = base;
    find(sc, "Crate")->mesh->materials[0].shine.texture = "textures/brick.png";
    splash::ExportResult r = splash::exportSplashpack(sc, project, dir / "shine.splashpack");
    CHECK(r.ok() && r.stats.shinyObjects == 1);
    const std::string b = slurp(dir / "shine.splashpack");
    CHECK(b.size() > 168 && rd16(b, 2) == 30);
    CHECK(rd32(b, 156) == 0 && rd32(b, 160) == 0);  // no shadows, no backgrounds
    const uint32_t table = uint32_t(rd32(b, 164));
    CHECK(table != 0 && table % 4 == 0 && table + 20 <= b.size());
    if (table == 0 || table + 20 > b.size()) return;
    const size_t nlua = rd16(b, 4), ngo = rd16(b, 6);
    CHECK(rd16(b, table) == 1 && rd16(b, table + 2) == 0);
    const size_t obj = rd16(b, table + 4), tris = rd16(b, table + 6);
    CHECK(obj < ngo);
    if (obj >= ngo) return;
    {
        // The frame debugger's tag map reads the v30 header too: its object
        // table after 168 bytes, so the Crate comes back with its Tri count.
        gpudump::TagScene tags;
        std::string err;
        CHECK(gpudump::parseTagScene(std::vector<uint8_t>(b.begin(), b.end()), tags, &err));
        CHECK(err.empty());
        CHECK(tags.objects.size() == ngo);
        CHECK(tags.objects.size() == ngo && tags.objects[obj].triangles == tris && !tags.objects[obj].streamed);
    }
    const size_t at = 168 + 8 * nlua + 92 * obj;
    // The Crate: at (0, 0.5, 1), its Tri count in the record.
    const float gte = sc.settings.gteScaling;
    CHECK(rd32(b, at + 4) == splash::toWorldFixed12(0.f) && rd32(b, at + 8) == splash::toWorldFixed12(-0.5f / gte) &&
          rd32(b, at + 12) == splash::toWorldFixed12(1.f / gte));
    CHECK(tris == rd16(b, at + 52) && tris > 0);
    CHECK(r.stats.shineTriangles == tris);
    // Its Tris carry flag 0x4, no other object's do.
    for (size_t i = 0; i < ngo; i++) {
        const size_t go = 168 + 8 * nlua + 92 * i;
        const uint32_t polys = uint32_t(rd32(b, go));
        bool all = true, none = true;
        for (size_t t = 0; t < rd16(b, go + 52); t++) {
            const bool f = (rd16(b, polys + 52 * t + 50) & 4) != 0;
            all &= f;
            none &= !f;
        }
        CHECK(i == obj ? all : none);
    }
    // The record: the brick texture where the packer put it, as an 8 bpp
    // texture page with the dither bit, default strength 0.5 (64), add.
    const splash::ExportStats::TexturePlacement* tp = nullptr;
    for (const auto& t : r.stats.textures)
        if (t.source == "shine:8:textures/brick.png") tp = &t;
    CHECK(tp != nullptr);
    if (!tp) return;
    // The page is the atlas's (an 8 bpp page spans 128 words, from a
    // multiple of 64), u0 the texture's offset in it in texels (2 per word).
    const uint16_t tpage = uint16_t(rd16(b, table + 8));
    const int pageX = (tpage & 0xF) * 64, pageY = ((tpage >> 4) & 1) * 256;
    CHECK(tp->bitDepth == 8 && (tpage & ~0x1Fu) == ((1u << 7) | 0x200u));
    CHECK(pageX <= tp->x && tp->x + tp->width / 2 <= pageX + 128 && pageY <= tp->y &&
          tp->y + tp->height <= pageY + 256);
    CHECK(rd16(b, table + 10) * 16 == tp->clutX && rd16(b, table + 12) == tp->clutY);
    CHECK(uint8_t(b[table + 14]) == (tp->x - pageX) * 2 && uint8_t(b[table + 15]) == tp->y - pageY);
    CHECK(uint8_t(b[table + 16]) == tp->width - 1 && uint8_t(b[table + 17]) == tp->height - 1);
    CHECK(uint8_t(b[table + 18]) == 64 && uint8_t(b[table + 19]) == 0);
    // The normals: unit, and the first corner's the same as the Tri's own
    // (the Crate is not scaled), for every Tri.
    CHECK(table + 20 + 18 * tris <= b.size());
    const uint32_t polys = uint32_t(rd32(b, at));
    for (size_t t = 0; t < tris && table + 20 + 18 * tris <= b.size(); t++) {
        for (int k = 0; k < 3; k++) {
            const size_t n = table + 20 + 18 * t + 6 * size_t(k);
            const double x = int16_t(rd16(b, n)), y = int16_t(rd16(b, n + 2)), z = int16_t(rd16(b, n + 4));
            CHECK(std::abs(std::sqrt(x * x + y * y + z * z) - 4096.0) < 4.0);
        }
        CHECK(b.compare(table + 20 + 18 * t, 6, b, polys + 52 * t + 18, 6) == 0);
    }
    // The reflection texture's CLUT in the .vram file: STP on every entry but
    // a transparent 0. The Crate's own texture keeps its CLUT as it was.
    {
        const std::string v = slurp(dir / "shine.vram");
        size_t p = 8;
        const size_t atlases = rd16(v, 2), cluts = rd16(v, 4);
        for (size_t i = 0; i < atlases; i++) {
            p += 8 + size_t(rd16(v, p + 4)) * rd16(v, p + 6) * 2;
            p = (p + 3) & ~size_t(3);
        }
        bool found = false;
        for (size_t i = 0; i < cluts; i++) {
            const size_t x = rd16(v, p), y = rd16(v, p + 2), len = rd16(v, p + 4);
            if (int(x) * 16 == tp->clutX && int(y) == tp->clutY) {
                found = true;
                bool stp = true;
                for (size_t k = 0; k < len; k++) {
                    const uint16_t c = uint16_t(rd16(v, p + 8 + 2 * k));
                    stp &= c == 0 || (c & 0x8000) != 0;
                }
                CHECK(stp);
            }
            p += 8 + len * 2;
        }
        CHECK(found);
    }
    // Budgets: each shiny Tri one more textured triangle (40 bytes) and in
    // view, plus one texture page a frame; the ordering table does not grow
    // (the overlay sits in its triangle's bucket).
    CHECK(r.stats.trianglesInView == ra.stats.trianglesInView + tris);
    CHECK(r.stats.bumpAllocatorNeed == ra.stats.bumpAllocatorNeed + uint32_t(40 * tris + 8));
    CHECK(r.stats.orderingTableNeed == ra.stats.orderingTableNeed);
    // Half blend under fog: a texture page more per shiny Tri, before its fog
    // pass; strength 1 is 128.
    {
        splash::Scene fa = base, fb = base;
        fa.settings.fog.enabled = fb.settings.fog.enabled = true;
        find(fb, "Crate")->mesh->materials[0].shine = {"textures/brick.png", 1.f, splash::ShineBlend::Half};
        splash::ExportResult rfa = splash::exportSplashpack(fa, project, dir / "foga.splashpack");
        splash::ExportResult rfb = splash::exportSplashpack(fb, project, dir / "fogb.splashpack");
        CHECK(rfa.ok() && rfb.ok());
        CHECK(rfb.stats.bumpAllocatorNeed == rfa.stats.bumpAllocatorNeed + uint32_t(48 * tris + 8));
        const std::string fbb = slurp(dir / "fogb.splashpack");
        const uint32_t ft = uint32_t(rd32(fbb, 164));
        CHECK(ft != 0 && uint8_t(fbb[ft + 18]) == 128 && uint8_t(fbb[ft + 19]) == 1);
    }
    // Two shiny materials that differ: one record, the first's, and a warning.
    {
        splash::Scene s2 = base;
        splash::MeshComponent& mc = *find(s2, "Crate")->mesh;
        mc.materials[0].shine.texture = "textures/brick.png";
        mc.materials.push_back(mc.materials[0]);
        mc.materials[1].shine.texture = "textures/stone.png";
        splash::ExportResult r2 = splash::exportSplashpack(s2, project, dir / "two.splashpack");
        CHECK(r2.ok() && r2.stats.shinyObjects == 1);
        bool warned = false;
        for (const std::string& w : r2.warnings) warned |= w.find("shine differently") != std::string::npos;
        CHECK(warned);
    }
}

TEST(Gpu, testUiImageTexels) { testUiImageTexels(); }
TEST(Gpu, testGpuDumpParse) { testGpuDumpParse(); }
TEST(Gpu, testGpuDecode) { testGpuDecode(); }
TEST(Gpu, testGpuTags) { testGpuTags(); }
TEST(Gpu, testShadows) { testShadows(); }
TEST(Gpu, testShine) { testShine(); }
