#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

namespace {

using roomtest::readAll;

}  // namespace

// Sprite sheets: the scene JSON round trip, the exact sprite table of the
// tests/sprite fixture (2 sheets, 3 animations), each error export refuses
// with, and the inspector's edits as undo steps.
// A HUD sprite: a UI Image backed by a cell of a scene sprite sheet. JSON keys
// "sheet"/"cell" (only on a sheet-backed image), the exact 16 type-data bytes
// psxsplash's uisystem.cpp reads (texture page, CLUT, the cell's UVs and the
// grid UI.SetFrame steps through), one VRAM copy of the sheet, the export's
// two errors, the --stats list, the canvas preview's cell and the edits.
void testUiSprite() {
    using namespace roomtest;
    const fs::path src = SPLASHEDIT_SOURCE_DIR;
    const fs::path project = g_outDir / "uisprite";
    fs::remove_all(project);
    fs::create_directories(project);
    fs::copy(src / "tests" / "sprite", project, fs::copy_options::recursive);
    fs::copy(src / "examples" / "courtyard" / "textures" / "crate.png", project / "crate.png");
    splash::Scene scene = splash::loadScene(project / "sprite.scene");
    for (splash::Object& o : scene.objects)
        if (o.mesh) {
            o.mesh->mesh = (src / "examples" / "courtyard" / "meshes" / "crate.mesh").string();
            for (splash::Material& m : o.mesh->materials)
                m.texture = (src / "examples" / "courtyard" / "textures" / "crate.png").string();
        }
    splash::UICanvas hud;
    hud.name = "hud";
    splash::UIElement icon;
    icon.type = splash::UIElementType::Image;
    icon.name = "icon";
    icon.rect = {10, 20, 16, 16};
    icon.color = {0.5f, 0.5f, 0.5f};
    icon.sheet = "hero";
    icon.cell = 6;  // column 2, row 1 of hero's 4 x 2
    splash::UIElement plain = icon;
    plain.name = "plain";
    plain.sheet.clear();
    plain.cell = 0;
    plain.texture = "crate.png";
    plain.bitDepth = splash::BitDepth::Bpp8;
    plain.rect = {100, 20, 32, 32};
    hud.elements = {icon, plain};
    scene.canvases.push_back(hud);

    // JSON: sheet and cell come back; a plain image writes neither key; a
    // second save is byte for byte the first.
    splash::saveScene(scene, project / "rt1.scene");
    {
        const splash::Scene back = splash::loadScene(project / "rt1.scene");
        CHECK(back.canvases.size() == 1 && back.canvases[0].elements.size() == 2);
        if (back.canvases.size() == 1 && back.canvases[0].elements.size() == 2) {
            const auto& a = back.canvases[0].elements[0];
            const auto& b = back.canvases[0].elements[1];
            CHECK(a.sheet == "hero" && a.cell == 6 && b.sheet.empty() && b.cell == 0 && b.texture == "crate.png");
            CHECK(a.extra.empty() && b.extra.empty());
        }
        splash::saveScene(back, project / "rt2.scene");
        CHECK(readAll(project / "rt1.scene") == readAll(project / "rt2.scene"));
        const std::string text = readAll(project / "rt1.scene");
        size_t n = 0;
        for (size_t at = text.find("\"sheet\""); at != std::string::npos; at = text.find("\"sheet\"", at + 1)) n++;
        CHECK(n == 1 && text.find("\"cell\": 6") != std::string::npos);
    }

    // The type-data bytes.
    splash::ExportResult r = splash::exportSplashpack(scene, project, project / "u.splashpack");
    for (const std::string& e : r.errors) std::fprintf(stderr, "uisprite export: %s\n", e.c_str());
    CHECK(r.ok());
    const std::string b = readAll(project / "u.splashpack");
    if (r.ok() && b.size() > 100) {
        CHECK(rd16(b, 92) == 1 && uint8_t(b[94]) == 0);
        const size_t table = rd32(b, 96);
        const size_t data = rd32(b, table);
        CHECK(uint8_t(b[table + 6]) == 2);  // element count
        int heroCopies = 0;
        splash::ExportStats::TexturePlacement hero, crate;
        for (const auto& t : r.stats.textures) {
            if (fs::path(t.source).filename() == "hero.png") hero = t, heroCopies++;
            if (fs::path(t.source).filename() == "crate.png" && t.bitDepth == 8) crate = t;
        }
        CHECK(heroCopies == 1);  // the image shares the sprite table's texture
        CHECK(crate.width > 0 && crate.height > 0);
        std::string want;
        auto u8 = [&](int v) { want += char(uint8_t(v)); };
        auto u16 = [&](int v) { u8(v & 255), u8((v >> 8) & 255); };
        const int baseU = (hero.x % 64) * 4, baseV = hero.y % 256;
        const int u0 = baseU + 2 * 16, v0 = baseV + 1 * 16;
        u8(hero.x / 64), u8(hero.y / 256), u16(hero.clutX / 16), u16(hero.clutY), u8(u0), u8(v0), u8(u0 + 15),
            u8(v0 + 15), u8(0), u8(16), u8(16), u8(4), u8(baseU), u8(baseV);
        const std::string got = b.substr(data + 24, 16);
        CHECK(got == want);
        if (got != want)
            for (size_t i = 0; i < 16; i++)
                std::fprintf(stderr, "  icon byte %zu: got %d want %d\n", i, uint8_t(got[i]), uint8_t(want[i]));
        // Colour 0.5 (#808080) is the texture as drawn: 128.
        CHECK(uint8_t(b[data + 20]) == 128 && uint8_t(b[data + 21]) == 128 && uint8_t(b[data + 22]) == 128);
        // The plain image: its own texture, the whole of it, bytes 11..15 zero.
        want.clear();
        const int pu = (crate.x % 64) * 2, pv = crate.y % 256;
        u8(crate.x / 64), u8(crate.y / 256), u16(crate.clutX / 16), u16(crate.clutY), u8(pu), u8(pv),
            u8(pu + crate.width - 1), u8(pv + crate.height - 1), u8(1), u8(0), u8(0), u8(0), u8(0), u8(0);
        const std::string pgot = b.substr(data + 48 + 24, 16);
        CHECK(pgot == want);
        if (pgot != want)
            for (size_t i = 0; i < 16; i++)
                std::fprintf(stderr, "  plain byte %zu: got %d want %d\n", i, uint8_t(pgot[i]), uint8_t(want[i]));
        CHECK(pgot.substr(11) == std::string(5, '\0'));
        CHECK(uint8_t(b[data + 48 + 20]) == 128);
        // --stats: both images, in canvas order.
        CHECK(r.stats.uiImages.size() == 2);
        if (r.stats.uiImages.size() == 2) {
            const auto& i0 = r.stats.uiImages[0];
            const auto& i1 = r.stats.uiImages[1];
            CHECK(i0.canvas == "hud" && i0.element == "icon" && i0.sheet == "hero" && i0.cell == 6);
            CHECK(i1.element == "plain" && i1.sheet.empty() && i1.cell == 0);
        }
        // A sheet used only by images is still in the sprite table (and its 16-sheet limit).
        CHECK(rd16(b, 132) == 2);
    }

    // An animation: byte 3 of the element's record, only on an image that has
    // one; its keys; a name the sheet does not have; not on a loading screen.
    {
        auto animByte = [&](const splash::Scene& s, bool loader = false) {
            const fs::path to = project / "a.pack";
            r = loader ? splash::exportLoaderPack(s, project, to) : splash::exportSplashpack(s, project, to);
            if (!r.ok()) return -1;
            const std::string p = readAll(to);
            return int(uint8_t(p[rd32(p, rd32(p, loader ? 12 : 96)) + 3]));
        };
        CHECK(animByte(scene) == 0);
        splash::Scene s = scene;
        splash::UIElement& e = s.canvases[0].elements[0];
        const auto& sheets = s.spriteSheets;
        CHECK(sheets.size() == 2 && !sheets[0].anims.empty() && !sheets[1].anims.empty());
        e.anim = sheets[0].anims.back().name;
        CHECK(animByte(s) == int(0x80 | sheets[0].anims.size()));
        e.animAtStart = false;
        CHECK(animByte(s) == int(sheets[0].anims.size()));
        splash::saveScene(s, project / "anim.scene");
        const splash::UIElement back = splash::loadScene(project / "anim.scene").canvases[0].elements[0];
        CHECK(back.anim == e.anim && !back.animAtStart && back.extra.empty());
        CHECK(readAll(project / "rt1.scene").find("anim\"") == std::string::npos);
        e.sheet = sheets[1].name, e.cell = 0;
        CHECK(animByte(s) == -1 && r.errors.size() == 1 &&
              r.errors[0].find("element 'icon': sprite sheet '" + e.sheet + "' has no animation named '" + e.anim) !=
                  std::string::npos);
        e.anim = sheets[1].anims[0].name;
        CHECK(animByte(s) == int(sheets[0].anims.size()) + 1);
        s.settings.loadingCanvas = "hud";
        s.canvases[0].elements.pop_back();
        CHECK(animByte(s, true) == 0);

        // Renaming the animation takes the image along, in one step; another sheet drops it.
        editor::Document d;
        d.reset(s);
        auto el = [&]() -> const splash::UIElement& { return d.scene().canvases[0].elements[0]; };
        const std::string was = el().anim;
        CHECK(d.editSpriteSheets([](std::vector<splash::SpriteSheet>& v) { v[1].anims[0].name = "blaze"; }));
        CHECK(el().anim == "blaze" && d.historySize() == 1 && d.undo() && el().anim == was);
        CHECK(editor::uic::setImageSheet(d, 0, 0, "hero") && el().anim.empty() && el().animAtStart);
    }

    // The errors: no such sheet, a cell past the sheet's 8; the last cell exports.
    auto errorsWith = [&](const std::string& sheet, int cell) {
        splash::Scene s = scene;
        s.canvases[0].elements[0].sheet = sheet;
        s.canvases[0].elements[0].cell = cell;
        return splash::exportSplashpack(s, project, project / "e.splashpack").errors;
    };
    auto has = [](const std::vector<std::string>& es, const std::string& what) {
        return std::any_of(es.begin(), es.end(),
                           [&](const std::string& e) { return e.find(what) != std::string::npos; });
    };
    const std::vector<std::string> noSheet = errorsWith("nope", 0);
    CHECK(has(noSheet, "canvas 'hud', element 'icon': no sprite sheet named 'nope'"));
    const std::vector<std::string> pastEnd = errorsWith("hero", 8);
    CHECK(has(pastEnd, "canvas 'hud', element 'icon': cell 8 is outside sprite sheet 'hero', which has 8 cells"));
    CHECK(errorsWith("hero", 7).empty());
    CHECK(errorsWith("fx", 7).empty() &&
          has(errorsWith("fx", 8), "outside sprite sheet 'fx'"));  // fx: 48x16 in 12x8 cells, 4 x 2
    {
        // A bad cell in the scene file is refused on load.
        std::string text = readAll(project / "rt1.scene");
        const size_t at = text.find("\"cell\": 6");
        text.replace(at, 9, "\"cell\": 300");
        std::ofstream(project / "bad.scene", std::ios::binary) << text;
        bool threw = false;
        try {
            splash::loadScene(project / "bad.scene");
        } catch (const std::exception&) {
            threw = true;
        }
        CHECK(threw);
    }

    // On the loading screen (a loader pack has no sprite table) the image gets
    // its own copy of the sheet's texture, with the grid based at that copy.
    {
        splash::Scene ls = scene;
        ls.settings.loadingCanvas = "hud";
        ls.canvases[0].elements.pop_back();  // just the sheet-backed image
        splash::ExportResult lr = splash::exportLoaderPack(ls, project, project / "u.loading");
        for (const std::string& e : lr.errors) std::fprintf(stderr, "uisprite loader: %s\n", e.c_str());
        CHECK(lr.ok());
        const std::string lb = readAll(project / "u.loading");
        if (lr.ok() && lb.size() > 16) {
            CHECK(lb[0] == 'L' && lb[1] == 'P' && uint8_t(lb[4]) == 0 && uint8_t(lb[5]) == 1 && uint8_t(lb[10]) == 1);
            const size_t ltable = rd32(lb, 12), ldata = rd32(lb, ltable);
            const std::string td = lb.substr(ldata + 24, 16);
            auto at = [&](int i) { return int(uint8_t(td[size_t(i)])); };
            CHECK(at(10) == 0 && at(11) == 16 && at(12) == 16 && at(13) == 4);
            CHECK(at(6) == at(14) + 32 && at(7) == at(15) + 16 && at(8) == at(6) + 15 && at(9) == at(7) + 15);
            const int lx = rd16(lb, 16 + 8), ly = rd16(lb, 16 + 10);  // the one atlas: the sheet's copy
            CHECK(at(0) == lx / 64 && at(1) == ly / 256 && at(14) == (lx % 64) * 4 && at(15) == ly % 256);
        }
        // An animation that plays at start is a record of its own, in version 4.
        CHECK(rd16(lb, 2) == 2);
        const splash::SpriteSheet& sheet = *std::find_if(ls.spriteSheets.begin(), ls.spriteSheets.end(), [&](auto& s) {
            return s.name == ls.canvases[0].elements[0].sheet;
        });
        const_cast<splash::SpriteSheet&>(sheet).anims = {{"turn", 1, 3, 5, false, {}}};
        ls.canvases[0].elements[0].anim = "turn";
        CHECK(splash::exportLoaderPack(ls, project, project / "u3.loading").ok());
        const std::string mb = readAll(project / "u3.loading");
        const size_t records = rd32(mb, 20);
        CHECK(rd16(mb, 2) == 4 && rd32(mb, 16) == 0 && mb.size() == records + 12);
        CHECK(mb.substr(records) == std::string("\1\0\0\0\0\0\1\3\5\0\0\0", 12));
        ls.canvases[0].elements[0].animAtStart = false;
        CHECK(splash::exportLoaderPack(ls, project, project / "u3.loading").ok() &&
              rd16(readAll(project / "u3.loading"), 2) == 2);
        ls.canvases[0].elements[0].anim.clear();
        ls.canvases[0].elements[0].sheet = "nope";
        CHECK(
            has(splash::exportLoaderPack(ls, project, project / "u2.loading").errors, "no sprite sheet named 'nope'"));
    }

    // The canvas preview draws only that cell (tint 128: the texels as they are).
    {
        editor::uic::Assets assets;
        assets.refresh(project, 1);
        const editor::uic::Screen s;
        splash::Scene only = scene;
        only.canvases[0].elements[1].visible = false;
        const std::vector<uint32_t> px = editor::uic::render(only, {true}, s, assets, 0);
        const auto& t = assets.texture("hero.png", splash::BitDepth::Bpp4, true);
        CHECK(t.error.empty() && t.width == 64 && t.height == 32);
        int bad = 0, drawn = 0;
        auto ex = [](int c5) { return uint32_t((c5 << 3) | (c5 >> 2)); };
        for (int y = 0; y < 16 && t.error.empty(); y++)
            for (int x = 0; x < 16; x++) {
                const uint16_t w = t.words[size_t(16 + y) * 64 + size_t(32 + x)];  // 1:1: one texel per pixel
                const uint32_t want =
                    w ? 0xff000000u | (ex((w >> 10) & 31) << 16) | (ex((w >> 5) & 31) << 8) | ex(w & 31) : 0u;
                const uint32_t got = px[size_t(20 + y) * size_t(s.w) + size_t(10 + x)];
                bad += got != want;
                drawn += got != 0;
            }
        CHECK(bad == 0 && drawn > 0);
    }

    // The edits: each one undo step; a new sheet starts at cell 0; Snap size
    // sets the rect to one cell; None makes it a plain image again.
    {
        using namespace editor::uic;
        const Screen s;
        editor::Document d;
        splash::Scene ds = scene;
        ds.canvases[0].elements[0].sheet.clear();
        ds.canvases[0].elements[0].cell = 0;
        ds.canvases[0].elements[0].rect = {10, 20, 40, 30};
        d.reset(ds);
        auto el = [&]() -> const splash::UIElement& { return d.scene().canvases[0].elements[0]; };
        CHECK(setImageSheet(d, 0, 0, "hero") && el().sheet == "hero" && el().cell == 0 && d.historySize() == 1);
        CHECK(!setImageSheet(d, 0, 0, "hero") && d.historySize() == 1);
        CHECK(setImageCell(d, 0, 0, 5) && el().cell == 5 && d.historySize() == 2);
        CHECK(!setImageCell(d, 0, 0, -1) && !setImageCell(d, 0, 0, 256) &&
              !setImageCell(d, 0, 1, 2));  // plain image: no cell
        CHECK(imageSheet(d.scene(), el()) == &d.scene().spriteSheets[0]);
        CHECK(snapImageToCell(d, 0, 0, s) && el().rect == (std::array<int, 4>{10, 20, 16, 16}) && d.historySize() == 3);
        CHECK(!snapImageToCell(d, 0, 0, s));
        CHECK(setImageSheet(d, 0, 0, "fx") && el().cell == 0);
        CHECK(setImageSheet(d, 0, 0, "") && el().sheet.empty() && imageSheet(d.scene(), el()) == nullptr);
        d.undo();
        d.undo();
        CHECK(el().sheet == "hero" && el().cell == 5);
        d.undo();
        CHECK(el().rect == (std::array<int, 4>{10, 20, 40, 30}));
        // A missing sheet is a problem on the element.
        CHECK(setImageSheet(d, 0, 0, "gone"));
        const auto probs = elementProblems(d, 0, 0, s);
        CHECK(std::any_of(probs.begin(), probs.end(),
                          [](const Problem& p) { return p.title == "No such sprite sheet"; }));
    }

    // Renaming a sheet renames the images that show it, in every canvas, in
    // the same undo step; undo puts both back. Deleting a sheet leaves them.
    {
        editor::Document d;
        splash::Scene ds = scene;
        splash::UICanvas second;
        second.name = "pause";
        second.elements = {scene.canvases[0].elements[0]};  // hero
        second.elements[0].name = "icon2";
        second.elements.push_back(scene.canvases[0].elements[0]);
        second.elements[1].name = "spark";
        second.elements[1].sheet = "fx";
        ds.canvases.push_back(second);
        d.reset(ds);
        auto sheetOf = [&](int c, int e) { return d.scene().canvases[size_t(c)].elements[size_t(e)].sheet; };
        CHECK(editor::editSpriteSheet(d, 0, [](splash::SpriteSheet& s) { s.name = "hero2"; }));
        CHECK(d.historySize() == 1 && d.scene().spriteSheets[0].name == "hero2");
        CHECK(sheetOf(0, 0) == "hero2" && sheetOf(1, 0) == "hero2" && sheetOf(1, 1) == "fx" && sheetOf(0, 1).empty());
        d.undo();
        CHECK(d.scene().spriteSheets[0].name == "hero" && sheetOf(0, 0) == "hero" && sheetOf(1, 0) == "hero");
        d.redo();
        CHECK(sheetOf(0, 0) == "hero2" && sheetOf(1, 0) == "hero2");
        // Typed a key at a time (one merge key): one step, the images follow each name.
        CHECK(editor::editSpriteSheet(d, 1, [](splash::SpriteSheet& s) { s.name = "f"; }, "name"));
        CHECK(editor::editSpriteSheet(d, 1, [](splash::SpriteSheet& s) { s.name = "fire"; }, "name"));
        d.endMerge();
        CHECK(sheetOf(1, 1) == "fire" && d.historySize() == 2);
        d.undo();
        CHECK(sheetOf(1, 1) == "fx" && d.scene().spriteSheets[1].name == "fx");
        // Deleting a sheet keeps the images' names.
        CHECK(editor::deleteSpriteSheet(d, 0) && sheetOf(0, 0) == "hero2" && sheetOf(1, 0) == "hero2");
    }
}

