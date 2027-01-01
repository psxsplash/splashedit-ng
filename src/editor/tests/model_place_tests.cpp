#include "test_helpers.hh"

using namespace edtest;

namespace {

// Dropping a model: the file's node tree becomes objects in one undo step,
// the file is adopted into models/, and composing the objects' transforms
// over the per-node meshes lands every vertex where the baked mesh has it.
void testPlaceModel() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = g_outDir / "placemodel";
    fs::remove_all(dir, ec);
    fs::path proj = dir / "game", outside = dir / "downloads";
    fs::create_directories(proj, ec);
    fs::create_directories(outside, ec);
    // Body (moved 1 along X) holding Arm (moved, turned 90 degrees about Y),
    // each drawing the triangle (0,0,0) (1,0,0) (0,1,0).
    std::ofstream(outside / "robot.gltf") << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
"nodes":[{"name":"Body","mesh":0,"translation":[1,0,0],"children":[1]},
 {"name":"Arm","mesh":0,"translation":[0.5,1,2],"rotation":[0,0.70710678,0,0.70710678]}],
"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}],
"bufferViews":[{"buffer":0,"byteLength":36}],
"buffers":[{"byteLength":36,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}]})";
    std::ofstream(outside / "tri.obj") << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";

    splash::Scene sc;
    splash::Object a = named("A");
    a.mesh.emplace();
    sc.objects.push_back(a);
    editor::Document doc;
    doc.reset(sc, proj, "game");

    // On the viewport: a new top-level object at the drop point.
    editor::PlacedModel p = editor::placeModel(doc, outside / "robot.gltf", std::nullopt, {1}, {4, 5, 6});
    CHECK(p.error.empty() && p.path == editor::ObjectPath{1});
    CHECK(doc.historySize() == 1 && doc.scene().objects.size() == 2);
    const splash::Object* root = doc.object({1});
    CHECK(root && root->name == "robot" && !root->mesh && root->children.size() == 1);
    CHECK(root && near(root->transform.position.x, 4) && near(root->transform.position.y, 5) &&
          near(root->transform.position.z, 6));
    const splash::Object* body = doc.object({1, 0});
    const splash::Object* arm = doc.object({1, 0, 0});
    CHECK(body && body->name == "Body" && body->mesh && body->mesh->mesh == "meshes/robot/Body.mesh" &&
          body->mesh->materials.size() == 1);
    CHECK(body && near(body->transform.position.x, -1));
    CHECK(arm && arm->name == "Arm" && arm->mesh && arm->mesh->mesh == "meshes/robot/Arm.mesh" &&
          arm->children.empty());
    CHECK(arm && near(arm->transform.position.x, -0.5f) && near(arm->transform.position.y, 1) &&
          near(arm->transform.position.z, 2));
    CHECK(arm && near(arm->transform.rotation.y, -0.70710678f) && near(arm->transform.rotation.w, 0.70710678f));
    CHECK(fs::is_regular_file(proj / "models" / "robot.gltf"));  // adopted
    const editor::MeshInfo* mi = doc.mesh("meshes/robot/Arm.mesh");
    CHECK(mi && mi->status == editor::AssetStatus::Ok && mi->triangles == 1);
    // The editor's own composition over the node meshes gives the baked mesh, placed.
    {
        splash::Mesh baked = splash::loadMesh(proj / "meshes" / "robot" / "robot.mesh");
        std::vector<splash::Vec3> got;
        splash::Mat34 rootWorld;
        for (const splash::FlatObject& fo : splash::flatten(doc.scene())) {
            if (fo.object == root) rootWorld = fo.localToWorld;
            if (!fo.object->mesh || fo.object == doc.object({0})) continue;
            for (const splash::Vec3& v : splash::loadMesh(proj / fo.object->mesh->mesh).positions)
                got.push_back(fo.localToWorld.point(v));
        }
        bool same = got.size() == baked.positions.size() && got.size() == 6;
        for (size_t i = 0; same && i < got.size(); ++i) {
            splash::Vec3 w = rootWorld.point(baked.positions[i]);
            same = std::fabs(w.x - got[i].x) < 1e-4f && std::fabs(w.y - got[i].y) < 1e-4f &&
                   std::fabs(w.z - got[i].z) < 1e-4f;
        }
        CHECK(same);
    }
    // One undo takes the whole tree away, redo brings it back.
    CHECK(doc.undo());
    CHECK(doc.scene().objects.size() == 1 && !doc.canUndo());
    CHECK(doc.redo());
    CHECK(doc.object({1, 0, 0}) && doc.object({1, 0, 0})->name == "Arm");

    // On a scene tree row: a child of that row's object, at its origin.
    p = editor::placeModel(doc, outside / "robot.gltf", std::nullopt, {0, 0}, {0, 0, 0});
    CHECK(p.error.empty() && doc.historySize() == 2);
    CHECK(doc.object({0, 0}) && doc.object({0, 0})->name == "robot" && doc.object({0, 0, 0, 0}) &&
          doc.object({0, 0, 0, 0})->name == "Arm");
    CHECK(doc.undo() && doc.object({0})->children.empty());

    // A second drop at the top level is named apart from the first.
    p = editor::placeModel(doc, outside / "robot.gltf", std::nullopt, {2}, {0, 0, 0});
    CHECK(doc.object({2}) && doc.object({2})->name == "robot (2)");
    CHECK(doc.undo());

    // On the Model field: the object's model is replaced by the baked mesh.
    p = editor::placeModel(doc, outside / "robot.gltf", editor::ObjectPath{0}, {}, {});
    CHECK(p.error.empty() && doc.object({0})->mesh->mesh == "meshes/robot/robot.mesh" &&
          doc.object({0})->children.empty());
    CHECK(doc.undo() && doc.object({0})->mesh->mesh.empty());

    // A model of one node is one object drawing the baked mesh.
    p = editor::placeModel(doc, outside / "tri.obj", std::nullopt, {2}, {0, 0, 0});
    CHECK(p.error.empty() && doc.object({2}) && doc.object({2})->mesh &&
          doc.object({2})->mesh->mesh == "meshes/tri/tri.mesh" && doc.object({2})->children.empty());

    // A file that does not import changes nothing.
    std::ofstream(outside / "junk.glb") << "junk";
    size_t before = doc.historySize();
    p = editor::placeModel(doc, outside / "junk.glb", std::nullopt, {3}, {0, 0, 0});
    CHECK(!p.error.empty() && doc.historySize() == before && !fs::exists(proj / "models" / "junk.glb"));
}

