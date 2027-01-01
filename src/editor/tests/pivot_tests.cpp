#include "test_helpers.hh"

using namespace edtest;

namespace {

// #311 half 2: Set pivot. A new origin for the mesh an object draws moves
// nothing: not the object, not another copy of the model, not a child; undo
// and redo swap the files and the transforms together, importing again keeps
// it, Merge meshes swapping the mesh keeps it, and a mesh it cannot keep (no
// sidecar, skinned) or a zero move is refused with nothing written.
void testSetPivot() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = g_outDir / "setpivot";
    fs::remove_all(dir, ec);
    fs::path proj = dir / "game", outside = dir / "downloads";
    fs::create_directories(proj, ec);
    fs::create_directories(outside, ec);
    // Cube: moved 5 along X and 1 up, turned 90 degrees about Y, scaled 2
    // along X, drawing the triangle (0,0,0) (1,0,0) (0,1,0).
    std::ofstream(outside / "cube.gltf") << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
"nodes":[{"name":"Cube","mesh":0,"translation":[5,1,0],"rotation":[0,0.70710678,0,0.70710678],"scale":[2,1,1]}],
"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}],
"bufferViews":[{"buffer":0,"byteLength":36}],
"buffers":[{"byteLength":36,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}]})";
    // Robot: Body (moved, turned about Z, scaled 1 x 2 x 1) holding Arm
    // (moved, turned about Y), each drawing the same triangle.
    std::ofstream(outside / "robot.gltf") << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
"nodes":[{"name":"Body","mesh":0,"translation":[1,0,0],"rotation":[0,0,0.38268343,0.92387953],"scale":[1,2,1],"children":[1]},
 {"name":"Arm","mesh":0,"translation":[0.5,1,2],"rotation":[0,0.70710678,0,0.70710678]}],
