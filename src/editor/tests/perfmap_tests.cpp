#include "editor/perfmap.hh"
#include "editor/play.hh"
#include "splashpack.hh"
#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

// A flat square nav region from (x0, z0) to (x1, z1) at floor height y (metres, Y up).
static void square(splash::ExportStats& s, float x0, float z0, float x1, float z1, float y) {
    s.navOutlines.push_back({{x0, y, z0}, {x1, y, z0}, {x1, y, z1}, {x0, y, z1}});
    splash::ExportStats::NavRegionInfo info;
    info.centroid = {(x0 + x1) / 2, y, (z0 + z1) / 2};
    info.planeD = y;
    info.floorY = y;
    s.navInfo.push_back(info);
}

// Build > Performance Map (editor/perfmap.hh): the poses sampled from the nav
// regions, the perfmap.pos image psxsplash reads, the engine's lines and the
// per-point, per-region and overall render readings the Scene view paints.
static void testPerfMapLines() {
    editor::PerfLine l;
    CHECK(editor::parsePerfLine("psxsplash: perf begin 10 4", &l) && l.kind == editor::PerfLine::Begin &&
          l.count == 10 && l.yawCount == 4);
    CHECK(
        editor::parsePerfLine("psxsplash: perf point 3 yaw 2 total 33351 max 33408 render 32513 anim 0 coll 404 lua 13 "
                              "ctrl 62 nav 357 other 0 stream 1",
                              &l));
    CHECK(l.kind == editor::PerfLine::Point && l.point == 3 && l.yaw == 2 && l.total == 33351 && l.max == 33408 &&
          l.render == 32513 && l.coll == 404 && l.lua == 13 && l.ctrl == 62 && l.nav == 357 && l.other == 0 &&
          l.stream == 1);
    // A TTY prefix and a carriage return, and fields a newer engine appends.
    CHECK(editor::parsePerfLine(
              "[tty] psxsplash: perf point 0 yaw 0 total 1 max 2 render 3 anim 4 coll 5 lua 6 ctrl 7 nav 8 "
              "other 9 stream 0 extra 5\r",
              &l) &&
          l.kind == editor::PerfLine::Point && l.render == 3 && l.other == 9);
    CHECK(editor::parsePerfLine("psxsplash: perf done 10", &l) && l.kind == editor::PerfLine::Done && l.count == 10);
    CHECK(editor::parsePerfLine("psxsplash: perf noplayer", &l) && l.kind == editor::PerfLine::NoPlayer);
    CHECK(editor::parsePerfLine("psxsplash: perf badfile 7", &l) && l.kind == editor::PerfLine::BadFile &&
          l.count == 7);
    CHECK(editor::parsePerfLine("psxsplash: perf abort 5", &l) && l.kind == editor::PerfLine::Abort && l.point == 5);
    // A debug line a hacked engine adds is a perf line of no known kind.
    CHECK(editor::parsePerfLine("psxsplash: perf tris 84164 clip 0 split 0", &l) && l.kind == editor::PerfLine::Other);
    // Malformed known lines and other reports are refused.
    CHECK(!editor::parsePerfLine("psxsplash: perf point 3 yaw 2 total 33351 max 33408", &l));
    CHECK(!editor::parsePerfLine(
        "psxsplash: perf point 3 yaw x total 1 max 1 render 1 anim 0 coll 0 lua 0 ctrl 0 nav 0 other 0 stream 0", &l));
    CHECK(!editor::parsePerfLine(
        "psxsplash: perf point 3 yaw 2 total 1 max 1 render -1 anim 0 coll 0 lua 0 ctrl 0 nav 0 other 0 stream 0", &l));
    CHECK(!editor::parsePerfLine("psxsplash: perf begin 10", &l));
    CHECK(!editor::parsePerfLine("psxsplash: render peak depth 258 of 988, bump 11808 of 51656", &l));
    CHECK(!editor::parsePerfLine("psxsplash: perfect", &l));

    // A walk as it arrives: lines before begin are ignored, done finishes it.
    editor::PerfMapRun run;
    CHECK(!run.feed("psxsplash: render peak depth 3 of 256, bump 0 of 4000") &&
          run.state == editor::PerfMapRun::Waiting);
    CHECK(
        run.feed(
            "psxsplash: perf point 9 yaw 0 total 1 max 1 render 1 anim 0 coll 0 lua 0 ctrl 0 nav 0 other 0 stream 0") &&
        run.poses.empty());
    CHECK(run.feed("psxsplash: perf begin 2 2") && run.state == editor::PerfMapRun::Walking && run.count == 2 &&
          run.yawCount == 2);
    const char* pts[] = {
        "psxsplash: perf point 0 yaw 0 total 21000 max 21500 render 20000 anim 0 coll 1 lua 900 ctrl 0 nav 0 other 0 "
        "stream 0",
        "psxsplash: perf point 0 yaw 1 total 31000 max 31500 render 30000 anim 0 coll 1 lua 900 ctrl 0 nav 0 other 0 "
        "stream 0",
        "psxsplash: perf point 1 yaw 0 total 61000 max 61500 render 10000 anim 0 coll 1 lua 50000 ctrl 0 nav 0 other 0 "
        "stream 0",
        "psxsplash: perf point 1 yaw 1 total 13000 max 13500 render 12000 anim 0 coll 1 lua 900 ctrl 0 nav 0 other 0 "
        "stream 0"};
    for (const char* p : pts) CHECK(run.feed(p));
    CHECK(run.poses.size() == 4 && !run.done());
    CHECK(run.feed("psxsplash: perf done 2") && run.state == editor::PerfMapRun::Finished && run.done());

    editor::PerfMapRun bad;
    CHECK(bad.feed("psxsplash: perf noplayer") && bad.state == editor::PerfMapRun::Failed && !bad.error.empty());
    editor::PerfMapRun aborted;
    CHECK(aborted.feed("psxsplash: perf begin 2 1") && aborted.feed("psxsplash: perf abort 1") &&
          aborted.state == editor::PerfMapRun::Failed && aborted.error.find("point 1") != std::string::npos);

    // Points 0 and 1 in region 1, point 2 in region 0 (no reading).
    std::vector<editor::PerfMapPoint> points(3);
    points[0].region = 1;
    points[1].region = 1;
    points[2].region = 0;
    const editor::PerfMapResult r = editor::aggregatePerfMap(points, run.poses, 3);
    CHECK(r.poses == 4 && r.min == 10000 && r.max == 30000 && r.median == 16000);  // (12000 + 20000) / 2
    // render, not total: point 1's 61 ms total is Lua, its render 12 ms worst.
    CHECK(r.pointRender.size() == 3 && r.pointRender[0] == 30000 && r.pointRender[1] == 12000 &&
          r.pointRender[2] == -1);
    CHECK(r.regionRender.size() == 3 && r.regionRender[0] == -1 && r.regionRender[1] == 30000 &&
          r.regionRender[2] == -1);
    CHECK(r.worstPoint == 0 && r.worstYaw == 1);
    // The ramp spans the painted values: the points' worst facings, 12 and 30 ms.
    CHECK(r.paintMin == 12000 && r.paintMax == 30000);
    // A pose naming a point the map does not have is dropped; no poses, empty.
    editor::PerfLine stray = run.poses[0];
    stray.point = 7;
    CHECK(editor::aggregatePerfMap(points, {stray}, 3).empty());
    std::vector<editor::PerfLine> three(run.poses.begin(), run.poses.begin() + 3);
    CHECK(editor::aggregatePerfMap(points, three, 3).median == 20000);

    CHECK(editor::perfMapLevel(10000, 10000, 30000) == 0.f && editor::perfMapLevel(30000, 10000, 30000) == 1.f);
    CHECK(editor::perfMapLevel(20000, 10000, 30000) == 0.5f && editor::perfMapLevel(5, 7, 7) == 0.f);
    uint8_t cr, cg, cb;
    editor::perfMapRamp(0.f, &cr, &cg, &cb);
    CHECK(cg > cr);  // fast is green
    editor::perfMapRamp(1.f, &cr, &cg, &cb);
    CHECK(cr > 200 && cg < 80);  // slow is red
    CHECK(editor::perfMapMs(16667) == "16.7 ms");
}

