#include "project_file.hh"
#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

namespace {

void put(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}
std::string get(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
nlohmann::json parsed(const fs::path& p) { return nlohmann::json::parse(get(p), nullptr, false); }

fs::path fresh(const char* name) {
    const fs::path root = g_outDir / "projectfile" / name;
    fs::remove_all(root);
    fs::create_directories(root);
    return root;
}

splash::UIFont ttf(const std::string& name, const std::string& source, int size, bool shared) {
    splash::UIFont f;
    f.name = name;
    f.source = source;
    f.size = size;
    f.shared = shared;
    return f;
}

const std::vector<fs::path> kScenes{"b.scene", "levels/a.scene"};

// The four older files move into one, whole, and everything that read them reads it.
TEST(ProjectFile, Convert) {
    const fs::path root = fresh("Old Game");
    put(root / "scenes.list", "b.scene\r\nlevels/a.scene\n\n");
    put(root / "disc.json",
        R"({"volume": "GAME", "licence": "none", "tracks": ["m.wav"], "songs": ["n.xm"], "later": 7})");
    put(root / "vram.json", R"({"prohibited": [{"x": 512, "y": 0, "w": 64, "h": 32}]})");
    put(root / "player.json", R"({"exe": "play", "fastBoot": false})");
    CHECK(splash::findProjectFile(root).empty() &&
          splash::projectSettingsFile(root, "disc.json") == root / "disc.json");
    CHECK(splash::readProjectScenes(root) == kScenes && splash::readProjectDisc(root).volume == "GAME");

    CHECK(splash::createProjectFile(root) == "");
    const fs::path file = root / "Old Game.psxsplashproj";
    CHECK(splash::findProjectFile(root) == file && splash::projectFileError(root).empty());
    CHECK(splash::projectSettingsFile(root, "disc.json") == file);
    for (const char* old : {"scenes.list", "disc.json", "vram.json", "player.json"}) CHECK(!fs::exists(root / old));
    CHECK(splash::readProjectScenes(root) == kScenes);
    const splash::DiscSettings d = splash::readProjectDisc(root);
    CHECK(d.volume == "GAME" && d.licence == "none" && d.tracks == std::vector<std::string>{"m.wav"} &&
          d.songs == std::vector<std::string>{"n.xm"});
    CHECK(splash::readProjectVram(root).prohibited.size() == 1 && splash::readProjectVram(root).prohibited[0].x == 512);
    CHECK(splash::readProjectPlayer(root).exe == "play" && !splash::readProjectPlayer(root).fastBoot);
    CHECK(parsed(file)["disc"]["later"] == 7);  // a key this build does not know came along
    CHECK(splash::createProjectFile(root).find("already") != std::string::npos);
}

// A write changes its own part and leaves the rest, keys nobody knows included.
TEST(ProjectFile, WritesOnePart) {
    const fs::path root = fresh("Part");
    const fs::path file = root / "p.psxsplashproj";
    put(file,
        R"({"format": "splashedit-ng/project", "version": 1, "future": [1], "scenes": ["b.scene", "levels/a.scene"], "disc": {"volume": "V"}})");
    splash::VramSettings vs;
    vs.prohibited.push_back({640, 256, 8, 8});
    CHECK(splash::writeProjectVram(root, vs));
    CHECK(splash::writeProjectScenes(root, {"levels/a.scene"}));
    const nlohmann::json j = parsed(file);
    CHECK(j["future"] == nlohmann::json({1}) && j["disc"]["volume"] == "V" && j["vram"]["prohibited"][0]["x"] == 640);
    CHECK(splash::readProjectScenes(root) == std::vector<fs::path>{"levels/a.scene"});
    CHECK(!fs::exists(root / "vram.json") && !fs::exists(root / "scenes.list") &&
          !fs::exists(root / "p.psxsplashproj.tmp"));
}

// A project without the file goes on with the older ones, and shares no fonts.
TEST(ProjectFile, OlderProject) {
    const fs::path root = fresh("Older");
    CHECK(splash::writeProjectScenes(root, kScenes) && get(root / "scenes.list") == "b.scene\nlevels/a.scene\n");
    CHECK(splash::writeProjectDisc(root, {}) && fs::exists(root / "disc.json"));
    CHECK(!splash::writeProjectFonts(root, {ttf("t", "t.ttf", 16, true)}) && splash::findProjectFile(root).empty());
}

// A file that cannot be read is said, never written over, and stops an export.
TEST(ProjectFile, Unreadable) {
    const std::vector<std::pair<std::string, std::string>> cases{
        {"{ <<<<<<< HEAD", "not valid JSON"},
        {R"({"format": "other", "version": 1})", "not a SplashEdit project file"},
        {R"({"format": "splashedit-ng/project"})", "no version"},
        {R"({"format": "splashedit-ng/project", "version": 2})", "newer SplashEdit"}};
    for (const auto& [text, why] : cases) {
        const fs::path root = fresh("Bad");
        put(root / "g.psxsplashproj", text);
        put(root / "disc.json", R"({"volume": "STALE"})");
        CHECK(splash::projectFileError(root).find(why) != std::string::npos);
        CHECK(splash::readProjectDisc(root).volume.empty() && splash::readProjectScenes(root).empty());
        CHECK(!splash::writeProjectScenes(root, kScenes) && !splash::writeProjectDisc(root, {}));
        CHECK(get(root / "g.psxsplashproj") == text);
        const splash::ExportResult r = splash::exportSplashpack({}, root, root / "out.splashpack");
        CHECK(!r.ok() && r.errors[0].find(why) != std::string::npos && !fs::exists(root / "out.splashpack"));
    }
    // Converting refuses a settings file it cannot carry over, and touches nothing.
    const fs::path root = fresh("BadOld");
    put(root / "scenes.list", "b.scene\n");
    put(root / "vram.json", "{");
    CHECK(splash::createProjectFile(root).find("vram.json") == 0 && splash::findProjectFile(root).empty());
    CHECK(get(root / "scenes.list") == "b.scene\n" && get(root / "vram.json") == "{");
}

// Shared fonts: the project's definition wins on load, an edited one goes back
// on save, and one the project dropped becomes the scene's own.
TEST(ProjectFile, SharedFonts) {
    const fs::path root = fresh("Fonts");
    CHECK(splash::createProjectFile(root).empty() && splash::readProjectFonts(root).empty());
    splash::Scene a;
    a.fonts = {ttf("title", "fonts/t.ttf", 16, true), ttf("own", "fonts/o.ttf", 12, false)};
    fs::create_directories(root / "levels");
    splash::saveScene(a, root / "a.scene");
    splash::saveScene(a, root / "levels" / "b.scene");
    CHECK(splash::shareSceneFonts(a, {}, root));
    CHECK(splash::readProjectFonts(root).size() == 1 && splash::readProjectFonts(root)[0].name == "title");
    CHECK(!parsed(splash::findProjectFile(root))["fonts"][0].contains("shared"));

    // Edited in the editor and saved: the other scene, a folder down, has it when it loads.
    editor::Document doc;
    CHECK(!doc.load(root, "a.scene"));
    CHECK(editor::uic::editFont(doc, 0, [](splash::UIFont& f) { f.size = 24; }));
    CHECK(splash::loadScene(root / "levels" / "b.scene").fonts[0].size == 16);
    CHECK(!doc.save());
    CHECK(splash::loadScene(root / "levels" / "b.scene").fonts[0].size == 24 &&
          splash::readProjectFonts(root)[0].size == 24);
    // Undone and saved, so is that.
    CHECK(doc.undo() && !doc.save() && splash::readProjectFonts(root)[0].size == 16);

    // Changed in the project while the scene is open: a save that did not touch the font leaves it.
    CHECK(splash::writeProjectFonts(root, {ttf("title", "fonts/t.ttf", 32, true)}));
    CHECK(editor::uic::editFont(doc, 1, [](splash::UIFont& f) { f.size = 13; }) && !doc.save());
    CHECK(splash::readProjectFonts(root)[0].size == 32);

    // Sharing a name the project has takes the project's font; adding offers no second one.
    CHECK(!doc.load(root, "a.scene") && doc.scene().fonts[0].size == 32);
    const std::vector<splash::UIFont> project{ttf("own", "fonts/p.ttf", 20, true),
                                              ttf("third", "fonts/3.ttf", 8, true)};
    CHECK(editor::uic::setFontShared(doc, 1, true, project) && doc.scene().fonts[1].source == "fonts/p.ttf" &&
          doc.scene().fonts[1].shared);
    CHECK(editor::uic::addSharedFont(doc, project[0]) == -1 && editor::uic::addSharedFont(doc, project[1]) == 2);
    CHECK(editor::uic::addSharedFont(doc, ttf("fourth", "f.ttf", 8, true)) == -1);

    // Dropped by the project: the scene keeps the copy in its own file.
    CHECK(splash::removeProjectFont(root, "title") && splash::readProjectFonts(root).empty());
    const splash::Scene b = splash::loadScene(root / "levels" / "b.scene");
    CHECK(b.fonts.size() == 2 && !b.fonts[0].shared && b.fonts[0].source == "fonts/t.ttf");
    // Not so in a project whose file cannot be read just now.
    put(splash::findProjectFile(root), "{");
    CHECK(splash::loadScene(root / "levels" / "b.scene").fonts[0].shared);
}

// What a project font's entry holds that this build cannot read outlives every write around it.
TEST(ProjectFile, UnreadFontStays) {
    const fs::path root = fresh("Unread");
    const fs::path file = root / "u.psxsplashproj";
    put(file,
        R"({"format": "splashedit-ng/project", "version": 1, "fonts": [{"name": "vector", "outline": "v.svg", "size": 200}]})");
    CHECK(splash::readProjectFonts(root).empty());
    splash::Scene s;
    s.fonts = {ttf("vector", "fonts/old.ttf", 16, true), ttf("title", "fonts/t.ttf", 16, true)};
    splash::saveScene(s, root / "a.scene");
    CHECK(splash::shareSceneFonts(s, {s.fonts[0]}, root));
    CHECK(splash::removeProjectFont(root, "nothing"));
    CHECK(parsed(file)["fonts"].size() == 2 && parsed(file)["fonts"][0]["outline"] == "v.svg");
    // The scene goes on with its copy, still shared.
    const splash::Scene back = splash::loadScene(root / "a.scene");
    CHECK(back.fonts[0].shared && back.fonts[0].source == "fonts/old.ttf");
}

// The project of a scene: the folder above it with the project file, or its own folder.
TEST(ProjectFile, RootOfScene) {
    const fs::path root = fresh("Root");
    fs::create_directories(root / "levels" / "deep");
    splash::saveScene({}, root / "levels" / "a.scene");
    CHECK(splash::projectRootOf(root / "levels" / "a.scene") == root / "levels");
    CHECK(splash::projectRootOf("a.scene") == fs::path("."));
    CHECK(splash::createProjectFile(root).empty());
    CHECK(splash::projectRootOf(root / "levels" / "a.scene") == root &&
          splash::projectRootOf(root / "levels" / "deep" / "x.scene") == root);
    // The file macOS leaves beside another on a shared drive is no project file.
    put(root / "._Root.psxsplashproj", "\x05\x16\x07");
    CHECK(splash::findProjectFile(root) == root / "Root.psxsplashproj" && splash::projectFileError(root).empty());
}

// A shared font takes no name the project has for another; a save while the project
// file cannot be read fails only when there is a shared font to write.
TEST(ProjectFile, SharedFontRenameAndBrokenSave) {
    const fs::path root = fresh("Rename");
    CHECK(splash::createProjectFile(root).empty());
    CHECK(splash::writeProjectFonts(root, {ttf("title", "t.ttf", 16, true), ttf("hud", "h.ttf", 12, true)}));
    splash::Scene s;
    s.fonts = {ttf("title", "t.ttf", 16, true), ttf("own", "o.ttf", 12, false)};
    splash::saveScene(s, root / "a.scene");
    editor::Document doc;
    CHECK(!doc.load(root, "a.scene"));
    std::string why;
    CHECK(!editor::uic::renameFont(doc, 0, "hud", &why) && why.find("project") != std::string::npos);
    CHECK(editor::uic::renameFont(doc, 1, "hud"));  // the scene's own may
    CHECK(editor::uic::renameFont(doc, 0, "head") && !doc.save());
    CHECK(splash::readProjectFonts(root).size() == 3 && splash::readProjectFonts(root)[1].source == "h.ttf");

    put(splash::findProjectFile(root), "{");
    CHECK(editor::uic::editFont(doc, 1, [](splash::UIFont& f) { f.size = 20; }) && !doc.save());
    CHECK(editor::uic::editFont(doc, 0, [](splash::UIFont& f) { f.size = 20; }));
    const std::optional<std::string> error = doc.save();
    CHECK(error && error->find("Rename.psxsplashproj") != std::string::npos);
    CHECK(get(splash::findProjectFile(root)) == "{");
}

// A shared font's file renamed in the Project panel: the project follows, and back on undo.
TEST(ProjectFile, FontFileMoves) {
    const fs::path root = fresh("Moves");
    CHECK(splash::createProjectFile(root).empty());
    put(root / "fonts" / "t.ttf", "x");
    CHECK(splash::writeProjectFonts(root, {ttf("title", "fonts/t.ttf", 16, true)}));
    CHECK(splash::writeProjectScenes(root, {"a.scene"}));
    splash::saveScene({}, root / "a.scene");
    editor::Document doc;
    CHECK(!doc.load(root, "a.scene"));
    editor::AssetIndex index;
    index.scan(root);
    editor::AssetReferences refs;
    refs.update(index, doc.scene(), "a.scene", doc.revision());
    CHECK(refs.to(index, "fonts/t.ttf").size() == 1);
    const editor::AssetOp op =
        editor::applyAssetPlan(doc, index, "a.scene", editor::planRename(index, refs, "fonts/t.ttf", "new", "a.scene"));
    CHECK(op.error.empty() && op.references == 1 && splash::readProjectFonts(root)[0].source == "fonts/new.ttf");
    // Settings changed since stay when the move is undone.
    CHECK(splash::writeProjectScenes(root, kScenes) && doc.undo());
    CHECK(splash::readProjectFonts(root)[0].source == "fonts/t.ttf" && splash::readProjectScenes(root) == kScenes);
    CHECK(doc.redo() && splash::readProjectFonts(root)[0].source == "fonts/new.ttf");
    // Not while the project file cannot be read: it would keep the old name.
    put(splash::findProjectFile(root), "{");
    index.scan(root);
    refs.update(index, doc.scene(), "a.scene", doc.revision());
    const editor::AssetOp no =
        editor::applyAssetPlan(doc, index, "a.scene", editor::planRename(index, refs, "fonts/new.ttf", "t", "a.scene"));
    CHECK(no.error.find("psxsplashproj") != std::string::npos && fs::exists(root / "fonts" / "new.ttf"));
}

}  // namespace
