#include "test_helpers.hh"

using namespace edtest;

namespace {

// New script: the file name from the object's or scene's name, numbered
// rather than overwriting, and a template that compiles for the PS1.
void testNewScript() {
    namespace fs = std::filesystem;
    std::error_code ec;
    CHECK(editor::scriptFileStem("Game Logic") == "game_logic");
    CHECK(editor::scriptFileStem("  Door (2)!") == "door_2");
    CHECK(editor::scriptFileStem("Crate--Big__one") == "crate_big_one");
    CHECK(editor::scriptFileStem("\xc3\xa9t\xc3\xa9") == "t");
    CHECK(editor::scriptFileStem("***") == "script");
    CHECK(editor::scriptFileStem("") == "script");

    const std::string object = editor::scriptTemplate("Door", false), scene = editor::scriptTemplate("courtyard", true);
    CHECK(object.find("function onCreate(self)") != std::string::npos);
    CHECK(scene.find("function onSceneCreationStart()") != std::string::npos);
    CHECK(scene.find("function onSceneCreationEnd()") != std::string::npos);
    CHECK(editor::lua::check(object).ok() && editor::lua::check(scene).ok());
    CHECK(editor::lua::check(editor::scriptTemplate("two\nlines", false)).ok());

    fs::path proj = g_outDir / "newscript";
    fs::remove_all(proj, ec);
    fs::create_directories(proj, ec);
    editor::NewScript a = editor::createScript(proj, "Game Logic", false);
    CHECK(a.error.empty() && a.path == "scripts/game_logic.lua");
    std::ifstream in(proj / "scripts" / "game_logic.lua", std::ios::binary);
    CHECK(std::string((std::istreambuf_iterator<char>(in)), {}) == editor::scriptTemplate("Game Logic", false));
    // Taken: numbered, the first left alone.
    std::ofstream(proj / "scripts" / "game_logic.lua", std::ios::binary) << "mine";
    editor::NewScript b = editor::createScript(proj, "Game Logic", false);
    CHECK(b.error.empty() && b.path == "scripts/game_logic_2.lua");
    std::ifstream mine(proj / "scripts" / "game_logic.lua", std::ios::binary);
    CHECK(std::string((std::istreambuf_iterator<char>(mine)), {}) == "mine");
    CHECK(editor::createScript(proj, "Game Logic", true).path == "scripts/game_logic_3.lua");
    CHECK(!editor::createScript({}, "x", false).error.empty());
    // A Trigger's script: its own file, the trigger callbacks.
    const std::string trig = editor::scriptTemplate("Door", editor::ScriptKind::Trigger);
    CHECK(trig.find("function onTriggerEnter(index)") != std::string::npos && trig.find("function onTriggerExit(index)") != std::string::npos);
    // The template and the editor's API agree, with the index psxsplash
    // passes a Trigger's script (Lua::OnTriggerEnterScript pushes it).
    for (const char* cb : {"onTriggerEnter", "onTriggerExit"}) {
        const editor::lua::ApiSymbol* api = editor::lua::findApi("", cb);
        CHECK(api && api->kind == editor::lua::ApiKind::Callback && std::string(api->signature) == std::string("function ") + cb + "(index)");
        CHECK(api && trig.find(api->signature) != std::string::npos);
    }
    CHECK(editor::lua::check(trig).ok());
    // psxsplash never calls onDestroy, so autocomplete does not offer it.
    CHECK(!editor::lua::findApi("", "onDestroy") && editor::lua::findApi("", "onDisable"));
    editor::NewScript t =editor::createScript(proj, "Game Logic", editor::ScriptKind::Trigger);
    CHECK(t.error.empty() && t.path == "scripts/game_logic_trigger.lua");
    std::ifstream tin(proj / "scripts" / "game_logic_trigger.lua", std::ios::binary);
    CHECK(std::string((std::istreambuf_iterator<char>(tin)), {}) == editor::scriptTemplate("Game Logic", editor::ScriptKind::Trigger));
    // An Interactable object's script: the object starter plus onInteract,
    // which psxsplash calls (L.OnInteract(go)) when the player uses it.
    const std::string inter = editor::scriptTemplate("Lever", editor::ScriptKind::Interactable);
    CHECK(inter.find("function onCreate(self)") != std::string::npos);
    CHECK(inter.find("function onInteract(self)") != std::string::npos);
    CHECK(inter.find("-- The player pressed the interact button near this object.") != std::string::npos);
    CHECK(editor::lua::check(inter).ok());
    CHECK(editor::scriptDefinesCallback(inter, false, "onInteract") && editor::scriptDefinesCallback(inter, false, "onCreate"));
    {
        const editor::lua::ApiSymbol* api = editor::lua::findApi("", "onInteract");
        CHECK(api && inter.find(api->signature) != std::string::npos);
    }
    editor::NewScript ia = editor::createScript(proj, "Lever", editor::ScriptKind::Interactable);
    CHECK(ia.error.empty() && ia.path == "scripts/lever.lua");
    std::ifstream iin(proj / "scripts" / "lever.lua", std::ios::binary);
    CHECK(std::string((std::istreambuf_iterator<char>(iin)), {}) == inter);
}

// View > Set up external editor (VS Code): the embedded psxsplash.d.lua is
// the committed one; .luarc.json is written once and then left alone; a
// stale psxsplash.d.lua is rewritten when the project opens.
void testExternalEditorSetup() {
    namespace fs = std::filesystem;
    std::error_code ec;
    auto slurp = [](const fs::path& p) {
        std::ifstream in(p, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), {});
    };
    const std::string committed = slurp(fs::path(SPLASHEDIT_SOURCE_DIR) / "src" / "editor" / "psxsplash.d.lua");
    CHECK(!committed.empty() && editor::lua::luaDefinitions() == committed);
    CHECK(editor::lua::luarcJson().find("\"runtime.version\": \"Lua 5.2\"") != std::string_view::npos);