static void testPerfMapPoints() {
    splash::ExportStats s;
    s.gteScaling = 2.f;
    s.playerHeightPsx = 3686;  // 1.8 m at GTE scaling 2
    square(s, 0, 0, 4, 4, 0.5f);
    square(s, 10, 0, 10.2f, 0.2f, 0);  // too small for a grid point: its centroid
    float step = -1;
    std::vector<editor::PerfMapPoint> pts = editor::perfMapPoints(s, 20, &step);
    CHECK(pts.size() <= 20 && pts.size() >= 5 && step > 0);
    CHECK(pts.back().region == 1 && std::fabs(pts.back().at.x - 10.1f) < 1e-4f &&
          std::fabs(pts.back().at.z - 0.1f) < 1e-4f);
    bool inside = true;
    for (const editor::PerfMapPoint& p : pts)
        if (p.region == 0)
            inside = inside && p.at.x >= 0 && p.at.x <= 4 && p.at.z >= 0 && p.at.z <= 4 && p.at.y == 0.5f;
    CHECK(inside);
    // Raw 20.12 at GTE scaling 2: x / 2 * 4096; Y down, at the eye.
    const editor::PerfMapPoint& c = pts.back();
    CHECK(c.x == int32_t(std::lround(10.1 / 2 * 4096)) && c.z == int32_t(std::lround(0.1 / 2 * 4096)) && c.y == -3686);
    const editor::PerfMapPoint& a = pts.front();
    CHECK(a.y == -1024 - 3686);
    std::printf("perfmap: %zu points at step %.2f m\n", pts.size(), double(step));
    // More regions than points asked for: one centroid each.
    CHECK(editor::perfMapPoints(s, 1, &step).size() == 2 && step == 0);
    CHECK(editor::perfMapPoints(splash::ExportStats(), 64).empty());

    // The image psxsplash's perfmap::parse takes.
    editor::PerfMapLayout layout;
    layout.yaws = 4;
    layout.settle = 2;
    layout.sample = 4;
    const std::vector<uint8_t> img = editor::perfMapFile(pts, layout);
    CHECK(img.size() == 16 + 12 * pts.size());
    CHECK(img[0] == 'P' && img[1] == 'M' && img[2] == 'A' && img[3] == 'P' && img[4] == 1 && img[5] == 0);
    CHECK(img[6] == pts.size() && img[7] == 0 && img[8] == 4 && img[10] == 2 && img[12] == 4 && img[14] == 0 &&
          img[15] == 0);
    const size_t o = 16 + 12 * (pts.size() - 1);
    const int32_t y = int32_t(uint32_t(img[o + 4]) | uint32_t(img[o + 5]) << 8 | uint32_t(img[o + 6]) << 16 |
                              uint32_t(img[o + 7]) << 24);
    CHECK(y == -3686);
    layout.settle = 0;
    layout.sample = 5000;
    const std::vector<uint8_t> clamped = editor::perfMapFile(pts, layout);
    CHECK(clamped[10] == 1 && clamped[12] == 0x00 && clamped[13] == 0x04);  // settle 1, sample 1024

    const fs::path dir = g_outDir / "perfmap-play";
    fs::create_directories(dir);
    std::string err;
    CHECK(editor::writePerfMapFile(dir, img, &err) && fs::file_size(dir / "perfmap.pos") == img.size());
    editor::removePerfMapFile(dir);
    CHECK(!fs::exists(dir / "perfmap.pos"));
}