"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}],
"bufferViews":[{"buffer":0,"byteLength":36}],
"buffers":[{"byteLength":36,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}]})";
    std::ofstream(outside / "tri.obj") << "v 0 0 0\nv 2 0 0\nv 0 1 4\nf 1 2 3\n";
    const fs::path cube = proj / "models" / "cube.gltf", side = splash::importSettingsPath(cube);
    const std::string node = "meshes/cube/Cube_2.mesh", baked = "meshes/cube/cube.mesh";
    editor::Document doc;
    doc.reset(splash::Scene{}, proj, "game");
    auto bytes = [](const fs::path& f) { return fileBytes(f); };
    // Where an object's mesh (and, with `kids`, its children) is in the world.
    auto world = [&](const editor::ObjectPath& path, bool kids = false) {
        std::vector<splash::Vec3> out;
        const splash::Object* o = doc.object(path);
        if (!o) return out;
        std::vector<splash::FlatObject> flat = splash::flatten(doc.scene());
        for (const splash::FlatObject& fo : flat)
            if (fo.object == o && o->mesh)
                for (const splash::Vec3& v : splash::loadMesh(proj / o->mesh->mesh).positions)
                    out.push_back(fo.localToWorld.point(v));
        for (size_t c = 0; kids && c < o->children.size(); ++c)
            for (const splash::FlatObject& fo : flat)
                if (fo.object == &o->children[c]) out.push_back(fo.worldPosition);
        return out;
    };
    auto same = [](const std::vector<splash::Vec3>& a, const std::vector<splash::Vec3>& b) { return samePoints(a, b); };
    auto bounds = [&](const std::string& mesh) { return splash::loadMesh(proj / mesh).bounds(); };
    auto sameTransform = [](const splash::Transform& a, const splash::Transform& b) {
        return a.position == b.position && a.scale == b.scale && a.rotation.x == b.rotation.x &&
               a.rotation.y == b.rotation.y && a.rotation.z == b.rotation.z && a.rotation.w == b.rotation.w;
    };
    auto pivotOf = [&](const fs::path& model, const std::string& mesh) -> std::optional<splash::Vec3> {
        splash::ImportSettings s = splash::loadImportSettings(model);
        auto it = s.pivots.find(mesh);
        if (it == s.pivots.end()) return std::nullopt;
        return it->second;
    };

    // The sidecar keeps pivots, and writes the key only with one.
    {
        const fs::path m = proj / "models" / "probe.gltf";
        fs::create_directories(m.parent_path(), ec);
        splash::ImportSettings s;
        splash::saveImportSettings(m, s);
        CHECK(bytes(splash::importSettingsPath(m)).find("pivots") == std::string::npos);
        s.pivots["meshes/probe/probe.mesh"] = {0.5f, -1.25f, 3};
        s.pivots["meshes/probe/Leg.mesh"] = {0, 2, 0};
        splash::saveImportSettings(m, s);
        splash::ImportSettings back = splash::loadImportSettings(m);
        CHECK(back.pivots.size() == 2 && back.pivots["meshes/probe/probe.mesh"] == splash::Vec3({0.5f, -1.25f, 3}) &&
              back.pivots["meshes/probe/Leg.mesh"] == splash::Vec3({0, 2, 0}) && back.extra.empty());
        std::ofstream(splash::importSettingsPath(m)) << R"({"pivots": {"meshes/probe/probe.mesh": [1, 2]}})";
        bool threw = false;
        try {
            splash::loadImportSettings(m);
        } catch (const std::exception& e) {
            threw = std::string(e.what()).find("probe.gltf.import.json") != std::string::npos;
        }
        CHECK(threw);
        fs::remove(splash::importSettingsPath(m), ec);
    }

    // (a) The one-node cube, twice, the first holding a lamp; Bottom centre on the first.
    CHECK(editor::placeModel(doc, outside / "cube.gltf", std::nullopt, {0}, {4, 5, 6}).error.empty());
    CHECK(editor::placeModel(doc, cube, std::nullopt, {1}, {-3, 0, 2}).error.empty());
    doc.edit({1}, [](splash::Object& o) { o.transform.rotation = {0, 0, 0.38268343f, 0.92387953f}; });
    splash::Object lamp = named("Lamp");
    lamp.transform.position = {0, 2, 0.5f};
    doc.insertObject({0, 0}, lamp);
    CHECK(doc.object({0}) && doc.object({0})->mesh && doc.object({0})->mesh->mesh == node);
    CHECK(doc.object({1}) && doc.object({1})->mesh && doc.object({1})->mesh->mesh == node);
    const std::vector<splash::Vec3> w0 = world({0}, true), w1 = world({1});
    const splash::Transform t0 = doc.object({0})->transform, t1 = doc.object({1})->transform,
                            tl = doc.object({0, 0})->transform;
    // Not while an object drawing the mesh has levels of detail, which have its origin.
    {
        splash::Scene with = doc.scene();
        with.objects[1].mesh->lods = {{"lods/cube_1.mesh", 20, false, {}}};
        editor::Document other;
        other.reset(with, proj, "game");
        CHECK(editor::pivotBlocker(other, {0}).find("levels of detail") != std::string::npos);
    }
    const std::string meshBefore = bytes(proj / node), sideBefore = bytes(side);
    const size_t steps = doc.historySize();
    std::string err;
    CHECK(editor::pivotBlocker(doc, {0}).empty());
    CHECK(editor::setPivot(doc, {0}, editor::PivotMode::BottomCentre, {}, &err) && err.empty());
    CHECK(doc.historySize() == steps + 1);
    CHECK(same(world({0}, true), w0) && same(world({1}), w1));
    splash::Bounds b = bounds(node);
    CHECK(near(b.min().y, 0) && near(b.center.x, 0) && near(b.center.z, 0));
    CHECK(pivotOf(cube, node).has_value() && !pivotOf(cube, baked));
    const std::string meshAfter = bytes(proj / node), sideAfter = bytes(side);
    CHECK(meshAfter != meshBefore && sideAfter != sideBefore);

    // (b) Undo: transforms, mesh and sidecar as they were; redo: as set.
    CHECK(doc.undo());
    CHECK(sameTransform(doc.object({0})->transform, t0) && sameTransform(doc.object({1})->transform, t1) &&
          sameTransform(doc.object({0, 0})->transform, tl));
    CHECK(bytes(proj / node) == meshBefore && bytes(side) == sideBefore);
    CHECK(same(world({0}, true), w0) && same(world({1}), w1));
    CHECK(doc.redo());
    CHECK(bytes(proj / node) == meshAfter && bytes(side) == sideAfter);
    CHECK(same(world({0}, true), w0) && same(world({1}), w1));

    // (c) Imported again: the pivot stays, and so does everything.
    CHECK(editor::reimportModel(doc, cube).error.empty());
    CHECK(same(world({0}, true), w0) && same(world({1}), w1));
    b = bounds(node);
    CHECK(near(b.min().y, 0) && near(b.center.x, 0) && pivotOf(cube, node).has_value());

    // (i) A zero move, or the pivot already there: refused, nothing written.
    size_t now = doc.historySize();
    err.clear();
    CHECK(!editor::setPivot(doc, {0}, editor::PivotMode::Custom, {0, 0, 0}, &err) && !err.empty());
    CHECK(!editor::setPivot(doc, {1}, editor::PivotMode::BottomCentre, {}, &err));
    CHECK(doc.historySize() == now && bytes(proj / node) == meshAfter && bytes(side) == sideAfter);
    // Custom, from the second copy: a point in the mesh as it is now.
    CHECK(editor::setPivot(doc, {1}, editor::PivotMode::Custom, {0.25f, 0.5f, 0}, &err));
    CHECK(same(world({0}, true), w0) && same(world({1}), w1));
    b = bounds(node);
    CHECK(near(b.min().y, -0.5f) && near(b.center.x, -0.25f));
    CHECK(pivotOf(cube, node) && near(pivotOf(cube, node)->y, 0.5f));  // 0 + 0.5: the moves add up

    // (g) Merge meshes on: both copies swap to the baked mesh, nothing moves.
    splash::ImportSettings rs = splash::loadImportSettings(cube);
    rs.mergeMeshes = true;
    splash::saveImportSettings(cube, rs);
    CHECK(editor::reimportModel(doc, cube, false).error.empty());
    CHECK(doc.object({0})->mesh->mesh == baked && doc.object({1})->mesh->mesh == baked);
    CHECK(same(world({0}, true), w0) && same(world({1}), w1));
    // (e) Centre on the baked mesh as well, then imported again.
    CHECK(editor::setPivot(doc, {1}, editor::PivotMode::Centre, {}, &err));
    CHECK(same(world({0}, true), w0) && same(world({1}), w1));
    b = bounds(baked);
    CHECK(nearV(b.center, {0, 0, 0}, 1e-4f) && pivotOf(cube, baked).has_value());
    CHECK(editor::reimportModel(doc, cube).error.empty());
    CHECK(same(world({0}, true), w0) && same(world({1}), w1));
    // Off again with both meshes pivoted: the second copy goes back to the
    // node mesh (the first keeps the baked one for its lamp, as without a
    // pivot), and nothing moves.
    rs = splash::loadImportSettings(cube);
    rs.mergeMeshes = false;
    splash::saveImportSettings(cube, rs);
    CHECK(editor::reimportModel(doc, cube, true).error.empty());
    CHECK(doc.object({1})->mesh->mesh == node);
    CHECK(same(world({0}, true), w0) && same(world({1}), w1));
    // And on once more, from the node mesh to the pivoted baked mesh.
    rs.mergeMeshes = true;
    splash::saveImportSettings(cube, rs);
    CHECK(editor::reimportModel(doc, cube, false).error.empty());
    CHECK(doc.object({1})->mesh->mesh == baked);
    CHECK(same(world({0}, true), w0) && same(world({1}), w1));
    rs.mergeMeshes = false;
    splash::saveImportSettings(cube, rs);
    CHECK(editor::reimportModel(doc, cube, true).error.empty());
    CHECK(same(world({0}, true), w0) && same(world({1}), w1));

    // (e) A one-node model that is not moved draws the baked mesh: Centre.
    CHECK(editor::placeModel(doc, outside / "tri.obj", std::nullopt, {2}, {7, 0, 1}).error.empty());
    CHECK(doc.object({2}) && doc.object({2})->mesh && doc.object({2})->mesh->mesh == "meshes/tri/tri.mesh");
    const std::vector<splash::Vec3> w2 = world({2});
    CHECK(editor::setPivot(doc, {2}, editor::PivotMode::Centre, {}, &err));
    CHECK(same(world({2}), w2) && nearV(bounds("meshes/tri/tri.mesh").center, {0, 0, 0}, 1e-4f));
    CHECK(editor::reimportModel(doc, proj / "models" / "tri.obj").error.empty());
    CHECK(same(world({2}), w2) && nearV(bounds("meshes/tri/tri.mesh").center, {0, 0, 0}, 1e-4f));

    // (f) A tree: Body, holding Arm and a user's tag, gets a pivot.
    CHECK(editor::placeModel(doc, outside / "robot.gltf", std::nullopt, {3}, {0, 0, -4}).error.empty());
    const editor::ObjectPath body{3, 0}, arm{3, 0, 0};
    CHECK(doc.object(body) && doc.object(body)->name == "Body" && doc.object(arm) && doc.object(arm)->name == "Arm");
    splash::Object tag = named("Tag");
    tag.transform.position = {0.5f, 0.5f, 0.5f};
    doc.insertObject({3, 0, 1}, tag);
    const fs::path robot = proj / "models" / "robot.gltf";
    const std::vector<splash::Vec3> wb = world(body, true), wa = world(arm);
    CHECK(editor::setPivot(doc, body, editor::PivotMode::Custom, {0.5f, 0.25f, 0}, &err));
    CHECK(same(world(body, true), wb) && same(world(arm), wa));
    CHECK(pivotOf(robot, "meshes/robot/Body.mesh") && !pivotOf(robot, "meshes/robot/Arm.mesh"));
    editor::Reimported re = editor::reimportModel(doc, robot);
    CHECK(re.error.empty());
    CHECK(same(world(body, true), wb) && same(world(arm), wa));
    // The node transforms the import made are the ones setPivot left.
    CHECK(re.model.nodes.size() == 2 &&
          nearV(doc.object(body)->transform.position, re.model.nodes[0].transform.position) &&
          nearV(doc.object(arm)->transform.position, re.model.nodes[1].transform.position));
    // A second copy placed now draws where the first does, offset by the drop point.
    CHECK(editor::placeModel(doc, robot, std::nullopt, {4}, {0, 0, -4}).error.empty());
    CHECK(same(world({4, 0}), world(body)) && same(world({4, 0, 0}), wa));
    CHECK(doc.undo());

    // (h) A skinned mesh, and a mesh no import wrote: refused, nothing written.
    {
        const fs::path rigs = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "skinimport";
        fs::copy_file(rigs / "rig_host.gltf", outside / "rig_host.gltf", ec);
        CHECK(editor::placeModel(doc, outside / "rig_host.gltf", std::nullopt, {4}, {0, 0, 0}).error.empty());
        editor::ObjectPath skinned;
        for (const editor::ObjectPath& p : doc.flatPaths())
            if (p.size() > 1 && p[0] == 4 && doc.object(p)->mesh && doc.object(p)->skin) skinned = p;
        CHECK(!skinned.empty());
        const fs::path rig = proj / "models" / "rig_host.gltf";
        const std::string rigSide = bytes(splash::importSettingsPath(rig));
        now = doc.historySize();
        err.clear();
        CHECK(!skinned.empty() && !editor::pivotBlocker(doc, skinned).empty());
        CHECK(!skinned.empty() && !editor::setPivot(doc, skinned, editor::PivotMode::Centre, {}, &err) && !err.empty());
        CHECK(doc.historySize() == now && bytes(splash::importSettingsPath(rig)) == rigSide);

        fs::create_directories(proj / "meshes", ec);
        splash::Mesh hand;
        hand.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
        hand.submeshes = {{0, 1, 2}};
        splash::saveMesh(hand, proj / "meshes" / "hand.mesh");
        const std::string handBytes = bytes(proj / "meshes" / "hand.mesh");
        splash::Object h = named("Hand");
        h.mesh.emplace();
        h.mesh->mesh = "meshes/hand.mesh";
        doc.insertObject({5}, h);
        now = doc.historySize();
        err.clear();
        CHECK(!editor::pivotBlocker(doc, {5}).empty());
        CHECK(!editor::setPivot(doc, {5}, editor::PivotMode::Centre, {}, &err) && !err.empty());
        CHECK(doc.historySize() == now && bytes(proj / "meshes" / "hand.mesh") == handBytes &&
              !fs::exists(proj / "meshes" / "hand.mesh.import.json") &&
              !fs::exists(proj / "meshes" / "hand.import.json"));
        // An object with no mesh at all.
        CHECK(!editor::setPivot(doc, {3}, editor::PivotMode::Centre, {}, &err) && doc.historySize() == now);
    }
}