// #311: a model of one node that is moved (a cube exported from a level) is
// placed with the node's pivot: the object draws the node's own mesh and
// carries the node's transform on top of the drop point, every vertex where
// the baked mesh placed the old way has it. A reimport keeps a transform the
// user gave it, and Merge meshes swapping the mesh moves nothing.
void testPlaceOneNodeModel() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = g_outDir / "placeonenode";
    fs::remove_all(dir, ec);
    fs::path proj = dir / "game", outside = dir / "downloads";
    fs::create_directories(proj, ec);
    fs::create_directories(outside, ec);
    // Cube: moved 5 along X and 1 up, turned 90 degrees about Y, scaled 2
    // along X, drawing the triangle (0,0,0) (1,0,0) (0,1,0) in `red`.
    auto cubeGltf = [](float x, float red) {
        return std::string(R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
"nodes":[{"name":"Cube","mesh":0,"translation":[)") +
               std::to_string(x) + R"(,1,0],"rotation":[0,0.70710678,0,0.70710678],"scale":[2,1,1]}],
"materials":[{"pbrMetallicRoughness":{"baseColorFactor":[)" +
               std::to_string(red) + R"(,0,0,1]}}],
"meshes":[{"primitives":[{"attributes":{"POSITION":0},"material":0}]}],
"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}],
"bufferViews":[{"buffer":0,"byteLength":36}],
"buffers":[{"byteLength":36,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}]})";
    };
    std::ofstream(outside / "cube.gltf") << cubeGltf(5, 1);
    const fs::path cube = proj / "models" / "cube.gltf";
    editor::Document doc;
    doc.reset(splash::Scene{}, proj, "game");

    // Where an object's mesh (and, with `kids`, its children's) is in the world.
    auto world = [&](const splash::Object* o, bool kids = false) {
        std::vector<splash::Vec3> out;
        std::vector<splash::FlatObject> flat = splash::flatten(doc.scene());
        for (size_t i = 0; i < flat.size(); ++i) {
            if (flat[i].object != o) continue;
            for (const splash::Vec3& v : splash::loadMesh(proj / o->mesh->mesh).positions)
                out.push_back(flat[i].localToWorld.point(v));
        }
        for (size_t c = 0; kids && c < o->children.size(); ++c)
            for (const splash::FlatObject& fo : flat)
                if (fo.object == &o->children[c]) out.push_back(fo.worldPosition);
        return out;
    };
    auto same = [](const std::vector<splash::Vec3>& a, const std::vector<splash::Vec3>& b) { return samePoints(a, b); };

    // (a) Dropped at (4, 5, 6): the node's transform on top of the drop point.
    const splash::Vec3 drop{4, 5, 6};
    editor::PlacedModel p = editor::placeModel(doc, outside / "cube.gltf", std::nullopt, {0}, drop);
    CHECK(p.error.empty() && p.model.nodes.size() == 1 && doc.historySize() == 1);
    const splash::Object* root = doc.object({0});
    CHECK(root && root->name == "cube" && root->children.empty() && root->mesh &&
          root->mesh->mesh == "meshes/cube/Cube_2.mesh" && !root->skin);
    CHECK(root && root->mesh && root->mesh->materials.size() == 1 && near(root->mesh->materials[0].color[0], 1));
    const splash::Transform node = p.model.nodes[0].transform;
    CHECK(near(node.position.x, -5) && near(node.position.y, 1));  // the .mesh space mirrors X
    CHECK(root && nearV(root->transform.position, node.position + drop) &&
          near(root->transform.rotation.y, node.rotation.y) && near(root->transform.rotation.w, node.rotation.w) &&
          nearV(root->transform.scale, node.scale));
    CHECK(root && near(root->transform.position.x, -1) && near(root->transform.scale.x, 2));
    // The old way: the baked mesh drawn at the drop point.
    std::vector<splash::Vec3> baked;
    for (const splash::Vec3& v : splash::loadMesh(proj / "meshes" / "cube" / "cube.mesh").positions)
        baked.push_back(v + drop);
    const std::vector<splash::Vec3> placed = world(root);
    CHECK(placed.size() == 3 && same(placed, baked));
    // As a child of another object, `drop` is in its space: the same holds there.
    {
        splash::Object holder = named("Holder");
        holder.transform.position = {1, 2, 3};
        doc.insertObject({1}, holder);
        CHECK(editor::placeModel(doc, outside / "cube.gltf", std::nullopt, {1, 0}, drop).error.empty());
        std::vector<splash::Vec3> under;
        for (const splash::Vec3& v : baked) under.push_back(v + splash::Vec3{1, 2, 3});
        CHECK(doc.object({1, 0}) && same(world(doc.object({1, 0})), under));
        CHECK(doc.undo() && doc.undo() && doc.scene().objects.size() == 1);
    }

    // (b) Moved and turned by the user, then reimported from a file where
    // the cube moved and changed colour: the materials follow, the
    // transform the user gave stays.
    root = doc.object({0});
    CHECK(root && same(world(root), placed));
    splash::Transform mine = root->transform;
    mine.position = {10, 0, -3};
    mine.rotation = {0, 0, 0.38268343f, 0.92387953f};
    doc.edit({0}, [&](splash::Object& o) { o.transform = mine; });
    std::ofstream(outside / "cube.gltf") << cubeGltf(7, 0.5f);
    editor::Reimported re = editor::reimportModel(doc, cube);
    root = doc.object({0});
    CHECK(re.error.empty() && root && root->mesh && root->mesh->mesh == "meshes/cube/Cube_2.mesh");
    CHECK(root && root->mesh && root->mesh->materials.size() == 1 && near(root->mesh->materials[0].color[0], 0.5f));
    CHECK(root && root->transform.position == mine.position && root->transform.rotation.z == mine.rotation.z &&
          root->transform.scale == mine.scale);
    // Back where the import put it, for the rest.
    std::ofstream(outside / "cube.gltf") << cubeGltf(5, 1);
    CHECK(editor::reimportModel(doc, cube).error.empty());
    doc.edit({0}, [&](splash::Object& o) {
        o.transform.position = node.position + drop, o.transform.rotation = node.rotation;
    });
    root = doc.object({0});
    CHECK(root && same(world(root), baked));

    // (c) Skinned, merged or not moved: the baked mesh, as before.
    {
        splash::ImportedModel skinned;
        skinned.mesh = "meshes/rig/rig.mesh";
        skinned.skinned = true;
        skinned.nodes.push_back({});
        skinned.nodes[0].name = "Body";
        skinned.nodes[0].transform.position = {5, 0, 0};
        skinned.nodes[0].mesh = "meshes/rig/Body.mesh";
        skinned.nodes[0].skinned = true;
        splash::Object o = editor::modelObject(skinned, "rig");
        CHECK(o.mesh && o.mesh->mesh == "meshes/rig/rig.mesh" && o.transform.position == splash::Vec3{} &&
              o.children.empty());
        splash::ImportSettings merged;
        merged.mergeMeshes = true;
        o = editor::modelObject(p.model, "cube", merged);
        CHECK(o.mesh && o.mesh->mesh == "meshes/cube/cube.mesh" && o.transform.position == splash::Vec3{} &&
              o.children.empty());
        splash::ImportedModel still = p.model;
        still.nodes[0].transform = {};
        o = editor::modelObject(still, "cube");
        CHECK(o.mesh && o.mesh->mesh == "meshes/cube/cube.mesh" && o.transform.position == splash::Vec3{});
        // Placed with Merge meshes on in its sidecar: the baked mesh at the drop point.
        splash::ImportSettings rs = splash::loadImportSettings(cube);
        rs.mergeMeshes = true;
        splash::saveImportSettings(cube, rs);
        p = editor::placeModel(doc, cube, std::nullopt, {1}, drop);
        CHECK(p.error.empty() && doc.object({1}) && doc.object({1})->mesh &&
              doc.object({1})->mesh->mesh == "meshes/cube/cube.mesh" && doc.object({1})->transform.position == drop);
        CHECK(doc.object({1}) && same(world(doc.object({1})), baked));
        CHECK(doc.undo());
        rs.mergeMeshes = false;
        splash::saveImportSettings(cube, rs);
    }

    // (d) An object drawing the baked mesh (a project from before) is left
    // as it is by a reimport: mesh, transform, and so where it is drawn.
    splash::Object old = named("Old");
    old.transform.position = {-2, 0, 1};
    old.transform.scale = {1, 3, 1};
    old.mesh.emplace();
    old.mesh->mesh = "meshes/cube/cube.mesh";
    doc.insertObject({1}, old);
    const std::vector<splash::Vec3> oldWorld = world(doc.object({1}));
    re = editor::reimportModel(doc, cube);
    CHECK(re.error.empty() && doc.object({1}) && doc.object({1})->mesh->mesh == "meshes/cube/cube.mesh" &&
          doc.object({1})->transform.position == old.transform.position &&
          doc.object({1})->transform.scale == old.transform.scale);
    CHECK(doc.object({1}) && same(world(doc.object({1})), oldWorld));

    // (e) Merge meshes on: the placed cube draws the baked mesh, its
    // transform taken back to the drop point, nothing moves (a child neither).
    splash::Object kid = named("Lamp");
    kid.transform.position = {0, 2, 0};
    doc.insertObject({0, 0}, kid);
    // One the user scaled so that no transform keeps it in place: left as it is.
    p = editor::placeModel(doc, cube, std::nullopt, {2}, drop);
    CHECK(p.error.empty() && doc.object({2}) && doc.object({2})->mesh->mesh == "meshes/cube/Cube_2.mesh");
    doc.edit({2}, [](splash::Object& o) { o.transform.scale = {2, 3, 1}; });
    // And an old object scaled evenly and turned, which can take the node's pivot.
    splash::Object older = named("Older");
    older.transform.position = {3, 0, 0};
    older.transform.rotation = {0.38268343f, 0, 0, 0.92387953f};
    older.transform.scale = {2, 2, 2};
    older.mesh.emplace();
    older.mesh->mesh = "meshes/cube/cube.mesh";
    doc.insertObject({3}, older);
    const std::vector<splash::Vec3> before = world(doc.object({0}), true), oldBefore = world(doc.object({1})),
                                    shearBefore = world(doc.object({2})), olderBefore = world(doc.object({3}));
    splash::ImportSettings rs = splash::loadImportSettings(cube);
    rs.mergeMeshes = true;
    splash::saveImportSettings(cube, rs);
    re = editor::reimportModel(doc, cube, false);
    root = doc.object({0});
    CHECK(re.error.empty() && root && root->mesh && root->mesh->mesh == "meshes/cube/cube.mesh" &&
          root->children.size() == 1);
    CHECK(root && nearV(root->transform.position, drop) && near(root->transform.rotation.w, 1) &&
          nearV(root->transform.scale, {1, 1, 1}));
    CHECK(root && same(world(root, true), before));
    CHECK(doc.object({1}) && doc.object({1})->mesh->mesh == "meshes/cube/cube.mesh" &&
          same(world(doc.object({1})), oldBefore));
    CHECK(doc.object({2}) && doc.object({2})->mesh->mesh == "meshes/cube/Cube_2.mesh" &&
          doc.object({2})->transform.scale == splash::Vec3({2, 3, 1}) && same(world(doc.object({2})), shearBefore));
    CHECK(doc.object({3}) && doc.object({3})->mesh->mesh == "meshes/cube/cube.mesh" &&
          same(world(doc.object({3})), olderBefore));
    // Off again: the node's mesh and pivot are back, still nothing moves. An
    // old object goes the same way, since the setting asked for it, unless
    // its scale would shear the node's turn: that one keeps the baked mesh,
    // as does the cube while it holds the lamp (which would need the node's
    // scale undone across its turn).
    rs.mergeMeshes = false;
    splash::saveImportSettings(cube, rs);
    re = editor::reimportModel(doc, cube, true);
    root = doc.object({0});
    CHECK(re.error.empty() && root && root->mesh && root->mesh->mesh == "meshes/cube/cube.mesh" &&
          same(world(root, true), before));
    CHECK(doc.undo());
    CHECK(doc.removeObject({0, 0}) && doc.object({0})->children.empty());
    const std::vector<splash::Vec3> alone = world(doc.object({0}));
    re = editor::reimportModel(doc, cube, true);
    root = doc.object({0});
    CHECK(re.error.empty() && root && root->mesh && root->mesh->mesh == "meshes/cube/Cube_2.mesh");
    CHECK(root && nearV(root->transform.position, node.position + drop) &&
          near(root->transform.rotation.y, node.rotation.y) && nearV(root->transform.scale, node.scale));
    CHECK(root && same(world(root), alone));
    CHECK(doc.object({1}) && doc.object({1})->mesh->mesh == "meshes/cube/cube.mesh" &&
          same(world(doc.object({1})), oldBefore));
    CHECK(doc.object({2}) && same(world(doc.object({2})), shearBefore));
    CHECK(doc.object({3}) && doc.object({3})->mesh->mesh == "meshes/cube/Cube_2.mesh" &&
          same(world(doc.object({3})), olderBefore));
    // One undo step each way.
    CHECK(doc.undo() && doc.object({0}) && doc.object({0})->mesh->mesh == "meshes/cube/cube.mesh");
}

}  // namespace

TEST(ModelPlace, testPlaceModel) { testPlaceModel(); }
TEST(ModelPlace, testPlaceOneNodeModel) { testPlaceOneNodeModel(); }