// The courtyard's live nav bake gives points on its floor, every region one at least.
static void testPerfMapCourtyard() {
    const fs::path courtyard = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    const splash::Scene scene = splash::loadScene(courtyard / "courtyard.scene");
    splash::ExportOptions dry;
    dry.dryRun = true;
    const splash::ExportResult r =
        splash::exportSplashpack(scene, courtyard, g_outDir / "perfmap-courtyard.splashpack", dry);
    CHECK(r.ok() && r.stats.navRegions > 0 && r.stats.playerHeightPsx > 0 && r.stats.gteScaling > 0);
    float step = 0;
    const std::vector<editor::PerfMapPoint> pts = editor::perfMapPoints(r.stats, 64, &step);
    std::vector<int> per(size_t(r.stats.navRegions), 0);
    for (const editor::PerfMapPoint& p : pts) per[size_t(p.region)]++;
    CHECK(pts.size() <= 64 || pts.size() == size_t(r.stats.navRegions));
    CHECK(std::all_of(per.begin(), per.end(), [](int n) { return n > 0; }));
    std::printf("perfmap: courtyard %d regions, %zu points at step %.2f m, player height %d\n", r.stats.navRegions,
                pts.size(), double(step), r.stats.playerHeightPsx);
}

// The engine Build > Performance Map boots: the -profiler build of the
// configured psxsplash's family.
static void testProfilerEngine() {
    CHECK(editor::profilerEngine(fs::path("/x/engine/psxsplash.ps-exe")) ==
          fs::path("/x/engine/psxsplash-profiler.ps-exe"));
    CHECK(editor::profilerEngine(fs::path("/x/engine/psxsplash-perf-rooms-nologo.ps-exe")) ==
          fs::path("/x/engine/psxsplash-profiler.ps-exe"));
    CHECK(editor::profilerEngine(fs::path("/x/engine/psxsplash-profiler.ps-exe")) ==
          fs::path("/x/engine/psxsplash-profiler.ps-exe"));
    CHECK(editor::profilerEngine(fs::path()).empty());
}

TEST(PerfMap, testPerfMapLines) { testPerfMapLines(); }
TEST(PerfMap, testPerfMapPoints) { testPerfMapPoints(); }
TEST(PerfMap, testPerfMapCourtyard) { testPerfMapCourtyard(); }
TEST(PerfMap, testProfilerEngine) { testProfilerEngine(); }
