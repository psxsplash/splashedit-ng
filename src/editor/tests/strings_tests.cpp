#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

// ---- Localisation (splashedit-ng#209, core/strings.hh)
namespace stringstest {
namespace fs = std::filesystem;

splash::StringTable table2() {
    splash::StringTable t;
    t.languages = {{"en", "English"}, {"fr", "Francais"}};
    t.entries = {{"menu.start", {"Start", "Jouer"}},
                 {"menu.quit", {"Quit", ""}},
                 {"hud.score", {"Score, \"total\"", "Points\nmultiligne"}},
                 {"unused", {"Never", "Jamais"}}};
    return t;
}

bool has(const std::vector<std::string>& v, const std::string& a, const std::string& b = {}) {
    return std::any_of(v.begin(), v.end(), [&](const std::string& s) {
        return s.find(a) != std::string::npos && (b.empty() || s.find(b) != std::string::npos);
    });
}

splash::UIElement textElement(const std::string& name, const std::string& key, int w = 200) {
    splash::UIElement e;
    e.type = splash::UIElementType::Text;
    e.name = name;
    e.text = "own text";
    e.textKey = key;
    e.rect = {10, 10, w, 16};
    return e;
}

void writeFile(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out << text;
}

}  // namespace stringstest

static void testStringTable() {
    using namespace stringstest;
    const fs::path dir = g_outDir / "strings-table";
    fs::remove_all(dir);
    fs::create_directories(dir);
    splash::StringTable t = table2();
    t.rememberOnCard = true;
    // strings.json keeps the author's order, the languages and the card setting.
    CHECK(splash::writeStringTable(splash::stringTablePath(dir), t));
    splash::StringTable r = splash::readStringTable(splash::stringTablePath(dir));
    CHECK(r.languages.size() == 2 && r.languages[1].id == "fr" && r.languages[1].name == "Francais" &&
          r.rememberOnCard);
    CHECK(r.entries.size() == 4 && r.entries[0].key == "menu.start" && r.entries[3].key == "unused");
    CHECK(r.entries[2].text[1] == "Points\nmultiligne" && r.entries[1].text[1].empty());
    CHECK(splash::readStringTable(dir / "missing.json").languages.empty());
    // Text: the language's, or the default's when empty; none for an unknown key.
    CHECK(*r.text("menu.quit", 1) == "Quit" && *r.text("menu.start", 1) == "Jouer" && !r.text("nope", 0));
    CHECK(r.languageIndex("fr") == 1 && r.languageIndex("de") == -1);
    CHECK(splash::validLanguageId("pt-BR") && !splash::validLanguageId("") && !splash::validLanguageId("e n"));
    // CSV round trip: quotes, commas and newlines survive; names of known languages are kept.
    const std::string csv = splash::stringTableToCsv(t);
    CHECK(csv.rfind("key,en,fr\r\n", 0) == 0 && csv.find("\"Score, \"\"total\"\"\"") != std::string::npos);
    splash::StringTable c;
    c.languages = {{"fr", "French (kept)"}};
    std::string err;
    CHECK(splash::stringTableFromCsv(csv, c, &err) && err.empty());
    CHECK(c.languages.size() == 2 && c.languages[0].name == "en" && c.languages[1].name == "French (kept)");
    CHECK(c.entries.size() == 4 && c.entries[2].text[0] == "Score, \"total\"" &&
          c.entries[2].text[1] == "Points\nmultiligne");
    // A BOM and short rows are fine; bad tables leave the target alone.
    CHECK(splash::stringTableFromCsv("\xEF\xBB\xBFkey,en,de\nа,b\n", c, &err) && c.entries.size() == 1 &&
          c.entries[0].text[1].empty() && c.languages[1].id == "de");
    CHECK(!splash::stringTableFromCsv("id,en\na,b\n", c, &err) && err.find("key") != std::string::npos &&
          c.languages.size() == 2);
    CHECK(!splash::stringTableFromCsv("key,en\na,1\na,2\n", c, &err) && err.find("twice") != std::string::npos);
    CHECK(!splash::stringTableFromCsv("key,e n\n", c, &err) && err.find("language id") != std::string::npos);
    CHECK(!splash::stringTableFromCsv("key,en\n\"a,1\n", c, &err));
}