    fs::path proj = g_outDir / "luadefs";
    fs::remove_all(proj, ec);
    fs::create_directories(proj, ec);
    CHECK(!editor::lua::refreshLuaDefinitions(proj));  // none there: nothing written
    CHECK(!fs::exists(proj / "psxsplash.d.lua"));
    editor::lua::ExternalEditorSetup r = editor::lua::setUpExternalEditor(proj);
    CHECK(r.error.empty() && r.wroteLuarc);
    CHECK(slurp(proj / "psxsplash.d.lua") == committed && slurp(proj / ".luarc.json") == editor::lua::luarcJson());
    { std::ofstream(proj / ".luarc.json", std::ios::binary) << "{\"mine\": true}"; }
    { std::ofstream(proj / "psxsplash.d.lua", std::ios::binary) << "---@meta old"; }
    r = editor::lua::setUpExternalEditor(proj);
    CHECK(r.error.empty() && !r.wroteLuarc && slurp(proj / ".luarc.json") == "{\"mine\": true}");
    CHECK(slurp(proj / "psxsplash.d.lua") == committed);
    { std::ofstream(proj / "psxsplash.d.lua", std::ios::binary) << "---@meta old"; }
    CHECK(editor::lua::refreshLuaDefinitions(proj) && slurp(proj / "psxsplash.d.lua") == committed);
    CHECK(!editor::lua::refreshLuaDefinitions(proj));  // current: left alone
}

// The hand-kept tables (Path, Strings) are in psxsplash.d.lua too: a row added
// to path_api.inc or strings_api.inc without rerunning tools/gen_lua_api.py fails.
void testHandKeptLuaDefinitions() {
    using editor::lua::ApiKind;  // the rows say ApiKind::Function
    static const editor::lua::ApiSymbol rows[] = {
#include "editor/path_api.inc"
#include "editor/strings_api.inc"
    };
    const std::string_view defs = editor::lua::luaDefinitions();
    int functions = 0;
    for (const editor::lua::ApiSymbol& s : rows) {
        if (s.kind != ApiKind::Function) continue;
        ++functions;
        // The line ends in \r\n where git checks the file out with CRLF (Windows).
        const std::string cls = std::string("---@class ") + s.table;
        const std::string fn = std::string("function ") + s.table + "." + s.name + "(";
        const bool hasClass = defs.find(cls + "\n") != std::string_view::npos || defs.find(cls + "\r\n") != std::string_view::npos;
        const bool ok = hasClass && defs.find(fn) != std::string_view::npos;
        if (!ok) std::fprintf(stderr, "  psxsplash.d.lua lacks %s.%s\n", s.table, s.name);
        CHECK(ok);
    }
    CHECK(functions >= 12);  // Path's 7 and Strings' 5 when this was written
}

