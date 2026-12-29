#include "test_helpers.hh"

using namespace edtest;

namespace {

// File menu: a new project on disk, Save As inside it, and the recent list.
// The project-level File menu (#343): what makes a folder a project, the
// scene Open Project opens, New Scene and Export's default disc name.
void testProjectScenes() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = g_outDir / "projectscenes";
    fs::remove_all(dir, ec);
    fs::path proj = dir / "Game";
    CHECK(!editor::isProject(proj) && editor::projectStartScene(proj).empty());
    fs::create_directories(proj, ec);
    CHECK(!editor::isProject(proj));
    editor::NewProject made = editor::createProject(proj);
    CHECK(made.error.empty() && editor::isProject(proj));
    CHECK(editor::projectStartScene(proj) == fs::path("Game.scene"));
    // New Project refuses it, naming the project.
    editor::NewProject again = editor::createProject(proj);
    CHECK(again.scene.empty() && again.error.find("already holds a project (Game.scene)") != std::string::npos);

    // New Scene: written beside the others, the open scene put first in an empty build list.
    editor::NewProject sc = editor::createScene(proj, "  Level 2 ", "Game.scene");
    CHECK(sc.error.empty() && sc.scene == fs::path("Level 2.scene") && fs::is_regular_file(proj / sc.scene));
    CHECK((editor::loadBuildList(proj) == std::vector<fs::path>{"Game.scene", "Level 2.scene"}));
    editor::Document doc;
    CHECK(!doc.load(proj, sc.scene) && doc.objectCount() == 0);
    // Appended to a list that has entries; refused when taken or badly named.
    CHECK(editor::createScene(proj, "boss.scene", "Level 2.scene").scene == fs::path("boss.scene"));
    CHECK((editor::loadBuildList(proj) == std::vector<fs::path>{"Game.scene", "Level 2.scene", "boss.scene"}));
    CHECK(!editor::createScene(proj, "boss", "Game.scene").error.empty());
    CHECK(!editor::createScene(proj, "a/b", "Game.scene").error.empty());
    CHECK(!editor::createScene(proj, "  ", "Game.scene").error.empty());
    CHECK(!editor::createScene({}, "x", {}).error.empty());
    CHECK(editor::loadBuildList(proj).size() == 3);
    // Open Project starts on the build list's first scene.
    CHECK(editor::saveBuildList(proj, {"boss.scene", "Game.scene"}));
    CHECK(editor::projectStartScene(proj) == fs::path("boss.scene"));

    // Export's default name: the disc volume, else the folder, else the scene.
    CHECK(editor::exportFileStem(proj, "Game") == "Game");
    splash::DiscSettings ds;
    ds.volume = "MY_DISC";
    CHECK(editor::saveDiscSettings(proj, ds));
    CHECK(editor::exportFileStem(proj, "Game") == "MY_DISC");
    CHECK(editor::exportFileStem({}, "lvl:1") == "lvl1");
    CHECK(editor::exportFileStem({}, "??") == "disc");
    CHECK(editor::safeFileStem(" a<b>c|d. ") == "abcd");
    CHECK(editor::safeFileStem("CON") == "CON_" && editor::safeFileStem("com3") == "com3_" &&
          editor::safeFileStem("COM10") == "COM10");
}

