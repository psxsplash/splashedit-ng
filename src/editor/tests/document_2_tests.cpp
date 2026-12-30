#include "test_helpers.hh"

using namespace edtest;

namespace {

// The inspector's file fields' Clear (#323): each sets its field back to
// None as one undo step, which undo takes back and redo does again; a field
// that is None already takes no step, nor do a Model and a skin's Clips.
void testClearAssetField() {
    using F = editor::AssetField;
    splash::Scene sc;
    splash::Object a = named("A");
    a.mesh.emplace();
    a.mesh->mesh = "meshes/crate.mesh";
    a.mesh->materials.resize(2);
    a.mesh->materials[0].texture = "textures/crate.png";
    a.mesh->materials[1].texture = "textures/lid.png";
    a.script.emplace().lua = "scripts/a.lua";
    a.trigger.emplace().lua = "scripts/a_trigger.lua";
    a.audio.emplace().clip = "audio/hit.wav";
    a.audio->clipName = "hit";
    a.skin.emplace().clips = {"anims/walk.anim", "anims/run.anim"};
    sc.objects.push_back(a);
    splash::Object b = named("B");
    b.script.emplace().lua = "scripts/b.lua";
    sc.objects.push_back(b);
    sc.objects.push_back(named("C"));
    sc.settings.script = "scripts/scene.lua";
    sc.settings.memCard.icons = {"textures/i0.png", "textures/i1.png", "textures/i2.png"};

    editor::Document d;
    d.reset(sc);
    // The file each field shows.
    CHECK(editor::assetFieldFile(d, F::Model, {0}) == "meshes/crate.mesh");
    CHECK(editor::assetFieldFile(d, F::Texture, {0}, -1) == "textures/crate.png");
    CHECK(editor::assetFieldFile(d, F::Texture, {0}, 1) == "textures/lid.png");
    CHECK(editor::assetFieldFile(d, F::Texture, {0}, 2).empty());
    CHECK(editor::assetFieldFile(d, F::SkinClips, {0}) == "anims/walk.anim");
    CHECK(editor::assetFieldFile(d, F::MemCardIcon, {}, 1) == "textures/i1.png");
    CHECK(editor::assetFieldFile(d, F::Lua, {2}).empty());

    // Clear `f`, then undo and redo: `get` reads the field.
    auto cycle = [&](F f, const editor::ObjectPath& p, int index, const std::function<std::string()>& get,
                     const std::string& was) {
        const size_t steps = d.historySize();
        CHECK(get() == was);
        CHECK(editor::clearAssetField(d, f, p, index));
        CHECK(get().empty());
        CHECK(d.historySize() == steps + 1);
        CHECK(d.dirty());
        CHECK(d.undo());
        CHECK(get() == was);
        CHECK(d.redo());
        CHECK(get().empty());
        // Already None: no step.
        CHECK(!editor::clearAssetField(d, f, p, index));
        CHECK(d.historySize() == steps + 1);
    };
    auto obj = [&]() -> const splash::Object& { return *d.object({0}); };
    // A mesh without a model and a skin without clips stop the export: no Clear.
    CHECK(!editor::assetFieldClearable(F::Model) && !editor::assetFieldClearable(F::SkinClips));
    CHECK(editor::assetFieldClearable(F::Texture) && editor::assetFieldClearable(F::MemCardIcon));
    CHECK(!editor::clearAssetField(d, F::Model, {0}));
    CHECK(!editor::clearAssetField(d, F::SkinClips, {0}));
    CHECK(obj().mesh->mesh == "meshes/crate.mesh" && obj().skin->clips.size() == 2);
    CHECK(d.historySize() == 0 && !d.dirty());
    cycle(F::Texture, {0}, 1, [&] { return obj().mesh->materials[1].texture; }, "textures/lid.png");
    CHECK(obj().mesh->materials[0].texture == "textures/crate.png");  // only that material's
    CHECK(obj().mesh->materials.size() == 2);
    cycle(F::Texture, {0}, -1, [&] { return obj().mesh->materials[0].texture; }, "textures/crate.png");
    cycle(F::Lua, {0}, -1, [&] { return obj().script->lua; }, "scripts/a.lua");
    CHECK(obj().script.has_value());  // the component stays
    cycle(F::TriggerLua, {0}, -1, [&] { return obj().trigger->lua; }, "scripts/a_trigger.lua");
    cycle(F::Clip, {0}, -1, [&] { return obj().audio->clip; }, "audio/hit.wav");
    CHECK(obj().audio->clipName == "hit");
    cycle(F::SceneLua, {}, -1, [&] { return d.scene().settings.script; }, "scripts/scene.lua");
    // An icon frame without an image cannot export: Clear takes the frame out.
    {
        const size_t steps = d.historySize();
        CHECK(editor::clearAssetField(d, F::MemCardIcon, {}, 1));
        CHECK((d.scene().settings.memCard.icons == std::vector<std::string>{"textures/i0.png", "textures/i2.png"}));
        CHECK(d.historySize() == steps + 1);
        CHECK(d.undo());
        CHECK(d.scene().settings.memCard.icons.size() == 3 && d.scene().settings.memCard.icons[1] == "textures/i1.png");
        CHECK(d.redo());
        CHECK(d.scene().settings.memCard.icons.size() == 2);
        CHECK(!editor::clearAssetField(d, F::MemCardIcon, {}, 5));
    }
    // The multi-object inspector: every selected object's script, one step;
    // the one without a file is left as it is.
    {
        const size_t steps = d.historySize();
        d.edit({0}, [](splash::Object& o) { o.script->lua = "scripts/a.lua"; });
        d.endMerge();
        CHECK(editor::clearAssetField(d, F::Lua, {1}, -1, {{0}, {1}, {2}}));
        CHECK(d.object({0})->script->lua.empty() && d.object({1})->script->lua.empty());
        CHECK(!d.object({2})->script);
        CHECK(d.historySize() == steps + 2);
        CHECK(d.undo());
        CHECK(d.object({0})->script->lua == "scripts/a.lua" && d.object({1})->script->lua == "scripts/b.lua");
    }
    // No such object or component: nothing.
    CHECK(!editor::clearAssetField(d, F::Clip, {2}));
    CHECK(!editor::clearAssetField(d, F::Model, {9}));
}

void testStructure() {
    editor::Document d;
    d.reset(sample());
    d.select(editor::ObjectPath{2});  // C
    CHECK(d.removeObject({0}));       // A
    CHECK(d.scene().objects.size() == 2);
    CHECK(d.objectCount() == 3);
    CHECK(d.selected() && d.selected()->name == "C");  // the selection follows C to index 1
    CHECK(d.undo());
    CHECK(d.scene().objects.size() == 3 && d.object({0})->name == "A");
    CHECK(d.objectCount() == 4);

    // Delete the selected object; undo brings it back with its children.
    d.select(editor::ObjectPath{1});
    CHECK(d.removeObject({1}));
    CHECK(!d.selection());
    CHECK(d.undo());
    CHECK(d.object({1})->name == "B" && d.object({1, 0}) && d.object({1, 0})->name == "B1");

    // Duplicate: inserted after the original, numbered, selected, undoable.
    auto p = d.duplicateObject({1});
    CHECK(p && *p == editor::ObjectPath({2}));
    CHECK(d.object({2})->name == "B (2)" && d.object({2, 0}) && d.object({2, 0})->name == "B1");
    CHECK(d.object({3})->name == "C");
    CHECK(d.selected() == d.object({2}));
    auto q = d.duplicateObject({2});
    CHECK(q && d.object(*q)->name == "B (3)");
    CHECK(d.undo() && d.undo());
    CHECK(d.scene().objects.size() == 3 && d.object({2})->name == "C");
    CHECK(d.redo());
    CHECK(d.object({2})->name == "B (2)");

    // Rename through edit().
    d.edit({0}, [](splash::Object& o) { o.name = "Renamed"; });
    CHECK(d.object({0})->name == "Renamed");
    CHECK(d.undo());
    CHECK(d.object({0})->name == "A");

    // Flatten order paths.
    std::vector<editor::ObjectPath> fp = d.flatPaths();
    std::vector<splash::FlatObject> flats = splash::flatten(d.scene());
    CHECK(fp.size() == flats.size());
    for (size_t i = 0; i < fp.size() && i < flats.size(); ++i) CHECK(d.object(fp[i]) == flats[i].object);
}

void testPick() {
    editor::PickMesh m;
    addBox(m, 7, {0, 0, 0}, 1);
    // Hit: straight down the Z axis from z = -5 hits the near face at z = -1.
    auto hit = editor::pickNearest({{0, 0, -5}, {0, 0, 1}}, m);
    CHECK(hit && hit->object == 7 && near(hit->t, 4));
    // Off-centre and oblique still hit.
    hit = editor::pickNearest({{0.9f, -0.9f, -5}, {0, 0, 1}}, m);
    CHECK(hit && hit->object == 7);
    hit = editor::pickNearest({{-4, 3, -4}, {1, -0.75f, 1}}, m);
    CHECK(hit && hit->object == 7);
    // Miss: beside the box, and pointing away from it.
    CHECK(!editor::pickNearest({{1.5f, 0, -5}, {0, 0, 1}}, m));
    CHECK(!editor::pickNearest({{0, 0, -5}, {0, 0, -1}}, m));
    CHECK(!editor::pickNearest({{0, 2, -5}, {0, 0, 1}}, m));
    // From inside the box the far side counts (both faces).
    hit = editor::pickNearest({{0, 0, 0}, {0, 0, 1}}, m);
    CHECK(hit && near(hit->t, 1));

    // With the Scene view's back-face cull, a triangle picks only from the
    // side its face normal, cross(b - a, c - a), points to: the side drawn.
    // Two: one at z = 0 facing -Z, one at z = 2 facing +Z.
    editor::PickMesh tri;
    tri.positions = {{-1, -1, 0}, {-1, 1, 0}, {1, -1, 0}, {-1, -1, 2}, {1, -1, 2}, {-1, 1, 2}};
    tri.ranges = {{3, 0, 1}, {4, 1, 1}};
    hit = editor::pickNearest({{-0.5f, -0.5f, -5}, {0, 0, 1}}, tri, true);
    CHECK(hit && hit->object == 3 && near(hit->t, 5));
    hit = editor::pickNearest({{-0.5f, -0.5f, 5}, {0, 0, -1}}, tri, true);
    CHECK(hit && hit->object == 4 && near(hit->t, 3));
    // From between them each sees the other's back: nothing picks.
    CHECK(!editor::pickNearest({{-0.5f, -0.5f, 1}, {0, 0, 1}}, tri, true));
    CHECK(!editor::pickNearest({{-0.5f, -0.5f, 1}, {0, 0, -1}}, tri, true));
    // Without the cull both faces pick, as before.
    hit = editor::pickNearest({{-0.5f, -0.5f, 1}, {0, 0, 1}}, tri);
    CHECK(hit && hit->object == 4 && near(hit->t, 1));
    CHECK(editor::rayTriangle({{-0.5f, -0.5f, -5}, {0, 0, 1}}, tri.positions[0], tri.positions[1], tri.positions[2],
                              true));
    CHECK(!editor::rayTriangle({{-0.5f, -0.5f, 5}, {0, 0, -1}}, tri.positions[0], tri.positions[1], tri.positions[2],
                               true));

    // Nearest of two: a second box behind the first along the ray, added
    // first and last so the order in the soup cannot decide.
    editor::PickMesh two;
    addBox(two, 2, {0, 0, 6}, 1);
    addBox(two, 1, {0, 0, 0}, 1);
    hit = editor::pickNearest({{0, 0, -5}, {0, 0, 1}}, two);
    CHECK(hit && hit->object == 1 && near(hit->t, 4));
    hit = editor::pickNearest({{0, 0, 12}, {0, 0, -1}}, two);
    CHECK(hit && hit->object == 2 && near(hit->t, 5));
    // A ray that only passes the far box.
    hit = editor::pickNearest({{0, 5, 6}, {0, -1, 0}}, two);
    CHECK(hit && hit->object == 2);

    // Sphere (scene icons).
    auto s = editor::raySphere({{0, 0, -5}, {0, 0, 1}}, {0, 0, 0}, 0.5f);
    CHECK(s && near(*s, 4.5f));
    CHECK(!editor::raySphere({{1, 0, -5}, {0, 0, 1}}, {0, 0, 0}, 0.5f));
}

// A Trigger box in world space is the axis-aligned bounds of the turned,
// scaled box: the splashpack stores it and the viewport draws it.
void testTriggerWorldBox() {
    splash::Object o;
    o.trigger = splash::TriggerComponent{};
    o.trigger->size = {2, 4, 6};
    const float s45 = std::sqrt(0.5f);
    splash::FlatObject fo{&o,
                          {1, 2, 3},
                          splash::Quat{0, s45, 0, s45},
                          {1, 1, 1},
                          splash::Mat34::trs({1, 2, 3}, splash::Quat{0, s45, 0, s45}, {1, 1, 1}),
                          true};
    splash::Vec3 mn, mx;
    splash::triggerWorldBox(fo, &mn, &mx);
    auto near = [](splash::Vec3 a, splash::Vec3 b) {
        return std::fabs(a.x - b.x) < 1e-4f && std::fabs(a.y - b.y) < 1e-4f && std::fabs(a.z - b.z) < 1e-4f;
    };
    CHECK(near(mn, {-2, 0, 2}));  // a quarter turn about Y swaps the X and Z extents
    CHECK(near(mx, {4, 4, 4}));
    fo.localToWorld = splash::Mat34::trs({0, 0, 0}, splash::Quat{0, 0, 0, 1}, {2, 1, 0.5f});
    splash::triggerWorldBox(fo, &mn, &mx);
    CHECK(near(mn, {-2, -2, -1.5f}) && near(mx, {2, 2, 1.5f}));  // scale stretches the box
    // Round shapes: a sphere of diameter x under the largest scale, an upright
    // cylinder of diameter x and height y whatever the rotation.
    o.trigger->shape = splash::TriggerShape::Sphere;
    splash::triggerWorldBox(fo, &mn, &mx);
    CHECK(near(mn, {-2, -2, -2}) && near(mx, {2, 2, 2}));
    o.trigger->shape = splash::TriggerShape::Cylinder;
    fo.localToWorld = splash::Mat34::trs({1, 2, 3}, splash::Quat{s45, 0, 0, s45}, {1, 0.5f, 3});
    splash::triggerWorldBox(fo, &mn, &mx);
    CHECK(near(mn, {-2, 1, 0}) && near(mx, {4, 3, 6}));
}

// #370: the Trigger inspector's Index is the box's record in the pack, the
// index onTriggerEnter/onTriggerExit get: exported triggers in hierarchy
// (pre-)order, an off object or one under an off parent left out.
void testTriggerIndexMatchesExport() {
    auto trig = [](const char* name, float x) {
        splash::Object o;
        o.name = name;
        o.transform.position = {x, 0, 0};
        o.trigger = splash::TriggerComponent{};
        return o;
    };
    splash::Scene sc;
    splash::Object hall;
    hall.name = "Hall";
    hall.children.push_back(trig("Door", 40));
    sc.objects.push_back(hall);
    splash::Object off = trig("Off", 20);
    off.active = false;
    sc.objects.push_back(off);
    splash::Object group;
    group.name = "Group";
    group.active = false;
    group.children.push_back(trig("Hidden", -20));
    sc.objects.push_back(group);
    splash::Object gate = trig("Gate", -40);
    gate.startActive = false;  // still exported: its box is there from the start
    sc.objects.push_back(gate);
    sc.objects.push_back(trig("Pit", 0));

    // What the inspector shows, as it asks for it.
    editor::Document d;
    d.reset(sc);
    auto shown = [&](const editor::ObjectPath& p) { return splash::exportedTriggerIndex(d.scene(), d.object(p)); };
    CHECK(shown({0, 0}) == 0);   // Door
    CHECK(shown({3}) == 1);      // Gate
    CHECK(shown({4}) == 2);      // Pit
    CHECK(shown({1}) == -1);     // Off: not exported
    CHECK(shown({2, 0}) == -1);  // Hidden: its parent is off
    CHECK(shown({0}) == -1);     // Hall: no Trigger

    // What the export writes: the trigger records after the header, the Lua
    // table, the game objects and the colliders (tests/splashdiff.py's walk).
    const std::filesystem::path project = g_outDir / "trigindex";
    std::filesystem::remove_all(project);
    std::filesystem::create_directories(project);
    const splash::ExportResult r = splash::exportSplashpack(d.scene(), project, project / "scene.splashpack");
    CHECK(r.ok());
    std::ifstream in(project / "scene.splashpack", std::ios::binary);
    const std::string b((std::istreambuf_iterator<char>(in)), {});
    auto u16 = [&](size_t at) { return unsigned(uint8_t(b[at])) | unsigned(uint8_t(b[at + 1])) << 8; };
    auto i32 = [&](size_t at) { return int32_t(uint32_t(u16(at)) | uint32_t(u16(at + 2)) << 16); };
    // The header is 156 bytes in v25-v27, 160 from v28 (shadows).
    CHECK(b.size() > 160 && u16(2) >= 25);
    if (b.size() <= 160 || u16(2) < 25) return;
    const unsigned count = u16(38);
    const size_t start = (u16(2) >= 28 ? 160 : 156) + size_t(u16(4)) * 8 + size_t(u16(6)) * 92 + size_t(u16(12)) * 32;
    CHECK(count == 3 && b.size() >= start + count * 32);
    if (count != 3 || b.size() < start + count * 32) return;
    // Each record's box centre on X tells its object: Gate -40, Pit 0, Door +40.
    std::vector<std::string> written;
    int64_t far = 0;
    for (unsigned i = 0; i < count; i++)
        far = std::max<int64_t>(far, std::abs(int64_t(i32(start + i * 32)) + i32(start + i * 32 + 12)));
    for (unsigned i = 0; i < count; i++) {
        const size_t at = start + i * 32;
        CHECK(int16_t(u16(at + 24)) == -1 && u16(at + 26) == 0 && i32(at + 28) == 0);  // no script, the pad
        const int64_t cx = int64_t(i32(at)) + i32(at + 12);
        written.push_back(cx < -far / 4 ? "Gate" : cx > far / 4 ? "Door" : "Pit");
    }
    CHECK((written == std::vector<std::string>{"Door", "Gate", "Pit"}));
    for (const char* name : {"Door", "Gate", "Pit"}) {
        const editor::ObjectPath p = std::string(name) == "Door"   ? editor::ObjectPath{0, 0}
                                     : std::string(name) == "Gate" ? editor::ObjectPath{3}
                                                                   : editor::ObjectPath{4};
        const int i = shown(p);
        CHECK(i >= 0 && size_t(i) < written.size() && written[size_t(i)] == name);
    }
}

// A trigger box on a game object moves with it: the record's old padding2 word
// (offset 28) is the game object's index + 1. A bare trigger is no game object,
// so its box stays put (0).
void testTriggerFollowsEntity() {
    namespace fs = std::filesystem;
    const fs::path project = g_outDir / "trigfollow";
    fs::remove_all(project);
    fs::create_directories(project / "scripts");
    std::ofstream(project / "scripts/s.lua") << "function onUpdate(self) end\n";
    splash::Scene sc;
    auto obj = [](const char* name, float x, bool script, bool trigger) {
        splash::Object o;
        o.name = name;
        o.transform.position = {x, 0, 0};
        if (script) o.script.emplace().lua = "scripts/s.lua";
        if (trigger) o.trigger = splash::TriggerComponent{};
        return o;
    };
    sc.objects.push_back(obj("Lever", -40, true, false));  // a game object before the cart's
    sc.objects.push_back(obj("Cart", 40, true, true));
    sc.objects.push_back(obj("Pit", 0, false, true));
    const splash::ExportResult r = splash::exportSplashpack(sc, project, project / "scene.splashpack");
    CHECK(r.ok());
    std::ifstream in(project / "scene.splashpack", std::ios::binary);
    const std::string b((std::istreambuf_iterator<char>(in)), {});
    auto u16 = [&](size_t at) { return unsigned(uint8_t(b[at])) | unsigned(uint8_t(b[at + 1])) << 8; };
    auto i32 = [&](size_t at) { return int32_t(uint32_t(u16(at)) | uint32_t(u16(at + 2)) << 16); };
    CHECK(b.size() > 160 && u16(2) >= 25 && u16(2) < 28);  // none of shadows, backgrounds, shine: 156 bytes
    if (b.size() <= 160 || u16(2) < 25 || u16(2) >= 28) return;
    const size_t objCount = u16(6), objects = 156 + size_t(u16(4)) * 8;
    const size_t start = objects + objCount * 92 + size_t(u16(12)) * 32;
    CHECK(objCount == 2 && u16(38) == 2 && b.size() >= start + 64);
    if (objCount != 2 || u16(38) != 2 || b.size() < start + 64) return;
    // Cart's box: centred on the game object it names.
    const unsigned follow = u16(start + 28);
    CHECK(follow >= 1 && follow <= objCount && u16(start + 30) == 0);
    if (follow < 1 || follow > objCount) return;
    const int64_t cx = (int64_t(i32(start)) + i32(start + 12)) / 2;
    const int64_t ox = i32(objects + 92 * (follow - 1) + 4);
    CHECK(ox > 0 && std::abs(cx - ox) <= 1);
    // Pit's box: fixed in the world.
    CHECK(i32(start + 32 + 28) == 0);
}

// #369: the Project settings tab reads a music track or movie again only
// when the file changes (appears, goes, is written), not every second.
void testFileCache() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "filecache";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const fs::path f = dir / "track.wav";
    auto write = [&](const std::string& bytes) { std::ofstream(f, std::ios::binary) << bytes; };
    editor::FileCache<std::string> cache;
    auto read = [](const fs::path& p) {
        std::ifstream in(p, std::ios::binary);
        return in ? std::string((std::istreambuf_iterator<char>(in)), {}) : std::string("missing");
    };
    CHECK(cache.get(f, read) == "missing" && cache.reads() == 1);
    CHECK(cache.get(f, read) == "missing" && cache.reads() == 1);  // still not there: not read again
    write("abc");
    CHECK(cache.get(f, read) == "abc" && cache.reads() == 2);  // it appeared
    for (int i = 0; i < 5; i++) CHECK(cache.get(f, read) == "abc");
    CHECK(cache.reads() == 2);  // unchanged: kept
    write("abcdef");
    CHECK(cache.get(f, read) == "abcdef" && cache.reads() == 3);  // written: read again
    write("ABCDEF");                                              // same size: the time tells
    fs::last_write_time(f, fs::last_write_time(f) + std::chrono::seconds(2));
    CHECK(cache.get(f, read) == "ABCDEF" && cache.reads() == 4);
    fs::remove(f);
    CHECK(cache.get(f, read) == "missing" && cache.reads() == 5);  // gone
    CHECK(editor::fileStamp(f) == editor::FileStamp{});
}

}  // namespace