// #316: Set pivot keeps the mesh in place in every scene and prefab file of
// the project too, not only in the open scene: another scene drawing it
// directly and through prefab instances, a prefab drawing it at its root and
// one drawing it deeper down, and instances of both in the open scene.
// Undo puts every file back byte for byte; a file that does not draw the
// mesh is never written; one that cannot be read stops it, nothing changed.
namespace pivotfiles {
namespace fs = std::filesystem;

struct Project {
    fs::path proj, outside;
    std::string mesh;  // the cube's node mesh
};

std::string bytes(const fs::path& f) {
    std::ifstream in(f, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

// Every vertex of every object drawing `mesh` in `s` (instances filled in)
// where it is in the world, and every child of one where it is.
std::vector<splash::Vec3> worldIn(const Project& p, const splash::Scene& s) {
    std::vector<splash::Vec3> out;
    const std::vector<splash::Vec3> verts = splash::loadMesh(p.proj / p.mesh).positions;
    const std::vector<splash::FlatObject> flat = splash::flatten(s);
    for (const splash::FlatObject& fo : flat) {
        if (!fo.object->mesh || fo.object->mesh->mesh != p.mesh) continue;
        for (const splash::Vec3& v : verts) out.push_back(fo.localToWorld.point(v));
        for (const splash::Object& c : fo.object->children)
            for (const splash::FlatObject& g : flat)
                if (g.object == &c) out.push_back(g.worldPosition);
    }
    return out;
}

// The same for a scene or prefab file as it is on disk.
std::vector<splash::Vec3> worldInFile(const Project& p, const std::string& rel) {
    splash::Scene s;
    if (rel.ends_with(".prefab"))
        s.objects.push_back(splash::loadPrefab(p.proj / rel).root);
    else
        s = splash::loadScene(p.proj / rel);
    splash::resolvePrefabs(s, p.proj);
    return worldIn(p, s);
}

bool same(const std::vector<splash::Vec3>& a, const std::vector<splash::Vec3>& b) {
    bool ok = !a.empty() && a.size() == b.size();
    for (size_t i = 0; ok && i < a.size(); ++i) ok = nearV(a[i], b[i], 1e-4f);
    if (!ok) {
        std::fprintf(stderr, "  %zu vs %zu points\n", a.size(), b.size());
        for (size_t i = 0; i < a.size() && i < b.size(); ++i)
            std::fprintf(stderr, "  %zu: (%g %g %g) vs (%g %g %g)\n", i, a[i].x, a[i].y, a[i].z, b[i].x, b[i].y,
                         b[i].z);
    }
    return ok;
}

splash::Object drawing(const char* name, const std::string& mesh, splash::Vec3 at, splash::Quat rot,
                       splash::Vec3 scale) {
    splash::Object o = named(name);
    o.mesh.emplace();
    o.mesh->mesh = mesh;
    o.transform.position = at;
    o.transform.rotation = rot;
    o.transform.scale = scale;
    return o;
}

splash::Object instance(const char* name, const std::string& prefab, splash::Vec3 at, splash::Quat rot) {
    splash::Object o = named(name);
    o.prefab = prefab;
    o.transform.position = at;
    o.transform.rotation = rot;
    return o;
}

// A project with the cube imported, drawn in the open scene (saved as
// main.scene), in levels/second.scene, in two prefabs, and not at all in
// other.scene (dated an hour back, so a rewrite shows in its time).
Project make(const char* name, editor::Document& doc) {
    std::error_code ec;
    Project p;
    const fs::path dir = g_outDir / name;
    fs::remove_all(dir, ec);
    p.proj = dir / "game";
    p.outside = dir / "downloads";
    fs::create_directories(p.proj / "levels", ec);
    fs::create_directories(p.proj / "prefabs", ec);
    fs::create_directories(p.outside, ec);
    std::ofstream(p.outside / "cube.gltf") << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
"nodes":[{"name":"Cube","mesh":0,"translation":[5,1,0],"rotation":[0,0.70710678,0,0.70710678],"scale":[2,1,1]}],
"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}],
"bufferViews":[{"buffer":0,"byteLength":36}],
"buffers":[{"byteLength":36,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}]})";
    doc.reset(splash::Scene{}, p.proj, "main");
    CHECK(editor::placeModel(doc, p.outside / "cube.gltf", std::nullopt, {0}, {4, 5, 6}).error.empty());
    CHECK(doc.object({0}) && doc.object({0})->mesh);
    p.mesh = doc.object({0}) && doc.object({0})->mesh ? doc.object({0})->mesh->mesh : std::string();
    const splash::Quat turnY{0, 0.38268343f, 0, 0.92387953f}, turnZ{0, 0, 0.38268343f, 0.92387953f};

    // A prefab drawing the cube at its root, holding a tag.
    splash::Object root = drawing("Crate", p.mesh, {1, 2, 3}, turnZ, {1, 1, 2});
    splash::Object tag = named("Tag");
    tag.transform.position = {0, 1, 0};
    root.children.push_back(tag);
    splash::savePrefab({root, {}}, p.proj / "prefabs" / "crate.prefab");
    // A prefab drawing it deeper down: Post > Head (the cube) > Bulb.
    splash::Object post = named("Post");
    post.transform.position = {0, 0, 1};
    splash::Object head = drawing("Head", p.mesh, {0, 3, 0}, turnY, {2, 1, 1});
    splash::Object bulb = named("Bulb");
    bulb.transform.position = {0.5f, 0.5f, 0};
    head.children.push_back(bulb);
    post.children.push_back(head);
    splash::savePrefab({post, {}}, p.proj / "prefabs" / "lamppost.prefab");

    // Another scene: the cube with a child, both prefabs placed, and an object without it.
    splash::Scene second;
    splash::Object rock = drawing("Rock", p.mesh, {-2, 0, 5}, turnY, {1, 2, 3});
    splash::Object moss = named("Moss");
    moss.transform.position = {0.25f, 1, 0};
    rock.children.push_back(moss);
    second.objects.push_back(rock);
    second.objects.push_back(instance("Crate1", "prefabs/crate.prefab", {7, 0, 0}, turnY));
    second.objects.push_back(instance("Lamp1", "prefabs/lamppost.prefab", {0, 0, -7}, turnZ));
    second.objects.push_back(named("Empty"));
    splash::saveScene(second, p.proj / "levels" / "second.scene");
    // A scene that does not draw the cube.
    splash::Scene other;
    other.objects.push_back(named("Alone"));
    splash::saveScene(other, p.proj / "other.scene");
    fs::last_write_time(p.proj / "other.scene", fs::file_time_type::clock::now() - std::chrono::hours(1), ec);

    // Instances of both in the open scene, which is saved.
    std::string err;
    CHECK(doc.insertPrefab({1}, "prefabs/crate.prefab", {3, 0, 1}, &err));
    CHECK(doc.insertPrefab({2}, "prefabs/lamppost.prefab", {-3, 0, 1}, &err));
    CHECK(!doc.save().has_value());
    return p;
}

}  // namespace pivotfiles

