#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

// psxsplash#169 allocates the UI pools, the collision storage and the memory
// card buffer per scene, from what the scene has, instead of in the BSS. The
// RAM meter counts each as its own part (budget.hh).

static size_t part(const splash::ExportStats& s, const char* name) {
    for (const splash::RamPart& p : splash::ramParts(s))
        if (std::string(p.name) == name) return p.bytes;
    return size_t(-1);
}

static size_t partsSum(const splash::ExportStats& s) {
    size_t n = 0;
    for (const splash::RamPart& p : splash::ramParts(s)) n += p.bytes;
    return n;
}

// The sizes, from psxsplash's structs: UICanvas 16, UIElement 108 and its
// PendingText 12; SpatialGrid 512 x 36 and 32 CollisionResults x 20;
// CollisionData 52; TriggerBoxData 28 and TriggerPair 8; the 16 KB buffer.
static void testRamPartSizes() {
    CHECK(splash::kUiCanvasBytes == 16 && splash::kUiElementBytes == 120);
    CHECK(splash::kEngineUiCanvases * splash::kUiCanvasBytes + splash::kEngineUiElements * splash::kUiElementBytes ==
          31104);
    CHECK(splash::kCollisionGridBytes == 19072 && splash::kColliderBytes == 52 && splash::kTriggerBoxBytes == 36);
    CHECK(splash::kMemCardBufferBytes == 16384);
    CHECK(splash::kEngineTriggerBoxes == 32 && splash::kEngineColliders == 64);

    splash::ExportStats none;
    CHECK(splash::uiPoolBytes(none) == 0 && splash::collisionBytes(none) == 0 && splash::memCardBytes(none) == 0);
    CHECK(part(none, "UI") == 0 && part(none, "Collision") == 0 && part(none, "Memory card") == 0);
    CHECK(splash::ramBudget(none).used == partsSum(none));

    splash::ExportStats s;
    // UI: per canvas and per element; elements without a canvas cannot be.
    s.uiCanvases = 2;
    s.uiElements = 5;
    CHECK(splash::uiPoolBytes(s) == 2 * 16 + 5 * 120);
    s.uiElements = 0;
    CHECK(splash::uiPoolBytes(s) == 2 * 16);
    s.uiCanvases = 0;
    s.uiElements = 5;
    CHECK(splash::uiPoolBytes(s) == 0);
    s.uiCanvases = 30;
    s.uiElements = 400;
    CHECK(splash::uiPoolBytes(s) == 31104);  // psxsplash's caps

    // Collision: the grid and results only with a collider.
    s = {};
    s.colliders = 1;
    CHECK(splash::collisionBytes(s) == 19072 + 52);
    s.colliders = 3;
    s.triggerBoxes = 2;
    CHECK(splash::collisionBytes(s) == 19072 + 3 * 52 + 2 * 36);
    s.colliders = 0;
    CHECK(splash::collisionBytes(s) == 2 * 36);
    s.colliders = 100;
    s.triggerBoxes = 40;
    CHECK(splash::collisionBytes(s) == 19072 + 64 * 52 + 32 * 36);

    // Hit boxes: a record, an entry in the sorted list and two bits per other one (HitBoxes::bytesFor).
    s = {};
    s.hitBoxes = 3;
    CHECK(splash::collisionBytes(s) == 216);
    s.hitBoxes = 40;
    s.triggerBoxes = 1;
    CHECK(splash::collisionBytes(s) == 3200 + 36);
    s.hitBoxes = 200;
    CHECK(splash::collisionBytes(s) == 12288 + 36);

    // The memory card buffer: all of it or none.
    s = {};
    s.memCardUse = "scripts/save.lua line 2: MemCard.Save";
    CHECK(splash::memCardBytes(s) == 16384);

    // Every part adds to the meter.
    s.uiCanvases = 1;
    s.uiElements = 4;
    s.colliders = 2;
    s.triggerBoxes = 1;
    CHECK(splash::ramBudget(s).used == partsSum(s));
    CHECK(splash::ramBudget(s).used - splash::ramBudget(none).used == (16 + 4 * 120) + (19072 + 2 * 52 + 36) + 16384);
}