// Reparenting keeps the object where it is in the world, follows the paths
// of everything else, and undoes in one step.
void testMove() {
    auto worldOf = [](const editor::Document& d, const std::string& name) {
        for (const splash::FlatObject& fo : splash::flatten(d.scene()))
            if (fo.object->name == name) return fo;
        return splash::FlatObject{};
    };
    auto same = [](splash::Vec3 a, splash::Vec3 b) { return near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z); };
    editor::Document d;
    splash::Scene s = sample();
    // B: moved, turned 90 degrees around Y and scaled 2; C sits elsewhere.
    s.objects[1].transform.position = {10, 0, 0};
    s.objects[1].transform.rotation = {0, 0.70710678f, 0, 0.70710678f};
    s.objects[1].transform.scale = {2, 2, 2};
    s.objects[1].children[0].transform.position = {1, 2, 3};
    s.objects[2].transform.position = {5, 1, -2};
    d.reset(s);
    const splash::FlatObject c0 = worldOf(d, "C");
    const splash::FlatObject b10 = worldOf(d, "B1");

    // C into B: becomes B's second child, same world position.
    d.select(editor::ObjectPath{0});
    d.pin(editor::ObjectPath{0});
    auto to = d.moveObject({2}, {1}, 1);
    CHECK(to && *to == editor::ObjectPath({1, 1}));
    CHECK(d.scene().objects.size() == 2 && d.object({1, 1}) && d.object({1, 1})->name == "C");
    CHECK(same(worldOf(d, "C").worldPosition, c0.worldPosition));
    CHECK(same(worldOf(d, "C").lossyScale, c0.lossyScale));
    {
        // Same rotation (q and -q are the same turn).
        splash::Quat a = worldOf(d, "C").worldRotation, b = c0.worldRotation;
        CHECK(near(std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w), 1));
    }
    CHECK(d.object({1, 1})->transform.scale == splash::Vec3({0.5f, 0.5f, 0.5f}));
    CHECK(d.selected() && d.selected()->name == "C");
    CHECK(d.pinned() && d.object(*d.pinned())->name == "A");  // the pin stays on A
    CHECK(d.undo());
    CHECK(d.object({2}) && d.object({2})->name == "C" && d.object({1})->children.size() == 1);
    CHECK(d.object({2})->transform.position == splash::Vec3({5, 1, -2}));
    CHECK(d.redo());
    CHECK(d.object({1, 1})->name == "C");
    CHECK(d.undo());

    // B1 out to the root, before A: world position kept, B loses its child.
    auto out = d.moveObject({1, 0}, {}, 0);
    CHECK(out && *out == editor::ObjectPath({0}));
    CHECK(d.object({0})->name == "B1" && d.object({2})->name == "B" && d.object({2})->children.empty());
    CHECK(same(worldOf(d, "B1").worldPosition, b10.worldPosition));
    CHECK(same(d.object({0})->transform.position, b10.worldPosition));
    CHECK(d.pinned() && d.object(*d.pinned())->name == "A");  // A moved to index 1, the pin followed
    CHECK(d.undo());
    CHECK(d.object({1, 0}) && d.object({1, 0})->name == "B1");
    CHECK(d.object({1, 0})->transform.position == splash::Vec3({1, 2, 3}));

    // Reorder among siblings: A after C (index counts A still in place).
    auto re = d.moveObject({0}, {}, 3);
    CHECK(re && *re == editor::ObjectPath({2}));
    CHECK(d.object({0})->name == "B" && d.object({2})->name == "A");
    CHECK(d.pinned() && *d.pinned() == editor::ObjectPath({2}));  // the pinned object itself moved
    CHECK(d.undo());

    // Refused: into itself, into its own child, no-op, bad paths.
    size_t steps = d.historySize();
    CHECK(!d.moveObject({1}, {1}, 0));
    CHECK(!d.moveObject({1}, {1, 0}, 0));
    CHECK(!d.moveObject({1}, {}, 1));
    CHECK(!d.moveObject({1}, {}, 2));  // after itself = where it is
    CHECK(!d.moveObject({9}, {}, 0));
    CHECK(!d.moveObject({0}, {7}, 0));
    CHECK(d.historySize() == steps);

    // Expand / collapse all.
    d.setAllExpanded(false);
    CHECK(!d.expanded({1}) && d.expanded({0}) && d.expanded({}));
    d.setAllExpanded(true);
    CHECK(d.expanded({1}));

    // Removing the pinned object clears the pin.
    d.pin(editor::ObjectPath{1});
    CHECK(d.removeObject({1}));
    CHECK(!d.pinned());
}

TEST(Document, testClearAssetField) { testClearAssetField(); }
TEST(Document, testStructure) { testStructure(); }
TEST(Document, testMove) { testMove(); }
TEST(Document, testPick) { testPick(); }
TEST(Document, testTriggerWorldBox) { testTriggerWorldBox(); }
TEST(Document, testTriggerIndexMatchesExport) { testTriggerIndexMatchesExport(); }
TEST(Document, testTriggerFollowsEntity) { testTriggerFollowsEntity(); }
TEST(Document, testFileCache) { testFileCache(); }