// The Scene view's selection outline after Pivot > Centre (#387): the
// outline's box (the mesh's cached local bounds through the object's
// transform) stays on the mesh the view draws, not where the old bounds put it
// from the new origin; and again after undo.
void testPivotOutline() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = g_outDir / "pivotoutline";
    fs::remove_all(dir, ec);
    fs::path proj = dir / "game", outside = dir / "downloads";
    fs::create_directories(proj, ec);
    fs::create_directories(outside, ec);
    std::ofstream(outside / "cube.gltf") << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
"nodes":[{"name":"Cube","mesh":0,"translation":[5,1,0],"rotation":[0,0.70710678,0,0.70710678],"scale":[2,1,1]}],
"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}],
"bufferViews":[{"buffer":0,"byteLength":36}],
"buffers":[{"byteLength":36,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}]})";
    editor::Document doc;
    doc.reset(splash::Scene{}, proj, "game");
    CHECK(editor::placeModel(doc, outside / "cube.gltf", std::nullopt, {0}, {4, 5, 6}).error.empty());
    const splash::Object* o = doc.object({0});
    CHECK(o && o->mesh && !o->mesh->mesh.empty());
    if (!o || !o->mesh) return;
    const std::string mesh = o->mesh->mesh;
    editor::MeshBoundsCache cache;
    // The outline's box, and the world AABB of the triangles as drawn.
    auto boxes = [&](splash::Vec3* lo, splash::Vec3* hi, splash::Vec3* dlo, splash::Vec3* dhi) {
        for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
            if (fo.object == doc.object({0})) {
                const std::optional<splash::Bounds>& lb = cache.local(doc, mesh);
                if (!lb) return false;
                editor::worldBox(*lb, fo.localToWorld, lo, hi);
                const std::vector<splash::Vec3> pos = splash::loadMesh(proj / mesh).positions;
                for (size_t i = 0; i < pos.size(); ++i) {
                    const splash::Vec3 w = fo.localToWorld.point(pos[i]);
                    *dlo = i == 0 ? w : splash::vmin(*dlo, w);
                    *dhi = i == 0 ? w : splash::vmax(*dhi, w);
                }
                return !pos.empty();
            }
        return false;
    };
    auto onMesh = [&](const char* when) {
        splash::Vec3 lo{}, hi{}, dlo{}, dhi{};
        const bool ok = boxes(&lo, &hi, &dlo, &dhi) && nearV(lo, dlo, 1e-4f) && nearV(hi, dhi, 1e-4f);
        if (!ok)
            std::fprintf(stderr, "  %s: outline (%g %g %g)-(%g %g %g), mesh (%g %g %g)-(%g %g %g)\n", when, lo.x, lo.y,
                         lo.z, hi.x, hi.y, hi.z, dlo.x, dlo.y, dlo.z, dhi.x, dhi.y, dhi.z);
        return ok;
    };
    CHECK(onMesh("placed"));
    const splash::Vec3 before = doc.object({0})->transform.position;
    std::string err;
    CHECK(editor::setPivot(doc, {0}, editor::PivotMode::Centre, {}, &err) && err.empty());
    CHECK(!nearV(doc.object({0})->transform.position, before, 1e-4f));
    CHECK(onMesh("after Pivot > Centre"));
    CHECK(doc.undo());
    CHECK(onMesh("after undo"));
    // Read again only when the assets changed: placed, set, undone.
    const unsigned reads = cache.reads();
    CHECK(onMesh("unchanged") && cache.reads() == reads);
}

