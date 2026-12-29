#include "test_helpers.hh"

using namespace edtest;

// UI fonts stop at row 456: psxsplash's screen effects keep rows 456-463 of
// the x = 960 column for their dither masks. Two bitmap fonts of 8x69 cells
// (3 rows of 32 glyphs, 207 rows each): the first fills rows 0-206, the
// second fits only the second bin, where it would reach row 463 under the old
// end (464). It must be refused, and no font may reach row 456; two 8x66
// fonts (198 rows) both fit, the second ending at row 453.
void testScreenFxFontBin() {
    namespace fs = std::filesystem;
    using K = splash::ExportStats::VramKind;
    const fs::path root = g_outDir / "screenfxfonts";
    fs::remove_all(root);
    fs::create_directories(root);
    splash::Image img;
    img.width = 256, img.height = 207;
    img.pixels.assign(size_t(256) * 207, splash::Image::Px{1, 1, 1, 1});
    splash::savePng(img, root / "font.png");
    auto exportFonts = [&](int glyphH) {
        splash::Scene sc;
        for (const char* n : {"one", "two"}) {
            splash::UIFont f;
            f.name = n;
            f.bitmap = "font.png";
            f.glyphWidth = 8;
            f.glyphHeight = glyphH;
            sc.fonts.push_back(f);
        }
        splash::ExportOptions dry;
        dry.dryRun = true;
        return splash::exportSplashpack(sc, root, root / "fonts.splashpack", dry);
    };
    auto fontRects = [&](const splash::ExportResult& r) {
        std::vector<std::pair<int, int>> v;  // first row, one past the last
        for (const auto& m : r.stats.vramMap)
            if (m.kind == K::Font) v.push_back({m.y, m.y + m.h});
        return v;
    };
    const splash::ExportResult tall = exportFonts(69);
    const auto t = fontRects(tall);
    CHECK(std::all_of(t.begin(), t.end(), [](auto p) { return p.second <= 456; }));
    CHECK(std::any_of(tall.errors.begin(), tall.errors.end(), [](const std::string& e) {
        return e.find("font 'two' (207 rows) does not fit in the font column") != std::string::npos;
    }));
    const splash::ExportResult fits = exportFonts(66);
    const auto f = fontRects(fits);
    CHECK(fits.ok() && f.size() == 2 && f[0] == std::make_pair(0, 198) && f[1] == std::make_pair(256, 454));
}

