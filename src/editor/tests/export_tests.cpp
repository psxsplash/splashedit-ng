#include "editor/build_features.hh"
#include "luascan.hh"
#include "test_helpers.hh"
#include "triggernames.hh"

using namespace edtest;

namespace {

// What the Add object / Add component pickers offer, and how search ranks it.
void testCatalog() {
    using editor::ComponentKind;
    std::vector<std::pair<const char*, const char*>> items;
    for (const editor::ObjectPreset& p : editor::presets()) items.push_back({p.label, p.keywords});
    auto first = [&](const char* q) {
        std::vector<int> r = editor::rank(q, items);
        return r.empty() ? std::string() : std::string(editor::presets()[r[0]].label);
    };
    CHECK(editor::rank("", items).size() == items.size());
    CHECK(editor::rank("   ", items).size() == items.size());
    CHECK(first("") == "Empty");             // empty query keeps the list order
    CHECK(first("lig") == "Point light");    // word prefix inside the label
    CHECK(first("POINT") == "Point light");  // case-insensitive
    CHECK(first("sfx") == "Audio clip");     // keyword
    CHECK(first("tbx") == "Trigger box");    // letters in order
    CHECK(first("Inter") == "Interactable");
    CHECK(editor::rank("zzq", items).empty());  // nothing matches
    // A label prefix outranks a keyword hit: "mesh" is the Mesh preset, not one tagged "model".
    CHECK(first("mesh") == "Mesh");

    // Components: dependencies, cascade on removal, no double add.
    splash::Object o;
    o.name = "Crate";
    CHECK(editor::cannotAdd(o, ComponentKind::Collider) == "Needs a Mesh");
    CHECK(!editor::addComponent(o, ComponentKind::Collider) && !o.collider);
    CHECK(!editor::addComponent(o, ComponentKind::Skin) && !o.skin);
    CHECK(editor::addComponent(o, ComponentKind::Mesh) && o.mesh);
    CHECK(editor::cannotAdd(o, ComponentKind::Mesh) == "Already added");
    CHECK(!editor::addComponent(o, ComponentKind::Mesh));
    CHECK(editor::addComponent(o, ComponentKind::Collider));
    CHECK(o.collider && o.collider->kind == splash::ColliderKind::Static);
    CHECK(editor::addComponent(o, ComponentKind::Skin) && o.skin);
    CHECK(editor::addComponent(o, ComponentKind::Audio) && o.audio && o.audio->clipName == "Crate");
    CHECK(editor::removeComponent(o, ComponentKind::Mesh));
    CHECK(!o.mesh && !o.collider && !o.skin && o.audio);
    CHECK(!editor::removeComponent(o, ComponentKind::Mesh));
    for (const editor::ComponentInfo& c : editor::components()) {
        splash::Object m;
        m.mesh.emplace();
        if (c.kind != ComponentKind::Mesh) CHECK(editor::addComponent(m, c.kind) && editor::hasComponent(m, c.kind));
        CHECK(editor::removeComponent(m, c.kind) && !editor::hasComponent(m, c.kind));
    }

    // New objects take a free Unity-style name among their siblings.
    splash::Scene sc = sample();
    sc.objects.push_back(named("Point light"));
    const editor::ObjectPreset& light = editor::presets()[2];
    CHECK(std::string(light.label) == "Point light");
    splash::Object l2 = editor::makeObject(light, sc.objects);
    CHECK(l2.name == "Point light (2)" && l2.light && !l2.mesh);
    sc.objects.push_back(l2);
    CHECK(editor::uniqueName("Point light", sc.objects) == "Point light (3)");
    CHECK(editor::uniqueName("Empty", sc.objects) == "Empty");

    // Through the document: one undo step each way.
    editor::Document d;
    d.reset(sample());
    CHECK(d.edit({0}, [](splash::Object& ob) { editor::addComponent(ob, ComponentKind::Trigger); }));
    CHECK(d.object({0})->trigger);
    CHECK(d.undo() && !d.object({0})->trigger);
    CHECK(d.insertObject({3}, editor::makeObject(editor::presets()[0], d.scene().objects)));
    CHECK(d.object({3}) && d.object({3})->name == "Empty" && d.selection() == editor::ObjectPath{3});
    CHECK(d.undo() && !d.object({3}));
}

// Export stats: a dry run writes nothing and reports the sizes a real export
// writes; SPU use follows psxsplash's allocator, recomputed here from the .spu.
void testExportStats() {
    namespace fs = std::filesystem;
    const fs::path src = SPLASHEDIT_SOURCE_DIR;
    const fs::path project = src / "examples" / "courtyard";
    splash::Scene scene = splash::loadScene(project / "courtyard.scene");
    for (const char* clip : {"short11.wav", "sine22.wav"}) {
        splash::Object o = named(clip);
        splash::AudioComponent a;
        a.clip = (fs::path("..") / ".." / "tests" / "audio" / clip).generic_string();
        a.clipName = clip;
        a.sampleRate = 11025;
        o.audio = a;
        scene.objects.push_back(o);
    }
    const fs::path dir = g_outDir / "stats";
    fs::remove_all(dir);
    fs::create_directories(dir);
    splash::ExportOptions dry;
    dry.dryRun = true;
    splash::ExportResult d = splash::exportSplashpack(scene, project, dir / "scene.splashpack", dry);
    CHECK(d.ok());
    CHECK(fs::is_empty(dir));
    splash::ExportResult r = splash::exportSplashpack(scene, project, dir / "scene.splashpack");
    CHECK(r.ok());
    std::error_code ec;
    CHECK(d.stats.splashpackBytes == fs::file_size(dir / "scene.splashpack", ec));
    CHECK(d.stats.vramFileBytes == fs::file_size(dir / "scene.vram", ec));
    CHECK(d.stats.spuFileBytes == fs::file_size(dir / "scene.spu", ec));
    CHECK(d.stats.framebufferBytes == 320 * 240 * 2 * 2);
    CHECK(d.stats.atlasBytes > 0 && d.stats.triangles > 0);

    // .spu: "SA", u16 count, then per clip u32 size, u16 rate, u8 loop, u8 0, data, align 4.
    std::ifstream in(dir / "scene.spu", std::ios::binary);
    std::vector<unsigned char> b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    size_t end = 0x1010, p = 4;
    int clips = 0;
    while (p + 8 <= b.size()) {
        size_t n = b[p] | b[p + 1] << 8 | b[p + 2] << 16 | size_t(b[p + 3]) << 24;
        end = (end + 15) / 16 * 16 + (n + 15) / 16 * 16;
        p += (8 + n + 3) / 4 * 4;
        clips++;
    }
    CHECK(clips == 2);
    CHECK(d.stats.spuEnd == end);
    CHECK(splash::spuBudget(d.stats).used == end);
    // The list of triangles in view is sized from the header's bvhNodeCount
    // (u16 at offset 32), read back from the written file; bvhTriangleRefCount follows it.
    {
        std::ifstream f(dir / "scene.splashpack", std::ios::binary);
        unsigned char h[36] = {};
        f.read(reinterpret_cast<char*>(h), sizeof h);
        CHECK(f.good());
        uint32_t refs = h[34] | h[35] << 8;
        CHECK(refs > 0);
        CHECK(d.stats.bvhTriangleRefs == refs);
        const uint32_t nodes = h[32] | h[33] << 8;
        CHECK(nodes > 0 && d.stats.visibleListBytes() == 4 * ((nodes + 1) / 2));
    }
    CHECK(splash::ramBudget(d.stats).used ==
          d.stats.rendererBytes() + d.stats.visibleListBytes() +
              std::max({d.stats.splashpackBytes, d.stats.vramFileBytes, d.stats.spuFileBytes}) +
              splash::objectLoadBytes(d.stats) + splash::kEngineLoadBytes);

    // Overrides replace the estimate in the pack and in the RAM meter; an
    // ordering table below the minimum is raised to it.
    CHECK(d.stats.orderingTableSize == d.stats.orderingTableNeed &&
          d.stats.bumpAllocatorSize == d.stats.bumpAllocatorAuto &&
          d.stats.bumpAllocatorAuto <= d.stats.bumpAllocatorNeed);
    scene.settings.orderingTableSize = 10;
    scene.settings.bumpAllocatorSize = 4001;
    splash::ExportResult o = splash::exportSplashpack(scene, project, dir / "scene.splashpack", dry);
    CHECK(o.ok());
    CHECK(o.stats.orderingTableSize == splash::kOtMin);
    CHECK(o.stats.bumpAllocatorSize == 4004);
    CHECK(o.stats.orderingTableNeed == d.stats.orderingTableNeed);
    CHECK(o.stats.rendererBytes() == 2 * (splash::kOtMin + 1) * 4 + 2 * 4004);
    CHECK(o.stats.bvhTriangleRefs == d.stats.bvhTriangleRefs);
    CHECK(splash::ramBudget(o.stats).used ==
          o.stats.rendererBytes() + o.stats.visibleListBytes() +
              std::max({o.stats.splashpackBytes, o.stats.vramFileBytes, o.stats.spuFileBytes}) +
              splash::objectLoadBytes(o.stats) + splash::kEngineLoadBytes);
}

// The ordering table is the far clip, so it must reach from wherever the
// camera can be to the farthest vertex. The courtyard floor alone
// (x -9..9, y -0.2..0, z -9..6 in the world) with the Player Start above one
// corner, a high eye: the far corner is farther from the camera than the
// floor's own diagonal. Then the player off the floor (the camera outside
// every mesh), and a cutscene camera key far away.
void testOrderingTableReach() {
    namespace fs = std::filesystem;
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    const splash::Scene base = splash::loadScene(project / "courtyard.scene");
    splash::Scene scene = base;
    scene.objects.clear();
    for (const splash::Object& o : base.objects) {
        if (o.name == "Environment") {
            splash::Object env = o;
            env.children.erase(std::remove_if(env.children.begin(), env.children.end(),
                                              [](const splash::Object& c) { return c.name != "Floor"; }),
                               env.children.end());
            scene.objects.push_back(env);
        }
        if (o.name == "Player Start") scene.objects.push_back(o);
    }
    CHECK(scene.objects.size() == 2 && scene.objects[0].children.size() == 1);
    splash::Object& player = scene.objects[1];
    CHECK(player.player.has_value());
    if (scene.objects.size() != 2 || !player.player) return;
    splash::ExportOptions dry;
    dry.dryRun = true;
    const fs::path out = g_outDir / "otreach" / "scene.splashpack";
    auto need = [&]() {
        splash::ExportResult r = splash::exportSplashpack(scene, project, out, dry);
        CHECK(r.ok());
        return r.stats.orderingTableNeed;
    };
    const double perMetre = 4096.0 / 100.0;           // gteScaling 100
    auto reach = [&](double x, double y, double z) {  // camera to the farthest floor corner, in GTE units
        double far = 0;
        for (double cx : {-9.0, 9.0})
            for (double cy : {-0.2, 0.0})
                for (double cz : {-9.0, 6.0})
                    far = std::max(far, std::sqrt((cx - x) * (cx - x) + (cy - y) * (cy - y) + (cz - z) * (cz - z)));
        return far * perMetre;
    };
    const double floorDiagonal = std::sqrt(18.0 * 18.0 + 0.2 * 0.2 + 15.0 * 15.0) * perMetre;

    // Over a corner, the eye 10 m over the floor (the camera sits playerHeight over the floor it stands on).
    player.transform.position = {-8.95f, 0.5f, -8.95f};
    player.player->playerHeight = 10.f;
    const uint32_t high = need();
    CHECK(reach(-8.95, 10.0, -8.95) > floorDiagonal + 50);  // the case is real: the diagonal falls short
    CHECK(high >= reach(-8.95, 10.0, -8.95));

    // Off the floor: no floor under it, so the camera is the Player Start raised by its height.
    player.player->playerHeight = 1.8f;
    player.transform.position = {0.f, 0.f, -60.f};
    const uint32_t outside = need();
    CHECK(outside >= reach(0.0, 1.8, -60.0));
    CHECK(outside > floorDiagonal * 2);

    // A cutscene camera key farther still.
    player.transform.position = {0.f, 0.5f, 0.f};
    const uint32_t onFloor = need();
    splash::Cutscene cs;
    cs.name = "flyby";
    splash::CutsceneTrack cam;
    cam.type = splash::TrackType::CameraPosition;
    cam.keyframes.push_back({});
    cam.keyframes.back().value = {0.f, 20.f, 100.f};
    cs.tracks.push_back(cam);
    scene.cutscenes.push_back(cs);
    const uint32_t flyby = need();
    CHECK(onFloor < flyby && flyby >= reach(0.0, 20.0, 100.0));
}

// RAM per game object: the engine's agent state and Lua's tables, measured on
// psxsplash (budget.hh). A scene of many small props fails on the object count
// and says so with its fix; the same geometry in few objects fits.
void testObjectRamBudget() {
    splash::ExportStats s;
    s.gameObjects = 0;
    CHECK(splash::objectLoadBytes(s) == splash::kAgentStateBytes + splash::luaRegistryPeakBytes(0));
    s.gameObjects = 545;
    // 1090 registry entries -> 2048 nodes.
    CHECK(splash::luaRegistryPeakBytes(545) == 2048 * splash::kLuaRegistryNodeBytes * 3 / 2);
    CHECK(splash::objectLoadBytes(s) ==
          546 * splash::kAgentStateBytes + 545 * splash::kLuaObjectBytes + splash::luaRegistryPeakBytes(545));
    // The measured heap after loading that 545-object scene was 1097504 bytes
    // with 795328 from the other terms: the model must not undercount it.
    s.splashpackBytes = 795328;
    CHECK(splash::ramBudget(s).used >= 1097504);
    CHECK(!splash::objectsBindRam(s));
    // The 1257-object scene that ran Lua out of memory, 1078168 bytes before.
    s.gameObjects = 1257;
    s.splashpackBytes = 1078168;
    CHECK(splash::ramBudget(s).used > splash::ramBudget(s).capacity);
    CHECK(splash::objectsBindRam(s));
    const std::string w = splash::objectRamWarning(s);
    CHECK(w.find("1257 objects") != std::string::npos && w.find("Merge props") != std::string::npos);
    // Geometry alone over budget is not the object count's fault.
    s.splashpackBytes = splash::kEngineRamCapacity;
    CHECK(!splash::objectsBindRam(s));
}

// Auto for the primitive buffer: all of a small world, half of the rest of a
// large one, and an eighth of it no less than what is drawn after the world.
void testBumpAllocatorAuto() {
    CHECK(splash::bumpAllocatorAuto(65536 + 500, 65536, 500) == 65536 + 500);
    CHECK(splash::bumpAllocatorAuto(265536 + 500, 265536, 500) == 165536 + 500);
    CHECK(splash::bumpAllocatorAuto(265536 + 25000, 265536, 25000) == 200000);
    CHECK(splash::bumpAllocatorAuto(265536 + 50000, 265536, 50000) == 265536 + 50000);  // never over the worst case
    CHECK(splash::bumpAllocatorAuto(1001, 0, 1001) == 1004);
}

// The RAM meter's capacity is the bundled engine's heap less the stack
// (budget.hh). Measured on psxsplash.ps-exe in pcsx-redux, one 5512-triangle
// scene the meter put at 1241734 bytes booted and ran, one of 6050 triangles
// at 1347438 bytes crashed. That engine's heap started at 0x800c27f0, so on
// this one both scenes have to be smaller by what the start has moved.
void testEngineRamCapacity() {
    CHECK(splash::kEngineHeapStart == 0x800d34a8u);
    CHECK(splash::kEngineStackReserve == 32 * 1024);
    CHECK(splash::kEngineHeapTop == 0x801ffff8u - 32 * 1024);
    splash::ExportStats s;
    const size_t capacity = splash::ramBudget(s).capacity;
    CHECK(capacity == size_t(0x801ffff8u - 0x800d34a8u) - 32 * 1024);
    const size_t moved = splash::kEngineHeapStart - 0x800c27f0u;
    const splash::Budget booted{1241734 - moved, capacity}, crashed{1347438 - moved, capacity};
    CHECK(booted.fraction() < 1.0f);
    CHECK(crashed.fraction() >= 1.0f);
}

// A script on an object with no mesh (the courtyard's Game Logic) ships as a
// game object with no triangles, so the engine still runs it.
void testScriptWithoutMesh() {
    namespace fs = std::filesystem;
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    const fs::path dir = g_outDir / "meshless-script";
    fs::remove_all(dir);
    fs::create_directories(dir);
    auto exportBytes = [&](const splash::Scene& scene, splash::ExportResult& r) {
        r = splash::exportSplashpack(scene, project, dir / "scene.splashpack");
        std::ifstream in(dir / "scene.splashpack", std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    splash::Scene scene = splash::loadScene(project / "courtyard.scene");
    splash::ExportResult with;
    std::string a = exportBytes(scene, with);
    CHECK(with.ok());
    CHECK(a.find("scene-wide game logic") != std::string::npos);
    CHECK(a.find("Game Logic") != std::string::npos);
    std::erase_if(scene.objects, [](const splash::Object& o) { return o.name == "Game Logic"; });
    splash::ExportResult without;
    std::string b = exportBytes(scene, without);
    CHECK(without.ok());
    CHECK(b.find("scene-wide game logic") == std::string::npos);
    CHECK(with.stats.triangles == without.stats.triangles);
}

// The bundled engines run precompiled Lua and have no compiler: the scan
// finds the globals that need one (or a file system), and nothing else.
void testRuntimeLuaScan() {
    auto names = [](const std::string& src) {
        std::vector<std::string> out;
        for (const splash::RuntimeLuaUse& u : splash::runtimeLuaUses(src))
            out.push_back(u.name + ":" + std::to_string(u.line));
        return out;
    };
    using V = std::vector<std::string>;
    CHECK(names("local f = loadstring('return 1')\n") == V({"loadstring:1"}));
    CHECK(names("-- top\n\nload(\"x = 1\")()\ndofile 'a.lua'\nloadfile[[b]]\n") ==
          V({"load:3", "dofile:4", "loadfile:5"}));
    CHECK(names("pcall(load, s)\nlocal ok = _G.loadstring\nlocal d = string.dump(f)\n") ==
          V({"load:1", "loadstring:2", "string.dump:3"}));
    // Not uses: strings, comments, fields, methods, table keys.
    CHECK(
        names("print('load(x)', \"dofile\")\n-- loadstring(s)\n--[==[ load(s)\n]==]\nlocal s = [[load(s)]]\n").empty());
    CHECK(names("Scene.Load(1)\nMemCard.load(0)\nobj:load()\nlocal t = {load = 1, dofile = 2}\nlocal x = t.load\n")
              .empty());
    CHECK(names("local mystring = 1\nlocal d = self.string.dump\n").empty());
    // The script's own load: declared, a parameter, or assigned.
    CHECK(names("local function load(n) end\nload(1)\n").empty());
    CHECK(names("local load = function() end\nload()\n").empty());
    CHECK(names("local a, loadfile = 1, 2\nloadfile()\n").empty());
    CHECK(names("function f(x, dofile) dofile() end\n").empty());
    CHECK(names("function load() end\nload()\n").empty());
    CHECK(names("load = print\nload('hi')\n").empty());
    // Lines count through long strings and escaped newlines.
    CHECK(names("local s = [[\n\n]]\nlocal t = 'a\\\nb'\nloadstring(s)\n") == V({"loadstring:6"}));
    CHECK(names("x = 1..2\nload(s)\n") == V({"load:2"}));

    CHECK(splash::runtimeLuaWarning("scripts/a.lua", {}).empty());
    const std::string w = splash::runtimeLuaWarning(
        "scripts/a.lua", splash::runtimeLuaUses("loadstring(s)\nloadstring(t)\ndofile('x')\n"));
    CHECK(w.rfind("scripts/a.lua: loadstring on line 1, dofile on line 3. ", 0) == 0);
    CHECK(w.find("line 2") == std::string::npos);
    CHECK(w.find("The engine runs precompiled scripts and has no Lua compiler for text at run time") !=
          std::string::npos);
    CHECK(w.find("loadstring of Lua text fails with \"parser not loaded\"") != std::string::npos);
    CHECK(w.find("dofile does not exist on the PS1") != std::string::npos);
    CHECK(w.find("Write that code in a script as a function and call it") != std::string::npos);
    const std::string both = splash::runtimeLuaWarning("b.lua", splash::runtimeLuaUses("load(a) loadstring(b)"));
    CHECK(both.find("load and loadstring of Lua text fail with") != std::string::npos);
}

// UI.DrawTexturedTriangle, Sprite.Create and Sprite.SheetIndex with a literal
// sheet name: the scan finds those calls and only those, and the warning
// names a sheet the scene does not have, once per call and name.
void testSpriteSheetRefScan() {
    auto refs = [](const std::string& src) {
        std::vector<std::string> out;
        for (const splash::SheetNameRef& r : splash::spriteSheetRefs(src))
            out.push_back(r.call + ":" + r.name + ":" + std::to_string(r.line));
        return out;
    };
    using V = std::vector<std::string>;
    CHECK(refs("UI.DrawTexturedTriangle(\"hud\", {0,0}, {8,0}, {0,8}, {0,0}, {8,0}, {0,8})\n") ==
          V({"UI.DrawTexturedTriangle:hud:1"}));
    CHECK(refs("-- x\nlocal s = Sprite.Create('hero')\nlocal i = Sprite.SheetIndex ( \"fx\" )\n") ==
          V({"Sprite.Create:hero:2", "Sprite.SheetIndex:fx:3"}));
    CHECK(refs("Sprite.Create(\"a\\\"b\")") == V({"Sprite.Create:a\"b:1"}));
    // Not literal names: computed, a variable, an index, nothing.
    CHECK(refs("Sprite.Create(\"he\" .. \"ro\")\nSprite.Create(name)\nSprite.Create(0)\nSprite.Create()\n").empty());
    CHECK(refs("UI.DrawTexturedTriangle(sheets[1], p, p, p, uv, uv, uv)\n").empty());
    // Not the calls: strings, comments, fields, other functions.
    CHECK(refs("print('Sprite.Create(\"x\")')\n-- UI.DrawTexturedTriangle(\"x\")\n--[[ Sprite.Create(\"y\") ]]\n")
              .empty());
    CHECK(refs("t.Sprite.Create(\"x\")\nUI.DrawTriangle(\"x\")\nSprite.Destroy(\"x\")\nMySprite.Create(\"x\")\n")
              .empty());

    const std::vector<std::string> sheets = {"hero", "fx"};
    CHECK(splash::spriteSheetRefWarnings(
              "a.lua", splash::spriteSheetRefs("Sprite.Create('hero') UI.DrawTexturedTriangle('fx')"), sheets)
              .empty());
    const std::vector<std::string> w = splash::spriteSheetRefWarnings(
        "scripts/hud.lua",
        splash::spriteSheetRefs(
            "UI.DrawTexturedTriangle('ghost')\nUI.DrawTexturedTriangle('ghost')\nSprite.Create('ghost')\n"),
        sheets);
    CHECK(w.size() == 2);
    if (w.size() == 2) {
        CHECK(
            w[0] ==
            "scripts/hud.lua line 1: UI.DrawTexturedTriangle(\"ghost\"): the scene has no sprite sheet named 'ghost'; "
            "the console draws a magenta triangle instead");
        CHECK(w[1].rfind("scripts/hud.lua line 3: Sprite.Create(\"ghost\"): the scene has no sprite sheet named "
                         "'ghost'; it returns -1",
                         0) == 0);
    }
    const std::vector<std::string> none =
        splash::spriteSheetRefWarnings("b.lua", splash::spriteSheetRefs("Sprite.Create('x')"), {});
    CHECK(none.size() == 1 && none[0].find("add one in the scene inspector's Sprite sheets") != std::string::npos);
}

// TriggerBoxes in a script: which names it uses, the table the export makes,
// and the warnings for a name no Trigger has or more than one has.
void testTriggerBoxNames() {
    auto refs = [](const std::string& src) {
        std::string out;
        for (const splash::TableRef& r : splash::tableRefs(src, "TriggerBoxes"))
            out += r.name + ":" + std::to_string(r.line) + " ";
        return out;
    };
    CHECK(refs("if index == TriggerBoxes.Door then\nTrigger.IsInside(TriggerBoxes['Back yard'])\nend") ==
          "Door:1 Back yard:2 ");
    CHECK(refs("_G.TriggerBoxes.Door") == "Door:1 ");
    // The table used any other way: needed, but no name to check.
    CHECK(refs("local t = TriggerBoxes\nfor k in pairs(TriggerBoxes) do end\nx = TriggerBoxes[name]") == ":1 :2 :3 ");
    CHECK(refs("-- TriggerBoxes.Door\ns = 'TriggerBoxes.Door' my.TriggerBoxes.Door = 1") == "");

    std::vector<splash::Object> objects(4);
    objects[0].name = "Door", objects[1].name = "Back yard", objects[2].name = "Door", objects[3].name = "a\"b";
    std::vector<splash::FlatObject> flat(4);
    std::vector<const splash::FlatObject*> boxes;
    for (size_t i = 0; i < 4; i++) flat[i].object = &objects[i], boxes.push_back(&flat[i]);
    const std::string t = splash::triggerBoxesLua(boxes);
    CHECK(t.find("_G.TriggerBoxes = {\n    Door = 0,\n    [\"Back yard\"] = 1,\n    [\"a\\\"b\"] = 3,\n}\n") !=
          std::string::npos);
    CHECK(splash::triggerBoxesLua({}).find("_G.TriggerBoxes = {\n}\n") != std::string::npos);

    const std::vector<std::string> w = splash::triggerBoxRefWarnings(
        "a.lua",
        splash::tableRefs("f(TriggerBoxes['Back "
                          "yard'])\nf(TriggerBoxes.Dor)\nf(TriggerBoxes.Dor)\nf(TriggerBoxes.Door, TriggerBoxes[i])",
                          "TriggerBoxes"),
        boxes);
    CHECK(w.size() == 2);
    if (w.size() != 2) return;
    CHECK(w[0].rfind("a.lua line 2: TriggerBoxes.Dor: the scene has no Trigger box on an object named 'Dor'", 0) == 0);
    CHECK(w[1].rfind("a.lua line 4: TriggerBoxes.Door: 2 Trigger boxes are on objects named 'Door', and this is the "
                     "first, index 0",
                     0) == 0);
}

// The warning reaches the export: a script naming a missing sheet warns, the
// same script with the sheet in the scene does not.
void testSpriteSheetRefExport() {
    namespace fs = std::filesystem;
    const fs::path src = SPLASHEDIT_SOURCE_DIR;
    const fs::path dir = g_outDir / "sheet_ref_export";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "scripts", ec);
    fs::copy_file(src / "tests" / "sprite" / "hero.png", dir / "hero.png", ec);
    std::ofstream(dir / "scripts/hud.lua", std::ios::binary)
        << "function onUpdate(self)\n  UI.DrawTexturedTriangle(\"hud\", {0,0}, {8,0}, {0,8}, {0,0}, {8,0}, {0,8})\n"
           "  UI.DrawTexturedTriangle(\"hero\", {0,0}, {8,0}, {0,8}, {0,0}, {8,0}, {0,8})\nend\n";
    splash::Scene sc;
    splash::Object o;
    o.name = "Hud";
    o.script = splash::ScriptComponent{"scripts/hud.lua", {}};
    sc.objects = {o};
    splash::SpriteSheet hero;
    hero.name = "hero";
    hero.texture = "hero.png";
    sc.spriteSheets = {hero};
    auto count = [&](const splash::ExportResult& r, const std::string& name) {
        size_t n = 0;
        for (const std::string& w : r.warnings)
            if (w.find("no sprite sheet named '" + name + "'") != std::string::npos) n++;
        return n;
    };
    splash::ExportResult a = splash::exportSplashpack(sc, dir, dir / "a.splashpack");
    for (const std::string& e : a.errors) std::fprintf(stderr, "sheet ref export: %s\n", e.c_str());
    CHECK(a.ok());
    CHECK(count(a, "hud") == 1 && count(a, "hero") == 0);
    bool line = false;
    for (const std::string& w : a.warnings)
        line = line || w.rfind("scripts/hud.lua line 2: UI.DrawTexturedTriangle(\"hud\")", 0) == 0;
    CHECK(line);
    splash::SpriteSheet hud = hero;
    hud.name = "hud";
    sc.spriteSheets.push_back(hud);
    splash::ExportResult b = splash::exportSplashpack(sc, dir, dir / "b.splashpack");
    CHECK(b.ok() && count(b, "hud") == 0);
}

// The scan reaches Problems: the live export (what the Problems popup lists)
// warns about a script that loads Lua text, and not about one that does not.
void testRuntimeLuaProblem() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "runtime_lua_problem";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "scripts", ec);
    std::ofstream(dir / "scripts/door.lua", std::ios::binary)
        << "function onCreate(self)\n  local f = loadstring(\"return 1\")\nend\n";
    std::ofstream(dir / "scripts/lamp.lua", std::ios::binary)
        << "function onCreate(self)\n  print('loadstring')\nend\n";
    splash::Scene sc;
    splash::Object door, lamp;
    door.name = "Door";
    door.script = splash::ScriptComponent{"scripts/door.lua", {}};
    lamp.name = "Lamp";
    lamp.script = splash::ScriptComponent{"scripts/lamp.lua", {}};
    sc.objects = {door, lamp};
    editor::Document d;
    d.reset(sc, dir, "s");
    editor::LiveExport live(0.0);
    live.update(d, 1.0);
    live.update(d, 2.0);
    live.wait();
    CHECK(live.result().has_value());
    if (!live.result()) return;
    size_t door_ = 0, lamp_ = 0;
    for (const std::string& w : live.result()->warnings) {
        if (w.rfind("scripts/door.lua: loadstring on line 2. The engine runs precompiled scripts", 0) == 0) door_++;
        if (w.find("scripts/lamp.lua") != std::string::npos) lamp_++;
    }
    CHECK(door_ == 1 && lamp_ == 0);
    fs::remove_all(dir, ec);
}