static void testStringScan() {
    splash::StringRefs r = splash::scanStringRefs(
        "local a = Strings.Get(\"menu.start\")\n"
        "local b = Strings.Get('hud.score')\n"
        "-- Strings.Get(\"commented\")\n"
        "--[[ Strings.Get(\"block comment\") ]]\n"
        "local s = \"Strings.Get('in a string')\"\n"
        "local c = Strings.Get(\"item_\" .. n)\n"
        "local d = Strings . Get ( \"spaced\" )\n"
        "local e = t.Strings.Get(\"field\")\n"
        "local f = Strings.Get \"bare\"\n"
        "Strings.SetLanguage(2)\n"
        "local g = Strings.Get(key)\n");
    CHECK(r.uses && r.keys == (std::vector<std::string>{"menu.start", "hud.score", "spaced", "bare"}));
    CHECK(r.computedLines == (std::vector<int>{6, 11}));
    splash::StringRefs none = splash::scanStringRefs("local Get = 1 -- Strings\nprint('Strings')\n");
    CHECK(!none.uses && none.keys.empty());
    CHECK(splash::scanStringRefs("Strings.SetLanguage(1)").uses);
    CHECK(splash::luaQuote("a\"b\\c\n\x01\xC3\xA9") == "\"a\\\"b\\\\c\\n\\001\\195\\169\"");
}

static void testStringsBake() {
    using namespace stringstest;
    splash::Scene scene;
    splash::UICanvas cv;
    cv.name = "Menu";
    cv.elements = {textElement("Start", "menu.start"), textElement("Score", "hud.score", 40),
                   textElement("Lost", "no.such"), textElement("Plain", "")};
    scene.canvases.push_back(cv);
    scene.settings.script = "scripts/scene.lua";
    std::map<std::string, std::string> files = {{"scripts/scene.lua",
                                                 "function onSceneCreationStart() print(Strings.Get(\"menu.quit\")) "
                                                 "print(Strings.Get(\"gone\")) print(Strings.Get(k)) end\n"}};
    auto read = [&](const std::string& p) {
        auto it = files.find(p);
        if (it == files.end()) throw std::runtime_error("no " + p);
        return it->second;
    };
    splash::StringTable t = table2();
    t.entries.push_back({"menu.long", {std::string(70, 'x'), "y\xC3\xA9"}});
    splash::StringsBake b = splash::bakeStrings(scene, t, {}, read);
    // Carried: keyed elements + literal Get keys, in table order; not the unused key.
    CHECK(b.keys == (std::vector<std::string>{"menu.start", "menu.quit", "hud.score"}));
    CHECK(b.libraryPath == "<strings>/library.lua" && b.library.find("_G.Strings = S") != std::string::npos);
    CHECK(b.library.find("\"unused\"") == std::string::npos &&
          b.library.find("[\"menu.quit\"]=\"Quit\"") != std::string::npos);
    CHECK(b.library.find("{\"Menu\", \"Start\", \"menu.start\"}") != std::string::npos);
    CHECK(b.library.find("local CARD = false") != std::string::npos && b.library.find("MemCard") != std::string::npos);
    // Empty non-default cells are left out (the default shows): en 3 + fr 2.
    CHECK(b.cells == 5);
    // Text bytes en 5+4+14, fr 5+17; two element rows ('Lost' names no key in the table, 'Plain' none).
    CHECK(b.luaHeapBytes == splash::stringsLuaHeapBytes(5 + 4 + 14 + 5 + 17, 5, 2));
    // The pack shows the default language; unkeyed and unknown keys keep their own text.
    const auto& el = b.scene.canvases[0].elements;
    CHECK(el[0].text == "Start" && el[1].text == "Score, \"total\"" && el[2].text == "own text" &&
          el[3].text == "own text");
    // Warnings, naming language, key and element.
    CHECK(has(b.warnings, "element 'Lost'", "'no.such' is not in the string table"));
    CHECK(has(b.warnings, "scripts/scene.lua", "Strings.Get(\"gone\"): no such key"));
    CHECK(has(b.warnings, "scripts/scene.lua' line 1", "computed key"));
    CHECK(has(b.warnings, "element 'Score', key 'hud.score', language 'en'", "112 px wide, the element 40 px"));
    CHECK(has(b.warnings, "element 'Score', key 'hud.score', language 'fr'", "0x20-0x7E"));
    CHECK(has(b.warnings, "language 'fr': 'menu.quit' has no text"));
    CHECK(!has(b.warnings, "language 'en'", "no text"));
    // A prefix carries the keys under it, and silences the computed-key warning.
    scene.settings.stringPrefixes = {"menu."};
    scene.canvases[0].elements[0].textKey = "menu.long";
    b = splash::bakeStrings(scene, t, {}, read);
    CHECK(std::find(b.keys.begin(), b.keys.end(), "menu.long") != b.keys.end() && !has(b.warnings, "computed key"));
    CHECK(has(b.warnings, "element 'Start', key 'menu.long', language 'en'", "70 bytes, cut to 63"));
    CHECK(has(b.warnings, "key 'menu.long', language 'fr'", "\"\xC3\xA9\" shows as '?'"));
    // Card remembered: the boot read is in.
    t.rememberOnCard = true;
    CHECK(splash::bakeStrings(scene, t, {}, read).library.find("local CARD = true") != std::string::npos);
    // No strings anywhere: nothing generated; strings without a table: one warning.
    splash::Scene plain;
    CHECK(splash::bakeStrings(plain, t, {}, read).library.empty());
    splash::StringsBake nt = splash::bakeStrings(scene, splash::StringTable{}, {}, read);
    CHECK(nt.library.empty() && has(nt.warnings, "no string table"));
}