void testProject() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = g_outDir / "project";
    fs::remove_all(dir, ec);
    fs::path proj = dir / "My Game";

    editor::NewProject made = editor::createProject(proj);
    CHECK(made.error.empty());
    CHECK(made.scene == fs::path("My Game.scene"));
    CHECK(fs::is_directory(proj / "meshes") && fs::is_directory(proj / "textures") &&
          fs::is_directory(proj / "scripts"));
    CHECK(fs::is_regular_file(proj / made.scene));
    CHECK(editor::firstScene(proj) == made.scene);

    // The new scene loads, empty, and is not dirty.
    editor::Document doc;
    CHECK(!doc.load(proj, made.scene));
    CHECK(doc.objectCount() == 0 && !doc.dirty());

    // A folder that already holds a scene is never overwritten.
    CHECK(doc.insertObject({0}, named("Crate")));
    CHECK(!doc.save());
    editor::NewProject again = editor::createProject(proj);
    CHECK(!again.error.empty() && again.scene.empty());
    editor::Document reread;
    CHECK(!reread.load(proj, made.scene) && reread.objectCount() == 1);

    // Save As: inside the project only, with .scene added when missing.
    CHECK(editor::sceneInProject(proj, proj / "level2") == fs::path("level2.scene"));
    CHECK(editor::sceneInProject(proj, proj / "levels" / "a.scene") == fs::path("levels") / "a.scene");
    CHECK(!editor::sceneInProject(proj, dir / "outside.scene"));
    CHECK(!editor::sceneInProject(proj, proj / ".." / "escape.scene"));
    CHECK(!editor::sceneInProject({}, proj / "a.scene"));
    CHECK(!doc.saveAs("level2.scene"));
    CHECK(doc.sceneStem() == "level2" && doc.scenePath() == proj / "level2.scene" && !doc.dirty());
    CHECK(fs::is_regular_file(proj / "level2.scene"));
    editor::Document level2;
    CHECK(!level2.load(proj, "level2.scene") && level2.objectCount() == 1);
    // A failed Save As keeps the document on its old file.
    fs::create_directories(proj / "blocked.scene", ec);
    CHECK(doc.saveAs("blocked.scene").has_value());
    CHECK(doc.sceneStem() == "level2");

    // Recent scenes: newest first, no duplicates, capped, persisted.
    fs::path cfg = dir / "recent.cfg";
    {
        editor::RecentScenes r(cfg);
        r.load();
        CHECK(r.items().empty());
        for (int i = 0; i < 10; ++i) r.add(proj / ("s" + std::to_string(i) + ".scene"));
        CHECK(r.items().size() == editor::RecentScenes::kMax);
        CHECK(r.items().front() == proj / "s9.scene");
        r.add(proj / "s5.scene");
        CHECK(r.items().front() == proj / "s5.scene" && r.items().size() == editor::RecentScenes::kMax);
        CHECK(std::count(r.items().begin(), r.items().end(), proj / "s5.scene") == 1);
        CHECK(r.items().back() == proj / "s2.scene");
        r.remove(proj / "s9.scene");
        CHECK(r.items().size() == editor::RecentScenes::kMax - 1);
    }
    editor::RecentScenes back(cfg);
    back.load();
    CHECK(back.items().size() == editor::RecentScenes::kMax - 1 && back.items().front() == proj / "s5.scene");
    CHECK(std::find(back.items().begin(), back.items().end(), proj / "s9.scene") == back.items().end());
}

// The taskbar Jump List's entries (Windows): one per recent project that is
// still a folder, newest first, capped, each running --project "<folder>"
// quoted so CommandLineToArgvW reads the path back whole. Recent projects
// tell the list of each change.
void testJumpList() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = g_outDir / "jumplist";
    fs::remove_all(dir, ec);
    const fs::path spaced = dir / "My Game", plain = dir / "level", gone = dir / "deleted";
    fs::create_directories(spaced, ec);
    fs::create_directories(plain, ec);
    std::vector<editor::JumpListEntry> e = editor::jumpListEntries({spaced, gone, plain});
    CHECK(e.size() == 2);
    if (e.size() == 2) {
        CHECK(e[0].title == "My Game" && e[1].title == "level");
        CHECK(e[0].description == spaced.string() && e[1].description == plain.string());
        CHECK(e[0].arguments == "--project \"" + spaced.string() + "\"");
        CHECK(e[1].arguments == "--project \"" + plain.string() + "\"");
    }
    // Backslashes double only before a quote: a drive root keeps its closing quote.
    CHECK(editor::quoteArgument("C:\\") == "\"C:\\\\\"");
    CHECK(editor::quoteArgument("C:\\My Game") == "\"C:\\My Game\"");
    CHECK(editor::quoteArgument("a\\\"b") == "\"a\\\\\\\"b\"");
    CHECK(editor::quoteArgument("") == "\"\"");
    std::vector<fs::path> many;
    for (int i = 0; i < 12; ++i) many.push_back(spaced);
    CHECK(editor::jumpListEntries(many).size() == editor::kJumpListMax);
    CHECK(editor::jumpListEntries({gone}).empty());

    editor::RecentScenes recents;
    int calls = 0;
    std::vector<fs::path> seen;
    recents.onChange([&](const std::vector<fs::path>& items) {
        ++calls;
        seen = items;
    });
    recents.add(plain);
    recents.add(spaced);
    CHECK(calls == 2 && seen.size() == 2 && seen.front() == spaced);
    recents.add(plain);  // moved to the front: one change, not a remove and an add
    CHECK(calls == 3 && seen.front() == plain);
    recents.remove(gone);  // not in the list: no change
    CHECK(calls == 3);
    recents.remove(spaced);
    CHECK(calls == 4 && seen.size() == 1);
}