// The Interactable section's Event row: does the script define the callback,
// and Add onInteract's edit of a Lua or block script.
void testScriptDefinesCallback() {
    using editor::scriptDefinesCallback;
    // Lua.
    CHECK(scriptDefinesCallback("function onInteract(self)\nend\n", false, "onInteract"));
    CHECK(scriptDefinesCallback("-- x\n  \tfunction onInteract(self)\nend", false, "onInteract"));
    CHECK(scriptDefinesCallback("function  onInteract (self) end", false, "onInteract"));
    CHECK(scriptDefinesCallback("function onCreate(self)\nend\r\nfunction onInteract(self)\r\nend\r\n", false, "onInteract"));
    CHECK(!scriptDefinesCallback("", false, "onInteract"));
    CHECK(!scriptDefinesCallback("function onCreate(self)\nend\n", false, "onInteract"));
    CHECK(!scriptDefinesCallback("-- function onInteract(self)\n-- end\n", false, "onInteract"));
    CHECK(!scriptDefinesCallback("  --function onInteract(self)\n", false, "onInteract"));
    CHECK(!scriptDefinesCallback("--[[\nfunction onInteract(self)\nend\n]]\n", false, "onInteract"));
    CHECK(scriptDefinesCallback("--[[ off ]]\nfunction onInteract(self)\nend\n", false, "onInteract"));
    CHECK(!scriptDefinesCallback("function onInteractX(self)\nend\n", false, "onInteract"));
    CHECK(!scriptDefinesCallback("function onInteract_2(self)\nend\n", false, "onInteract"));
    CHECK(!scriptDefinesCallback("functiononInteract(self)\n", false, "onInteract"));
    CHECK(!scriptDefinesCallback("local function_onInteract = 1\n", false, "onInteract"));
    // Blocks: a stack whose hat makes the function.
    const std::string withHat = editor::blocksTemplate(editor::ScriptKind::Interactable);
    const std::string without = editor::blocksTemplate(editor::ScriptKind::Object);
    {
        const splash::BlockScript hats = splash::parseBlocks(withHat, "lever.blocks");
        CHECK(hats.stacks.size() == 2 && hats.stacks[0].blocks[0].op == "on_create" && hats.stacks[1].blocks[0].op == "on_interact");
    }
    CHECK(scriptDefinesCallback(withHat, true, "onInteract"));
    CHECK(scriptDefinesCallback(withHat, true, "onCreate"));
    CHECK(!scriptDefinesCallback(without, true, "onInteract"));
    CHECK(!scriptDefinesCallback("{ not json", true, "onInteract"));
    CHECK(!scriptDefinesCallback("", true, "onInteract"));
    // Lua text read as blocks, and blocks JSON read as Lua: neither counts.
    CHECK(!scriptDefinesCallback("function onInteract(self)\nend\n", true, "onInteract"));
    CHECK(!scriptDefinesCallback(withHat, false, "onInteract"));
    {
        // A hat that is not the first block of its stack does not count.
        splash::BlockScript bs;
        bs.stacks.push_back({40, 40, {splash::Block{"on_create", {}, {}, {}}, splash::Block{"on_interact", {}, {}, {}}}});
        CHECK(!scriptDefinesCallback(splash::saveBlocks(bs), true, "onInteract"));
    }
    CHECK(splash::hatCallback("on_interact") == "onInteract" && splash::hatCallback("say").empty());

    // Add onInteract: Lua gets the stub once, at the end.
    const std::string obj = editor::scriptTemplate("Lever", editor::ScriptKind::Object);
    const std::string added = editor::addInteractCallback(obj, false);
    CHECK(added.starts_with(obj) && scriptDefinesCallback(added, false, "onInteract"));
    CHECK(added.find("function onInteract(self)\nend\n") == added.size() - std::string("function onInteract(self)\nend\n").size());
    CHECK(editor::lua::check(added).ok());
    CHECK(editor::addInteractCallback("x = 1", false).starts_with("x = 1\n"));
    CHECK(scriptDefinesCallback(editor::addInteractCallback("", false), false, "onInteract"));
    // Blocks: an on_interact stack below the others; the rest untouched.
    const std::string addedB = editor::addInteractCallback(without, true);
    CHECK(scriptDefinesCallback(addedB, true, "onInteract"));
    const splash::BlockScript before = splash::parseBlocks(without, "a"), after = splash::parseBlocks(addedB, "b");
    CHECK(after.stacks.size() == before.stacks.size() + 1);
    CHECK(std::equal(before.stacks.begin(), before.stacks.end(), after.stacks.begin()));
    for (const splash::BlockStack& st : before.stacks) CHECK(after.stacks.back().y >= st.y + 80);
    CHECK(splash::blocksFileToLua(addedB, "b").find("function onInteract(self)") != std::string::npos);
    CHECK(editor::addInteractCallback("{ not json", true).empty());
}