// LiveExport: waits for edits to settle, then exports the current revision.
void testLiveExport() {
    const std::filesystem::path project = std::filesystem::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    editor::Document d;
    CHECK(!d.load(project, "courtyard.scene"));
    editor::LiveExport live(0.3);
    live.update(d, 10.0);
    CHECK(!live.busy());
    live.update(d, 10.2);
    CHECK(!live.busy());
    live.update(d, 10.4);
    CHECK(live.busy());
    live.wait();
    CHECK(live.result() && live.result()->ok());
    // The meters' engine: the bundled one's until set, then stamped on the kept results.
    CHECK(splash::ramBudget(live.result()->stats).capacity == splash::kEngineRamCapacity);
    splash::EngineInfo bigger;
    bigger.heapStart = splash::kEngineHeapStart - 0x8000;
    live.setEngine(bigger);
    CHECK(splash::ramBudget(live.result()->stats).capacity == splash::kEngineRamCapacity + 0x8000);
    CHECK(live.lastGood() && live.lastGood()->stats.engine.heapStart == bigger.heapStart);
    live.setEngine({});
    live.setSongs({{"NIGHT", 100, 2000}});
    CHECK(live.result()->stats.songs.size() == 1 && live.lastGood()->stats.songs.size() == 1);
    CHECK(live.resultRevision() == d.revision());
    const size_t before = live.result()->stats.triBytes;
    CHECK(d.duplicateObject({0}));
    live.update(d, 10.5);
    CHECK(!live.busy());
    live.update(d, 10.9);
    CHECK(live.busy());
    live.wait();
    CHECK(live.resultRevision() == d.revision());
    CHECK(live.result()->stats.triBytes > before);
    CHECK(live.result()->stats.songs.size() == 1);  // on the next result too
    live.update(d, 20.0);
    CHECK(!live.busy());  // nothing changed since the last export
}