// A project's songs in both meters: the largest, whatever its place in the list.
static void testSongBudgets() {
    for (const splash::ReverbPreset& p : splash::kReverbPresets) CHECK(p.workAreaBytes <= splash::kSongReverbBytes);

    splash::ExportStats s;
    s.spuEnd = 0x1010 + 300 * 1024;
    s.reverbBytes = 0x26C0;
    s.splashpackBytes = 100000;
    s.vramFileBytes = 160000;
    s.spuFileBytes = 40000;
    const splash::Budget spu = splash::spuBudget(s), ram = splash::ramBudget(s);
    CHECK(spu.used == s.spuEnd + 0x26C0 && part(s, "Song") == 0);

    // 300 KB of clips and a 150 KB song do not fit: the song stays under the largest reverb.
    s.songs = {{"SMALL", 9000, 10000}, {"BIG", 8000, 150 * 1024 + 16}};
    CHECK(splash::songSpuBytes(s) == 150 * 1024 + 64);
    CHECK(splash::spuBudget(s).used == s.spuEnd + 150 * 1024 + 64 + 0x18040);
    CHECK(splash::spuBudget(s).used > splash::kSpuRamCapacity);
    // Main RAM: the patterns only, until a script starts one; then its samples past what the loaded files left.
    CHECK(part(s, "Song") == 9000);
    s.musicPlay = "scripts/a.lua line 3";
    CHECK(part(s, "Song") == 8000 + 150 * 1024 + 16 - 60000);
    CHECK(splash::ramBudget(s).used == ram.used + part(s, "Song"));
    s.vramFileBytes = 400000;
    CHECK(part(s, "Song") == 9000);
}

// What counts as a scene saving to or loading from the card.
static void testMemCardUses() {
    auto calls = [](const std::string& src) {
        std::string out;
        for (const splash::MemCardUse& u : splash::memCardUses(src))
            out += (out.empty() ? "" : ",") + u.call + "@" + std::to_string(u.line);
        return out;
    };
    CHECK(calls("MemCard.Save(0, 'k', {a = 1})") == "MemCard.Save@1");
    CHECK(calls("\nlocal t = MemCard.Load(0, 'k')") == "MemCard.Load@2");
    CHECK(calls("local ok = pcall(MemCard.Save, 0, 'k', {})") == "MemCard.Save@1");
    CHECK(calls("MemCard[\"Load\"](0, 'k')") == "MemCard.Load@1");
    CHECK(calls("Strings.Save()") == "Strings.Save@1");
    CHECK(calls("local mc = MemCard\nmc.Save(0, 'k', {})") == "MemCard@1");
    // The card's other functions, existence tests, fields, strings, comments.
    CHECK(calls("if MemCard.IsPresent(0) then print(MemCard.FreeBlocks(0)) end") == "");
    CHECK(calls("if MemCard then end\nif MemCard ~= nil and not MemCard then end") == "");
    CHECK(calls("t.MemCard.Save(0)\nobj:MemCard()") == "");
    CHECK(calls("print('MemCard.Save(0)') -- MemCard.Load(0)\n--[[ MemCard.Save ]]") == "");
    CHECK(calls("local Strings = {}\nStrings.Get('a')") == "");
}

