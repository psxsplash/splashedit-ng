#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

// A model of `n` triangles, each in a column of its own.
static void writeObj(const fs::path& file, int n) {
    fs::create_directories(file.parent_path());
    std::ofstream out(file);
    for (int i = 0; i < n; i++) out << "v " << i << " 0 0\nv " << i << ".5 0 0\nv " << i << " 1 0\n";
    for (int i = 0; i < n; i++) out << "f " << i * 3 + 1 << " " << i * 3 + 2 << " " << i * 3 + 3 << "\n";
}

static fs::path freshProject(const char* name) {
    const fs::path proj = g_outDir / name;
    fs::remove_all(proj);
    fs::create_directories(proj / "models");
    return proj;
}

static int trianglesOf(const fs::path& mesh) {
    int n = 0;
    for (const auto& s : splash::loadMesh(mesh).submeshes) n += int(s.size()) / 3;
    return n;
}

static void testImportOutputs() {
    splash::ImportSettings s;
    CHECK((splash::importOutputs(s, "models/a/kni.fe.glb") ==
           splash::ImportOutputs{"models/kni_fe.mesh", "models/kni_fe/", "models/kni_fe"}));
    s.outputs = "weapons/knife";
    const splash::ImportOutputs o = splash::importOutputs(s, "models/other.glb");
    CHECK((o == splash::ImportOutputs{"meshes/weapons/knife/knife.mesh", "meshes/weapons/knife/",
                                      "textures/weapons/knife/knife"}));
    for (const char* f : {"meshes/weapons/knife/knife.mesh", "meshes/weapons/knife/Blade.mesh",
                          "textures/weapons/knife/knife.png", "textures/weapons/knife/knife_12.png"})
        CHECK(splash::isImportOutput(o, f));
    for (const char* f :
         {"meshes/weapons/knife.mesh", "textures/weapons/knife/knife_.png", "textures/weapons/knife/knife_a.png",
          "textures/weapons/knife/knife2.png", "textures/weapons/knife/rust.png", "textures/weapons/knife/knife.jpg"})
        CHECK(!splash::isImportOutput(o, f));

    const fs::path proj = freshProject("import-outputs");
    CHECK(splash::defaultImportOutputs(proj, proj / "models/weapons/melee/knife.glb") == "weapons/melee/knife");
    CHECK(splash::defaultImportOutputs(proj, proj / "models/old stuff/a b.v2.glb") == "old_stuff/a_b_v2");
    CHECK(splash::defaultImportOutputs(proj, proj / "art/models/car.glb") == "art/models/car");
    CHECK(splash::defaultImportOutputs(proj, g_outDir / "elsewhere/car.glb") == "car");
    CHECK(splash::freeImportOutputs(proj, proj / "models/car.glb") == "car");
    fs::create_directories(proj / "meshes/car/wheel");  // a folder alone is not in the way
    CHECK(splash::freeImportOutputs(proj, proj / "models/car.glb") == "car");
    fs::create_directories(proj / "textures/car");
    std::ofstream(proj / "textures/car/mine.png") << "x";
    CHECK(splash::freeImportOutputs(proj, proj / "models/car.glb") == "car_2");
}