// What the Problems popup keeps of a build over the build list: every scene's
// tagged message except those the open scene's live export already lists,
// and the status line of a failed build.
void testBuildReport() {
    CHECK(splash::sceneTag(0, 1, "courtyard").empty());
    CHECK(splash::sceneTag(1, 3, "cave") == "scene 1 (cave): ");
    CHECK(splash::sceneTag(2, 3, "") == "scene 2: ");

    splash::ExportResult live;
    live.errors = {"bad mesh"};
    live.warnings = {"no icon"};
    splash::ExportResult build;
    build.errors = {"scene 0 (a): bad mesh", "scene 1 (cave): bad mesh", "Cannot load c.scene: oops"};
    build.warnings = {"scene 0 (a): no icon", "scene 1 (cave): no icon", "scene 0 (a): only in the build"};

    // The open scene is scene 0: its copies of the live messages are left out, nothing else.
    editor::BuildReport r = editor::buildReport("Play", 3, build, std::string("scene 0 (a): "), &live);
    CHECK(r.what == "Play" && r.scenes == 3);
    CHECK(r.errors == std::vector<std::string>({"scene 1 (cave): bad mesh", "Cannot load c.scene: oops"}));
    CHECK(r.warnings == std::vector<std::string>({"scene 1 (cave): no icon", "scene 0 (a): only in the build"}));
    // Open at scene 1 instead: scene 0's copies stay, scene 1's go.
    r = editor::buildReport("Play", 3, build, std::string("scene 1 (cave): "), &live);
    CHECK(r.errors == std::vector<std::string>({"scene 0 (a): bad mesh", "Cannot load c.scene: oops"}));
    CHECK(r.warnings == std::vector<std::string>({"scene 0 (a): no icon", "scene 0 (a): only in the build"}));
    // The open scene is not in the build list, or there is no live export yet: everything stays.
    r = editor::buildReport("Export", 3, build, std::nullopt, &live);
    CHECK(r.errors == build.errors && r.warnings == build.warnings);
    r = editor::buildReport("Export", 3, build, std::string("scene 0 (a): "), nullptr);
    CHECK(r.errors == build.errors && r.warnings == build.warnings);
    // One scene, the open one: untagged, so an exact match is left out.
    splash::ExportResult one;
    one.errors = {"bad mesh", "Cannot write reload.flag"};
    one.warnings = {"no icon"};
    r = editor::buildReport("Run on hardware", 1, one, std::string(), &live);
    CHECK(r.errors == std::vector<std::string>({"Cannot write reload.flag"}) && r.warnings.empty() && !r.empty());
    CHECK(editor::buildReport("Play", 1, splash::ExportResult(), std::string(), &live).empty());

    // A failed build's status line puts the count first.
    CHECK(editor::buildFailure("Play", splash::ExportResult()).empty());
    CHECK(editor::buildFailure("Play", one) == "Play, 2 errors: bad mesh");
    one.errors.pop_back();
    CHECK(editor::buildFailure("Export failed", one) == "Export failed: bad mesh");
}