void testSetPivotOtherFiles() {
    using namespace pivotfiles;
    editor::Document doc;
    const Project p = make("setpivotfiles", doc);
    const std::vector<std::string> files = {"main.scene", "levels/second.scene", "prefabs/crate.prefab",
                                            "prefabs/lamppost.prefab", "other.scene"};
    const std::vector<std::string> drawn = {"levels/second.scene", "prefabs/crate.prefab", "prefabs/lamppost.prefab"};
    std::map<std::string, std::string> before;
    std::map<std::string, std::vector<splash::Vec3>> world;
    for (const std::string& f : files) before[f] = bytes(p.proj / f);
    for (const std::string& f : drawn) world[f] = worldInFile(p, f);
    const auto otherTime = std::filesystem::last_write_time(p.proj / "other.scene");
    // The open scene: the cube, the crate instance (its root draws it) and the lamppost's head.
    const std::vector<splash::Vec3> open = worldIn(p, doc.scene());
    CHECK(open.size() == 3 + 4 + 4);
    CHECK(world["levels/second.scene"].size() == 3 * 4);
    const splash::Transform crateAt = doc.object({1})->transform;

    const size_t steps = doc.historySize();
    std::string err;
    CHECK(editor::pivotBlocker(doc, {0}).empty());
    CHECK(editor::setPivot(doc, {0}, editor::PivotMode::BottomCentre, {}, &err) && err.empty());
    if (!err.empty()) std::fprintf(stderr, "  setPivot: %s\n", err.c_str());
    CHECK(doc.historySize() == steps + 1);
    const splash::Bounds b = splash::loadMesh(p.proj / p.mesh).bounds();
    CHECK(near(b.min().y, 0) && near(b.center.x, 0) && near(b.center.z, 0));
    // Nothing moved, anywhere: the open scene (instances showing their
    // rewritten prefabs) and every file drawing the cube.
    CHECK(same(worldIn(p, doc.scene()), open));
    for (const std::string& f : drawn) CHECK(same(worldInFile(p, f), world[f]));
    // The crate instance moved where it is placed, its root drawing the cube.
    CHECK(!nearV(doc.object({1})->transform.position, crateAt.position, 1e-4f));
    std::map<std::string, std::string> after;
    for (const std::string& f : files) after[f] = bytes(p.proj / f);
    for (const std::string& f : drawn) CHECK(after[f] != before[f]);
    // The open scene's own file waits for its save; a file without the cube is never written.
    CHECK(after["main.scene"] == before["main.scene"]);
    CHECK(after["other.scene"] == before["other.scene"] &&
          std::filesystem::last_write_time(p.proj / "other.scene") == otherTime);

    // Undo: every file byte for byte, and still nothing moved.
    CHECK(doc.undo());
    for (const std::string& f : files) CHECK(bytes(p.proj / f) == before[f]);
    CHECK(same(worldIn(p, doc.scene()), open));
    for (const std::string& f : drawn) CHECK(same(worldInFile(p, f), world[f]));
    CHECK(nearV(doc.object({1})->transform.position, crateAt.position, 1e-6f));
    // Redo: as set.
    CHECK(doc.redo());
    for (const std::string& f : files) CHECK(bytes(p.proj / f) == after[f]);
    CHECK(same(worldIn(p, doc.scene()), open));
    for (const std::string& f : drawn) CHECK(same(worldInFile(p, f), world[f]));
    CHECK(std::filesystem::last_write_time(p.proj / "other.scene") == otherTime);

    // Saved, and opened again from disk: the open scene is in place too.
    CHECK(!doc.save().has_value());
    editor::Document again;
    CHECK(!again.load(p.proj, "main.scene").has_value());
    CHECK(same(worldIn(p, again.scene()), open));
}