// New blocks: a .blocks starter per kind that makes Lua with the same
// callbacks as the Lua starter, and a stem taken by either extension.
void testNewBlocksScript() {
    namespace fs = std::filesystem;
    std::error_code ec;
    auto read = [](const fs::path& p) {
        std::ifstream in(p, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), {});
    };
    fs::path proj = g_outDir / "newblocks";
    fs::remove_all(proj, ec);
    fs::create_directories(proj, ec);
    struct Want {
        editor::ScriptKind kind;
        const char* path;
        std::vector<std::string> functions;
    };
    for (const Want& w : {Want{editor::ScriptKind::Object, "scripts/game_logic.blocks", {"function onCreate(self)"}},
                          Want{editor::ScriptKind::Scene, "scripts/game_logic.blocks", {"function onSceneCreationEnd()"}},
                          Want{editor::ScriptKind::Trigger, "scripts/game_logic_trigger.blocks",
                               {"function onTriggerEnter(index)", "function onTriggerExit(index)"}},
                          Want{editor::ScriptKind::Interactable, "scripts/game_logic.blocks",
                               {"function onCreate(self)", "function onInteract(self)"}}}) {
        fs::remove_all(proj / "scripts", ec);
        editor::NewScript n = editor::createScript(proj, "Game Logic", w.kind, editor::ScriptLanguage::Blocks);
        CHECK(n.error.empty() && n.path == w.path);
        const std::string text = read(proj / fs::path(n.path));
        CHECK(text == editor::blocksTemplate(w.kind));
        std::string lua, err;
        try {
            lua = splash::blocksFileToLua(text, n.path);
        } catch (const std::exception& e) {
            err = e.what();
        }
        CHECK(err.empty());
        for (const std::string& f : w.functions) CHECK(lua.find(f) != std::string::npos);
        const splash::BlockScript bs = splash::parseBlocks(text, n.path);
        CHECK(bs.stacks.size() == w.functions.size() && bs.variables.empty());
        // One hat per stack, and the stacks apart.
        for (size_t i = 0; i < bs.stacks.size(); i++) {
            CHECK(bs.stacks[i].blocks.size() == 1);
            for (size_t j = 0; j < i; j++) CHECK(std::abs(bs.stacks[i].y - bs.stacks[j].y) >= 80);
        }
    }
    // A stem is taken by a file of either language.
    fs::remove_all(proj / "scripts", ec);
    fs::create_directories(proj / "scripts", ec);
    std::ofstream(proj / "scripts" / "door.lua", std::ios::binary) << "mine";
    CHECK(editor::createScript(proj, "Door", editor::ScriptKind::Object, editor::ScriptLanguage::Blocks).path == "scripts/door_2.blocks");
    CHECK(!fs::exists(proj / "scripts" / "door.blocks"));
    CHECK(editor::createScript(proj, "Door", editor::ScriptKind::Object, editor::ScriptLanguage::Lua).path == "scripts/door_3.lua");
    std::ofstream(proj / "scripts" / "gate.blocks", std::ios::binary) << "mine";
    CHECK(editor::createScript(proj, "Gate", editor::ScriptKind::Object).path == "scripts/gate_2.lua");
    CHECK(read(proj / "scripts" / "door.lua") == "mine" && read(proj / "scripts" / "gate.blocks") == "mine");
    // The asset browser's: any folder, the project's top included.
    editor::NewScript top = editor::writeNewScript(proj, "", "new_script", editor::ScriptLanguage::Blocks, "x");
    CHECK(top.error.empty() && top.path == "new_script.blocks" && read(proj / "new_script.blocks") == "x");
    CHECK(editor::writeNewScript(proj, "", "new_script", editor::ScriptLanguage::Lua, "y").path == "new_script_2.lua");
    editor::NewScript deep = editor::writeNewScript(proj, "scripts/ai", "new_script", editor::ScriptLanguage::Lua, "z");
    CHECK(deep.error.empty() && deep.path == "scripts/ai/new_script.lua" && read(proj / "scripts" / "ai" / "new_script.lua") == "z");
    CHECK(!editor::writeNewScript({}, "", "x", editor::ScriptLanguage::Blocks, "").error.empty());
    fs::remove_all(proj, ec);
}