// The build list and a Play of several scenes: scenes.list round trip, what
// buildScenes makes of missing files and an empty list, exportForPlay writing
// scene_<i> per scene and dropping stale ones, and a live reload of one index.
void testBuildScenes() {
    namespace fs = std::filesystem;
    const fs::path src = SPLASHEDIT_SOURCE_DIR;
    const fs::path project = g_outDir / "multiscene";
    fs::remove_all(project);
    fs::copy(src / "examples" / "courtyard", project, fs::copy_options::recursive);
    fs::create_directories(project / "levels");
    fs::copy_file(project / "courtyard.scene", project / "levels" / fs::path(u8"höhle.scene"));

    // Round trip, '/'-separated and UTF-8; a missing file is an empty list.
    CHECK(editor::loadBuildList(project).empty());
    const std::vector<fs::path> list = {"courtyard.scene", fs::path(u8"levels/höhle.scene"), "gone.scene"};
    CHECK(editor::saveBuildList(project, list));
    CHECK(editor::loadBuildList(project) == list);
    {
        std::ifstream in(project / "scenes.list", std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(text == "courtyard.scene\nlevels/h\xc3\xb6hle.scene\ngone.scene\n");
    }

    // A listed file that is gone is left out; an empty list is the open scene.
    const std::vector<fs::path> built = editor::buildScenes(project, "courtyard.scene");
    CHECK(built.size() == 2 && built[0] == "courtyard.scene" && built[1] == fs::path(u8"levels/höhle.scene"));
    CHECK(editor::saveBuildList(project, {}));
    CHECK(editor::loadBuildList(project).empty());
    CHECK(editor::buildScenes(project, "courtyard.scene") == std::vector<fs::path>{"courtyard.scene"});
    CHECK(editor::saveBuildList(project, {"gone.scene"}));
    CHECK(editor::buildScenes(project, "courtyard.scene") == std::vector<fs::path>{"courtyard.scene"});

    // The open scene comes from memory, the rest from disk; a file that does
    // not load is an error naming it.
    splash::Scene open = splash::loadScene(project / "courtyard.scene");
    open.objects.push_back(named("unsaved"));
    open.settings.fog.enabled = !open.settings.fog.enabled;  // an edit the pack shows
    editor::BuildScenes b = editor::loadBuildScenes(project, built, "courtyard.scene", open);
    CHECK(b.errors.empty() && b.scenes.size() == 2 && b.names.size() == 2 && b.names[1] == "h\xc3\xb6hle");
    CHECK(b.scenes.size() == 2 && b.scenes[0].objects.size() == open.objects.size() &&
          b.scenes[1].objects.size() + 1 == open.objects.size());
    { std::ofstream(project / "broken.scene", std::ios::binary) << "not a scene"; }
    editor::BuildScenes bad =
        editor::loadBuildScenes(project, {"courtyard.scene", "broken.scene"}, "courtyard.scene", open);
    CHECK(bad.errors.size() == 1 && bad.errors[0].find("broken.scene") != std::string::npos);

    // Two scenes: scene_0.* and scene_1.*, and an earlier scene_2 is gone.
    const fs::path dir = g_outDir / "multiplay";
    fs::remove_all(dir);
    fs::create_directories(dir);
    for (const char* ext : {".splashpack", ".vram", ".spu"})
        std::ofstream(dir / (std::string("scene_2") + ext), std::ios::binary) << "old";
    splash::ExportResult r = editor::exportForPlay(b.pointers(), project, dir, b.names);
    CHECK(r.ok());
    for (const char* ext : {".splashpack", ".vram", ".spu"}) {
        CHECK(fs::exists(dir / (std::string("scene_0") + ext)));
        CHECK(fs::exists(dir / (std::string("scene_1") + ext)));
        CHECK(!fs::exists(dir / (std::string("scene_2") + ext)));
    }
    auto bytes = [&](const char* name) { return fileBytes(dir / name); };
    std::error_code ec;
    CHECK(fs::file_size(dir / "scene_0.splashpack", ec) == r.stats.splashpackBytes);
    CHECK(!bytes("scene_1.splashpack").empty() && bytes("scene_1.splashpack") != bytes("scene_0.splashpack"));

    // psxsplash allocates its render buffers once, from scene 0: Play gives it
    // the largest of the build. Scene 1 asking for a bigger ordering table
    // raises scene 0's; scene 0 alone keeps its own.
    {
        splash::Scene deep = b.scenes[1];
        deep.settings.orderingTableSize = int(r.stats.orderingTableSize) + 1000;
        const splash::ExportResult raised =
            editor::exportForPlay({&b.scenes[0], &deep}, project, g_outDir / "multiplay-buffers", b.names);
        CHECK(raised.ok() && raised.stats.orderingTableSize == r.stats.orderingTableSize + 1000 &&
              raised.stats.renderBuffersRaised());
        CHECK(raised.stats.ownOrderingTableSize == r.stats.orderingTableSize &&
              raised.stats.bumpAllocatorSize >= r.stats.bumpAllocatorSize);
        CHECK(!r.stats.renderBuffersRaised() || r.stats.orderingTableSize >= r.stats.ownOrderingTableSize);
        const splash::ExportResult alone = editor::exportForPlay(b.scenes[0], project, g_outDir / "multiplay-alone");
        CHECK(alone.ok() && !alone.stats.renderBuffersRaised());
    }

    // An error names the scene it is in.
    splash::Scene broken = b.scenes[1];
    splash::Object o = named("broken");
    o.mesh = splash::MeshComponent{};
    o.mesh->mesh = "no/such.mesh";
    broken.objects.push_back(o);
    splash::ExportResult e =
        editor::exportForPlay({&b.scenes[0], &broken}, project, g_outDir / "multiplay-bad", b.names);
    CHECK(!e.ok() && e.errors.front().rfind(std::string("scene 1 (") + b.names[1] + "): ", 0) == 0);

    // A live reload of index 1 rewrites scene_1 and leaves scene_0 alone.
    const std::string pack0 = bytes("scene_0.splashpack"), vram0 = bytes("scene_0.vram"),
                      pack1 = bytes("scene_1.splashpack");
    splash::Scene edited = b.scenes[1];
    edited.settings.fog.color = {0.25f, 0.5f, 0.75f};
    splash::ExportResult lr = editor::reloadForPlay(edited, project, dir, 7, 1);
    CHECK(lr.ok());
    CHECK(bytes("scene_1.splashpack").size() == lr.stats.splashpackBytes && bytes("scene_1.splashpack") != pack1);
    CHECK(bytes("scene_0.splashpack") == pack0 && bytes("scene_0.vram") == vram0);
    CHECK(!fs::exists(dir / "scene_0.splashpack.tmp") && !fs::exists(dir / "next" / "scene_1.splashpack"));
    CHECK(bytes("reload.flag") == "7");
}

// The word of unused features: the same in every pack of a build, without what any of its scenes needs.
// A live edit keeps the running game's, and one that needs more is not sent.
void testUnusedFeatures() {
    using namespace splash;
    namespace fs = std::filesystem;
    CHECK(luaFeatures("-- Music.Play\nlocal a = Audio") == 0);
    CHECK(luaFeatures("Music.Play('x')\n_G['Net'].Host()") == (kFeatureMusic | kFeatureNet));
    CHECK(luaFeatures("MovieList = {}; x = 'Music box'") == 0);

    const fs::path dir = g_outDir / "unused", play = dir / "play";
    fs::remove_all(dir);
    fs::create_directories(dir / "scripts");
    std::ofstream(dir / "scripts" / "song.lua") << "function onSceneCreationEnd() Music.Play('TUNE') end\n";
    std::ofstream(dir / "scripts" / "card.lua") << "local card = MemCard\n";
    Scene plain, song;
    plain.objects.push_back(named("box"));
    song = plain;
    song.settings.script = "scripts/song.lua";
    auto word = [&](const char* name) {
        const std::string b = fileBytes(play / name);
        uint32_t v = 0;
        if (b.size() > kHeaderUnusedFeatures + 4) std::memcpy(&v, b.data() + kHeaderUnusedFeatures, 4);
        return v;
    };
    CHECK(editor::exportForPlay(plain, dir, play).ok() && word("scene_0.splashpack") == kOptionalFeatures);
    const uint32_t want = kOptionalFeatures & ~kFeatureMusic;
    Scene shown = plain;
    shown.cutscenes.emplace_back().name = "intro";
    CHECK(editor::exportForPlay(shown, dir, play).stats.unusedFeatures == (kOptionalFeatures & ~kFeatureCutscene));
    const ExportResult both = editor::exportForPlay({&plain, &song}, dir, play);
    CHECK(both.ok() && both.stats.unusedFeatures == want);
    CHECK(word("scene_0.splashpack") == want && word("scene_1.splashpack") == want);

    CHECK(editor::reloadForPlay(song, dir, play, 1, 0).ok() && word("scene_0.splashpack") == want);
    Scene card = plain;
    card.settings.script = "scripts/card.lua";
    const ExportResult refused = editor::reloadForPlay(card, dir, play, 2, 0);
    CHECK(!refused.ok() && refused.errors.front().find("memory card") != std::string::npos);
    CHECK(word("scene_0.splashpack") == want && fileBytes(play / "reload.flag") == "1");

    // The meter reads the other scenes' files: an agent in a prefab, a script by its name.
    saveScene(song, dir / "song.scene");
    std::vector<fs::path> read;
    CHECK(editor::fileFeatures(dir, "song.scene", read) == kFeatureMusic && read.size() == 2);
    std::ofstream(dir / "guard.prefab") << R"({"root": {"components": [{"type": "agent"}]}})";
    std::ofstream(dir / "guards.scene") << R"({"objects": [{"prefab": "guard.prefab"}]})";
    read.clear();
    CHECK(editor::fileFeatures(dir, "guards.scene", read) == kFeatureAgents && read.size() == 2);
}

// A clip's near and far in its 16-byte record: metres / GTE scaling * 4096, or
// 0, 0 where that is what the engine takes by itself.
void testAudioDistances() {
    namespace fs = std::filesystem;
    const fs::path src = SPLASHEDIT_SOURCE_DIR;
    const fs::path project = src / "examples" / "courtyard";
    const fs::path dir = g_outDir / "distances";
    fs::remove_all(dir);
    fs::create_directories(dir);
    std::string error;
    // The first two u16 of the clip's record, -1, -1 when the export fails.
    auto exported = [&](float nearDistance, float farDistance, float gte) -> std::array<int, 2> {
        splash::Scene scene;
        scene.settings.gteScaling = gte;
        splash::Object o = named("Bell");
        o.audio = splash::AudioComponent{};
        o.audio->clip = (fs::path("..") / ".." / "tests" / "audio" / "short11.wav").generic_string();
        o.audio->clipName = "bell";
        o.audio->nearDistance = nearDistance;
        o.audio->farDistance = farDistance;
        scene.objects.push_back(o);
        const splash::ExportResult r = splash::exportSplashpack(scene, project, dir / "scene.splashpack");
        error = r.ok() ? "" : r.errors.front();
        if (!r.ok()) return {-1, -1};
        const std::string b = fileBytes(dir / "scene.splashpack");
        auto word = [&](size_t at) { return at + 1 < b.size() ? uint8_t(b[at]) | uint8_t(b[at + 1]) << 8 : -1; };
        CHECK(word(64) == 1);  // audioClipCount
        const size_t table = size_t(word(68)) | size_t(word(70)) << 16;
        return {word(table), word(table + 2)};
    };
    using Pair = std::array<int, 2>;
    CHECK(exported(2, 12, 100) == Pair({0, 0}));
    CHECK(exported(4, 20, 100) == Pair({164, 819}));
    CHECK(exported(0, 12, 100) == Pair({0, 492}));
    // The defaults are metres at any scaling, Far cut where it does not fit.
    CHECK(exported(2, 12, 50) == Pair({164, 983}));
    CHECK(exported(2, 12, 0.5f) == Pair({16384, 65535}));
    // Never 0, 0 or an empty range from rounding.
    CHECK(exported(0, 0.01f, 100) == Pair({0, 1}));
    CHECK(exported(5, 5.01f, 100) == Pair({204, 205}));
    // The top of the range, and past it.
    CHECK(exported(1500, 1599, 100) == Pair({61440, 65495}));
    CHECK(exported(2, 1600, 100) == Pair({-1, -1}));
    CHECK(error.find("object 'Bell'") != std::string::npos && error.find("at most 1599 m") != std::string::npos);
    CHECK(exported(1, 12, 0.5f) == Pair({-1, -1}));
}

// Play on start: the v39 table, one 20-byte record per clip with data, the object
// it follows or its place; a scene without one keeps its version.
void testStartSounds() {
    namespace fs = std::filesystem;
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    const fs::path dir = g_outDir / "startsounds";
    fs::remove_all(dir);
    fs::create_directories(dir);
    auto bell = [](const char* name, splash::Vec3 at, bool start) {
        splash::Object o = named(name);
        o.transform.position = at;
        o.audio = splash::AudioComponent{};
        o.audio->clip = (fs::path("..") / ".." / "tests" / "audio" / "short11.wav").generic_string();
        o.audio->clipName = name;
        o.audio->playOnStart = start;
        return o;
    };
    splash::ExportResult r;
    auto bytes = [&](const splash::Scene& s) {
        r = splash::exportSplashpack(s, project, dir / "scene.splashpack");
        CHECK(r.ok());
        return fileBytes(dir / "scene.splashpack");
    };
    auto word = [](const std::string& b, size_t at) { return uint8_t(b.at(at)) | uint8_t(b.at(at + 1)) << 8; };
    auto value = [&](const std::string& b, size_t at) {
        return int32_t(uint32_t(word(b, at)) | uint32_t(word(b, at + 2)) << 16);
    };
    splash::Scene s;
    s.objects.push_back(bell("Quiet", {}, false));
    CHECK(word(bytes(s), 2) == 27);

    splash::Object fire = bell("Fire", {1, 2, -3}, true);
    fire.mesh.emplace().mesh = "meshes/crate.mesh";
    fire.mesh->materials.emplace_back();
    fire.audio->defaultVolume = 300;  // a file by hand
    s.objects.push_back(fire);
    s.objects.push_back(bell("Hum", {0, 0, 100}, true));
    splash::Object copies = bell("Copies", {}, true), empty = bell("Empty", {}, true), off = bell("Off", {}, true);
    copies.spawnPool = 2;
    copies.mesh = fire.mesh;
    empty.audio->clip.clear();
    off.active = false;
    for (const splash::Object& o : {copies, empty, off}) s.objects.push_back(o);
    const std::string b = bytes(s);
    CHECK(word(b, 2) == 39 && value(b, 184) == 0);  // no levels of detail
    const size_t at = size_t(value(b, 188));
    CHECK(at % 4 == 0 && word(b, at) == 2 && word(b, at + 2) == 0);
    // Fire: clip 1, the first object, volume cut to 128.
    CHECK(word(b, at + 4) == 1 && word(b, at + 6) == 0 && value(b, at + 8) == 41 && value(b, at + 12) == -82 &&
          value(b, at + 16) == -123 && word(b, at + 20) == 128 && word(b, at + 22) == 0);
    // Hum: clip 2, no game object.
    CHECK(word(b, at + 24) == 2 && word(b, at + 26) == 0xFFFF && value(b, at + 36) == 4096 && word(b, at + 40) == 100);
    auto warned = [&](const char* text) {
        return std::count_if(r.warnings.begin(), r.warnings.end(),
                             [&](const std::string& w) { return w.find(text) != std::string::npos; });
    };
    CHECK(warned("object 'Copies': a spawn pool's copies are off") == 1);
    CHECK(warned("object 'Empty': Play on start is on, but it has no clip") == 1 && warned("'Off'") == 0);
}

}  // namespace

