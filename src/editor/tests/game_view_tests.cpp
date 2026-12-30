#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

static void testTvPreview() {
    namespace tv = editor::tv;
    auto eq = [](tv::Rect r, float x0, float y0, float x1, float y1) {
        return r.x0 == x0 && r.y0 == y0 && r.x1 == x1 && r.y1 == y1;
    };
    // Action safe 90%, title safe 80%, at a frame's own pixels.
    CHECK(eq(tv::safeRect({0, 0, 320, 240}, tv::kActionSafe), 16, 12, 304, 228));
    CHECK(eq(tv::safeRect({0, 0, 320, 240}, tv::kTitleSafe), 32, 24, 288, 216));
    CHECK(eq(tv::safeRect({0, 0, 640, 480}, tv::kActionSafe), 32, 24, 608, 456));
    CHECK(eq(tv::safeRect({0, 0, 640, 480}, tv::kTitleSafe), 64, 48, 576, 432));
    CHECK(eq(tv::safeRect({100, 50, 420, 290}, tv::kActionSafe), 116, 62, 404, 278));
    // In an 800x600 panel: 4:3 fills it whatever the width; integer shows the
    // largest whole multiple of the frame that fits, centred.
    const tv::Rect panel{0, 0, 800, 600};
    CHECK(eq(tv::displayRect(panel, 256, 240, true), 0, 0, 800, 600));
    CHECK(eq(tv::displayRect(panel, 512, 240, true), 0, 0, 800, 600));
    CHECK(eq(tv::displayRect(panel, 320, 240, true), 0, 0, 800, 600));
    CHECK(eq(tv::displayRect(panel, 320, 240, false), 80, 60, 720, 540));   // 2x, not the 4:3 rect
    CHECK(eq(tv::displayRect(panel, 640, 480, false), 80, 60, 720, 540));   // 1x
    CHECK(eq(tv::displayRect(panel, 256, 240, false), 144, 60, 656, 540));  // 2x: 3x is 720 rows
    CHECK(eq(tv::displayRect(panel, 512, 240, false), 144, 180, 656, 420));
    CHECK(eq(tv::displayRect({0, 0, 1000, 760}, 320, 240, false), 20, 20, 980, 740));  // 3x
    CHECK(eq(tv::displayRect({10, 20, 1010, 620}, 320, 240, false), 190, 80, 830, 560));
    CHECK(eq(tv::displayRect({10, 20, 1010, 620}, 512, 240, true), 110, 20, 910, 620));
    // 1x does not fit: 4:3 as large as fits.
    CHECK(eq(tv::displayRect({0, 0, 300, 200}, 320, 240, false), 17, 0, 283, 199));
    CHECK(eq(tv::displayRect({0, 0, 600, 500}, 640, 480, false), 0, 25, 600, 475));
    CHECK(eq(tv::safeRect(tv::displayRect(panel, 512, 240, true), tv::kActionSafe), 40, 30, 760, 570));
    CHECK(eq(tv::safeRect(tv::displayRect(panel, 512, 240, false), tv::kActionSafe), 170, 192, 630, 408));
    // The Game view's and UI tab's toggles, saved with Play's tools.
    {
        const fs::path cfg = g_outDir / "tv" / "play.cfg";
        editor::PlayTools t;
        CHECK(!t.safeArea && t.tvAspect && t.look == 0 && !t.uiSafeArea && t.uiBorders && !t.scaleLock);
        t.safeArea = true, t.tvAspect = false, t.look = int(tv::Look::Composite), t.uiSafeArea = true,
        t.uiBorders = false, t.scaleLock = true;
        const editor::PlayTools back = editor::savePlayTools(cfg, t) ? editor::loadPlayTools(cfg) : editor::PlayTools{};
        CHECK(back.safeArea && !back.tvAspect && back.look == int(tv::Look::Composite) && back.uiSafeArea &&
              !back.uiBorders && back.scaleLock);
        CHECK(back.snapSteps == editor::SnapSteps{});
        // The snap steps: as set, held to what their fields take, the usual ones for what is not a number.
        t.snapSteps = {0.05f, 22.5f, 0.25f};
        CHECK(editor::savePlayTools(cfg, t) && editor::loadPlayTools(cfg).snapSteps == t.snapSteps);
        // The bottom dock's height, one for every tab.
        t.dockHeight = 341;
        CHECK(editor::savePlayTools(cfg, t) && editor::loadPlayTools(cfg).dockHeight == 341);
        const auto stepsOf = [&](const char* value) {
            const fs::path f = g_outDir / "tv" / "steps.cfg";
            std::ofstream(f) << "snap_steps=" << value << "\n";
            return editor::loadPlayTools(f).snapSteps;
        };
        CHECK(stepsOf("0,-5,99") == (editor::SnapSteps{0.01f, 0.1f, 10}));
        CHECK(stepsOf("1,x") == (editor::SnapSteps{1, 15, 0.1f}));
        const editor::PlayTools none = editor::loadPlayTools(g_outDir / "tv" / "absent.cfg");
        CHECK(!none.safeArea && none.tvAspect && none.look == 0 && !none.uiSafeArea && none.uiBorders &&
              !none.scaleLock);
        // Saved as integer; a play.cfg from before integer scaling says square, read as integer.
        {
            std::ifstream in(cfg, std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            CHECK(text.find("game_aspect=integer\n") != std::string::npos);
        }
        {
            std::ofstream old(g_outDir / "tv" / "old.cfg", std::ios::binary);
            old << "game_aspect=square\n";
        }
        CHECK(!editor::loadPlayTools(g_outDir / "tv" / "old.cfg").tvAspect);
        // Dithering: on by default and when the key is missing, saved off.
        CHECK(editor::PlayTools{}.dither && none.dither && back.dither &&
              editor::loadPlayTools(g_outDir / "tv" / "old.cfg").dither);
        editor::PlayTools off;
        off.dither = false;
        CHECK(editor::savePlayTools(cfg, off) && !editor::loadPlayTools(cfg).dither);
        // Wireframe (emulator.PolygonMode): off by default and when the key is missing, saved on.
        CHECK(!editor::PlayTools{}.wireframe && !none.wireframe && !back.wireframe &&
              !editor::loadPlayTools(g_outDir / "tv" / "old.cfg").wireframe);
        off.wireframe = true;
        CHECK(editor::savePlayTools(cfg, off) && editor::loadPlayTools(cfg).wireframe);
        {
            std::ifstream in(cfg, std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            CHECK(text.find("game_wireframe=1\n") != std::string::npos);
        }
    }

    // Pure grey keeps its luma under every look; with scanlines a 240-line
    // frame gets a darker line under each of its lines, a 480-line one none.
    auto image = [](int w, int h, std::array<uint8_t, 3> c) {
        std::vector<uint8_t> v(size_t(w) * size_t(h) * 4);
        for (size_t i = 0; i < v.size(); i += 4) v[i] = c[0], v[i + 1] = c[1], v[i + 2] = c[2], v[i + 3] = 200;
        return v;
    };
    const std::vector<uint8_t> grey = image(320, 240, {128, 128, 128});
    for (tv::Look look : {tv::Look::RGB, tv::Look::SVideo, tv::Look::Composite}) {
        int oh = 0;
        const std::vector<uint8_t> out = tv::applyLook(grey.data(), 320, 240, look, true, &oh);
        const bool scan = look != tv::Look::RGB;
        CHECK(oh == (scan ? 480 : 240) && out.size() == size_t(320) * size_t(oh) * 4);
        bool lines = true, gaps = true;
        for (int y = 0; y < oh; ++y)
            for (int x = 0; x < 320; ++x) {
                const uint8_t* p = out.data() + (size_t(y) * 320 + size_t(x)) * 4;
                const int want = scan && (y & 1) ? 96 : 128;
                const bool ok = p[0] == want && p[1] == want && p[2] == want && p[3] == 200;
                (scan && (y & 1) ? gaps : lines) = (scan && (y & 1) ? gaps : lines) && ok;
            }
        CHECK(lines && gaps);
    }
    {
        const std::vector<uint8_t> hi = image(640, 480, {90, 90, 90});
        int oh = 0;
        const std::vector<uint8_t> out = tv::applyLook(hi.data(), 640, 480, tv::Look::Composite, true, &oh);
        CHECK(oh == 480 && out == hi);
        // Without room for scanlines a 240-line frame keeps its lines, grey unchanged.
        const std::vector<uint8_t> flat = tv::applyLook(grey.data(), 320, 240, tv::Look::Composite, false, &oh);
        CHECK(oh == 240 && flat == grey);
    }

    // A 1-pixel chroma stripe (luma as the grey around it) spreads across:
    // under composite wider than under S-video, under RGB not at all; S-video
    // leaves luma where it was.
    auto spread = [&](tv::Look look, bool* lumaKept) {
        std::vector<uint8_t> v = image(320, 2, {128, 128, 128});
        for (int y = 0; y < 2; ++y) {
            uint8_t* p = v.data() + (size_t(y) * 320 + 160) * 4;
            p[0] = 166, p[1] = 117, p[2] = 84;  // Y 128, I +40, Q 0
        }
        int oh = 0;
        const std::vector<uint8_t> out = tv::applyLook(v.data(), 320, 2, look, false, &oh);
        int n = 0;
        *lumaKept = true;
        for (int x = 0; x < 320; ++x) {
            const uint8_t* p = out.data() + size_t(x) * 4;
            n += std::abs(p[0] - 128) + std::abs(p[1] - 128) + std::abs(p[2] - 128) > 3;
            const double luma = 0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2];
            *lumaKept = *lumaKept && std::abs(luma - 128) < 1.5;
        }
        return n;
    };
    bool rgbLuma = false, svLuma = false, cvLuma = false;
    const int rgb = spread(tv::Look::RGB, &rgbLuma), sv = spread(tv::Look::SVideo, &svLuma),
              cv = spread(tv::Look::Composite, &cvLuma);
    CHECK(rgb == 1 && rgbLuma);
    CHECK(sv > rgb && svLuma);
    CHECK(cv > sv);
    // Names in play.cfg.
    for (tv::Look look : {tv::Look::RGB, tv::Look::SVideo, tv::Look::Composite})
        CHECK(tv::lookFromName(tv::lookName(look)) == look);
    CHECK(tv::lookFromName("bogus") == tv::Look::RGB);
}

// The Game view (#345): the crop to a safe area, the frame rate meter, where
// Screenshot writes, the pause flag, and the overlay, crop and frame rate
// settings saved with Play's tools.
static void testGameView() {
    namespace tv = editor::tv;
    namespace fs = std::filesystem;
    auto eq = [](tv::Rect r, float x0, float y0, float x1, float y1) {
        return r.x0 == x0 && r.y0 == y0 && r.x1 == x1 && r.y1 == y1;
    };
    // Crop: the safe area's pixels of the frame, shown as displayRect shows a frame that size.
    {
        const tv::Rect panel{0, 0, 800, 600};
        tv::Crop c = tv::cropDisplay(panel, 320, 240, 1.0f, true);
        CHECK(eq(c.src, 0, 0, 320, 240) && eq(c.dst, 0, 0, 800, 600));
        c = tv::cropDisplay(panel, 320, 240, tv::kActionSafe, true);
        CHECK(eq(c.src, 16, 12, 304, 228) && eq(c.dst, 0, 0, 800, 600));
        c = tv::cropDisplay(panel, 320, 240, tv::kTitleSafe, true);
        CHECK(eq(c.src, 32, 24, 288, 216) && eq(c.dst, 0, 0, 800, 600));
        // Integer: whole multiples of the cropped size, 288 x 216 twice.
        CHECK(eq(tv::cropDisplay(panel, 320, 240, 1.0f, false).dst, 80, 60, 720, 540));
        CHECK(eq(tv::cropDisplay(panel, 320, 240, tv::kActionSafe, false).dst, 112, 84, 688, 516));
        // 256 x 240 to title safe: 25.6 rounds to 26 a side, 204 x 192, three times.
        c = tv::cropDisplay(panel, 256, 240, tv::kTitleSafe, false);
        CHECK(eq(c.src, 26, 24, 230, 216) && eq(c.dst, 94, 12, 706, 588));
        CHECK(tv::cropFraction(0) == 1.0f && tv::cropFraction(1) == tv::kActionSafe &&
              tv::cropFraction(2) == tv::kTitleSafe);
        CHECK(tv::cropDisplay(panel, 0, 0, tv::kActionSafe, true).dst.w() == 0);
    }
    // The frame rate: display-area moves a second, and vblanks a second.
    {
        editor::FrameRate r;
        CHECK(r.fps() < 0 && r.hz() < 0);
        // 60 vblanks a second, the display moving every 2: 30 fps.
        for (int v = 0; v <= 60; ++v) r.sample(v / 60.0, uint32_t(1000 + v), 0, (v / 2) % 2 ? 256 : 0);
        CHECK(std::fabs(r.fps() - 30) < 0.01 && std::fabs(r.hz() - 60) < 0.01);
        // Paused: nothing moves for a second.
        for (int k = 1; k <= 60; ++k) r.sample(1.0 + k / 60.0, 1060, 0, 0);
        CHECK(r.fps() == 0 && r.hz() == 0);
        // Looked at 50 times a second, a game moving its display every 6 vblanks: 10 fps.
        r.reset();
        for (int k = 0; k <= 100; ++k) {
            const double t = k / 50.0;
            const uint32_t v = uint32_t(t * 60 + 1e-9);
            r.sample(t, v, (v / 6) % 2 ? 320 : 0, 0);
        }
        CHECK(std::fabs(r.fps() - 10) < 0.6 && std::fabs(r.hz() - 60) < 0.6);
        // The vblank counter wrapping round.
        r.reset();
        r.sample(0, 0xfffffff0u, 0, 0);
        r.sample(1.0, 0x2cu, 0, 0);
        CHECK(std::fabs(r.hz() - 60) < 0.01 && r.fps() == 0);
    }
    // Screenshot: <stem>_NNN.png, the first number not taken.
    {
        const fs::path dir = g_outDir / "gameview" / "shots";
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
        CHECK(editor::nextScreenshotPath(dir, "courtyard") == dir / "courtyard_001.png");
        std::ofstream(dir / "courtyard_001.png") << "x";
        std::ofstream(dir / "courtyard_003.png") << "x";
        CHECK(editor::nextScreenshotPath(dir, "courtyard") == dir / "courtyard_002.png");
        CHECK(editor::nextScreenshotPath(dir, "other") == dir / "other_001.png");
    }
    // Pause: the flag framecapture.lua looks for, written and taken away.
    {
        const fs::path dir = g_outDir / "gameview" / "console";
        std::error_code ec;
        fs::create_directories(dir, ec);
        std::string err;
        CHECK(editor::requestPause(dir, true, &err) && fs::is_regular_file(dir / "pause.flag") && err.empty());
        CHECK(editor::requestPause(dir, false, &err) && !fs::exists(dir / "pause.flag"));
        CHECK(editor::requestPause(dir, false, &err));  // nothing to take away
        CHECK(!editor::requestPause(dir / "missing", true, &err) && !err.empty());
        // A new Play clears a pause the last one left.
        CHECK(editor::requestPause(dir, true, &err));
        CHECK(editor::prepareConsole(dir, false, 0, &err, false, true, {}) && !fs::exists(dir / "pause.flag"));
    }
    // Saved with Play's tools: game_overlay, game_crop, game_fps.
    {
        const fs::path cfg = g_outDir / "gameview" / "play.cfg";
        editor::PlayTools t;
        CHECK(t.gameOverlay == 0 && t.gameCrop == 0 && !t.gameFps);
        for (int o = 0; o < 3; ++o)
            for (int c = 0; c < 3; ++c) {
                t.gameOverlay = o, t.gameCrop = c, t.gameFps = (o + c) % 2;
                const editor::PlayTools back =
                    editor::savePlayTools(cfg, t) ? editor::loadPlayTools(cfg) : editor::PlayTools{};
                CHECK(back.gameOverlay == o && back.gameCrop == c && back.gameFps == ((o + c) % 2 == 1));
            }
        {
            std::ifstream in(cfg, std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            CHECK(text.find("game_overlay=hover\n") != std::string::npos &&
                  text.find("game_crop=title\n") != std::string::npos &&
                  text.find("game_fps=0\n") != std::string::npos);
        }
        {
            std::ofstream odd(g_outDir / "gameview" / "odd.cfg", std::ios::binary);
            odd << "game_overlay=sideways\ngame_crop=half\ngame_fps=yes\n";
        }
        const editor::PlayTools odd = editor::loadPlayTools(g_outDir / "gameview" / "odd.cfg");
        CHECK(odd.gameOverlay == 0 && odd.gameCrop == 0 && !odd.gameFps);
        CHECK(editor::gameOverlayFromName("strip") == 1 && editor::gameCropFromName("action") == 1 &&
              editor::gameCropFromName("x") == -1);
        CHECK(std::string(editor::gameOverlayName(7)) == "hover" && std::string(editor::gameCropName(-1)) == "none");
    }
    // Saved with Play's tools: game_every_tab (on unless 0) and console_docked (off unless 1).
    {
        const fs::path cfg = g_outDir / "gameview" / "dock.cfg";
        editor::PlayTools t;
        CHECK(t.gameEveryTab && !t.consoleDocked);
        for (int k = 0; k < 4; ++k) {
            t.gameEveryTab = k & 1, t.consoleDocked = k & 2;
            const editor::PlayTools back =
                editor::savePlayTools(cfg, t) ? editor::loadPlayTools(cfg) : editor::PlayTools{};
            CHECK(back.gameEveryTab == bool(k & 1) && back.consoleDocked == bool(k & 2));
        }
        {
            std::ifstream in(cfg, std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            CHECK(text.find("game_every_tab=1\n") != std::string::npos &&
                  text.find("console_docked=1\n") != std::string::npos);
        }
        {
            std::ofstream old(g_outDir / "gameview" / "old.cfg", std::ios::binary);
            old << "game_fps=1\n";  // written before #345's dock: neither key
        }
        const editor::PlayTools old = editor::loadPlayTools(g_outDir / "gameview" / "old.cfg");
        CHECK(old.gameEveryTab && !old.consoleDocked && old.gameFps);
        {
            std::ofstream odd(g_outDir / "gameview" / "odd2.cfg", std::ios::binary);
            odd << "game_every_tab=0\nconsole_docked=yes\n";
        }
        const editor::PlayTools odd = editor::loadPlayTools(g_outDir / "gameview" / "odd2.cfg");
        CHECK(!odd.gameEveryTab && !odd.consoleDocked);
    }
}

TEST(GameView, testTvPreview) { testTvPreview(); }
TEST(GameView, testGameView) { testGameView(); }