// Every block says what it does: one plain sentence.
void testBlockHelp() {
    for (const splash::BlockSpec& s : splash::blockCatalogue()) {
        const std::string h(s.help);
        CHECK(!h.empty() && h.back() == '.' && h.find("%f") == std::string::npos);
        if (h.empty() || h.back() != '.') std::printf("  block %s: help \"%s\"\n", std::string(s.op).c_str(), h.c_str());
    }
}

void testAdoptAsset() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = g_outDir / "adopt";
    fs::remove_all(dir, ec);
    fs::path proj = dir / "game", outside = dir / "elsewhere";
    fs::create_directories(proj / "textures", ec);
    fs::create_directories(outside, ec);
    auto write = [](const fs::path& p, const std::string& bytes) { std::ofstream(p, std::ios::binary) << bytes; };
    auto read = [](const fs::path& p) {
        std::ifstream in(p, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), {});
    };

    // Inside the project: used where it is, never copied.
    write(proj / "textures" / "rock.png", "rock");
    editor::AdoptedAsset in = editor::adoptAsset(proj, proj / "textures" / "rock.png", "textures");
    CHECK(in.error.empty() && in.path == "textures/rock.png" && !in.copied);

    // Outside: copied into the folder, created if missing.
    write(outside / "door.lua", "print(1)");
    editor::AdoptedAsset lua = editor::adoptAsset(proj, outside / "door.lua", "scripts");
    CHECK(lua.error.empty() && lua.path == "scripts/door.lua" && lua.copied);
    CHECK(read(proj / "scripts" / "door.lua") == "print(1)");
    // The same file again reuses the copy.
    editor::AdoptedAsset again = editor::adoptAsset(proj, outside / "door.lua", "scripts");
    CHECK(again.path == "scripts/door.lua" && !again.copied);
    // A different file of the same name is numbered, never overwrites.
    fs::create_directories(outside / "b", ec);
    write(outside / "b" / "door.lua", "print(2)");
    editor::AdoptedAsset other = editor::adoptAsset(proj, outside / "b" / "door.lua", "scripts");
    CHECK(other.path == "scripts/door_2.lua" && other.copied);
    CHECK(read(proj / "scripts" / "door.lua") == "print(1)" && read(proj / "scripts" / "door_2.lua") == "print(2)");

    // Failures carry a reason and no path.
    editor::AdoptedAsset missing = editor::adoptAsset(proj, outside / "nope.wav", "audio");
    CHECK(!missing.error.empty() && missing.path.empty());
    editor::AdoptedAsset noProject = editor::adoptAsset({}, outside / "door.lua", "scripts");
    CHECK(!noProject.error.empty() && noProject.path.empty());

    // Every file field is checked on disk: script, trigger script, audio clip,
    // skin clips. Picking a file refreshes its entry.
    write(proj / "scripts" / "zone.lua", "");
    fs::create_directories(proj / "audio", ec);
    write(proj / "audio" / "bell.wav", "RIFF");
    splash::Scene sc;
    splash::Object ob = named("Thing");
    ob.trigger.emplace();
    ob.trigger->lua = "scripts/zone.lua";
    ob.audio.emplace();
    ob.audio->clip = "audio/bell.wav";
    ob.skin.emplace();
    ob.skin->clips = {"anims/walk.anim"};
    sc.objects.push_back(ob);
    editor::Document doc;
    doc.reset(sc, proj, "game");
    CHECK(doc.fileExists("scripts/zone.lua") && doc.fileExists("audio/bell.wav"));
    CHECK(!doc.fileExists("anims/walk.anim") && !doc.fileExists("scripts/new.lua"));
    fs::create_directories(proj / "anims", ec);
    write(proj / "anims" / "walk.anim", "x");
    write(proj / "scripts" / "new.lua", "");
    doc.refreshAssets({"anims/walk.anim", "scripts/new.lua"});
    CHECK(doc.fileExists("anims/walk.anim") && doc.fileExists("scripts/new.lua"));
}

}  // namespace

TEST(Scripts, testAdoptAsset) { testAdoptAsset(); }
TEST(Scripts, testNewScript) { testNewScript(); }
TEST(Scripts, testExternalEditorSetup) { testExternalEditorSetup(); }
TEST(Scripts, testHandKeptLuaDefinitions) { testHandKeptLuaDefinitions(); }
TEST(Scripts, testNewBlocksScript) { testNewBlocksScript(); }
TEST(Scripts, testScriptDefinesCallback) { testScriptDefinesCallback(); }
TEST(Scripts, testBlockHelp) { testBlockHelp(); }