// The sidecar keeps the folders, and takes none that lead out of the project.
static void testImportOutputsSidecar() {
    const fs::path proj = freshProject("import-outputs-sidecar"), model = proj / "models/a.obj";
    splash::ImportSettings s;
    splash::saveImportSettings(model, s);
    auto text = [&] {
        std::ifstream in(splash::importSettingsPath(model));
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    CHECK(text().find("outputs") == std::string::npos);
    s.outputs = "weapons/knife";
    splash::saveImportSettings(model, s);
    const splash::ImportSettings back = splash::loadImportSettings(model);
    CHECK(back.outputs == "weapons/knife" && back.extra.empty());
    for (const char* bad : {"../a", "/a", "a//b", "a/", "a/..", "a\\\\b", "C:/a"}) {
        std::ofstream(splash::importSettingsPath(model)) << "{\"outputs\": \"" << bad << "\"}";
        bool refused = false;
        try {
            splash::loadImportSettings(model);
        } catch (const std::runtime_error&) {
            refused = true;
        }
        CHECK(refused);
    }
}

// Two models of one name in different folders, which used to write the same files.
static void testSameNameInSubfolders() {
    const fs::path proj = freshProject("import-same-name");
    writeObj(proj / "models/melee/knife.obj", 1);
    writeObj(proj / "models/kitchen/knife.obj", 3);
    editor::Document doc;
    doc.reset(splash::Scene{}, proj, "game");
    const editor::PlacedModel a = editor::placeModel(doc, proj / "models/melee/knife.obj", std::nullopt, {0}, {});
    const editor::PlacedModel b = editor::placeModel(doc, proj / "models/kitchen/knife.obj", std::nullopt, {1}, {});
    CHECK(a.error.empty() && b.error.empty());
    const std::string ma = doc.object({0})->mesh->mesh, mb = doc.object({1})->mesh->mesh;
    CHECK(ma == "meshes/melee/knife/knife.mesh" && mb == "meshes/kitchen/knife/knife.mesh");
    CHECK(trianglesOf(proj / ma) == 1 && trianglesOf(proj / mb) == 3);
    CHECK(editor::modelOfMesh(proj, ma) == proj / "models/melee/knife.obj");
    CHECK(editor::modelOfMesh(proj, mb) == proj / "models/kitchen/knife.obj");
    // Both are watched, and a reimport writes to its own place.
    editor::ModelWatcher watch;
    CHECK(watch.poll(proj).empty());
    writeObj(proj / "models/kitchen/knife.obj", 4);
    fs::last_write_time(proj / "models/kitchen/knife.obj", fs::file_time_type::clock::now() + std::chrono::seconds(5));
    CHECK(watch.poll(proj) == std::vector<fs::path>{proj / "models/kitchen/knife.obj"});
    CHECK(editor::reimportModel(doc, proj / "models/kitchen/knife.obj").error.empty());
    CHECK(trianglesOf(proj / ma) == 1 && trianglesOf(proj / mb) == 4);
}

// A model imported when everything went to models/ keeps its place.
static void testOldImportStays() {
    const fs::path proj = freshProject("import-old-layout"), model = proj / "models/crate.obj";
    writeObj(model, 2);
    splash::saveImportSettings(model, {});
    const splash::ImportedModel was = splash::importModel(model, proj, {});
    CHECK(was.mesh == "models/crate.mesh");
    splash::Scene s;
    s.objects.emplace_back().mesh.emplace().mesh = was.mesh;
    editor::Document doc;
    doc.reset(s, proj, "game");
    writeObj(model, 5);
    CHECK(editor::modelOfMesh(proj, was.mesh) == model);
    CHECK(editor::reimportModel(doc, model).error.empty());
    CHECK(trianglesOf(proj / was.mesh) == 5 && !fs::exists(proj / "meshes/crate"));
    // Placed again it goes on drawing that file.
    CHECK(editor::placeModel(doc, model, std::nullopt, {1}, {}).error.empty());
    CHECK(doc.object({1})->mesh->mesh == was.mesh && splash::loadImportSettings(model).outputs.empty());
}

// Folders that fill up while an import runs are left alone.
static void testOutputsTakenWhileImporting() {
    const fs::path proj = freshProject("import-taken"), model = proj / "models/crate.obj";
    writeObj(model, 2);
    editor::Document doc;
    doc.reset(splash::Scene{}, proj, "game");
    editor::StagedModel s = editor::stagePlace(doc, model);
    editor::buildStaged(s);
    CHECK(s.error.empty() && s.settings.outputs == "crate");
    fs::create_directories(proj / "meshes/crate");
    std::ofstream(proj / "meshes/crate/crate.mesh") << "mine";
    CHECK(editor::applyPlace(doc, s, std::nullopt, {0}, {}).error.empty());
    CHECK(doc.object({0})->mesh->mesh == "meshes/crate_2/crate_2.mesh" &&
          trianglesOf(proj / "meshes/crate_2/crate_2.mesh") == 2);
    std::ifstream in(proj / "meshes/crate/crate.mesh");
    CHECK(std::string(std::istreambuf_iterator<char>(in), {}) == "mine");
    CHECK(splash::loadImportSettings(model).outputs == "crate_2");
}

// The Project panel: what a model wrote, also below another model's folder, and
// a rename or a move of the model, which leaves it where it is.
static void testOutputsInAssetBrowser() {
    const fs::path proj = freshProject("import-assets");
    writeObj(proj / "models/car.obj", 1);
    writeObj(proj / "models/car/wheel.obj", 2);
    editor::Document doc;
    doc.reset(splash::Scene{}, proj, "game");
    CHECK(editor::placeModel(doc, proj / "models/car.obj", std::nullopt, {0}, {}).error.empty());
    CHECK(editor::placeModel(doc, proj / "models/car/wheel.obj", std::nullopt, {1}, {}).error.empty());
    CHECK(doc.save() == std::nullopt);
    editor::AssetIndex index;
    index.scan(proj);
    auto by = [&](const char* p) { return index.find(p) ? index.find(p)->madeBy : std::string("?"); };
    CHECK(by("meshes/car/car.mesh") == "models/car.obj" && by("meshes/car/wheel/wheel.mesh") == "models/car/wheel.obj");
    CHECK(by("meshes/car/wheel") == "models/car/wheel.obj" && by("meshes/car").empty() && by("meshes").empty());
    editor::AssetReferences refs;
    refs.update(index, doc.scene(), "game.scene", doc.revision());
    CHECK(refs.to(index, "models/car.obj").size() == 1);
    // What an import wrote is not for moving.
    CHECK(!editor::planRename(index, refs, "meshes/car/car.mesh", "b.mesh", "game.scene").error.empty());
    CHECK(!editor::planRename(index, refs, "meshes/car", "b", "game.scene").error.empty());
    fs::create_directories(proj / "models/vehicles");
    index.scan(proj);
    const editor::AssetPlan p = editor::planMove(index, refs, "models/car.obj", "models/vehicles", "game.scene");
    CHECK(p.error.empty() && p.moves.size() == 2);
    for (const auto& [from, to] : p.moves) fs::rename(proj / from, proj / to);
    CHECK(editor::modelOfMesh(proj, "meshes/car/car.mesh") == proj / "models/vehicles/car.obj");
    index.scan(proj);
    CHECK(by("meshes/car/car.mesh") == "models/vehicles/car.obj");
}

// An old model's files moved to meshes/ and textures/: the references in the
// open scene and in a saved one follow, and so do the pivots; the next import
// writes the same files; undo puts every file back.
static void testMoveOutputsOut() {
    const fs::path proj = freshProject("import-move-out"), model = proj / "models/crate.obj";
    auto write = [&](int n) {
        std::ofstream out(model);
        out << "o Crate\n";
        for (int i = 0; i < n; i++) out << "v " << i << " 0 0\nv " << i << ".5 0 0\nv " << i << " 1 0\n";
        for (int i = 0; i < n; i++) out << "f " << i * 3 + 1 << " " << i * 3 + 2 << " " << i * 3 + 3 << "\n";
    };
    write(2);
    splash::ImportSettings settings;
    settings.pivots["models/crate.mesh"] = {0, 1, 0};
    settings.pivots["models/crate/Crate.mesh"] = {0, 2, 0};
    splash::saveImportSettings(model, settings);
    const splash::ImportedModel was = splash::importModel(model, proj, settings);
    CHECK(was.mesh == "models/crate.mesh" && was.nodes.size() == 1 && was.nodes[0].mesh == "models/crate/Crate.mesh");
    std::ofstream(proj / "models/crate_0.png") << "p";
    std::ofstream(proj / "models/crate_0.png.texture.json") << R"({"version": 1, "transparent": "#ff00ff"})";
    std::ofstream(proj / "models/crate_old.png") << "mine";  // not one of its names
    splash::Scene open, other;
    open.objects.emplace_back().mesh.emplace().mesh = "models/crate/Crate.mesh";
    other.objects.emplace_back().mesh.emplace().mesh = "models/crate.mesh";
    splash::saveScene(open, proj / "game.scene");
    splash::saveScene(other, proj / "other.scene");
    editor::Document doc;
    doc.reset(open, proj, "game");
    auto files = [&] {
        std::map<std::string, std::string> out;
        for (const auto& e : fs::recursive_directory_iterator(proj))
            if (e.is_regular_file()) out[e.path().lexically_relative(proj).generic_string()] = fileBytes(e.path());
        return out;
    };
    auto names = [](const std::map<std::string, std::string>& m) {
        std::vector<std::string> out;
        for (const auto& [n, bytes] : m) out.push_back(n);
        return out;
    };
    editor::AssetIndex index;
    index.scan(proj);
    CHECK(editor::modelsBesideOutputs(index, "models") == std::vector<std::string>{"models/crate.obj"});
    CHECK(editor::modelsBesideOutputs(index, "models/crate.obj").size() == 1);
    const auto before = files();
    const editor::AssetOp op = editor::moveOutputsOut(doc, index, "game.scene", {"models/crate.obj"});
    CHECK(op.error.empty() && op.references == 2 && op.scenes == std::vector<std::string>{"other.scene"});
    const auto after = files();
    CHECK(names(after) ==
          (std::vector<std::string>{"game.scene", "meshes/crate/Crate_2.mesh", "meshes/crate/crate.mesh",
                                    "models/crate.obj", "models/crate.obj.import.json", "models/crate_old.png",
                                    "other.scene", "textures/crate/crate_0.png",
                                    "textures/crate/crate_0.png.texture.json"}));
    CHECK(!fs::exists(proj / "models/crate"));
    CHECK(doc.object({0})->mesh->mesh == "meshes/crate/Crate_2.mesh");
    CHECK(splash::loadScene(proj / "other.scene").objects[0].mesh->mesh == "meshes/crate/crate.mesh");
    const splash::ImportSettings now = splash::loadImportSettings(model);
    CHECK(now.outputs == "crate" && now.pivots.size() == 2 && now.pivots.count("meshes/crate/crate.mesh") &&
          now.pivots.count("meshes/crate/Crate_2.mesh"));
    index.scan(proj);
    CHECK(editor::modelsBesideOutputs(index, "models").empty());

    CHECK(doc.undo() && files() == before && !fs::exists(proj / "meshes/crate") &&
          !fs::exists(proj / "textures/crate"));
    CHECK(doc.object({0})->mesh->mesh == "models/crate/Crate.mesh");
    CHECK(doc.redo() && files() == after && !fs::exists(proj / "models/crate"));

    // The next import writes to the same files.
    CHECK(editor::reimportModel(doc, model).error.empty());
    auto again = files();
    CHECK(names(again) == names(after));
    for (const char* f : {"meshes/crate/Crate_2.mesh", "meshes/crate/crate.mesh"}) CHECK(again[f] == after.at(f));
}

TEST(ImportOutputs, testMoveOutputsOut) { testMoveOutputsOut(); }
TEST(ImportOutputs, testImportOutputs) { testImportOutputs(); }
TEST(ImportOutputs, testImportOutputsSidecar) { testImportOutputsSidecar(); }
TEST(ImportOutputs, testSameNameInSubfolders) { testSameNameInSubfolders(); }
TEST(ImportOutputs, testOldImportStays) { testOldImportStays(); }
TEST(ImportOutputs, testOutputsTakenWhileImporting) { testOutputsTakenWhileImporting(); }
TEST(ImportOutputs, testOutputsInAssetBrowser) { testOutputsInAssetBrowser(); }