// Every default-language text fits its element: the bake warns about the other language only.
static void testStringsNoDefaultWarnings() {
    using namespace stringstest;
    splash::Scene scene;
    splash::UICanvas cv;
    cv.name = "Menu";
    cv.elements = {textElement("Start", "menu.start"), textElement("Score", "hud.score")};
    scene.canvases.push_back(cv);
    auto read = [](const std::string& p) -> std::string { throw std::runtime_error("no " + p); };
    splash::StringsBake b = splash::bakeStrings(scene, table2(), {}, read);
    CHECK(!has(b.warnings, "language 'en'"));
    CHECK(has(b.warnings, "key 'hud.score', language 'fr'"));
}

static void testStringsExport() {
    using namespace stringstest;
    const fs::path project = g_outDir / "strings-export";
    fs::remove_all(project);
    fs::copy(fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard", project, fs::copy_options::recursive);
    splash::Scene scene = splash::loadScene(project / "courtyard.scene");
    splash::UICanvas cv;
    cv.name = "Hud";
    cv.elements = {textElement("Title", "menu.start")};
    scene.canvases.push_back(cv);
    const fs::path out = project / "out" / "scene.splashpack";
    fs::create_directories(out.parent_path());
    // Without strings.json: a warning, the element's own text.
    splash::ExportResult r0 = splash::exportSplashpack(scene, project, out);
    CHECK(r0.ok() && has(r0.warnings, "no string table") && r0.stats.stringsLuaBytes == 0);
    CHECK(splash::writeStringTable(splash::stringTablePath(project), table2()));
    splash::ExportResult r = splash::exportSplashpack(scene, project, out);
    CHECK(r.ok() && r.stats.stringsLuaBytes > 0);
    CHECK(splash::ramBudget(r.stats).used == splash::ramBudget(r0.stats).used - r0.stats.splashpackBytes +
                                                 r.stats.splashpackBytes + r.stats.stringsLuaBytes);
    std::ifstream in(out, std::ios::binary);
    const std::string pack((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(pack.find("_G.Strings = S") != std::string::npos && pack.find("Jouer") != std::string::npos);
    CHECK(pack.find("Start") != std::string::npos && pack.find("own text") == std::string::npos);
    // Bytecode: the generated library compiles.
    splash::ExportOptions bc;
    bc.luaBytecode = true;
    CHECK(splash::exportSplashpack(scene, project, project / "out" / "bc.splashpack", bc).ok());
    // A Blocks script's literal key is found through its Lua.
    writeFile(project / "scripts" / "keys.lua", "function onCreate(self) Debug.Log(Strings.Get(\"unused\")) end\n");
    scene.objects[0].script.emplace();
    scene.objects[0].script->lua = "scripts/keys.lua";
    splash::ExportResult k = splash::exportSplashpack(scene, project, out, bc);
    std::ifstream in2(out, std::ios::binary);
    const std::string pack2((std::istreambuf_iterator<char>(in2)), std::istreambuf_iterator<char>());
    CHECK(k.ok() && pack2.find("Jamais") != std::string::npos);
}

// The loading screen: its pack carries every language, and is the version
// without them when no key needs them (psxsplash#238).
static void testStringsLoadingScreen() {
    using namespace stringstest;
    const fs::path project = g_outDir / "strings-loading";
    fs::remove_all(project);
    fs::create_directories(project);
    splash::Scene scene;
    splash::UICanvas cv;
    cv.name = "Wait";
    splash::UIElement box;
    box.type = splash::UIElementType::Box;
    box.name = "back";
    cv.elements = {box, textElement("Start", "menu.start"), textElement("Plain", ""), textElement("Quit", "menu.quit"),
                   textElement("Score", "hud.score")};
    scene.canvases.push_back(cv);
    scene.settings.loadingCanvas = "Wait";
    const fs::path out = project / "scene.loading";
    auto pack = [&] {
        splash::ExportResult r = splash::exportLoaderPack(scene, project, out);
        CHECK(r.ok());
        std::ifstream in(out, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    auto u16 = [](const std::string& p, size_t at) { return size_t(uint8_t(p[at])) | size_t(uint8_t(p[at + 1])) << 8; };
    auto u32 = [&](const std::string& p, size_t at) { return u16(p, at) | u16(p, at + 2) << 16; };
    // No string table: each element's own text.
    const std::string without = pack();
    CHECK(without.size() > 20 && u16(without, 2) == 2 && without.find("own text") != std::string::npos);

    splash::StringTable t = table2();
    t.languages.push_back({"it", "Italiano"});
    for (splash::StringEntry& e : t.entries) e.text.push_back(e.key == "menu.start" ? "Inizia" : "");
    CHECK(splash::writeStringTable(splash::stringTablePath(project), t));
    const std::string p = pack();
    CHECK(p.size() > 20 && u16(p, 2) == 3);
    if (p.size() <= 20 || u16(p, 2) != 3) return;
    const size_t at = u32(p, 16);
    // 'Quit' has the same text in all three and needs no row.
    CHECK(at % 4 == 0 && u16(p, at) == 3 && u16(p, at + 2) == 2);
    auto row = [&](size_t i) { return at + 4 + i * 12; };
    auto str = [&](size_t i, size_t l) { return std::string(p.c_str() + u32(p, row(i) + 4 + l * 4)); };
    CHECK(u32(p, row(0)) == 1 && str(0, 0) == "Jouer" && str(0, 1) == "Inizia");
    CHECK(u32(p, row(1)) == 4 && str(1, 0) == "Points\nmultiligne" && str(1, 1) == "Score, \"total\"");
    // The elements hold the default language, and only the one without a key its own text.
    CHECK(p.find("Start") != std::string::npos && p.find("Quit") != std::string::npos);
    CHECK(p.find("own text") != std::string::npos && p.find("own text") == p.rfind("own text"));

    // Every key the same in all languages: the older version, with the key's text.
    scene.canvases[0].elements = {textElement("Quit", "menu.quit")};
    const std::string same = pack();
    CHECK(u16(same, 2) == 2 && same.find("own text") == std::string::npos);
}

static void testStringsBlocks() {
    splash::LuaGen g = splash::blocksToLua(
        blockScript({}, {{blk("on_create"), blk("log", "", {blk("text_for_key", "menu.start")}),
                          blk("set_language", "", {blk("text", "fr")}),
                          blk("set_ui_text", "Hud/Title", {blk("join", "", {blk("language"), blk("text", "!")})}),
                          blk("save_language")}}));
    CHECK(g.errors.empty());
    for (const char* want : {"Debug.Log(Strings.Get(\"menu.start\"))", "Strings.SetLanguage(\"fr\")",
                             "UI.SetText(UI.FindElement(UI.FindCanvas(\"Hud\"), \"Title\"), tostring(",
                             "Strings.Language()", "Strings.Save()"})
        CHECK(g.lua.find(want) != std::string::npos);
    CHECK(splash::compileLua(g.lua, "strings.blocks").size() > 0);
    // The key a block names is one the export carries.
    CHECK(splash::scanStringRefs(g.lua).keys == std::vector<std::string>{"menu.start"});
    // No key, no element: located errors.
    splash::LuaGen bad =
        splash::blocksToLua(blockScript({}, {{blk("on_create"), blk("log", "", {blk("text_for_key", "")}),
                                              blk("set_ui_text", "Hud", {blk("text", "x")})}}));
    CHECK(bad.errors.size() == 2 && bad.errors[0].find("no key chosen") != std::string::npos &&
          bad.errors[1].find("no UI text chosen") != std::string::npos);
    // Their own palette category, after Debug.
    CHECK(splash::findBlockSpec("text_for_key")->category == "Text" &&
          splash::findBlockSpec("set_ui_text")->field == splash::BlockField::UiText);
    CHECK(!splash::blockNameError("Strings").empty());
}

static void testStringsDoc() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "strings-doc";
    fs::remove_all(dir);
    fs::create_directories(dir);
    editor::StringsDoc d;
    d.sync(dir);
    CHECK(d.table().languages.empty() && !d.canUndo());
    std::string err;
    CHECK(d.addKey("k", &err) && !d.addKey("k", &err) &&
          err.find("already") != std::string::npos);  // no language needed
    CHECK(d.addLanguage("en", "English", &err) && d.addLanguage("fr", "", &err) && d.table().languages[1].name == "fr");
    CHECK(!d.addLanguage("en", "again", &err) && err.find("already") != std::string::npos);
    CHECK(!d.addLanguage("e n", "", &err));
    CHECK(d.addKey(d.freeKey("new.key"), &err) && d.freeKey("new.key") == "new.key_2");
    CHECK(d.setText("new.key", 1, "Bonjour") && !d.setText("new.key", 1, "Bonjour") && !d.setText("nope", 0, "x"));
    CHECK(d.renameKey("new.key", "hello", &err) && !d.renameKey("hello", "", &err) && d.table().find("hello"));
    // Saved at once, read back by a fresh doc.
    editor::StringsDoc e;
    e.sync(dir);
    CHECK(e.table().find("hello") && e.table().find("hello")->text[1] == "Bonjour");
    // One undo step per edit, the file following.
    const size_t steps = 6;  // k, en, fr, new.key, text, rename
    size_t undone = 0;
    while (d.undo()) undone++;
    CHECK(undone == steps && d.table().languages.empty() &&
          splash::readStringTable(splash::stringTablePath(dir)).languages.empty());
    // Redo replays in order: k, then en, then fr.
    CHECK(d.redo() && d.redo() && d.table().languages.size() == 1);
    CHECK(d.redo() && d.table().languages.size() == 2 && d.canRedo());
    CHECK(d.deleteLanguage(0, &err) && d.table().languages.size() == 1 && d.table().languages[0].id == "fr" &&
          !d.canRedo());
    // The preview scene shows a key's text in the preview language.
    splash::Scene sc;
    splash::UICanvas cv;
    splash::UIElement el;
    el.type = splash::UIElementType::Text;
    el.text = "own";
    el.textKey = "k2";
    cv.elements = {el};
    sc.canvases = {cv};
    splash::StringTable t;
    t.languages = {{"en", "English"}, {"fr", "French"}};
    t.entries = {{"k2", {"Hi", ""}}};
    CHECK(editor::previewScene(sc, t, 0).canvases[0].elements[0].text == "Hi");
    CHECK(editor::previewScene(sc, t, 1).canvases[0].elements[0].text == "Hi");  // empty fr: the default
    t.entries[0].text = {"", "Salut"};
    CHECK(editor::previewScene(sc, t, 0).canvases[0].elements[0].text ==
          "own");  // no default text: its own, as exported
    CHECK(editor::filterStrings(t, "SAL") == std::vector<int>{0} && editor::filterStrings(t, "zz").empty());
}

// Dragging a row of a list (#341, #342): the gap it is dropped in gives its
// new index, and the move shifts the rows between by one.
static void testListReorder() {
    // Gaps 0..n of 4 rows; the gaps either side of the dragged row are no move.
    CHECK(ui::dropIndex(0, 4, 4) == 3 && ui::dropIndex(3, 0, 4) == 0 && ui::dropIndex(1, 3, 4) == 2);
    CHECK(ui::dropIndex(2, 2, 4) == -1 && ui::dropIndex(2, 3, 4) == -1);
    CHECK(ui::dropIndex(-1, 0, 4) == -1 && ui::dropIndex(4, 0, 4) == -1 && ui::dropIndex(0, 5, 4) == -1 &&
          ui::dropIndex(0, -1, 4) == -1);
    std::vector<int> v{0, 1, 2, 3};
    CHECK(ui::moveItem(v, 0, 3) && (v == std::vector<int>{1, 2, 3, 0}));   // first to last
    CHECK(ui::moveItem(v, 3, 0) && (v == std::vector<int>{0, 1, 2, 3}));   // last to first
    CHECK(ui::moveItem(v, 1, 2) && (v == std::vector<int>{0, 2, 1, 3}));   // by one: the arrows' swap
    CHECK(!ui::moveItem(v, 2, 2) && (v == std::vector<int>{0, 2, 1, 3}));  // onto itself
    CHECK(!ui::moveItem(v, 0, 4) && !ui::moveItem(v, -1, 0) && !ui::moveItem(v, 4, 1) &&
          (v == std::vector<int>{0, 2, 1, 3}));
    std::vector<int> none;
    CHECK(!ui::moveItem(none, 0, 0));
}

// The Strings window's row drag and Sort by key: one undo step each, saved
// at once, strings.json keeping the order.
static void testStringsReorder() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "strings-reorder";
    fs::remove_all(dir);
    fs::create_directories(dir);
    editor::StringsDoc d;
    d.sync(dir);
    std::string err;
    CHECK(d.addLanguage("en", "English", &err));
    for (const char* k : {"menu.start", "hud.score", "menu.quit", "boot.title"}) CHECK(d.addKey(k, &err));
    CHECK(d.setText("hud.score", 0, "Score"));
    auto keys = [](const splash::StringTable& t) {
        std::vector<std::string> out;
        for (const splash::StringEntry& e : t.entries) out.push_back(e.key);
        return out;
    };
    using V = std::vector<std::string>;
    CHECK(d.moveKey(0, 3) && (keys(d.table()) == V{"hud.score", "menu.quit", "boot.title", "menu.start"}));
    // The file has the new order and the texts go with their keys.
    const splash::StringTable read = splash::readStringTable(splash::stringTablePath(dir));
    CHECK((keys(read) == V{"hud.score", "menu.quit", "boot.title", "menu.start"}) &&
          read.entries[0].text[0] == "Score");
    CHECK(d.moveKey(3, 0) && (keys(d.table()) == V{"menu.start", "hud.score", "menu.quit", "boot.title"}));
    CHECK(!d.moveKey(1, 1) && !d.moveKey(0, 4) && !d.moveKey(-1, 0));  // no step
    CHECK(d.sortByKey() && (keys(d.table()) == V{"boot.title", "hud.score", "menu.quit", "menu.start"}) &&
          !d.sortByKey());
    CHECK((keys(splash::readStringTable(splash::stringTablePath(dir))) ==
           V{"boot.title", "hud.score", "menu.quit", "menu.start"}));
    // Undo: the sort, then the two moves.
    CHECK(d.undo() && (keys(d.table()) == V{"menu.start", "hud.score", "menu.quit", "boot.title"}));
    CHECK(d.undo() && (keys(d.table()) == V{"hud.score", "menu.quit", "boot.title", "menu.start"}));
    CHECK(d.undo() && (keys(d.table()) == V{"menu.start", "hud.score", "menu.quit", "boot.title"}));
    CHECK(d.table().find("hud.score")->text[0] == "Score" && d.redo() && keys(d.table())[3] == "menu.start");
}

TEST(Strings, testStringTable) { testStringTable(); }
TEST(Strings, testStringScan) { testStringScan(); }
TEST(Strings, testStringsBake) { testStringsBake(); }
TEST(Strings, testStringsNoDefaultWarnings) { testStringsNoDefaultWarnings(); }
TEST(Strings, testStringsExport) { testStringsExport(); }
TEST(Strings, testStringsLoadingScreen) { testStringsLoadingScreen(); }
TEST(Strings, testStringsBlocks) { testStringsBlocks(); }
TEST(Strings, testStringsDoc) { testStringsDoc(); }
TEST(Strings, testListReorder) { testListReorder(); }
TEST(Strings, testStringsReorder) { testStringsReorder(); }