// New Project's templates: the listing (built-in empty first, then by order
// and name, broken folders skipped), a project copied from one, and the
// shipped templates themselves.
void testProjectTemplates() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = g_outDir / "templates";
    fs::remove_all(root, ec);
    const fs::path lib = root / "lib";
    auto write = [](const fs::path& p, const std::string& text) { makeTextFile(p, text); };
    // An empty or missing templates folder still offers Empty.
    std::vector<editor::TemplateInfo> none = editor::listTemplates(root / "missing");
    CHECK(none.size() == 1 && none[0].id == "empty" && none[0].dir.empty() && !none[0].name.empty());

    write(lib / "zeta" / "template.json", R"({"name": "Zeta", "description": "last by order", "order": 30})");
    write(lib / "zeta" / "zeta.scene", "{}");
    write(lib / "beta" / "template.json", R"({"name": "Beta", "description": "b", "order": 5})");
    write(lib / "alpha" / "template.json", R"({"name": "Alpha", "order": 5})");
    write(lib / "early" / "template.json", R"({"name": "Early", "order": -10})");
    write(lib / "nojson" / "readme.txt", "no template.json");
    write(lib / "broken" / "template.json", "{not json");
    write(lib / "noname" / "template.json", R"({"description": "no name", "order": 1})");
    write(lib / "badorder" / "template.json", R"({"name": "Bad", "order": "first"})");
    write(lib / "empty" / "template.json", R"({"name": "Shadow of empty", "order": -100})");
    write(lib / "loose.json", R"({"name": "Not a folder"})");
    std::vector<editor::TemplateInfo> list = editor::listTemplates(lib);
    std::vector<std::string> ids;
    for (const editor::TemplateInfo& t : list) ids.push_back(t.id);
    // Empty first even though "early" orders below 0; equal orders by name.
    CHECK((ids == std::vector<std::string>{"empty", "early", "alpha", "beta", "zeta"}));
    CHECK(list.size() == 5 && list[0].dir.empty() && list[4].name == "Zeta" && list[4].description == "last by order" &&
          list[4].order == 30 && list[4].dir == lib / "zeta" && list[2].description.empty());

    // The shipped templates: empty, first person, third person.
    const fs::path shipped = fs::path(SPLASHEDIT_SOURCE_DIR) / "templates";
    std::vector<editor::TemplateInfo> real = editor::listTemplates(shipped);
    // Samples fetched into the tree (templates/samples.lock) are not part of it.
    {
        std::vector<std::string> samples;
        std::ifstream lock(shipped / "samples.lock", std::ios::binary);
        for (std::string line; std::getline(lock, line);)
            if (!line.empty() && line[0] != '#') samples.push_back(line.substr(0, line.find(' ')));
        std::erase_if(real, [&](const editor::TemplateInfo& t) {
            return std::find(samples.begin(), samples.end(), t.id) != samples.end();
        });
    }
    ids.clear();
    for (const editor::TemplateInfo& t : real) ids.push_back(t.id);
    CHECK((ids == std::vector<std::string>{"empty", "first-person", "third-person"}));

    // Copying one: the scene (named after the folder), its meshes, textures
    // and both scripts, and no template.json.
    for (size_t i = 1; i < real.size(); ++i) {
        const fs::path proj = root / ("Game " + real[i].id);
        editor::NewProject made = editor::createProject(proj, &real[i]);
        CHECK(made.error.empty());
        CHECK(made.scene == fs::path("Game " + real[i].id + ".scene"));
        CHECK(fs::is_regular_file(proj / made.scene) && editor::firstScene(proj) == made.scene);
        CHECK(fs::is_regular_file(proj / "scripts" / "lever_lua.lua"));
        CHECK(fs::is_regular_file(proj / "scripts" / "lever_blocks.blocks"));
        CHECK(fs::is_regular_file(proj / "meshes" / "floor.mesh") &&
              fs::is_regular_file(proj / "textures" / "stone.png"));
        CHECK(!fs::exists(proj / "template.json"));
        CHECK(fs::is_regular_file(proj / "scripts" / "third_person_camera.lua") == (real[i].id == "third-person"));
        editor::Document doc;
        CHECK(!doc.load(proj, made.scene) && !doc.dirty());
        CHECK(doc.objectCount() > 5 && doc.selectByName("Player") && doc.selectByName("Lever (Lua)") &&
              doc.selectByName("Lever (Blocks)"));
        // Again into the same folder: refused, it already holds a scene.
        editor::NewProject again = editor::createProject(proj, &real[i]);
        CHECK(!again.error.empty() && again.scene.empty() && again.error.find("already holds") != std::string::npos);
    }

    // Empty through the template path behaves as createProject(dir).
    {
        const fs::path proj = root / "Plain";
        editor::NewProject made = editor::createProject(proj, &real[0]);
        CHECK(made.error.empty() && made.scene == fs::path("Plain.scene") && fs::is_regular_file(proj / made.scene));
        CHECK(fs::is_directory(proj / "scripts") && fs::is_empty(proj / "scripts"));
    }

    // Several top scenes: the template's scenes.list names the one that
    // opens; without it the alphabetically first does.
    {
        write(lib / "multi" / "template.json", R"({"name": "Multi"})");
        write(lib / "multi" / "b.scene", "{}");
        write(lib / "multi" / "a.scene", "{}");
        write(lib / "multi" / "scenes.list", "gone.scene\nb.scene\na.scene\n");
        write(lib / "plain" / "template.json", R"({"name": "Plain"})");
        write(lib / "plain" / "b.scene", "{}");
        write(lib / "plain" / "a.scene", "{}");
        std::vector<editor::TemplateInfo> got = editor::listTemplates(lib);
        auto find = [&](const char* id) {
            for (const editor::TemplateInfo& t : got)
                if (t.id == id) return t;
            return editor::TemplateInfo{};
        };
        const editor::TemplateInfo multi = find("multi"), plain = find("plain");
        CHECK(!multi.dir.empty() && !plain.dir.empty());
        editor::NewProject listed = editor::createProject(root / "Listed", &multi);
        CHECK(listed.error.empty() && listed.scene == fs::path("b.scene"));
        CHECK(fs::is_regular_file(root / "Listed" / "a.scene") && !fs::exists(root / "Listed" / "scenes.list") &&
              fs::is_regular_file(root / "Listed" / "Listed.psxsplashproj") &&
              (editor::loadBuildList(root / "Listed") == std::vector<fs::path>{"gone.scene", "b.scene", "a.scene"}));
        editor::NewProject unlisted = editor::createProject(root / "Unlisted", &plain);
        CHECK(unlisted.error.empty() && unlisted.scene == fs::path("a.scene"));
        fs::remove_all(lib / "multi", ec);
        fs::remove_all(lib / "plain", ec);
    }

    // A file that would land on an existing one: nothing copied, the error names it.
    {
        const fs::path proj = root / "Clash";
        write(proj / "scripts" / "lever_lua.lua", "-- mine\n");
        editor::NewProject made = editor::createProject(proj, &real[1]);
        CHECK(!made.error.empty() && made.scene.empty() &&
              made.error.find("scripts/lever_lua.lua") != std::string::npos);
        CHECK(editor::firstScene(proj).empty() && !fs::exists(proj / "meshes" / "floor.mesh"));
        std::ifstream in(proj / "scripts" / "lever_lua.lua", std::ios::binary);
        std::string kept((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(kept == "-- mine\n");
    }
    // A template whose files cannot be read fails naming the file.
    {
        editor::TemplateInfo ghost = list[4];  // zeta: its scene is there
        write(lib / "zeta" / "meshes" / "m.mesh", "x");
        fs::permissions(lib / "zeta" / "meshes" / "m.mesh", fs::perms::none, ec);
        std::ifstream probe(lib / "zeta" / "meshes" / "m.mesh", std::ios::binary);
        if (!probe) {  // not when running as root, or on Windows
            editor::NewProject made = editor::createProject(root / "Ghost", &ghost);
            CHECK(!made.error.empty() && made.error.find("meshes/m.mesh") != std::string::npos);
            CHECK(editor::firstScene(root / "Ghost").empty());  // what was copied is taken back
        }
        probe.close();
        fs::permissions(lib / "zeta" / "meshes" / "m.mesh", fs::perms::owner_all, ec);
    }
    fs::remove_all(root, ec);
}

}  // namespace

TEST(Project, testProject) { testProject(); }
TEST(Project, testProjectScenes) { testProjectScenes(); }
TEST(Project, testProjectTemplates) { testProjectTemplates(); }
TEST(Project, testJumpList) { testJumpList(); }