void testTimelinePreview() {
    using splash::TrackType;
    auto keyed = [](TrackType type, const char* target,
                    std::initializer_list<std::pair<int, std::array<float, 3>>> keys) {
        splash::CutsceneTrack t;
        t.type = type;
        t.target = target;
        for (auto [f, v] : keys) {
            splash::Keyframe k;
            k.frame = f;
            k.value = v;
            t.keyframes.push_back(k);
        }
        return t;
    };
    auto nearV = [](splash::Vec3 a, splash::Vec3 b) {
        return std::fabs(a.x - b.x) < 1e-3f && std::fabs(a.y - b.y) < 1e-3f && std::fabs(a.z - b.z) < 1e-3f;
    };
    // Sampled as the console plays it: within one fixed-point step (GTE
    // scaling 100: 100 / 4096 world units; angles 180 / 1024 degrees).
    auto nearQ = [](splash::Vec3 a, splash::Vec3 b) {
        return std::fabs(a.x - b.x) < 0.025f && std::fabs(a.y - b.y) < 0.025f && std::fabs(a.z - b.z) < 0.025f;
    };
    auto sameRot = [](splash::Quat a, splash::Quat b) {
        return std::fabs(std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w) - 1) < 1e-4f;
    };
    // Euler round trip through Quaternion.eulerAngles.
    CHECK(nearV(splash::eulerAngles(editor::quatEuler({10, 20, 30})), {10, 20, 30}));

    splash::Scene sc = sample();  // A at x 1, B at x 2 with B1 at local x 3, C at x 4
    sc.objects[1].transform.rotation = editor::quatEuler({0, 30, 0});
    sc.objects[1].transform.scale = {2, 2, 2};
    sc.objects[2].mesh = splash::MeshComponent{};
    splash::Cutscene cs;
    cs.name = "intro";
    cs.tracks.push_back(keyed(TrackType::ObjectPosition, "A", {{0, {0, 0, 0}}, {10, {10, 0, 0}}}));
    cs.tracks.push_back(keyed(TrackType::ObjectPosition, "B1", {{0, {1, 2, 3}}}));
    cs.tracks.push_back(keyed(TrackType::ObjectRotation, "B1", {{0, {0, 0, 0}}, {10, {0, 90, 0}}}));
    cs.tracks.push_back(keyed(TrackType::ObjectActive, "C", {{0, {1, 0, 0}}, {5, {0, 0, 0}}}));
    cs.tracks.push_back(keyed(TrackType::CameraPosition, "", {{0, {0, 3, -10}}, {10, {10, 3, -10}}}));
    cs.tracks.push_back(keyed(TrackType::CameraRotation, "", {{0, {10, 0, 0}}}));
    cs.tracks.push_back(keyed(TrackType::ObjectPosition, "B", {}));  // keyless: B is left alone
    sc.cutscenes.push_back(cs);
    editor::Document d;
    d.reset(sc);
    const std::filesystem::path dir = g_outDir / "timeline_preview";
    std::filesystem::create_directories(dir);
    auto bytes = [](const std::filesystem::path& f) { return fileBytes(f); };
    splash::saveScene(d.scene(), dir / "before.scene");
    const unsigned rev = d.revision();
    const size_t hist = d.historySize();
    const editor::SeqRef ref{editor::SeqKind::Cutscene, 0};

    editor::Preview p = editor::samplePreview(d, ref, 5);
    CHECK(p.objects.size() == 3 && !p.objects.count("B"));
    CHECK(p.objects["A"].position && nearQ(*p.objects["A"].position, {5, 0, 0}) && !p.objects["A"].rotation);
    CHECK(p.objects["B1"].rotation && nearQ(*p.objects["B1"].rotation, {0, 45, 0}));
    CHECK(p.objects["C"].active == false && editor::samplePreview(d, ref, 4).objects["C"].active == true);
    CHECK(p.cameraPosition && nearQ(*p.cameraPosition, {5, 3, -10}) && p.cameraRotation &&
          nearQ(*p.cameraRotation, {10, 0, 0}));
    CHECK(editor::samplePreview(d, ref, 5) == p && !(editor::samplePreview(d, ref, 6) == p));
    CHECK(editor::samplePreview(d, {editor::SeqKind::Cutscene, 3}, 5).empty());
    CHECK(editor::samplePreview(d, {editor::SeqKind::Animation, 0}, 5).empty());

    // Applied to a copy: world poses as sampled, a nested target included.
    splash::Scene posed = d.scene();
    editor::applyPreview(posed, p);
    std::vector<splash::FlatObject> f = splash::flatten(posed);  // A, B, B1, C
    CHECK(f.size() == 4 && nearQ(f[0].worldPosition, {5, 0, 0}));
    CHECK(nearV(f[1].worldPosition, {2, 0, 0}) && sameRot(f[1].worldRotation, editor::quatEuler({0, 30, 0})));
    CHECK(nearQ(f[2].worldPosition, {1, 2, 3}) && sameRot(f[2].worldRotation, editor::quatEuler({0, 45, 0})));
    CHECK(!posed.objects[2].mesh && d.scene().objects[2].mesh);

    // The document is untouched: values, revision, history, dirty flag and the saved bytes.
    CHECK(d.object({0})->transform.position.x == 1 && d.object({1, 0})->transform.position.x == 3);
    CHECK(d.revision() == rev && d.historySize() == hist && !d.dirty() && !d.canUndo());
    splash::saveScene(d.scene(), dir / "after.scene");
    CHECK(bytes(dir / "before.scene") == bytes(dir / "after.scene") && !bytes(dir / "after.scene").empty());
}