// The export fills the counts the parts are sized by, for the courtyard with
// and without each system.
static void testRamPartsExport() {
    const fs::path project = g_outDir / "ram-parts";
    fs::remove_all(project);
    fs::copy(fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard", project, fs::copy_options::recursive);
    makeTextFile(project / "scripts" / "save.lua",
                 "function onCreate(self)\n  MemCard.Save(0, \"slot\", {score = 1})\nend\n");
    makeTextFile(project / "scripts" / "probe.lua",
                 "function onCreate(self)\n  if MemCard.IsPresent(0) then end\nend\n");
    makeTextFile(project / "scripts" / "lang.blocks",
                 splash::saveBlocks(blockScript({}, {{blk("on_create"), blk("save_language")}})));
    const splash::Scene base = splash::loadScene(project / "courtyard.scene");
    splash::ExportOptions dry;
    dry.dryRun = true;
    auto run = [&](const splash::Scene& sc) {
        return splash::exportSplashpack(sc, project, project / "out.splashpack", dry);
    };
    auto edit = [](splash::Scene sc, const char* name, const std::function<void(splash::Object&)>& f) {
        splash::Object* o = findNamed(sc, name);
        CHECK(o != nullptr);
        if (o) f(*o);
        return sc;
    };

    // The courtyard has Static colliders only, no triggers, canvases or card use.
    const splash::ExportResult r0 = run(base);
    CHECK(r0.ok());
    const splash::ExportStats& s0 = r0.stats;
    CHECK(s0.colliders == 0 && s0.triggerBoxes == 0 && s0.uiCanvases == 0 && s0.uiElements == 0 &&
          s0.memCardUse.empty());
    CHECK(part(s0, "UI") == 0 && part(s0, "Collision") == 0 && part(s0, "Memory card") == 0);
    CHECK(splash::ramBudget(s0).used == partsSum(s0));

    // UI: uiScene's two canvases of four and one elements.
    {
        splash::Scene sc = base;
        sc.canvases = uiScene().canvases;
        const splash::ExportResult r = run(sc);
        CHECK(r.ok() && r.stats.uiCanvases == 2 && r.stats.uiElements == 5);
        CHECK(part(r.stats, "UI") == 2 * 16 + 5 * 120);
        CHECK(part(r.stats, "Collision") == 0 && part(r.stats, "Memory card") == 0);
    }
    // Collision: a Dynamic collider brings the grid; a trigger box alone does not.
    {
        const splash::Scene dyn =
            edit(base, "Crate", [](splash::Object& o) { o.collider->kind = splash::ColliderKind::Dynamic; });
        const splash::ExportResult r = run(dyn);
        CHECK(r.ok() && r.stats.colliders == 1 && r.stats.triggerBoxes == 0);
        CHECK(part(r.stats, "Collision") == 19072 + 52);
        const splash::ExportResult rt = run(edit(dyn, "Pillar", [](splash::Object& o) { o.trigger.emplace(); }));
        CHECK(rt.ok() && rt.stats.colliders == 1 && rt.stats.triggerBoxes == 1);
        CHECK(part(rt.stats, "Collision") == 19072 + 52 + 36);
        const splash::ExportResult ro = run(edit(base, "Pillar", [](splash::Object& o) { o.trigger.emplace(); }));
        CHECK(ro.ok() && ro.stats.colliders == 0 && ro.stats.triggerBoxes == 1 && part(ro.stats, "Collision") == 36);
        CHECK(part(ro.stats, "UI") == 0 && part(ro.stats, "Memory card") == 0);
    }
    // The memory card: a script that saves, a blocks script that saves the
    // language; one that only asks whether a card is there does not count.
    {
        const splash::ExportResult r = run(
            edit(base, "Crate", [](splash::Object& o) { o.script = splash::ScriptComponent{"scripts/save.lua", {}}; }));
        CHECK(r.ok() && r.stats.memCardUse == "scripts/save.lua line 2: MemCard.Save");
        CHECK(part(r.stats, "Memory card") == 16384);
        CHECK(splash::ramBudget(r.stats).used == partsSum(r.stats));
        const splash::ExportResult rb = run(edit(
            base, "Crate", [](splash::Object& o) { o.script = splash::ScriptComponent{"scripts/lang.blocks", {}}; }));
        CHECK(rb.ok() && rb.stats.memCardUse.find("scripts/lang.blocks line ") == 0 &&
              rb.stats.memCardUse.find(": Strings.Save") != std::string::npos);
        CHECK(part(rb.stats, "Memory card") == 16384);
        const splash::ExportResult rp = run(edit(
            base, "Crate", [](splash::Object& o) { o.script = splash::ScriptComponent{"scripts/probe.lua", {}}; }));
        CHECK(rp.ok() && rp.stats.memCardUse.empty() && part(rp.stats, "Memory card") == 0);
    }
}

TEST(RamParts, testRamPartSizes) { testRamPartSizes(); }
TEST(RamParts, testSongBudgets) { testSongBudgets(); }
TEST(RamParts, testMemCardUses) { testMemCardUses(); }
TEST(RamParts, testRamPartsExport) { testRamPartsExport(); }
