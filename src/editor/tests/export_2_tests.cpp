#include "test_helpers.hh"

using namespace edtest;

namespace {

// The project's VRAM layout: vram.json round trip, a missing file and
// malformed entries; the export's vramMap (framebuffers, the font column,
// atlases kept out of a prohibited area) on a dry run, and the live export
// and Play packing with the project's areas.
// A scene's video mode (issue 202): saved only when not 320x240, written as
// header byte 95, and a 640x480 scene packs around one 640x480 buffer, counts
// it in the VRAM budget, labels it in the map, and says what to cut when its
// textures do not fit beside it.
void testVideoMode() {
    namespace fs = std::filesystem;
    using K = splash::ExportStats::VramKind;
    // Save and load: the default is not written, so existing files stay as they are.
    {
        const fs::path dir = g_outDir / "videomode";
        fs::remove_all(dir);
        fs::create_directories(dir);
        splash::Scene s = sample();
        splash::saveScene(s, dir / "lo.scene");
        std::ifstream lo(dir / "lo.scene");
        const std::string loText((std::istreambuf_iterator<char>(lo)), std::istreambuf_iterator<char>());
        CHECK(loText.find("videoMode") == std::string::npos);
        CHECK(splash::loadScene(dir / "lo.scene").settings.videoMode == splash::VideoMode::W320x240);
        s.settings.videoMode = splash::VideoMode::W640x480i;
        splash::saveScene(s, dir / "hi.scene");
        std::ifstream hi(dir / "hi.scene");
        const std::string hiText((std::istreambuf_iterator<char>(hi)), std::istreambuf_iterator<char>());
        CHECK(hiText.find("\"videoMode\": \"640x480i\"") != std::string::npos);
        CHECK(splash::loadScene(dir / "hi.scene").settings.videoMode == splash::VideoMode::W640x480i);
        // One undo step in the editor.
        editor::Document d;
        d.reset(sample());
        d.editSettings([](splash::SceneSettings& st) { st.videoMode = splash::VideoMode::W640x480i; });
        CHECK(d.scene().settings.videoMode == splash::VideoMode::W640x480i);
        CHECK(d.undo() && d.scene().settings.videoMode == splash::VideoMode::W320x240);
    }

    // The per-scene layout and the packer's reservation.
    {
        const splash::VramSettings lo = splash::vramForScene({}, splash::VideoMode::W320x240);
        const splash::VramSettings hi = splash::vramForScene({}, splash::VideoMode::W640x480i);
        CHECK(lo.resolutionX == 320 && lo.resolutionY == 240 && lo.dualBuffering);
        CHECK(hi.resolutionX == 640 && hi.resolutionY == 480 && !hi.dualBuffering);
        // Three 256x256 16 bpp textures: 256-wide atlases. 320x240 has room
        // for them; beside a 640x480 buffer only x 640..959 is left, two rows
        // of one atlas each.
        std::deque<splash::PsxTexture> store;
        std::vector<splash::PsxTexture*> three;
        for (int i = 0; i < 3; i++) {
            splash::PsxTexture& t = store.emplace_back();
            t.source = "t" + std::to_string(i) + ".png";
            t.bitDepth = splash::BitDepth::Bpp16;
            t.width = t.quantizedWidth = t.height = 256;
            t.imageData.assign(256 * 256, uint16_t(i));
            three.push_back(&t);
        }
        std::vector<std::string> errs;
        splash::packVram(three, lo, errs);
        CHECK(errs.empty());
        errs.clear();
        std::vector<splash::PsxTexture*> two(three.begin(), three.begin() + 2);
        splash::VramLayout l = splash::packVram(two, hi, errs);
        CHECK(errs.empty());
        CHECK(l.atlases.size() == 2);
        for (const splash::Atlas& a : l.atlases) CHECK(a.positionX >= 640 && a.positionX + a.width <= 960);
        // No second buffer: the rows below 256 are open at x 640 too.
        CHECK(l.atlases.size() == 2 && l.atlases[0].positionY != l.atlases[1].positionY);
        // The 32 rows under the buffer (y 480..511, x < 640) are free: a CLUT
        // goes there first, which a reserved second buffer would forbid.
        {
            splash::PsxTexture& p = store.emplace_back();
            p.source = "pal.png";
            p.bitDepth = splash::BitDepth::Bpp8;
            p.width = 64, p.quantizedWidth = 32, p.height = 64;
            p.imageData.assign(32 * 64, 0);
            p.hasPalette = true;
            p.palette.assign(256, 0x7fff);
            std::vector<splash::PsxTexture*> one{&p};
            errs.clear();
            splash::packVram(one, hi, errs);
            CHECK(errs.empty());
            CHECK(p.clutPackingX * 16 < 640 && p.clutPackingY >= 480);
        }
        errs.clear();
        splash::packVram(three, hi, errs);
        CHECK(!errs.empty());
        const std::string why = splash::hiresVramProblem(three);
        CHECK(why.find("640x480") != std::string::npos);
        CHECK(why.find("x 640 to 959") != std::string::npos);
        CHECK(why.find("3 textures") != std::string::npos);
        CHECK(why.find("8 or 4 bpp instead of 16 bpp (3 of them are 16 bpp)") != std::string::npos);
        CHECK(why.find("fewer or smaller textures") != std::string::npos);
    }

    // The export: header byte, map, budget, and the problem entry.
    const fs::path src = SPLASHEDIT_SOURCE_DIR;
    const fs::path project = g_outDir / "videomodeexport";
    fs::remove_all(project);
    fs::copy(src / "examples" / "courtyard", project, fs::copy_options::recursive);
    splash::Scene scene = splash::loadScene(project / "courtyard.scene");
    auto has = [](const splash::ExportResult& r, K k, int x, int y, int w, int h) {
        for (const auto& m : r.stats.vramMap)
            if (m.kind == k && m.x == x && m.y == y && m.w == w && m.h == h) return true;
        return false;
    };
    auto header95 = [&](const char* name) {
        std::ifstream in(project / name, std::ios::binary);
        std::vector<unsigned char> b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        return b.size() > 95 ? int(b[95]) : -1;
    };
    const splash::ExportResult lo = splash::exportSplashpack(scene, project, project / "lo.splashpack");
    CHECK(lo.ok());
    CHECK(header95("lo.splashpack") == 0);
    CHECK(lo.stats.framebufferBytes == 320 * 240 * 2 * 2);
    scene.settings.videoMode = splash::VideoMode::W640x480i;
    const splash::ExportResult hi = splash::exportSplashpack(scene, project, project / "hi.splashpack");
    for (const std::string& e : hi.errors) std::fprintf(stderr, "  hi-res courtyard: %s\n", e.c_str());
    CHECK(hi.ok());
    CHECK(header95("hi.splashpack") == 1);
    CHECK(hi.stats.framebufferBytes == 640 * 480 * 2);
    CHECK(splash::vramBudget(hi.stats).used == hi.stats.vramBytes());
    // The same textures either way: the budget grows by the buffer difference.
    CHECK(splash::vramBudget(hi.stats).used == splash::vramBudget(lo.stats).used + 640 * 480 * 2 - 320 * 240 * 2 * 2);
    CHECK(has(hi, K::Framebuffer, 0, 0, 640, 480));
    CHECK(!has(hi, K::Framebuffer, 0, 256, 640, 480));
    for (const auto& m : hi.stats.vramMap) {
        if (m.kind == K::Framebuffer) CHECK(m.label.find("640x480") != std::string::npos);
        if (m.kind == K::Atlas4 || m.kind == K::Atlas8 || m.kind == K::Atlas16 || m.kind == K::Clut)
            CHECK(!(m.x < 640 && m.y < 480));
    }
    for (const auto& m : lo.stats.vramMap)
        if (m.kind == K::Framebuffer) CHECK(m.label.find("320x240") != std::string::npos);
    // Too much for the strip: the problem entry, which the 320x240 export does not have.
    splash::ExportOptions tight;
    tight.dryRun = true;
    tight.vram.prohibited = {{640, 0, 320, 512}};
    const splash::ExportResult full = splash::exportSplashpack(scene, project, project / "full.splashpack", tight);
    CHECK(!full.ok());
    bool told = false;
    for (const std::string& e : full.errors) told = told || e.find("this scene runs at 640x480") != std::string::npos;
    CHECK(told);
    scene.settings.videoMode = splash::VideoMode::W320x240;
    const splash::ExportResult fine = splash::exportSplashpack(scene, project, project / "full.splashpack", tight);
    CHECK(fine.ok());
}

void testVramLayout() {
    namespace fs = std::filesystem;
    using K = splash::ExportStats::VramKind;
    const fs::path src = SPLASHEDIT_SOURCE_DIR;
    const fs::path project = g_outDir / "vramlayout";
    fs::remove_all(project);
    fs::copy(src / "examples" / "courtyard", project, fs::copy_options::recursive);

    // Missing file (or no project) = the defaults.
    CHECK(editor::loadVramSettings(project).prohibited.empty());
    CHECK(editor::loadVramSettings({}).prohibited.empty());
    const splash::VramSettings def = editor::loadVramSettings(project);
    CHECK(def.resolutionX == 320 && def.resolutionY == 240 && def.dualBuffering && def.verticalBuffering);
    CHECK(!editor::saveVramSettings({}, def));

    // Round trip.
    splash::VramSettings vs;
    vs.prohibited = {{512, 0, 64, 64}, {8, 300, 16, 24}};
    CHECK(editor::saveVramSettings(project, vs));
    const splash::VramSettings back = editor::loadVramSettings(project);
    CHECK(back.prohibited.size() == 2);
    if (back.prohibited.size() == 2) {
        CHECK(back.prohibited[0].x == 512 && back.prohibited[0].y == 0 && back.prohibited[0].w == 64 &&
              back.prohibited[0].h == 64);
        CHECK(back.prohibited[1].x == 8 && back.prohibited[1].y == 300 && back.prohibited[1].w == 16 &&
              back.prohibited[1].h == 24);
    }

    // Malformed entries are skipped, the rest clamped into VRAM; a file that
    // is no JSON is the defaults.
    {
        std::ofstream(project / "vram.json", std::ios::binary)
            << R"({"prohibited":[{"x":64,"y":8,"w":32,"h":16},{"x":"a","y":0,"w":1,"h":1},5,{"x":1,"y":2},)"
            << R"({"x":1000,"y":500,"w":100,"h":0},{"x":-8,"y":0,"w":16,"h":16}]})";
    }
    const splash::VramSettings odd = editor::loadVramSettings(project);
    CHECK(odd.prohibited.size() == 3);
    if (odd.prohibited.size() == 3) {
        CHECK(odd.prohibited[0].x == 64 && odd.prohibited[0].y == 8 && odd.prohibited[0].w == 32 &&
              odd.prohibited[0].h == 16);
        CHECK(odd.prohibited[1].x == 1000 && odd.prohibited[1].y == 500 && odd.prohibited[1].w == 24 &&
              odd.prohibited[1].h == 1);
        CHECK(odd.prohibited[2].x == 0 && odd.prohibited[2].w == 16);
    }
    { std::ofstream(project / "vram.json", std::ios::binary) << "not json"; }
    CHECK(editor::loadVramSettings(project).prohibited.empty());
    fs::remove(project / "vram.json");

    // The map of a dry run: both framebuffers, the font column, the atlases.
    const splash::Scene scene = splash::loadScene(project / "courtyard.scene");
    splash::ExportOptions opt;
    opt.dryRun = true;
    const splash::ExportResult plain = splash::exportSplashpack(scene, project, project / "x.splashpack", opt);
    CHECK(plain.ok());
    CHECK(!fs::exists(project / "x.splashpack"));
    auto has = [](const splash::ExportResult& r, K k, int x, int y, int w, int h) {
        for (const auto& m : r.stats.vramMap)
            if (m.kind == k && m.x == x && m.y == y && m.w == w && m.h == h) return true;
        return false;
    };
    CHECK(has(plain, K::Framebuffer, 0, 0, 320, 240));
    CHECK(has(plain, K::Framebuffer, 0, 256, 320, 240));
    CHECK(has(plain, K::Reserved, 960, 0, 64, 512));
    auto firstAtlas = [](const splash::ExportResult& r) -> const splash::ExportStats::VramRect* {
        for (const auto& m : r.stats.vramMap)
            if (m.kind == K::Atlas4 || m.kind == K::Atlas8 || m.kind == K::Atlas16) return &m;
        return nullptr;
    };
    const auto* atlas0 = firstAtlas(plain);
    CHECK(atlas0 != nullptr);
    int cluts = 0;
    for (const auto& m : plain.stats.vramMap)
        if (m.kind == K::Clut) {
            cluts++;
            CHECK(m.h == 1 && m.w >= 1 && m.w <= 256);  // the palette's length, as packed
        }
    CHECK(cluts > 0);
    if (!atlas0) return;

    // A prohibited area over the spot the first atlas took moves it, and no
    // atlas or CLUT overlaps the area.
    const splash::VramSettings::Area area{atlas0->x, atlas0->y, 64, 64};
    auto clean = [&](const splash::ExportResult& r) {
        bool ok = true;
        for (const auto& m : r.stats.vramMap) {
            if (m.kind == K::Prohibited || m.kind == K::Framebuffer || m.kind == K::Reserved || m.kind == K::Font)
                continue;
            if (m.x < area.x + area.w && area.x < m.x + m.w && m.y < area.y + area.h && area.y < m.y + m.h) ok = false;
        }
        return ok;
    };
    opt.vram.prohibited = {area};
    const splash::ExportResult moved = splash::exportSplashpack(scene, project, project / "x.splashpack", opt);
    CHECK(moved.ok());
    const auto* atlas1 = firstAtlas(moved);
    CHECK(atlas1 && (atlas1->x != area.x || atlas1->y != area.y));
    CHECK(has(moved, K::Prohibited, area.x, area.y, area.w, area.h));
    CHECK(clean(moved));
    CHECK(!clean(plain));

    // The live export packs with the project's vram.json, and exports again
    // when it changes though the scene did not.
    editor::Document d;
    CHECK(!d.load(project, "courtyard.scene"));
    editor::LiveExport live(0.3);
    live.update(d, 10.0);
    live.update(d, 10.4);
    live.wait();
    CHECK(live.result() && live.result()->ok() && !has(*live.result(), K::Prohibited, area.x, area.y, area.w, area.h));
    live.update(d, 11.0);
    CHECK(!live.busy());
    splash::VramSettings saved;
    saved.prohibited = {area};
    CHECK(editor::saveVramSettings(project, saved));
    live.settingsChanged();
    live.update(d, 11.1);
    CHECK(!live.busy());  // settles first
    live.update(d, 11.5);
    CHECK(live.busy());
    live.wait();
    CHECK(live.result() && has(*live.result(), K::Prohibited, area.x, area.y, area.w, area.h) && clean(*live.result()));

    // Play packs with it too.
    const fs::path dir = g_outDir / "vramplay";
    fs::remove_all(dir);
    const splash::ExportResult played = editor::exportForPlay(scene, project, dir);
    CHECK(played.ok() && has(played, K::Prohibited, area.x, area.y, area.w, area.h) && clean(played));
}

}  // namespace

TEST(Export, testVramLayout) { testVramLayout(); }
TEST(Export, testVideoMode) { testVideoMode(); }