TEST(Export, testCatalog) { testCatalog(); }
TEST(Export, testExportStats) { testExportStats(); }
TEST(Export, testAudioDistances) { testAudioDistances(); }
TEST(Export, testUnusedFeatures) { testUnusedFeatures(); }
TEST(Export, testStartSounds) { testStartSounds(); }
TEST(Export, testOrderingTableReach) { testOrderingTableReach(); }
TEST(Export, testObjectRamBudget) { testObjectRamBudget(); }
TEST(Export, testBumpAllocatorAuto) { testBumpAllocatorAuto(); }
TEST(Export, testEngineRamCapacity) { testEngineRamCapacity(); }
TEST(Export, testScriptWithoutMesh) { testScriptWithoutMesh(); }
TEST(Export, testRuntimeLuaScan) { testRuntimeLuaScan(); }
TEST(Export, testSpriteSheetRefScan) { testSpriteSheetRefScan(); }
TEST(Export, testTriggerBoxNames) { testTriggerBoxNames(); }
TEST(Export, testSpriteSheetRefExport) { testSpriteSheetRefExport(); }
TEST(Export, testRuntimeLuaProblem) { testRuntimeLuaProblem(); }
TEST(Export, testLiveExport) { testLiveExport(); }
TEST(Export, testBuildScenes) { testBuildScenes(); }
TEST(Export, testBuildReport) { testBuildReport(); }