void testSpriteSheets() {
    using namespace roomtest;
    const fs::path project = g_outDir / "sprites";
    splash::Scene scene = spriteTestScene(project);
    CHECK(scene.spriteSheets.size() == 2 && scene.spriteSheets[0].anims.size() == 2 &&
          scene.spriteSheets[1].anims.size() == 1);

    // JSON: what was read comes back, a second save is byte for byte the
    // first, and a scene without sheets writes no spriteSheets key.
    {
        splash::Scene s = scene;
        s.spriteSheets[1].anims[0].extra.push_back({"futureAnim", "7"});
        splash::saveScene(s, project / "rt1.scene");
        splash::Scene back = splash::loadScene(project / "rt1.scene");
        CHECK(back.spriteSheets == s.spriteSheets);
        splash::saveScene(back, project / "rt2.scene");
        CHECK(readAll(project / "rt1.scene") == readAll(project / "rt2.scene"));
        s.spriteSheets.clear();
        splash::saveScene(s, project / "rt3.scene");
        CHECK(readAll(project / "rt3.scene").find("spriteSheets") == std::string::npos);
        CHECK(splash::loadScene(project / "rt3.scene").spriteSheets.empty());
    }

    // The table, byte for byte.
    splash::ExportResult r = splash::exportSplashpack(scene, project, project / "s.splashpack");
    for (const std::string& e : r.errors) std::fprintf(stderr, "sprite export: %s\n", e.c_str());
    CHECK(r.ok());
    const std::string b = readAll(project / "s.splashpack");
    if (b.size() > 136 && r.ok()) {
        const size_t off = size_t(rd32(b, 128));
        CHECK(off % 4 == 0 && off > 136 && rd16(b, 132) == 2 && rd16(b, 134) == 3);
        auto placed = [&](const char* file) {
            for (const auto& t : r.stats.textures)
                if (fs::path(t.source).filename() == file) return t;
            CHECK(!"sprite texture placed");
            return splash::ExportStats::TexturePlacement{};
        };
        const auto hero = placed("hero.png"), fx = placed("fx.png");
        CHECK(hero.cutout && fx.cutout && hero.bitDepth == 4 && fx.bitDepth == 8);
        std::string want;
        auto u8 = [&](int v) { want += char(uint8_t(v)); };
        auto u16 = [&](int v) { u8(v & 255), u8((v >> 8) & 255); };
        auto u32 = [&](size_t v) { u16(int(v & 0xffff)), u16(int(v >> 16)); };
        const size_t names = off + 2 * 20 + 3 * 12;
        // name offset, texpage x/y, u0, v0, clut x (16-word units)/y, cell, grid, bpp index, pads
        u32(names), u8(hero.x / 64), u8(hero.y / 256), u8((hero.x % 64) * 4), u8(hero.y % 256), u16(hero.clutX / 16),
            u16(hero.clutY), u8(16), u8(16), u8(4), u8(2), u8(0), u8(0), u16(0);
        u32(names + 5), u8(fx.x / 64), u8(fx.y / 256), u8((fx.x % 64) * 2), u8(fx.y % 256), u16(fx.clutX / 16),
            u16(fx.clutY), u8(12), u8(8), u8(4), u8(2), u8(1), u8(0), u16(0);
        // name offset, sheet, first cell, frames, vsyncs, loop, pads
        u32(names + 8), u8(0), u8(0), u8(4), u8(8), u8(1), u8(0), u16(0);
        u32(names + 13), u8(0), u8(4), u8(4), u8(4), u8(0), u8(0), u16(0);
        u32(names + 18), u8(1), u8(2), u8(5), u8(3), u8(1), u8(0), u16(0);
        want += std::string("hero\0fx\0walk\0jump\0spark\0", 24);
        CHECK(b.size() >= off + want.size() && b.compare(off, want.size(), want) == 0);
        CHECK(r.stats.spriteTableBytes == 100 && r.stats.spriteAnims == 3 && r.stats.spriteSheets.size() == 2);
        if (r.stats.spriteSheets.size() == 2) {
            const auto& s0 = r.stats.spriteSheets[0];
            CHECK(s0.name == "hero" && s0.bitDepth == 4 && s0.cellW == 16 && s0.cols == 4 && s0.rows == 2 &&
                  s0.anims == 2);
        }
    }
    // Without sheets the header words stay zero.
    {
        splash::Scene none = scene;
        none.spriteSheets.clear();
        splash::ExportResult nr = splash::exportSplashpack(none, project, project / "none.splashpack");
        const std::string nb = readAll(project / "none.splashpack");
        CHECK(nr.ok() && nb.size() > 136 && rd32(nb, 128) == 0 && rd16(nb, 132) == 0 && rd16(nb, 134) == 0);
        CHECK(nr.stats.spriteSheets.empty() && nr.stats.spriteTableBytes == 0);
    }

    // Each error, from the check export and the inspector share.
    auto problems = [&](const std::function<void(std::vector<splash::SpriteSheet>&)>& edit) {
        std::vector<splash::SpriteSheet> sh = scene.spriteSheets;
        edit(sh);
        std::vector<std::string> errors, warnings;
        splash::checkSpriteSheets(
            sh,
            [](const splash::SpriteSheet& s) -> splash::SpriteTextureSize {
                if (s.texture == "hero.png") return {64, 32, {}};
                if (s.texture == "fx.png") return {48, 16, {}};
                return {0, 0, "cannot load image " + s.texture};
            },
            errors, warnings);
        std::string all;
        for (const std::string& e : errors) all += e + "\n";
        return all;
    };
    CHECK(problems([](auto&) {}).empty());
    CHECK(problems([](auto& sh) {
              for (int i = 0; i < 15; i++) {
                  splash::SpriteSheet c = sh[1];
                  c.name = "s" + std::to_string(i);
                  c.anims.clear();
                  sh.push_back(c);
              }
          }).find("17 sprite sheets") != std::string::npos);
    CHECK(problems([](auto& sh) {
              for (int i = 0; i < 62; i++) {
                  splash::SpriteAnim c;
                  c.name = "a" + std::to_string(i);
                  sh[1].anims.push_back(c);
              }
          }).find("65 sprite animations") != std::string::npos);
    CHECK(problems([](auto& sh) { sh[1].name.clear(); }).find("sprite sheet 2 has no name") != std::string::npos);
    CHECK(problems([](auto& sh) { sh[1].name = "hero"; }).find("two sprite sheets are named 'hero'") !=
          std::string::npos);
    CHECK(problems([](auto& sh) { sh[1].texture.clear(); }).find("'fx' has no texture") != std::string::npos);
    CHECK(problems([](auto& sh) { sh[1].texture = "gone.png"; }).find("'fx': cannot load image gone.png") !=
          std::string::npos);
    CHECK(problems([](auto& sh) { sh[0].cellW = 12; }).find("64x32, not a whole number of 12x16 cells") !=
          std::string::npos);
    CHECK(problems([](auto& sh) { sh[0].cellH = 256; }).find("each side must be 1..255") != std::string::npos);
    CHECK(problems([](auto& sh) { sh[0].cellW = 0; }).find("each side must be 1..255") != std::string::npos);
    CHECK(problems([](auto& sh) {
              sh[0].cellW = sh[0].cellH = 2;
              sh[0].anims.clear();
          }).find("32x16 = 512 cells") != std::string::npos);
    CHECK(problems([](auto& sh) {
              sh[1].anims[0].firstFrame = 6;
          }).find("cells 6..10 are outside the sheet's 8 cells") != std::string::npos);
    CHECK(problems([](auto& sh) { sh[1].anims[0].firstFrame = -1; }).find("are outside the sheet") !=
          std::string::npos);
    CHECK(problems([](auto& sh) { sh[1].anims[0].frameCount = 0; }).find("0 frames, it needs at least 1") !=
          std::string::npos);
    CHECK(problems([](auto& sh) { sh[1].anims[0].frameDuration = 0; }).find("lasts 0 vsyncs, it must be 1..255") !=
          std::string::npos);
    CHECK(problems([](auto& sh) { sh[1].anims[0].frameDuration = 256; }).find("it must be 1..255") !=
          std::string::npos);
    CHECK(problems([](auto& sh) { sh[1].anims[0].name = "jump"; }).find("two sprite animations are named 'jump'") !=
          std::string::npos);
    CHECK(problems([](auto& sh) { sh[0].anims[1].name = "walk"; }).find("two sprite animations are named 'walk'") !=
          std::string::npos);
    CHECK(problems([](auto& sh) { sh[1].anims[0].name.clear(); }).find("animation 1 has no name") != std::string::npos);
    // The texture page: inside, and past its right and bottom edges.
    CHECK(splash::spriteSheetPageError("p", 192, 224, 64, 32).empty());
    CHECK(splash::spriteSheetPageError("p", 224, 0, 64, 32).find("run past the page") != std::string::npos);
    CHECK(splash::spriteSheetPageError("p", 0, 240, 64, 32).find("packed at 0,240") != std::string::npos);
    // Through export: refused, nothing written.
    {
        splash::Scene bad = scene;
        bad.spriteSheets[1].anims[0].name = "walk";
        fs::remove(project / "bad.splashpack");
        splash::ExportResult br = splash::exportSplashpack(bad, project, project / "bad.splashpack");
        CHECK(!br.ok() && hasError(br, "two sprite animations are named 'walk'"));
        bad = scene;
        bad.spriteSheets[0].texture = "missing.png";
        br = splash::exportSplashpack(bad, project, project / "bad.splashpack");
        CHECK(!br.ok() && hasError(br, "sprite sheet 'hero'") && hasError(br, "missing.png"));
    }

    // The inspector's edits, each one undo step.
    {
        editor::Document d;
        d.reset(scene, project);
        CHECK(editor::uniqueSpriteSheetName(d.scene().spriteSheets, "hero") == "hero (2)");
        CHECK(editor::uniqueSpriteAnimName(d.scene().spriteSheets, "spark") == "spark (2)");
        CHECK(editor::uniqueSpriteAnimName(d.scene().spriteSheets, "idle") == "idle");
        const size_t h0 = d.historySize();
        CHECK(editor::addSpriteSheet(d, "art/hero.png") == 2);
        const splash::SpriteSheet& added = d.scene().spriteSheets[2];
        CHECK(added.name == "hero (2)" && added.texture == "art/hero.png" && added.bitDepth == splash::BitDepth::Bpp4 &&
              added.cellW == 16 && added.cellH == 16 && added.anims.size() == 1 && added.anims[0].name == "idle" &&
              added.anims[0].frameDuration == 6 && added.anims[0].loop);
        CHECK(d.historySize() == h0 + 1);
        // A second sheet's default animation is still unique scene-wide.
        CHECK(editor::addSpriteSheet(d, "fx.png") == 3 && d.scene().spriteSheets[3].name == "fx (2)" &&
              d.scene().spriteSheets[3].anims[0].name == "idle (2)");
        CHECK(d.undo() && d.scene().spriteSheets.size() == 3);
        // A typed cell size merges into one step under one key.
        CHECK(editor::editSpriteSheet(d, 2, [](splash::SpriteSheet& s) { s.cellW = 8; }, "cell"));
        CHECK(editor::editSpriteSheet(d, 2, [](splash::SpriteSheet& s) { s.cellW = 32; }, "cell"));
        d.endMerge();
        CHECK(d.scene().spriteSheets[2].cellW == 32 && d.historySize() == h0 + 2);
        CHECK(!editor::editSpriteSheet(d, 2, [](splash::SpriteSheet& s) { s.cellW = 32; }));  // no change, no step
        CHECK(d.historySize() == h0 + 2);
        CHECK(editor::addSpriteAnim(d, 0, 8) == 2 && d.scene().spriteSheets[0].anims[2].name == "anim" &&
              d.scene().spriteSheets[0].anims[2].firstFrame ==
                  0);  // walk 0..3 and jump 4..7 fill the 8 cells: wraps to 0
        CHECK(editor::addSpriteAnim(d, 1, 8) == 1 && d.scene().spriteSheets[1].anims[1].name == "anim (2)" &&
              d.scene().spriteSheets[1].anims[1].firstFrame == 7);  // after spark 2..6
        CHECK(editor::deleteSpriteAnim(d, 0, 0) && d.scene().spriteSheets[0].anims[0].name == "jump");
        CHECK(d.undo() && d.scene().spriteSheets[0].anims[0].name == "walk");
        CHECK(editor::deleteSpriteSheet(d, 0) && d.scene().spriteSheets[0].name == "fx");
        CHECK(d.undo() && d.scene().spriteSheets[0].name == "hero" && d.redo() &&
              d.scene().spriteSheets[0].name == "fx");
        CHECK(!editor::deleteSpriteSheet(d, 9) && !editor::deleteSpriteAnim(d, 0, 9) &&
              editor::addSpriteAnim(d, 9, 0) == -1);
        while (d.undo()) {
        }
        CHECK(d.scene().spriteSheets == scene.spriteSheets);
        // At 16 sheets Add refuses.
        d.editSpriteSheets([](std::vector<splash::SpriteSheet>& sh) { sh.resize(16); });
        CHECK(editor::addSpriteSheet(d, "x.png") == -1 && d.scene().spriteSheets.size() == 16);
    }

    // Grid readout and the preview's frame timing (spritemath::advanceAnim).
    {
        splash::SpriteSheet s;
        editor::SpriteGrid g = editor::spriteGrid(s, 64, 32);
        CHECK(g.whole && g.cols == 4 && g.rows == 2 && g.cells() == 8);
        s.cellW = 24;
        g = editor::spriteGrid(s, 64, 32);
        CHECK(!g.whole && g.cells() == 0 && g.cols == 2);
        splash::SpriteAnim a;
        a.frameCount = 4;
        a.frameDuration = 8;
        CHECK(editor::spriteAnimFrameAt(a, 0) == 0 && editor::spriteAnimFrameAt(a, 7) == 0 &&
              editor::spriteAnimFrameAt(a, 8) == 1);
        CHECK(editor::spriteAnimFrameAt(a, 31) == 3 && editor::spriteAnimFrameAt(a, 32) == 0);  // loops
        a.loop = false;
        CHECK(editor::spriteAnimFrameAt(a, 32) == 3 && editor::spriteAnimFrameAt(a, 1000) == 3);  // holds the last
        a.frameDuration = 0;
        CHECK(editor::spriteAnimFrameAt(a, 2) == 2);  // 0 steps every vsync, as the engine does
    }
}