void testSetPivotBrokenFile() {
    using namespace pivotfiles;
    editor::Document doc;
    const Project p = make("setpivotbroken", doc);
    std::ofstream(p.proj / "levels" / "broken.scene") << "{\"format\": \"splashedit-ng/scene\", \"objects\": [";
    const std::filesystem::path model = p.proj / "models" / "cube.gltf";
    const std::vector<std::string> files = {"main.scene",
                                            "levels/second.scene",
                                            "prefabs/crate.prefab",
                                            "prefabs/lamppost.prefab",
                                            "other.scene",
                                            "levels/broken.scene",
                                            p.mesh,
                                            splash::importSettingsPath(model).lexically_relative(p.proj).string()};
    std::map<std::string, std::string> before;
    for (const std::string& f : files) before[f] = bytes(p.proj / f);
    const std::vector<splash::Vec3> open = worldIn(p, doc.scene());
    const splash::Transform t0 = doc.object({0})->transform, t1 = doc.object({1})->transform;
    const size_t steps = doc.historySize();
    std::string err;
    CHECK(!editor::setPivot(doc, {0}, editor::PivotMode::BottomCentre, {}, &err));
    CHECK(err.find("levels/broken.scene") != std::string::npos);
    if (err.find("levels/broken.scene") == std::string::npos) std::fprintf(stderr, "  error: %s\n", err.c_str());
    CHECK(doc.historySize() == steps);
    for (const std::string& f : files) CHECK(bytes(p.proj / f) == before[f]);
    CHECK(doc.object({0})->transform.position == t0.position && doc.object({1})->transform.position == t1.position);
    CHECK(same(worldIn(p, doc.scene()), open));
    // A prefab file that is not one stops it the same way.
    std::filesystem::remove(p.proj / "levels" / "broken.scene");
    std::ofstream(p.proj / "prefabs" / "notone.prefab") << "{\"format\": \"splashedit-ng/scene\"}";
    err.clear();
    CHECK(!editor::setPivot(doc, {0}, editor::PivotMode::BottomCentre, {}, &err));
    CHECK(err.find("prefabs/notone.prefab") != std::string::npos);
    CHECK(doc.historySize() == steps);
    for (const std::string& f : files)
        if (f != "levels/broken.scene") CHECK(bytes(p.proj / f) == before[f]);
    // Gone, it goes through, and a Unity (YAML) prefab beside ours is left alone.
    std::filesystem::remove(p.proj / "prefabs" / "notone.prefab");
    const std::string unity = "%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n--- !u!1 &1\nGameObject:\n  m_Name: Crate\n";
    std::ofstream(p.proj / "prefabs" / "unity.prefab", std::ios::binary) << unity;
    err.clear();
    CHECK(editor::setPivot(doc, {0}, editor::PivotMode::BottomCentre, {}, &err));
    if (!err.empty()) std::fprintf(stderr, "  setPivot with a Unity prefab: %s\n", err.c_str());
    CHECK(bytes(p.proj / "prefabs" / "unity.prefab") == unity);
    CHECK(same(worldIn(p, doc.scene()), open));
}