// A track that leaves axes alone, or whose keys are offsets from the start (#375).
void testTrackAxes() {
    using splash::TrackType;
    auto keyed = [](TrackType type, const char* target,
                    std::initializer_list<std::pair<int, std::array<float, 3>>> keys) {
        splash::CutsceneTrack t;
        t.type = type;
        t.target = target;
        for (auto [f, v] : keys) {
            splash::Keyframe k;
            k.frame = f;
            k.value = v;
            t.keyframes.push_back(k);
        }
        return t;
    };
    splash::Scene sc = sample();  // A at x 1
    sc.objects[0].transform.position = {1, 2, 3};
    sc.objects[0].transform.rotation = editor::quatEuler({0, 30, 0});
    splash::Cutscene cs;
    cs.name = "intro";
    cs.tracks.push_back(keyed(TrackType::ObjectPosition, "A", {{0, {1, 2, 3}}, {10, {5, 4, 3}}}));
    cs.tracks.push_back(keyed(TrackType::ObjectRotation, "A", {{0, {0, 30, 0}}, {10, {0, 300, 0}}}));
    cs.tracks.push_back(keyed(TrackType::ObjectActive, "A", {{0, {1, 0, 0}}}));
    sc.cutscenes.push_back(cs);
    editor::Document d;
    d.reset(sc);
    const editor::SeqRef ref{editor::SeqKind::Cutscene, 0};
    auto tracks = [&]() -> const std::vector<splash::CutsceneTrack>& { return *editor::seqTracks(d, ref); };
    auto at = [&](int t, float f) { return editor::sampleAt(d, ref, t, f); };
    auto close = [](const editor::KeyValue& a, float x, float y, float z) {
        return std::fabs(a[0] - x) < 0.2f && std::fabs(a[1] - y) < 0.2f && std::fabs(a[2] - z) < 0.2f;
    };

    // Only Y: x and z stay the object's.
    CHECK(editor::setTrackAxes(d, ref, 0, 5, false) && close(at(0, 10), 1, 4, 3));
    CHECK(editor::trackLabel(tracks()[0]) == "A: Position (Y)");
    CHECK(!editor::setTrackAxes(d, ref, 0, 7, false));  // one axis has to stay
    CHECK(!editor::setTrackAxes(d, ref, 0, 5, false) && !editor::setTrackAxes(d, ref, 2, 1, false));

    // Offsets: the keys are converted, the motion is the same, and follows the object.
    CHECK(editor::setTrackAxes(d, ref, 0, 0, true) && close(at(0, 0), 1, 2, 3) && close(at(0, 10), 5, 4, 3) &&
          close(at(0, 5), 3, 3, 3));
    CHECK(near3(tracks()[0].keyframes[1].value, 4, 2, 0));
    CHECK(editor::setTrackAxes(d, ref, 1, 0, true) && close(at(1, 0), 0, 30, 0) && close(at(1, 10), 0, 300, 0));
    CHECK(near3(tracks()[1].keyframes[0].value, 0, 0, 0));
    // A new key on the curve is an offset too.
    CHECK(editor::addKey(d, ref, 0, 5) && near3(tracks()[0].keyframes[1].value, 2, 1, 0));
    d.undo();
    CHECK(editor::setTrackAxes(d, ref, 0, 0, false) && near3(tracks()[0].keyframes[1].value, 5, 4, 3));

    // Object rotation is worked out for the engine: the scene's angles on the
    // axes left alone, and a key at frame 0 to blend from.
    splash::CutsceneTrack r = keyed(TrackType::ObjectRotation, "A", {{10, {5, 90, 7}}});
    r.keepAxes = 5;
    r.relative = true;
    const splash::CutsceneTrack b = splash::bakeRotationAxes(r, {1, 30, 2});
    CHECK(b.keyframes.size() == 2 && b.keyframes[0].frame == 0 && near3(b.keyframes[0].value, 1, 30, 2));
    CHECK(near3(b.keyframes[1].value, 1, 120, 2) && !b.keepAxes && !b.relative);
}

TEST(Timeline, testTrackAxes) { testTrackAxes(); }
TEST(Timeline, testScreenFxFontBin) { testScreenFxFontBin(); }
TEST(Timeline, testTimelinePreview) { testTimelinePreview(); }