// A sheet's Semi-transparent option: STP (bit 15) on every drawn CLUT colour
// (4/8 bpp) or texel (16 bpp) in the exported VRAM, transparent words left 0,
// the colours and indices otherwise unchanged; written to the scene only when on.
void testSpriteSheetSemiTransparent() {
    using namespace roomtest;
    const fs::path src = SPLASHEDIT_SOURCE_DIR;
    const fs::path project = g_outDir / "sprites_stp";
    fs::remove_all(project);
    fs::create_directories(project);
    fs::copy(src / "tests" / "sprite", project, fs::copy_options::recursive);
    splash::Scene scene = splash::loadScene(project / "sprite.scene");
    scene.objects.clear();  // just the sheets
    CHECK(scene.spriteSheets.size() == 2);
    if (scene.spriteSheets.size() != 2) return;

    // JSON: off writes nothing, on round-trips.
    {
        splash::Scene s = scene;
        splash::saveScene(s, project / "off.scene");
        CHECK(readAll(project / "off.scene").find("semiTransparent") == std::string::npos);
        s.spriteSheets[1].semiTransparent = true;
        splash::saveScene(s, project / "on.scene");
        const std::string on = readAll(project / "on.scene");
        CHECK(on.find("\"semiTransparent\": true") != std::string::npos &&
              on.find("semiTransparent") == on.rfind("semiTransparent"));
        splash::Scene back = splash::loadScene(project / "on.scene");
        CHECK(!back.spriteSheets[0].semiTransparent && back.spriteSheets[1].semiTransparent &&
              back.spriteSheets == s.spriteSheets);
    }

    struct Out {
        std::vector<uint16_t> vram;
        std::vector<splash::ExportStats::TexturePlacement> textures;
    };
    auto run = [&](const splash::Scene& s, const char* name) {
        splash::ExportResult r = splash::exportSplashpack(s, project, project / (std::string(name) + ".splashpack"));
        for (const std::string& e : r.errors) std::fprintf(stderr, "stp export: %s\n", e.c_str());
        CHECK(r.ok());
        return Out{vramFromFile(project / (std::string(name) + ".vram")), r.stats.textures};
    };
    auto placed = [&](const Out& o, const char* file) {
        for (const auto& t : o.textures)
            if (fs::path(t.source).filename() == file) return t;
        CHECK(!"sheet texture placed");
        return splash::ExportStats::TexturePlacement{};
    };
    // The CLUT's words, or a 16 bpp texture's texels.
    auto words = [&](const Out& o, const char* file) {
        std::vector<uint16_t> w;
        const auto t = placed(o, file);
        if (o.vram.empty()) return w;
        if (t.clutLength)
            for (int k = 0; k < t.clutLength; k++) w.push_back(o.vram[size_t(t.clutY) * 1024 + size_t(t.clutX + k)]);
        else
            for (int y = 0; y < t.height; y++)
                for (int x = 0; x < t.width; x++) w.push_back(o.vram[size_t(t.y + y) * 1024 + size_t(t.x + x)]);
        return w;
    };
    // Paletted texels (the indices), which the option must not touch.
    auto indices = [&](const Out& o, const char* file) {
        std::vector<uint16_t> w;
        const auto t = placed(o, file);
        const int ww = t.bitDepth == 4 ? t.width / 4 : t.bitDepth == 8 ? t.width / 2 : t.width;
        if (!o.vram.empty())
            for (int y = 0; y < t.height; y++)
                for (int x = 0; x < ww; x++) w.push_back(o.vram[size_t(t.y + y) * 1024 + size_t(t.x + x)]);
        return w;
    };
    // `on` is `off` with STP added to every non-zero word; zeros stay zero.
    auto stpOf = [&](const std::vector<uint16_t>& off, const std::vector<uint16_t>& on, bool wantZero) {
        bool same = off.size() == on.size() && !off.empty(), anyClear = false, anyZero = false;
        for (size_t i = 0; same && i < off.size(); i++) {
            anyClear = anyClear || (off[i] != 0 && !(off[i] & 0x8000));
            anyZero = anyZero || off[i] == 0;
            same = off[i] == 0 ? on[i] == 0 : on[i] == (off[i] | 0x8000);
        }
        return same && anyClear && (!wantZero || anyZero);
    };

    splash::Scene stp = scene;
    for (splash::SpriteSheet& s : stp.spriteSheets) s.semiTransparent = true;
    const Out off = run(scene, "off"), on = run(stp, "on");
    CHECK(!off.vram.empty() && !on.vram.empty());
    // 4 bpp hero and 8 bpp fx: the CLUT; entry 0 is the cutout's transparent word.
    for (const char* file : {"hero.png", "fx.png"}) {
        const std::vector<uint16_t> a = words(off, file), b = words(on, file);
        CHECK(placed(off, file).clutLength > 0);
        CHECK(!a.empty() && a[0] == 0 && !b.empty() && b[0] == 0);
        CHECK(stpOf(a, b, true));
        CHECK(indices(off, file) == indices(on, file));
    }
    // Only the sheet with the option changes.
    {
        splash::Scene one = scene;
        one.spriteSheets[0].semiTransparent = true;
        const Out o = run(one, "one");
        CHECK(stpOf(words(off, "hero.png"), words(o, "hero.png"), true));
        CHECK(words(off, "fx.png") == words(o, "fx.png"));
    }
    // Two sheets on one image, one with the option: two textures, not one
    // deduplicated (the packer keys on the option too).
    {
        splash::Scene two = scene;
        splash::SpriteSheet copy = two.spriteSheets[0];
        copy.name = "hero_stp";
        copy.anims.clear();
        copy.semiTransparent = true;
        two.spriteSheets.push_back(copy);
        const Out o = run(two, "two");
        std::vector<std::vector<uint16_t>> cluts;
        for (const auto& t : o.textures)
            if (fs::path(t.source).filename() == "hero.png" && t.clutLength && !o.vram.empty()) {
                std::vector<uint16_t> w;
                for (int k = 0; k < t.clutLength; k++)
                    w.push_back(o.vram[size_t(t.clutY) * 1024 + size_t(t.clutX + k)]);
                cluts.push_back(w);
            }
        CHECK(cluts.size() == 2);
        if (cluts.size() == 2) CHECK(stpOf(cluts[0], cluts[1], true) || stpOf(cluts[1], cluts[0], true));
    }
    // 16 bpp: the texels, transparent ones left 0.
    {
        splash::Scene d16 = scene, d16on = stp;
        d16.spriteSheets[1].bitDepth = d16on.spriteSheets[1].bitDepth = splash::BitDepth::Bpp16;
        const Out a = run(d16, "off16"), b = run(d16on, "on16");
        CHECK(placed(a, "fx.png").clutLength == 0);
        CHECK(stpOf(words(a, "fx.png"), words(b, "fx.png"), true));
    }
    // The texture conversion itself.
    {
        splash::PsxTexture t;
        t.hasPalette = true;
        t.palette = {0, 0x001f, 0x8000, 0x7fff, 0, 0};
        t.imageData = {0x1234};
        splash::setSemiTransparent(t);
        CHECK(t.palette == std::vector<uint16_t>({0, 0x801f, 0x8000, 0xffff, 0, 0}) && t.imageData[0] == 0x1234 &&
              t.semiTransparent);
        splash::PsxTexture d;
        d.imageData = {0, 0x03e0, 0x8000};
        splash::setSemiTransparent(d);
        CHECK(d.imageData == std::vector<uint16_t>({0, 0x83e0, 0x8000}));
    }
}

TEST(Sprites, testSpriteSheets) { testSpriteSheets(); }
TEST(Sprites, testSpriteSheetSemiTransparent) { testSpriteSheetSemiTransparent(); }
TEST(Sprites, testUiSprite) { testUiSprite(); }
