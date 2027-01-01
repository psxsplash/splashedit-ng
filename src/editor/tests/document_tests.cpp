#include "test_helpers.hh"

using namespace edtest;

namespace {

void testApplyUndoRedo() {
    editor::Document d;
    d.reset(sample());
    CHECK(!d.dirty());
    CHECK(!d.canUndo() && !d.canRedo());
    unsigned rev = d.revision();
    setX(d, {0}, 10, "");
    CHECK(d.object({0})->transform.position.x == 10);
    CHECK(d.revision() != rev);
    CHECK(d.dirty());
    CHECK(d.canUndo());
    // The edit leaves children alone.
    setX(d, {1}, 20, "");
    CHECK(d.object({1, 0}) && d.object({1, 0})->name == "B1");
    rev = d.revision();
    CHECK(d.undo());
    CHECK(d.revision() != rev);
    CHECK(d.object({1})->transform.position.x == 2);
    CHECK(d.object({1, 0}) && d.object({1, 0})->name == "B1");
    CHECK(d.undo());
    CHECK(d.object({0})->transform.position.x == 1);
    CHECK(!d.dirty());
    CHECK(!d.undo());
    CHECK(d.redo());
    CHECK(d.object({0})->transform.position.x == 10);
    CHECK(d.dirty());
    // A new edit drops what could be redone.
    setX(d, {2}, 40, "");
    CHECK(!d.canRedo());
    CHECK(d.historySize() == 2);
}

void testMerge() {
    editor::Document d;
    d.reset(sample());
    // A drag: many updates with one key, one undo step.
    for (int i = 1; i <= 5; ++i) setX(d, {0}, 1.0f + static_cast<float>(i), "drag");
    CHECK(d.historySize() == 1);
    CHECK(d.object({0})->transform.position.x == 6);
    d.endMerge();
    // A second drag on the same field is its own step.
    for (int i = 1; i <= 3; ++i) setX(d, {0}, 6.0f + static_cast<float>(i), "drag");
    CHECK(d.historySize() == 2);
    CHECK(d.undo());
    CHECK(d.object({0})->transform.position.x == 6);
    CHECK(d.undo());
    CHECK(d.object({0})->transform.position.x == 1);
    CHECK(!d.dirty());
    CHECK(d.redo() && d.redo());
    CHECK(d.object({0})->transform.position.x == 9);

    // Different object or different key: no merge, even while a merge is open.
    editor::Document e;
    e.reset(sample());
    setX(e, {0}, 5, "drag");
    setX(e, {2}, 5, "drag");
    CHECK(e.historySize() == 2);
    setX(e, {2}, 6, "other");
    CHECK(e.historySize() == 3);
    // An edit without a key never merges.
    setX(e, {2}, 7, "");
    setX(e, {2}, 8, "");
    CHECK(e.historySize() == 5);
    // Undo closes the merge: the next keyed edit is a new step.
    setX(e, {1}, 1, "k");
    CHECK(e.undo());
    setX(e, {1}, 2, "k");
    setX(e, {1}, 3, "k");
    CHECK(e.historySize() == 6);
    CHECK(e.undo());
    CHECK(e.object({1})->transform.position.x == 2);
}

// Scene settings edit through the same history as objects.
void testSettings() {
    editor::Document d;
    d.reset(sample());
    unsigned rev = d.revision();
    for (int v : {300, 400, 500}) d.editSettings([&](splash::SceneSettings& s) { s.orderingTableSize = v; }, "ot");
    CHECK(d.historySize() == 1);
    CHECK(d.revision() > rev);
    CHECK(d.dirty());
    d.endMerge();
    d.editSettings([](splash::SceneSettings& s) { s.orderingTableSize = 0; });
    CHECK(d.scene().settings.orderingTableSize == 0);
    CHECK(d.undo());
    CHECK(d.scene().settings.orderingTableSize == 500);
    CHECK(d.undo());
    CHECK(d.scene().settings.orderingTableSize == 0);
    CHECK(!d.dirty());
    CHECK(d.redo());
    CHECK(d.scene().settings.orderingTableSize == 500);
}

// The scene inspector's Rendering section: fog, GTE scaling and scene type
// edit as one step each (a drag merges), survive save and load, and undo.
void testSceneRendering() {
    std::error_code ec;
    std::filesystem::path dir = g_outDir;
    std::filesystem::create_directories(dir, ec);
    editor::Document d;
    d.reset(sample(), dir, "rendering");
    d.editSettings([](splash::SceneSettings& s) { s.fog.enabled = true; });
    for (int v : {3, 6, 7}) d.editSettings([&](splash::SceneSettings& s) { s.fog.density = v; }, "fogdensity");
    d.endMerge();
    d.editSettings([](splash::SceneSettings& s) { s.fog.color = {0.25f, 0.5f, 1.f}; }, "fogcol");
    d.endMerge();
    d.editSettings([](splash::SceneSettings& s) { s.gteScaling = 50.f; }, "gte");
    d.endMerge();
    d.editSettings([](splash::SceneSettings& s) { s.sceneType = splash::SceneType::Interior; });
    CHECK(d.historySize() == 5);
    CHECK(!d.save());

    editor::Document r;
    CHECK(!r.load(dir, "rendering.scene"));
    const splash::SceneSettings& rs = r.scene().settings;
    CHECK(rs.fog.enabled && rs.fog.density == 7);
    CHECK(rs.fog.color[0] == 0.25f && rs.fog.color[1] == 0.5f && rs.fog.color[2] == 1.f);
    CHECK(rs.gteScaling == 50.f);
    CHECK(rs.sceneType == splash::SceneType::Interior);

    const splash::SceneSettings& ds = d.scene().settings;
    CHECK(d.undo() && ds.sceneType == splash::SceneType::Exterior && ds.gteScaling == 50.f);
    CHECK(d.undo() && ds.gteScaling == 100.f);
    CHECK(d.undo() && ds.fog.color[0] == 0.5f && ds.fog.density == 7);
    CHECK(d.undo() && ds.fog.density == 5 && ds.fog.enabled);  // the whole drag is one step
    CHECK(d.undo() && !ds.fog.enabled);
}

// The edge fade switch: on for a new scene and for a scene saved before it
// existed (no key), saved only when off, one undo step, and written to the
// splashpack header byte after the fog density (psxsplash renderFlags bit 0).
// Its fade pass needs the same bump room as fog's.
void testSceneEdgeFade() {
    namespace fs = std::filesystem;
    CHECK(splash::SceneSettings{}.edgeFade);
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    {
        std::ifstream in(project / "courtyard.scene", std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(text.find("edgeFade") == std::string::npos);
    }
    CHECK(splash::loadScene(project / "courtyard.scene").settings.edgeFade);

    const fs::path dir = g_outDir / "edgefade";
    fs::remove_all(dir);
    fs::create_directories(dir);
    auto slurp = [](const fs::path& f) { return fileBytes(f); };
    editor::Document d;
    d.reset(sample(), dir, "edge");
    CHECK(!d.save());
    CHECK(slurp(dir / "edge.scene").find("edgeFade") == std::string::npos);
    d.editSettings([](splash::SceneSettings& s) { s.edgeFade = !s.edgeFade; });
    CHECK(!d.scene().settings.edgeFade && d.historySize() == 1);
    CHECK(!d.save());
    CHECK(slurp(dir / "edge.scene").find("\"edgeFade\": false") != std::string::npos);
    editor::Document r;
    CHECK(!r.load(dir, "edge.scene"));
    CHECK(!r.scene().settings.edgeFade);
    CHECK(d.undo() && d.scene().settings.edgeFade);

    // An explicit true reads as on and is not kept as an unknown key.
    splash::Scene s = splash::loadScene(project / "courtyard.scene");
    s.settings.edgeFade = false;
    splash::saveScene(s, dir / "off.scene");
    {
        std::string text = slurp(dir / "off.scene");
        const size_t at = text.find("\"edgeFade\": false");
        CHECK(at != std::string::npos);
        if (at != std::string::npos) text.replace(at, std::strlen("\"edgeFade\": false"), "\"edgeFade\": true");
        std::ofstream(dir / "on.scene", std::ios::binary) << text;
    }
    splash::Scene on = splash::loadScene(dir / "on.scene");
    CHECK(on.settings.edgeFade && on.settings.extra.empty());
    splash::saveScene(on, dir / "on2.scene");
    CHECK(slurp(dir / "on2.scene").find("edgeFade") == std::string::npos);

    // The pack: header byte 77, the fog density at 76 before it.
    auto pack = [&](bool edge, bool fog, splash::ExportResult& res) {
        splash::Scene sc = splash::loadScene(project / "courtyard.scene");
        sc.settings.edgeFade = edge;
        sc.settings.fog.enabled = fog;
        sc.settings.fog.density = 7;
        res = splash::exportSplashpack(sc, project, dir / "scene.splashpack");
        return slurp(dir / "scene.splashpack");
    };
    splash::ExportResult a, b, c, e;
    const std::string onPack = pack(true, false, a), offPack = pack(false, false, b);
    CHECK(a.ok() && b.ok() && onPack.size() > 78 && offPack.size() > 78);
    if (onPack.size() > 78 && offPack.size() > 78) {
        CHECK(uint8_t(onPack[76]) == 7 && uint8_t(offPack[76]) == 7);
        CHECK(uint8_t(onPack[77]) == splash::kRenderFlagEdgeFade && uint8_t(offPack[77]) == 0);
    }
    CHECK(a.stats.bumpAllocatorNeed > b.stats.bumpAllocatorNeed);
    pack(true, true, c);
    pack(false, true, e);
    CHECK(c.ok() && e.ok() && c.stats.bumpAllocatorNeed == e.stats.bumpAllocatorNeed);
    CHECK(c.stats.bumpAllocatorNeed == a.stats.bumpAllocatorNeed);
}

// The starting field of view (settings.projectionH): 120 is neither saved nor
// exported, another H goes to the header's u16 at byte 42 and nothing else in
// the pack moves, and the export refuses what psxsplash does not take.
void testSceneFieldOfView() {
    namespace fs = std::filesystem;
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    const fs::path dir = g_outDir / "fov";
    fs::remove_all(dir);
    fs::create_directories(dir);
    splash::Scene s = splash::loadScene(project / "courtyard.scene");
    CHECK(s.settings.projectionH == 120);
    splash::saveScene(s, dir / "plain.scene");
    CHECK(fileBytes(dir / "plain.scene").find("projectionH") == std::string::npos);
    auto pack = [&](int h, splash::ExportResult& res) {
        splash::Scene sc = s;
        sc.settings.projectionH = h;
        res = splash::exportSplashpack(sc, project, dir / "scene.splashpack");
        return fileBytes(dir / "scene.splashpack");
    };
    auto at42 = [](const std::string& p) { return int(uint8_t(p[42])) | int(uint8_t(p[43])) << 8; };
    splash::ExportResult a, b, c;
    const std::string plain = pack(120, a);
    std::string wide = pack(300, b);
    CHECK(a.ok() && b.ok() && plain.size() > 44 && wide.size() == plain.size());
    if (plain.size() > 44 && wide.size() == plain.size()) {
        CHECK(at42(plain) == 0 && at42(wide) == 300);
        wide[42] = wide[43] = 0;
        CHECK(wide == plain);
    }
    for (int bad : {0, -3, 1025}) {
        pack(bad, c);
        CHECK(!c.ok());
    }
    s.settings.projectionH = 300;
    splash::saveScene(s, dir / "wide.scene");
    CHECK(fileBytes(dir / "wide.scene").find("\"projectionH\": 300") != std::string::npos);
    const splash::Scene back = splash::loadScene(dir / "wide.scene");
    CHECK(back.settings.projectionH == 300 && back.settings.extra.empty());
}

// Reverb: the scene, room, trigger and clip fields are saved only when not the
// default and by name; the export puts them in the pad fields psxsplash reads
// (header renderFlags bits 1-4 and 7, RoomData and trigger box pad, .spu clip
// pad bit 0) and reserves the largest work area any of them uses: ExportStats,
// the clip pad's bits 4-7, the SPU meter and a warning when it does not fit.
void testReverb() {
    namespace fs = std::filesystem;
    CHECK(splash::SceneSettings{}.reverb == 0 && !splash::SceneSettings{}.cdReverb);
    CHECK(splash::AudioComponent{}.reverbSend && splash::RoomComponent{}.reverb == 0 &&
          splash::TriggerComponent{}.reverb == 0);
    CHECK(splash::reverbFromKey("hall") == 5 && splash::reverbFromKey("delay") == 9 &&
          splash::reverbFromKey("x") == -1);
    CHECK(splash::reverbWorkAreaBytes(5) == 0xADE0 && splash::reverbWorkAreaBytes(8) == 0x18040 &&
          splash::reverbWorkAreaBytes(0) == 0 && splash::reverbWorkAreaBytes(10) == 0);
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    const fs::path dir = g_outDir / "reverb";
    fs::remove_all(dir);
    fs::create_directories(dir / "audio");
    fs::copy_file(fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "audio" / "noise22.wav", dir / "audio" / "noise.wav");
    for (const char* sub : {"meshes", "textures", "scripts"})
        fs::copy(project / sub, dir / sub, fs::copy_options::recursive);
    auto slurp = [](const fs::path& f) { return fileBytes(f); };
    auto object = [](const char* name, splash::Vec3 pos) {
        splash::Object o;
        o.name = name;
        o.transform.position = pos;
        return o;
    };

    splash::Scene sc = splash::loadScene(project / "courtyard.scene");
    splash::saveScene(sc, dir / "plain.scene");
    for (const char* key : {"reverb", "cdReverb", "reverbSend"})
        CHECK(slurp(dir / "plain.scene").find(key) == std::string::npos);

    sc.settings.reverb = 2;  // Studio small
    sc.settings.cdReverb = true;
    splash::Object west = object("West", {-3.6f, 2, 0.5f}), east = object("East", {3.6f, 2, 0.5f});
    west.room = splash::RoomComponent{{7, 4.4f, 12}, {}, 0, {}};
    east.room = splash::RoomComponent{{7, 4.4f, 12}, {}, 5, {}};  // Hall
    splash::Object door = object("Door", {0, 1.5f, -1.5f});
    door.transform.rotation = {0, 0.70710678f, 0, 0.70710678f};
    splash::PortalComponent pc;
    pc.roomA = "West";
    pc.roomB = "East";
    pc.width = 2;
    pc.height = 3;
    door.portal = pc;
    splash::Object zone = object("Zone", {2, 1, 3});
    zone.trigger = splash::TriggerComponent{splash::TriggerShape::Box, {2, 2, 2}, "", 3, {}};  // Studio medium
    splash::Object wet = object("Wet", {}), dry = object("Dry", {});
    wet.audio = splash::AudioComponent{};
    wet.audio->clip = "audio/noise.wav";
    wet.audio->clipName = "wet";
    dry.audio = wet.audio;
    dry.audio->clipName = "dry";
    dry.audio->reverbSend = false;
    for (splash::Object* o : {&west, &east, &door, &zone, &wet, &dry}) sc.objects.push_back(*o);
    splash::saveScene(sc, dir / "wet.scene");
    const std::string text = slurp(dir / "wet.scene");
    CHECK(text.find("\"reverb\": \"studioSmall\"") != std::string::npos);
    CHECK(text.find("\"reverb\": \"hall\"") != std::string::npos);
    CHECK(text.find("\"reverb\": \"studioMedium\"") != std::string::npos);
    CHECK(text.find("\"cdReverb\": true") != std::string::npos);
    CHECK(text.find("\"reverbSend\": false") != std::string::npos);
    const splash::Scene back = splash::loadScene(dir / "wet.scene");
    CHECK(back.settings.reverb == 2 && back.settings.cdReverb && back.settings.extra.empty());
    int rooms = 0, zones = 0, sends = 0, drys = 0;
    for (const splash::Object& o : back.objects) {
        if (o.room && o.name == "East") rooms += o.room->reverb == 5;
        if (o.room && o.name == "West") rooms += o.room->reverb == 0;
        if (o.trigger) zones += o.trigger->reverb == 3;
        if (o.audio) (o.audio->reverbSend ? sends : drys)++;
    }
    CHECK(rooms == 2 && zones == 1 && sends == 1 && drys == 1);
    {
        std::string bad = text;
        const size_t at = bad.find("\"hall\"");
        CHECK(at != std::string::npos);
        if (at != std::string::npos) bad.replace(at, 6, "\"cave\"");
        std::ofstream(dir / "bad.scene", std::ios::binary) << bad;
        bool threw = false;
        try {
            splash::loadScene(dir / "bad.scene");
        } catch (const std::exception& e) {
            threw = std::string(e.what()).find("unknown reverb 'cave'") != std::string::npos;
        }
        CHECK(threw);
    }

    splash::ExportResult r = splash::exportSplashpack(sc, dir, dir / "wet.splashpack");
    CHECK(r.ok());
    // Hall (room) is the largest work area of Studio small, Hall and Studio medium.
    CHECK(r.stats.reverbPreset == 5 && r.stats.reverbBytes == 0xADE0);
    CHECK(splash::spuBudget(r.stats).used == r.stats.spuEnd + 0xADE0);
    CHECK(!splash::reverbOverflowsSpu(r.stats));
    const std::string pk = slurp(dir / "wet.splashpack");
    CHECK(pk.size() > 160 && uint8_t(pk[77]) == (splash::kRenderFlagEdgeFade | 2 << 1 | 0x80));
    // The trigger box: its world box in 20.12 (Y flipped), no Lua (-1), Studio medium.
    {
        const int32_t box[6] = {41, -82, 82, 123, 0, 164};
        std::string want(reinterpret_cast<const char*>(box), sizeof box);
        want += std::string("\xff\xff\x03\x00", 4);
        CHECK(pk.find(want) != std::string::npos);
    }
    // The rooms: West inherits (0), East is Hall, the catch-all 0.
    {
        CHECK(r.stats.rooms.size() == 2);
        splash::RoomSet rs;
        rs.rooms.resize(3);
        rs.rooms[1].reverb = 5;
        rs.rooms[0].start = splash::RoomStart::Hidden;
        rs.rooms[1].start = splash::RoomStart::Always;
        splash::BinWriter w;
        splash::writeRooms(w, rs, 100.f);
        const std::vector<uint8_t>& b = w.data();
        CHECK(b.size() >= 3 * 36 && b[34] == 0 && b[36 + 34] == 5 && b[72 + 34] == 0);
        CHECK(b[35] == 1 && b[36 + 35] == 2 && b[72 + 35] == 0);
    }
    // .spu: per clip pad, bit 0 the send, bits 4-7 the reserved preset.
    {
        const std::string spu = slurp(dir / "wet.spu");
        CHECK(spu.size() > 12 && spu[0] == 'S' && spu[1] == 'A' && uint8_t(spu[2]) == 2);
        size_t o = 4;
        std::vector<uint8_t> pads;
        for (int i = 0; i < 2 && o + 8 <= spu.size(); i++) {
            uint32_t n;
            std::memcpy(&n, spu.data() + o, 4);
            pads.push_back(uint8_t(spu[o + 7]));
            o = (o + 8 + n + 3) & ~size_t(3);
        }
        CHECK(pads == std::vector<uint8_t>({0x51, 0x50}));
    }

    // No reverb anywhere: no reservation, pad bytes as before.
    splash::Scene dryScene = sc;
    dryScene.settings.reverb = 0;
    for (splash::Object& o : dryScene.objects) {
        if (o.room) o.room->reverb = 0;
        if (o.trigger) o.trigger->reverb = 0;
    }
    splash::ExportResult d = splash::exportSplashpack(dryScene, dir, dir / "dry.splashpack");
    CHECK(d.ok() && d.stats.reverbPreset == 0 && d.stats.reverbBytes == 0 &&
          splash::spuBudget(d.stats).used == d.stats.spuEnd);
    {
        const std::string spu = slurp(dir / "dry.spu"), pk2 = slurp(dir / "dry.splashpack");
        CHECK(spu.size() > 12 && uint8_t(spu[11]) == 0x01);
        CHECK(pk2.size() > 160 && uint8_t(pk2[77]) == (splash::kRenderFlagEdgeFade | 0x80));
    }

    // Clips plus work area past 512 KB: the meter shows the sum, Problems names
    // the preset to shrink and the largest that fits.
    splash::ExportStats big;
    big.spuEnd = 0x80000 - 0x10000;
    big.reverbPreset = 8;
    big.reverbBytes = 0x18040;
    CHECK(splash::reverbOverflowsSpu(big) && splash::spuBudget(big).used == big.spuEnd + 0x18040);
    const std::string warn = splash::reverbSpuWarning(big);
    CHECK(warn.find("Chaos echo reverb needs 96 KB") != std::string::npos);
    CHECK(warn.find("Shrink the Chaos echo reverb to Space echo or smaller") != std::string::npos);
    sc.settings.reverb = 8;
    splash::ExportResult w2 = splash::exportSplashpack(sc, dir, dir / "big.splashpack");
    CHECK(w2.ok() && w2.stats.reverbPreset == 8 && !splash::reverbOverflowsSpu(w2.stats));
    bool warned = false;
    for (const std::string& s2 : w2.warnings) warned |= s2.find("reverb") != std::string::npos;
    CHECK(!warned);
}

// The Memory card section's helpers: the filename preview, each problem's
// fix, and the icon decoded through the export's shared palette.
void testMemCard() {
    splash::MemCardSettings mc;
    CHECK(editor::memCardFilename(mc, "SAVE1") == "BASLUS-00000SAVE1");
    CHECK(editor::memCardKeyRoom(mc) == 8);
    CHECK(editor::memCardFilename(mc, "CHECKPOINT_42") == "BASLUS-00000CHECKPOI");
    CHECK(editor::memCardFilename(mc, "CHECKPOINT_42").size() == splash::kMemCardFilenameMax);
    mc.product = "LONGPRODUCTCODE12345";
    CHECK(editor::memCardKeyRoom(mc) == 0);
    CHECK(editor::memCardFilename(mc, "SAVE1") == "BALONGPRODUCTCODE123");

    // Off: no problems at all, whatever the values.
    mc = {};
    mc.region = "X";
    CHECK(editor::memCardProblems(mc).empty());

    auto only = [](const splash::MemCardSettings& m) {
        std::vector<editor::MemCardProblem> ps = editor::memCardProblems(m);
        return ps.size() == 1 ? ps[0] : editor::MemCardProblem{true, "?", "?", editor::MemCardFix::None, nullptr};
    };
    auto fixes = [&](splash::MemCardSettings m, editor::MemCardFix fix, bool error) {
        editor::MemCardProblem p = only(m);
        bool ok = p.fix == fix && p.error == error && p.fixLabel && !p.title.empty() && !p.body.empty();
        ok = ok && editor::applyMemCardFix(m, p.fix, "my_level-1") && editor::memCardProblems(m).empty();
        if (!ok) std::fprintf(stderr, "memcard: %s | %s\n", p.title.c_str(), p.body.c_str());
        return ok;
    };
    splash::MemCardSettings on;
    on.enabled = true;
    on.icons = {"textures/icon.png"};
    CHECK(editor::memCardProblems(on).empty());
    splash::MemCardSettings m = on;
    m.region = "B";
    CHECK(fixes(m, editor::MemCardFix::RegionBA, true));
    m = on, m.region = "BX";
    CHECK(fixes(m, editor::MemCardFix::RegionBA, false));
    m = on, m.product = "";
    CHECK(fixes(m, editor::MemCardFix::ProductDefault, true));
    m = on, m.product = "SLUS-0000012";
    CHECK(fixes(m, editor::MemCardFix::ProductCut, true));
    m = on, m.product =
                "SLUS\x01"
                "000";
    CHECK(fixes(m, editor::MemCardFix::ProductAscii, true));
    m = on, m.title = std::string(40, 'A');
    CHECK(fixes(m, editor::MemCardFix::TitleCut, true));
    m = on, m.title = "CAF\xc3\xa9";
    CHECK(fixes(m, editor::MemCardFix::TitleAscii, true));
    m = on, m.title = "";
    CHECK(fixes(m, editor::MemCardFix::TitleScene, false));
    applyMemCardFix(m, editor::MemCardFix::TitleScene, "my_level-1");
    CHECK(m.title == "my level1");
    m = on, m.title = "Bob's save - 1";
    CHECK(fixes(m, editor::MemCardFix::TitleDropMarks, false));
    m = on, m.icons = {"a.png", "b.png", "c.png", "d.png"};
    CHECK(fixes(m, editor::MemCardFix::IconsFirst3, true));
    m = on, m.icons.clear();
    CHECK(only(m).fix == editor::MemCardFix::AddIcon && !only(m).error);
    CHECK(!editor::applyMemCardFix(m, editor::MemCardFix::AddIcon, "x"));
    CHECK(editor::memCardTitleFrom("") == "SAVE");
    CHECK(editor::memCardTitleFrom(std::string(50, 'z')).size() == splash::kMemCardTitleMax);

    // Icons: a 16x16 frame with a transparent corner and 20 colours, a
    // 16x16 one-colour frame, a 8x8 frame and a missing one.
    std::error_code ec;
    const std::filesystem::path root = g_outDir / "memcard";
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root / "textures", ec);
    auto image = [](int w, int h, auto px) { return imageTopFirst(w, h, px); };
    splash::savePng(image(16, 16,
                          [](int x, int y) {
                              if (x == 0 && y == 0) return splash::Image::Px{0, 0, 0, 0};
                              return splash::Image::Px{float(x % 20) / 19.f, float(y) / 15.f, 0.5f, 1};
                          }),
                    root / "textures/a.png");
    splash::savePng(image(16, 16, [](int, int) { return splash::Image::Px{1, 0, 0, 1}; }), root / "textures/b.png");
    splash::savePng(image(8, 8, [](int, int) { return splash::Image::Px{0, 1, 0, 1}; }), root / "textures/small.png");
    editor::MemCardIcon ic =
        editor::memCardIcon({"textures/a.png", "textures/b.png", "textures/small.png", "textures/none.png"}, root);
    CHECK(ic.frames.size() == 3);  // the export reads 3 at most
    CHECK(ic.frames.size() == 3 && ic.frames[0].error.empty() && ic.frames[0].rgba.size() == 256);
    CHECK(ic.frames.size() == 3 && ic.frames[1].error.empty() && ic.frames[1].rgba.size() == 256);
    CHECK(ic.frames.size() == 3 && ic.frames[2].error == "8x8, not 16x16" && ic.frames[2].rgba.empty() &&
          ic.frames[2].width == 8);
    CHECK(ic.paletteColors == 15);
    CHECK(ic.colors > 16);
    if (ic.frames.size() == 3 && ic.frames[0].rgba.size() == 256 && ic.frames[1].rgba.size() == 256) {
        CHECK(ic.frames[0].rgba[0] == 0);  // the transparent top-left texel
        CHECK((ic.frames[0].rgba[1] >> 24) == 0xff);
        CHECK(ic.frames[1].rgba[0] == 0xff0000ffu);  // pure red, top row
        std::unordered_set<uint32_t> shown;
        for (const auto& f : ic.frames)
            for (uint32_t c : f.rgba)
                if (c) shown.insert(c);
        CHECK(shown.size() <= 15);  // one palette, entry 0 transparent
    }
    ic = editor::memCardIcon({"textures/none.png"}, root);
    CHECK(ic.frames.size() == 1 && ic.frames[0].error == "not found" && ic.colors == 0);

    // One edit, one undo step.
    editor::Document d;
    d.reset(sample());
    d.editSettings([](splash::SceneSettings& s) { s.memCard.enabled = true; });
    d.editSettings([](splash::SceneSettings& s) { s.memCard.title = "MY GAME"; });
    CHECK(d.historySize() == 2);
    CHECK(d.undo() && d.scene().settings.memCard.title == "PSXSPLASH SAVE" && d.scene().settings.memCard.enabled);
}

void testRenderPeak() {
    editor::RenderPeak p;
    CHECK(editor::parseRenderPeak("psxsplash: render peak depth 258 of 988, bump 11808 of 51656", &p));
    CHECK(p.depth == 258 && p.orderingTable == 988 && p.bump == 11808 && p.bumpSize == 51656);
    CHECK(editor::parseRenderPeak("[tty] psxsplash: render peak depth 3 of 256, bump 0 of 4000", &p) &&
          p.bumpSize == 4000);
    CHECK(!editor::parseRenderPeak("psxsplash: render peak depth", &p));
    CHECK(!editor::parseRenderPeak("Loading scene 0", &p));
}

void testRenderLost() {
    editor::RenderLost l;
    CHECK(editor::parseRenderLost("psxsplash: render lost ot 5340 skinnear 2 leaf 5940 clamp 7080 of 34560 tris", &l));
    CHECK(l.ot == 5340 && l.skinNear == 2 && l.leaf == 5940 && l.clamp == 7080 && l.tris == 34560 && l.any());
    CHECK(editor::parseRenderLost("[tty] psxsplash: render lost ot 0 skinnear 0 leaf 0 clamp 1 of 9 tris", &l) &&
          l.clamp == 1);
    CHECK(l.full == 0);
    // psxsplash#156's line: the fields after `tris`, with `full` last.
    CHECK(
        editor::parseRenderLost("psxsplash: render lost ot 0 skinnear 0 leaf 0 clamp 0 of 9000 tris clip 0 split 0 eq "
                                "4294967295 0 refused 0 full 37",
                                &l));
    CHECK(l.full == 37 && l.tris == 9000 && l.ot == 0 && l.any());
    CHECK(editor::describeRenderLost(l) == "37 triangles dropped, primitive buffer full");
    CHECK(!editor::parseRenderLost("psxsplash: render lost ot 1 skinnear 0 leaf 0 clamp 0 of 9 tris full x", &l));
    CHECK(!editor::parseRenderLost("psxsplash: render lost ot 1 skinnear", &l));
    CHECK(!editor::parseRenderLost("psxsplash: render peak depth 258 of 988, bump 11808 of 51656", &l));
    // A peak line is not a lost one, nor the other way round.
    editor::RenderPeak p;
    CHECK(!editor::parseRenderPeak("psxsplash: render lost ot 1 skinnear 0 leaf 0 clamp 0 of 9 tris", &p));
    CHECK(!editor::RenderLost().any());

    editor::RenderLost a;
    a.ot = 40;
    a.skinNear = 3;
    CHECK(editor::describeRenderLost(a) == "40 triangles past the draw distance, 3 skinned too close to the camera");
    editor::RenderLost b;
    b.clamp = 1;
    b.leaf = 12;
    CHECK(editor::describeRenderLost(b) == "1 triangle squashed at the screen edge, 12 near-camera pieces drawn rough");
    editor::RenderLost c;
    c.skinNear = 1;
    c.leaf = 1;
    CHECK(editor::describeRenderLost(c) ==
          "1 skinned triangle too close to the camera, 1 near-camera piece drawn rough");
    CHECK(editor::describeRenderLost(editor::RenderLost()).empty());
    b.ot = 7;
    b.tris = 100;
    const editor::RenderLost m = editor::maxRenderLost(a, b);
    CHECK(m.ot == 40 && m.skinNear == 3 && m.clamp == 1 && m.leaf == 12 && m.tris == 100 && m.full == 0);
    editor::RenderLost d;
    d.full = 1;
    d.ot = 2;
    CHECK(editor::describeRenderLost(d) == "1 triangle dropped, primitive buffer full, 2 past the draw distance");
    CHECK(editor::maxRenderLost(m, d).full == 1);
}

void testDirtyAndSave() {
    std::error_code ec;
    std::filesystem::path dir = g_outDir;
    std::filesystem::create_directories(dir, ec);
    editor::Document d;
    d.reset(sample(), dir, "saved");
    setX(d, {0}, 3, "");
    CHECK(d.dirty());
    CHECK(!d.save());
    CHECK(!d.dirty());
    CHECK(std::filesystem::is_regular_file(dir / "saved.scene"));
    setX(d, {0}, 4, "");
    CHECK(d.dirty());
    CHECK(d.undo());
    CHECK(!d.dirty());  // back at the saved state
    CHECK(d.undo());
    CHECK(d.dirty());  // before the saved state
    CHECK(d.redo());
    CHECK(!d.dirty());

    // Merging into the saved step makes the document dirty again.
    editor::Document m;
    m.reset(sample(), dir, "saved2");
    setX(m, {0}, 3, "drag");
    CHECK(!m.save());
    setX(m, {0}, 4, "drag");  // save closed the merge, so this is a new step
    CHECK(m.historySize() == 2);
    CHECK(m.dirty());

    // Reloading what was saved gives the edited value.
    editor::Document r;
    CHECK(!r.load(dir, "saved.scene"));
    CHECK(r.object({0}) && r.object({0})->transform.position.x == 3);
    CHECK(!r.dirty() && !r.canUndo());
}

// The component fields the object inspector edits: each set through
// doc.edit survives a save and reload of the scene JSON, and one undo puts
// the old value back.
void testComponentFieldsSaveUndo() {
    std::error_code ec;
    std::filesystem::path dir = g_outDir;
    std::filesystem::create_directories(dir, ec);
    splash::Scene sc;
    splash::Object lever = named("Lever");
    lever.interactable = splash::InteractableComponent{};
    sc.objects.push_back(lever);
    splash::Object hero = named("Hero");
    hero.player = splash::PlayerComponent{};
    sc.objects.push_back(hero);
    splash::Object bell = named("Bell");
    bell.audio = splash::AudioComponent{};
    bell.audio->clipName = "bell";
    sc.objects.push_back(bell);
    splash::Object box = named("Box");
    box.mesh = splash::MeshComponent{};
    sc.objects.push_back(box);
    splash::Object lamp = named("Lamp");
    lamp.light = splash::LightComponent{};
    lamp.light->kind = splash::LightKind::Spot;
    sc.objects.push_back(lamp);

    editor::Document d;
    d.reset(sc, dir, "compfields");
    // Each edit is its own undo step; undo restores the value before it.
    struct Step {
        std::function<void(splash::Object&)> set;
        std::function<bool(const splash::Object&)> isNew, isOld;
        int at;
    };
    const std::vector<Step> steps = {
        {[](splash::Object& o) { o.interactable->button = 12; },
         [](const splash::Object& o) { return o.interactable->button == 12; },
         [](const splash::Object& o) { return o.interactable->button == 14; }, 0},
        {[](splash::Object& o) { o.interactable->repeatable = false; },
         [](const splash::Object& o) { return !o.interactable->repeatable; },
         [](const splash::Object& o) { return o.interactable->repeatable; }, 0},
        {[](splash::Object& o) { o.interactable->cooldownFrames = 65535; },
         [](const splash::Object& o) { return o.interactable->cooldownFrames == 65535; },
         [](const splash::Object& o) { return o.interactable->cooldownFrames == 30; }, 0},
        {[](splash::Object& o) { o.interactable->showPrompt = true; },
         [](const splash::Object& o) { return o.interactable->showPrompt; },
         [](const splash::Object& o) { return !o.interactable->showPrompt; }, 0},
        {[](splash::Object& o) { o.interactable->promptCanvas = "Hint"; },
         [](const splash::Object& o) { return o.interactable->promptCanvas == "Hint"; },
         [](const splash::Object& o) { return o.interactable->promptCanvas.empty(); }, 0},
        {[](splash::Object& o) { o.player->sprintSpeed = 6.5f; },
         [](const splash::Object& o) { return o.player->sprintSpeed == 6.5f; },
         [](const splash::Object& o) { return o.player->sprintSpeed == 8.0f; }, 1},
        {[](splash::Object& o) { o.player->turnSpeed = 210.9375f; },
         [](const splash::Object& o) { return o.player->turnSpeed == 210.9375f; },
         [](const splash::Object& o) { return o.player->turnSpeed == 105.46875f; }, 1},
        {[](splash::Object& o) { o.player->sprintToggle = true; },
         [](const splash::Object& o) { return o.player->sprintToggle; },
         [](const splash::Object& o) { return !o.player->sprintToggle; }, 1},
        {[](splash::Object& o) { o.player->gravity = 12.0f; },
         [](const splash::Object& o) { return o.player->gravity == 12.0f; },
         [](const splash::Object& o) { return o.player->gravity == 20.0f; }, 1},
        {[](splash::Object& o) { o.player->nav.maxStepHeight = 0.5f; },
         [](const splash::Object& o) { return o.player->nav.maxStepHeight == 0.5f; },
         [](const splash::Object& o) { return o.player->nav.maxStepHeight == 0.35f; }, 1},
        {[](splash::Object& o) { o.player->nav.walkableSlopeAngle = 30.0f; },
         [](const splash::Object& o) { return o.player->nav.walkableSlopeAngle == 30.0f; },
         [](const splash::Object& o) { return o.player->nav.walkableSlopeAngle == 46.0f; }, 1},
        {[](splash::Object& o) { o.audio->clipName = "chime"; },
         [](const splash::Object& o) { return o.audio->clipName == "chime"; },
         [](const splash::Object& o) { return o.audio->clipName == "bell"; }, 2},
        {[](splash::Object& o) { o.audio->sampleRate = 11025; },
         [](const splash::Object& o) { return o.audio->sampleRate == 11025; },
         [](const splash::Object& o) { return o.audio->sampleRate == 22050; }, 2},
        {[](splash::Object& o) { o.audio->loop = true; }, [](const splash::Object& o) { return o.audio->loop; },
         [](const splash::Object& o) { return !o.audio->loop; }, 2},
        {[](splash::Object& o) { o.audio->trimLeadingSilence = true; },
         [](const splash::Object& o) { return o.audio->trimLeadingSilence; },
         [](const splash::Object& o) { return !o.audio->trimLeadingSilence; }, 2},
        {[](splash::Object& o) { o.audio->playOnStart = true; },
         [](const splash::Object& o) { return o.audio->playOnStart; },
         [](const splash::Object& o) { return !o.audio->playOnStart; }, 2},
        {[](splash::Object& o) { o.audio->nearDistance = 4; },
         [](const splash::Object& o) { return o.audio->nearDistance == 4; },
         [](const splash::Object& o) { return o.audio->nearDistance == 2; }, 2},
        {[](splash::Object& o) { o.audio->farDistance = 20; },
         [](const splash::Object& o) { return o.audio->farDistance == 20; },
         [](const splash::Object& o) { return o.audio->farDistance == 12; }, 2},
        {[](splash::Object& o) { o.mesh->smoothNormals = false; },
         [](const splash::Object& o) { return !o.mesh->smoothNormals; },
         [](const splash::Object& o) { return o.mesh->smoothNormals; }, 3},
        {[](splash::Object& o) { o.light->innerSpotAngle = 20.0f; },
         [](const splash::Object& o) { return o.light->innerSpotAngle == 20.0f; },
         [](const splash::Object& o) { return o.light->innerSpotAngle == 0.0f; }, 4},
    };
    for (size_t i = 0; i < steps.size(); i++) {
        const Step& st = steps[i];
        const editor::ObjectPath p{st.at};
        CHECK(st.isOld(*d.object(p)));
        d.edit(p, st.set);
        CHECK(st.isNew(*d.object(p)));
        CHECK(d.undo());
        if (!st.isOld(*d.object(p))) std::fprintf(stderr, "compfields: undo of step %zu did not restore\n", i);
        CHECK(st.isOld(*d.object(p)));
        CHECK(d.redo());
        CHECK(st.isNew(*d.object(p)));
    }
    CHECK(d.historySize() == steps.size());
    CHECK(!d.save());

    editor::Document r;
    CHECK(!r.load(dir, "compfields.scene"));
    for (size_t i = 0; i < steps.size(); i++) {
        const splash::Object* o = r.object(editor::ObjectPath{steps[i].at});
        const bool ok = o && steps[i].isNew(*o);
        if (!ok) std::fprintf(stderr, "compfields: step %zu did not survive save and reload\n", i);
        CHECK(ok);
    }
    // The reloaded scene keeps undoing nothing; the edited one undoes all the way back.
    for (size_t i = 0; i < steps.size(); i++) CHECK(d.undo());
    for (const Step& st : steps) CHECK(st.isOld(*d.object(editor::ObjectPath{st.at})));
}

// A clip's distances: a key each, only when not the default, and a pair that
// makes no sense is refused.
void testAudioDistances() {
    namespace fs = std::filesystem;
    const fs::path file = g_outDir / "distances.scene";
    auto saved = [&](float nearDistance, float farDistance) {
        splash::Scene sc;
        splash::Object o = named("Bell");
        o.audio = splash::AudioComponent{};
        o.audio->nearDistance = nearDistance;
        o.audio->farDistance = farDistance;
        sc.objects.push_back(o);
        splash::saveScene(sc, file);
        return fileBytes(file);
    };
    auto refusal = [&]() -> std::string {
        try {
            splash::loadScene(file);
        } catch (const std::exception& e) {
            return e.what();
        }
        return "";
    };
    std::string text = saved(2, 12);
    CHECK(text.find("nearDistance") == std::string::npos && text.find("farDistance") == std::string::npos);
    CHECK(splash::loadScene(file).objects[0].audio->farDistance == 12);
    text = saved(2, 30);
    CHECK(text.find("nearDistance") == std::string::npos && text.find("\"farDistance\"") != std::string::npos);
    CHECK(text.find("playOnStart") == std::string::npos);
    saved(0, 0.5f);
    const splash::Scene back = splash::loadScene(file);
    CHECK(back.objects[0].audio->nearDistance == 0 && back.objects[0].audio->farDistance == 0.5f &&
          back.objects[0].audio->extra.empty());
    saved(-1, 12);
    CHECK(refusal().find("object 'Bell': audio nearDistance") != std::string::npos);
    for (const float farDistance : {5.0f, 4.0f}) {
        saved(5, farDistance);
        CHECK(refusal().find("object 'Bell': audio farDistance") != std::string::npos);
    }
}

}  // namespace

TEST(Document, testApplyUndoRedo) { testApplyUndoRedo(); }
TEST(Document, testMerge) { testMerge(); }
TEST(Document, testSettings) { testSettings(); }
TEST(Document, testSceneRendering) { testSceneRendering(); }
TEST(Document, testSceneEdgeFade) { testSceneEdgeFade(); }
TEST(Document, testSceneFieldOfView) { testSceneFieldOfView(); }
TEST(Document, testReverb) { testReverb(); }
TEST(Document, testAudioDistances) { testAudioDistances(); }
TEST(Document, testRenderPeak) { testRenderPeak(); }
TEST(Document, testRenderLost) { testRenderLost(); }
TEST(Document, testMemCard) { testMemCard(); }
TEST(Document, testDirtyAndSave) { testDirtyAndSave(); }
TEST(Document, testComponentFieldsSaveUndo) { testComponentFieldsSaveUndo(); }
