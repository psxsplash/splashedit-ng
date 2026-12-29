#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

// The Game view and the Console out in OS windows of their own (#345): the
// detached state, where each window goes, and both saved with Play's tools.
static void testPanelWindows() {
    using editor::DetachPanel;
    using editor::WindowRect;
    CHECK(std::string(editor::detachPanelName(DetachPanel::Game)) == "game");
    CHECK(std::string(editor::detachPanelName(DetachPanel::Console)) == "console");
    // "x,y,w,h" both ways; anything else leaves the rect as it was.
    {
        const WindowRect r{-1200, 40, 640, 480};
        CHECK(editor::windowRectValue(r) == "-1200,40,640,480");
        WindowRect back;
        CHECK(editor::parseWindowRect(editor::windowRectValue(r), back) && back == r);
        for (const char* bad : {"", "1,2,3", "1,2,0,5", "1,2,5,-4", "a,b,c,d", "1,2,3,4x", "1,2,3,4,5"}) {
            WindowRect keep{7, 8, 9, 10};
            CHECK(!editor::parseWindowRect(bad, keep));
            CHECK((keep == WindowRect{7, 8, 9, 10}));
        }
        CHECK(WindowRect{}.empty() && !r.empty());
    }
    // Open while detached (testPanelWindowsOpen has each panel's).
    {
        editor::PanelWindow w;
        CHECK(!editor::panelWindowOpen(DetachPanel::Game, w, true) &&
              !editor::panelWindowOpen(DetachPanel::Console, w, true));
        w.detached = true;
        CHECK(editor::panelWindowOpen(DetachPanel::Game, w, true));
        CHECK(editor::panelWindowOpen(DetachPanel::Console, w, false));
    }
    // Where it opens: where it was while that is on a display, else centred on the first.
    {
        const std::vector<WindowRect> displays{{0, 0, 1920, 1040}, {1920, 0, 1280, 1000}};
        const WindowRect saved{2000, 100, 600, 400};
        CHECK(editor::placePanelWindow(DetachPanel::Game, saved, displays) == saved);  // on the second display
        const WindowRect gone{4000, 100, 600, 400};                                    // that display unplugged
        const WindowRect g = editor::placePanelWindow(DetachPanel::Game, gone, displays);
        const WindowRect d = editor::defaultPanelRect(DetachPanel::Game);
        CHECK(g.w == d.w && g.h == d.h && g.x == (1920 - d.w) / 2 && g.y == (1040 - d.h) / 2);
        CHECK(editor::placePanelWindow(DetachPanel::Console, WindowRect{}, displays).w ==
              editor::defaultPanelRect(DetachPanel::Console).w);
        // A quarter of it on screen is enough; less is not.
        CHECK((editor::placePanelWindow(DetachPanel::Game, WindowRect{-300, -200, 600, 400}, displays) ==
               WindowRect{-300, -200, 600, 400}));
        CHECK(!(editor::placePanelWindow(DetachPanel::Game, WindowRect{-301, -201, 600, 400}, displays) ==
                WindowRect{-301, -201, 600, 400}));
        // Bigger than every display: the default, shrunk to the first.
        const std::vector<WindowRect> small{{0, 0, 500, 300}};
        const WindowRect s = editor::placePanelWindow(DetachPanel::Game, WindowRect{0, 0, 2000, 2000}, small);
        CHECK((s == WindowRect{0, 0, 500, 300}));
        // No displays known: where it was, or the default size.
        CHECK(editor::placePanelWindow(DetachPanel::Game, gone, {}) == gone);
        CHECK(editor::placePanelWindow(DetachPanel::Game, WindowRect{}, {}) ==
              editor::defaultPanelRect(DetachPanel::Game));
    }
    // Saved with Play's tools: detached (off unless 1) and the window rects (written once placed).
    {
        const fs::path dir = g_outDir / "panelwindows";
        fs::create_directories(dir);
        editor::PlayTools t;
        CHECK(!t.gameWindow.detached && !t.consoleWindow.detached && t.gameWindow.rect.empty() &&
              t.consoleWindow.rect.empty());
        {
            CHECK(editor::savePlayTools(dir / "fresh.cfg", t));
            std::ifstream in(dir / "fresh.cfg", std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            CHECK(text.find("game_detached=0\n") != std::string::npos &&
                  text.find("console_detached=0\n") != std::string::npos);
            CHECK(text.find("game_window=") == std::string::npos && text.find("console_window=") == std::string::npos);
        }
        for (int k = 0; k < 4; ++k) {
            t.gameWindow.detached = k & 1, t.consoleWindow.detached = k & 2;
            t.gameWindow.rect = {10 * k, -20, 640 + k, 480};
            t.consoleWindow.rect = {k, 30, 700, 300 + k};
            const editor::PlayTools back = editor::savePlayTools(dir / "round.cfg", t)
                                               ? editor::loadPlayTools(dir / "round.cfg")
                                               : editor::PlayTools{};
            CHECK(back.gameWindow.detached == bool(k & 1) && back.consoleWindow.detached == bool(k & 2));
            CHECK(back.gameWindow.rect == t.gameWindow.rect && back.consoleWindow.rect == t.consoleWindow.rect);
            CHECK(back.consoleDocked == t.consoleDocked &&
                  back.gameEveryTab == t.gameEveryTab);  // the dock's own keys untouched
        }
        {
            std::ofstream odd(dir / "odd.cfg", std::ios::binary);
            odd << "game_detached=yes\nconsole_detached=1\ngame_window=1,2,0,4\nconsole_window=5,6,700,300\n";
        }
        const editor::PlayTools odd = editor::loadPlayTools(dir / "odd.cfg");
        CHECK(!odd.gameWindow.detached && odd.consoleWindow.detached);
        CHECK(odd.gameWindow.rect.empty() && (odd.consoleWindow.rect == WindowRect{5, 6, 700, 300}));
    }
}

// The Scene, Inspector, Project and Timeline panels out in windows of their
// own too (#345): each panel's name (the settings keys' prefix, --in's word)
// and title, when its window is open, and its first size. The Game view's
// window stays open between Plays while it is out, so a Play does not open it
// again (and take the focus); the Timeline's only while the Timeline is open.
static void testPanelWindowsOpen() {
    using editor::DetachPanel;
    const char* names[] = {"game", "console", "scene", "inspector", "project", "timeline", "view"};
    const char* titles[] = {"Game", "Console", "Scene", "Inspector", "Project", "Timeline", "Scene View"};
    CHECK(editor::kDetachPanels == 7);
    for (int k = 0; k < editor::kDetachPanels; ++k) {
        const DetachPanel panel = DetachPanel(k);
        CHECK(std::string(editor::detachPanelName(panel)) == names[k]);
        CHECK(std::string(editor::detachPanelTitle(panel)) == titles[k]);
        CHECK(!editor::defaultPanelRect(panel).empty());
        editor::PanelWindow w;
        CHECK(!editor::panelWindowOpen(panel, w, true) && !editor::panelWindowOpen(panel, w, false));
        w.detached = true;
        CHECK(editor::panelWindowOpen(panel, w, true));
        // Shown or not only matters to the Timeline: no Timeline open, no window.
        CHECK(editor::panelWindowOpen(panel, w, false) == (panel != DetachPanel::Timeline));
    }
    CHECK(editor::panelWindowOpen(DetachPanel::Game, editor::PanelWindow{true, {}}, false));  // between Plays
    // The side columns open tall, the bottom dock's panels wide.
    const editor::WindowRect s = editor::defaultPanelRect(DetachPanel::Scene),
                             i = editor::defaultPanelRect(DetachPanel::Inspector);
    const editor::WindowRect p = editor::defaultPanelRect(DetachPanel::Project),
                             t = editor::defaultPanelRect(DetachPanel::Timeline);
    CHECK(s.h > s.w && i.h > i.w && p.w > p.h && t.w > t.h);
    // The Scene view (the 3D viewport) opens wide, and bigger than the panels.
    const editor::WindowRect v = editor::defaultPanelRect(DetachPanel::View);
    CHECK(v.w > v.h && v.w >= 640 && v.h >= 480);
}

// Each panel's out-or-not and window saved with Play's tools under its own
// keys, <name>_detached= and <name>_window=, and read back to the same panel.
static void testPanelWindowsSaved() {
    namespace fs = std::filesystem;
    using editor::DetachPanel;
    using editor::WindowRect;
    const fs::path dir = g_outDir / "panelwindows";
    fs::create_directories(dir);
    editor::PlayTools t;
    CHECK(&t.window(DetachPanel::Scene) == &t.sceneWindow && &t.window(DetachPanel::Inspector) == &t.inspectorWindow);
    CHECK(&t.window(DetachPanel::Project) == &t.projectWindow && &t.window(DetachPanel::Timeline) == &t.timelineWindow);
    CHECK(&t.window(DetachPanel::Game) == &t.gameWindow && &t.window(DetachPanel::Console) == &t.consoleWindow);
    CHECK(&t.window(DetachPanel::View) == &t.viewWindow);
    for (int bits = 0; bits < (1 << editor::kDetachPanels); bits += 5) {
        for (int k = 0; k < editor::kDetachPanels; ++k) {
            t.window(DetachPanel(k)).detached = bits & (1 << k);
            t.window(DetachPanel(k)).rect =
                (bits >> k) & 1 ? WindowRect{k * 100 - 50, bits, 300 + k, 200 + bits} : WindowRect{};
        }
        CHECK(editor::savePlayTools(dir / "panels.cfg", t));
        std::ifstream in(dir / "panels.cfg", std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const editor::PlayTools back = editor::loadPlayTools(dir / "panels.cfg");
        for (int k = 0; k < editor::kDetachPanels; ++k) {
            const std::string name = editor::detachPanelName(DetachPanel(k));
            const bool out = bits & (1 << k);
            CHECK(text.find(name + "_detached=" + (out ? "1" : "0") + "\n") != std::string::npos);
            CHECK((text.find(name + "_window=") != std::string::npos) == out);  // written once placed
            CHECK(back.window(DetachPanel(k)).detached == out);
            CHECK(back.window(DetachPanel(k)).rect == t.window(DetachPanel(k)).rect);
        }
    }
    {
        std::ofstream odd(dir / "panels-odd.cfg", std::ios::binary);
        odd << "scene_detached=1\ninspector_detached=yes\ntimeline_window=1,2,3,0\nproject_window=-10,20,900,"
               "360\nprojects_detached=1\n"
               "view_detached=1\nview_window=5,6,960,640\n";
    }
    const editor::PlayTools odd = editor::loadPlayTools(dir / "panels-odd.cfg");
    CHECK(odd.viewWindow.detached && (odd.viewWindow.rect == WindowRect{5, 6, 960, 640}));
    CHECK(odd.sceneWindow.detached && !odd.inspectorWindow.detached && !odd.projectWindow.detached &&
          !odd.timelineWindow.detached);
    CHECK(odd.timelineWindow.rect.empty() && (odd.projectWindow.rect == WindowRect{-10, 20, 900, 360}));
}

TEST(Panels, testPanelWindows) { testPanelWindows(); }
TEST(Panels, testPanelWindowsOpen) { testPanelWindowsOpen(); }
TEST(Panels, testPanelWindowsSaved) { testPanelWindowsSaved(); }