void testSetPivotPrefabMode() {
    using namespace pivotfiles;
    editor::Document doc;
    const Project p = make("setpivotprefabmode", doc);
    // The crate open from the main scene, which draws the cube itself: refused.
    std::string err;
    CHECK(!doc.openPrefab("prefabs/crate.prefab").has_value() && doc.inPrefabMode());
    const std::string crateBytes = bytes(p.proj / "prefabs" / "crate.prefab");
    const std::string why = editor::pivotBlocker(doc, {0});
    CHECK(why.find("close the prefab first") != std::string::npos);
    size_t steps = doc.historySize();
    CHECK(!editor::setPivot(doc, {0}, editor::PivotMode::BottomCentre, {}, &err) && !err.empty());
    CHECK(doc.historySize() == steps && bytes(p.proj / "prefabs" / "crate.prefab") == crateBytes);
    CHECK(doc.closePrefab());

    // Open from other.scene, which does not draw it: the prefab moves in
    // memory, the other files on disk, and main.scene, not open, on disk too.
    editor::Document side;
    CHECK(!side.load(p.proj, "other.scene").has_value());
    CHECK(!side.openPrefab("prefabs/crate.prefab").has_value());
    const std::vector<splash::Vec3> crate = worldIn(p, side.scene()), second = worldInFile(p, "levels/second.scene"),
                                    main = worldInFile(p, "main.scene");
    const std::string otherBytes = bytes(p.proj / "other.scene"), mainBytes = bytes(p.proj / "main.scene");
    CHECK(editor::pivotBlocker(side, {0}).empty());
    err.clear();
    CHECK(editor::setPivot(side, {0}, editor::PivotMode::Centre, {}, &err));
    if (!err.empty()) std::fprintf(stderr, "  setPivot: %s\n", err.c_str());
    CHECK(same(worldIn(p, side.scene()), crate));
    // The open prefab waits for its save, as an open scene does; until then
    // the files placing it show its old content where they place it now.
    CHECK(bytes(p.proj / "prefabs" / "crate.prefab") == crateBytes);
    CHECK(bytes(p.proj / "main.scene") != mainBytes && bytes(p.proj / "other.scene") == otherBytes);
    CHECK(!side.save().has_value());
    CHECK(same(worldInFile(p, "levels/second.scene"), second) && same(worldInFile(p, "main.scene"), main));
}

}  // namespace

TEST(Pivot, testSetPivot) { testSetPivot(); }
TEST(Pivot, testPivotOutline) { testPivotOutline(); }
TEST(Pivot, testSetPivotOtherFiles) { testSetPivotOtherFiles(); }
TEST(Pivot, testSetPivotBrokenFile) { testSetPivotBrokenFile(); }
TEST(Pivot, testSetPivotPrefabMode) { testSetPivotPrefabMode(); }
