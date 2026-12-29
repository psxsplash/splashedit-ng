#include "test_helpers.hh"

using namespace edtest;

namespace {

// The block with its player set ("3", or "" for the default).
splash::Block bplayer(splash::Block b, const char* player) {
    b.player = player;
    return b;
}

void testBlocksNewBlock() {
    namespace eb = editor::blk;
    auto args = [](const splash::Block& b) {
        std::string s;
        for (const splash::Block& a : b.args)
            s += (s.empty() ? "" : ",") + (a.op.empty() ? std::string("_") : a.op + "=" + a.field);
        return s;
    };
    CHECK(args(eb::newBlock("move_by")) == "number=0,number=0,number=0" && eb::newBlock("move_by").field == "self");
    CHECK(args(eb::newBlock("go_to")) == "number=0,number=0,number=0");
    CHECK(args(eb::newBlock("set_var")) == "number=0" && eb::newBlock("set_var").field.empty());
    CHECK(args(eb::newBlock("change_var")) == "number=1");
    CHECK(args(eb::newBlock("repeat")) == "number=10" && eb::newBlock("repeat").bodies.size() == 1);
    CHECK(args(eb::newBlock("wait")) == "number=1");
    CHECK(eb::newBlock("wait_until").args.size() == 1 && eb::newBlock("wait_until").args[0].op.empty());
    CHECK(args(eb::newBlock("random")) == "number=1,number=10" && args(eb::newBlock("add")) == "number=0,number=0");
    CHECK(args(eb::newBlock("log")) == "text=" && args(eb::newBlock("join")) == "text=,text=" &&
          args(eb::newBlock("load_scene")) == "text=");
    CHECK(args(eb::newBlock("if")) == "_" && eb::newBlock("if").bodies.size() == 1 &&
          eb::newBlock("if_else").bodies.size() == 2);
    CHECK(args(eb::newBlock("and")) == "_,_" && args(eb::newBlock("not")) == "_" && args(eb::newBlock("while")) == "_");
    CHECK(args(eb::newBlock("eq")) == "number=0,number=0");
    CHECK(eb::newBlock("on_button_press").field == "CROSS" && eb::newBlock("bool").field == "true" &&
          eb::newBlock("number").field == "0");
    CHECK(eb::newBlock("hide").args.empty() && eb::newBlock("hide").bodies.empty() && eb::newBlock("fly").op == "fly");
    CHECK(eb::newBlock("light_on").field.empty() && eb::newBlock("light_off").args.empty());
    CHECK(args(eb::newBlock("remember")) == "number=0" && eb::newBlock("remember").field.empty() &&
          eb::newBlock("remembered").args.empty());
    CHECK(args(eb::newBlock("play_cdda")) == "number=2" && eb::newBlock("play_cdda").field == "true" &&
          eb::newBlock("stop_cdda").args.empty() && splash::findBlockSpec("stop_cdda")->category == "Sound and scenes");
    // Every block fits the catalogue, and the statements that need no choice make Lua as they come.
    bool shapes = true;
    for (const splash::BlockSpec& sp : splash::blockCatalogue()) {
        const splash::Block b = eb::newBlock(sp.op);
        shapes = shapes && b.args.size() == size_t(sp.args) && b.bodies.size() == size_t(sp.bodies);
    }
    CHECK(shapes);
    const splash::LuaGen g = splash::blocksToLua(blockScript(
        {}, {{eb::newBlock("on_create"), eb::newBlock("move_by"), eb::newBlock("repeat"), eb::newBlock("log")}}));
    CHECK(g.errors.empty() && g.lua.find("Debug.Log(\"\")") != std::string::npos);
    // The palette's categories, every block in one of them.
    CHECK(splash::blockCategories().size() == 12 && splash::blockCategories().front() == "Events" &&
          splash::blockCategories()[3] == "Sound and scenes" && splash::blockCategories()[8] == "Controllers" &&
          splash::blockCategories()[9] == "Debug" && splash::blockCategories()[10] == "Text" &&
          splash::blockCategories().back() == "Screen");
    bool cats = true;
    for (const splash::BlockSpec& sp : splash::blockCatalogue())
        cats = cats &&
               std::find(splash::blockCategories().begin(), splash::blockCategories().end(), sp.category) !=
                   splash::blockCategories().end() &&
               ((sp.kind == splash::BlockKind::Hat) == (sp.category == "Events"));
    CHECK(cats && splash::findBlockSpec("hide")->category == "Objects" &&
          splash::findBlockSpec("join")->category == "Operators");
}

// Controller blocks: a player per block (1 by default), a button hat's
// player filter through the callback's third argument, mouse buttons in a
// chain of their own that tests the device, the player in the file (which
// is then version 2), and the editor's player well and its edits.
void testBlocksPlayers() {
    namespace eb = editor::blk;
    using splash::Block;
    std::vector<std::string> generated;
    auto lua = [&](const splash::BlockScript& sc) {
        splash::LuaGen g = splash::blocksToLua(sc);
        for (const std::string& e : g.errors) std::fprintf(stderr, "  blocks: %s\n", e.c_str());
        if (!g.errors.empty()) return std::string("<errors>");
        generated.push_back(g.lua);
        return g.lua;
    };
    auto error = [&](const splash::BlockScript& sc) {
        splash::LuaGen g = splash::blocksToLua(sc);
        return g.errors.size() == 1 ? g.errors[0] : "<" + std::to_string(g.errors.size()) + " errors>";
    };
    auto expr = [&](Block e) {
        std::string out = lua(blockScript({{"x", "0"}}, {{blk("on_create"), blk("set_var", "x", {std::move(e)})}}));
        const std::string head = "local x = 0\n\nfunction onCreate(self)\n    x = ";
        if (out.rfind(head, 0) != 0 || out.size() < head.size() + 5) return out;
        return out.substr(head.size(), out.size() - head.size() - 5);
    };
    auto oneExpr = [&](Block e) {
        return error(blockScript({{"x", "0"}}, {{blk("on_create"), blk("set_var", "x", {std::move(e)})}}));
    };

    // Each controller block, at player 1 and at another.
    // Player 1 holding a button: the Lua it made before players.
    CHECK(expr(blk("button_held", "CROSS")) == "Input.IsHeldPlayer1(Input.CROSS)");
    CHECK(expr(bplayer(blk("button_held", "TRIANGLE"), "3")) == "Input.IsHeld(3, Input.TRIANGLE)");
    CHECK(expr(blk("button_pressed", "START")) == "Input.IsPressed(1, Input.START)");
    // A mouse button shares R1's or L1's bit: the block is true only when the player has a mouse,
    // also for player 1 holding it (no IsHeldPlayer1 there).
    CHECK(expr(bplayer(blk("button_pressed", "MOUSE_RIGHT"), "8")) ==
          "(Input.GetDevice(8) == \"mouse\" and Input.IsPressed(8, Input.MOUSE_RIGHT))");
    CHECK(expr(bplayer(blk("button_released", "MOUSE_LEFT"), "2")) ==
          "(Input.GetDevice(2) == \"mouse\" and Input.IsReleased(2, Input.MOUSE_LEFT))");
    CHECK(expr(blk("button_held", "MOUSE_LEFT")) ==
          "(Input.GetDevice(1) == \"mouse\" and Input.IsHeld(1, Input.MOUSE_LEFT))");
    CHECK(expr(bplayer(blk("button_held", "MOUSE_RIGHT"), "5")) ==
          "(Input.GetDevice(5) == \"mouse\" and Input.IsHeld(5, Input.MOUSE_RIGHT))");
    CHECK(expr(blk("not", "", {blk("button_held", "MOUSE_LEFT")})) ==
          "not (Input.GetDevice(1) == \"mouse\" and Input.IsHeld(1, Input.MOUSE_LEFT))");
    // R1 and L1 themselves stay plain.
    CHECK(expr(bplayer(blk("button_pressed", "R1"), "2")) == "Input.IsPressed(2, Input.R1)" &&
          expr(blk("button_held", "L1")) == "Input.IsHeldPlayer1(Input.L1)");
    CHECK(expr(blk("mouse_x")) == "(Input.GetMouse(1))");
    CHECK(expr(bplayer(blk("mouse_y"), "4")) == "select(2, Input.GetMouse(4))");
    CHECK(expr(blk("stick", "left x")) == "(Input.GetAnalog(1, 0))");
    CHECK(expr(blk("stick", "left y")) == "select(2, Input.GetAnalog(1, 0))");
    CHECK(expr(bplayer(blk("stick", "right x"), "2")) == "(Input.GetAnalog(2, 1))");
    CHECK(expr(bplayer(blk("stick", "right y"), "5")) == "select(2, Input.GetAnalog(5, 1))");
    CHECK(expr(blk("device_is", "mouse")) == "Input.GetDevice(1) == \"mouse\"");
    CHECK(expr(bplayer(blk("device_is", "none"), "7")) == "Input.GetDevice(7) == \"none\"");
    // A comparison: parenthesised under not.
    CHECK(expr(blk("not", "", {blk("device_is", "analog")})) == "not (Input.GetDevice(1) == \"analog\")");
    CHECK(expr(blk("add", "", {blk("mouse_x"), blk("stick", "left y")})) ==
          "(Input.GetMouse(1)) + select(2, Input.GetAnalog(1, 0))");
    // What it refuses.
    CHECK(oneExpr(bplayer(blk("button_held", "CROSS"), "9")) ==
          "stack 1, block 2 (set_var), input 1 (button_held): player \"9\" is not 1 to 8");
    CHECK(oneExpr(bplayer(blk("mouse_x"), "0")) ==
          "stack 1, block 2 (set_var), input 1 (mouse_x): player \"0\" is not 1 to 8");
    CHECK(oneExpr(blk("device_is", "gun")) ==
          "stack 1, block 2 (set_var), input 1 (device_is): unknown device \"gun\"");
    CHECK(oneExpr(blk("stick", "")) == "stack 1, block 2 (set_var), input 1 (stick): no stick axis chosen");
    CHECK(oneExpr(bplayer(blk("frame_count"), "2")) ==
          "stack 1, block 2 (set_var), input 1 (frame_count): has a player, but the block takes none");
    CHECK(error(blockScript({}, {{bplayer(blk("on_create"), "2"), blk("log", "", {blk("text", "a")})}})) ==
          "stack 1, block 1 (on_create): has a player, but the block takes none");
    CHECK(error(blockScript({},
                            {{bplayer(blk("on_button_press", "CROSS"), "any"), blk("log", "", {blk("text", "a")})}})) ==
          "stack 1, block 1 (on_button_press): player \"any\" is not 1 to 8");

    // Hats: without a player or a mouse button, the Lua it always made.
    auto log = [](const char* t) { return blk("log", "", {blk("text", t)}); };
    CHECK(lua(blockScript({}, {{blk("on_button_press", "CROSS"), log("x")}})) ==
          "function onButtonPress(self, button)\n    if button == Input.CROSS then\n        Debug.Log(\"x\")\n    "
          "end\nend\n");
    // A player filter names the third argument and tests it.
    CHECK(lua(blockScript({}, {{bplayer(blk("on_button_press", "CROSS"), "2"), log("p2")}})) ==
          "function onButtonPress(self, button, byPlayer)\n    if button == Input.CROSS then\n        if byPlayer == 2 "
          "then\n"
          "            Debug.Log(\"p2\")\n        end\n    end\nend\n");
    // Any player and player 2 in one arm, in stack order; a mouse button in its own chain,
    // which tests the device (MOUSE_LEFT is R1's bit), after the pad's.
    CHECK(lua(blockScript({}, {{blk("on_button_release", "MOUSE_LEFT"), log("click")},
                               {blk("on_button_release", "CROSS"), log("any")},
                               {bplayer(blk("on_button_release", "MOUSE_RIGHT"), "6"), log("right6")},
                               {bplayer(blk("on_button_release", "CROSS"), "2"), log("p2")},
                               {blk("on_button_release", "R1"), log("r1")}})) ==
          "function onButtonRelease(self, button, byPlayer)\n"
          "    if button == Input.CROSS then\n        Debug.Log(\"any\")\n\n        if byPlayer == 2 then\n"
          "            Debug.Log(\"p2\")\n        end\n"
          "    elseif button == Input.R1 then\n        Debug.Log(\"r1\")\n    end\n"
          "    if button == Input.MOUSE_LEFT and Input.GetDevice(byPlayer) == \"mouse\" then\n        "
          "Debug.Log(\"click\")\n"
          "    elseif button == Input.MOUSE_RIGHT and Input.GetDevice(byPlayer) == \"mouse\" then\n"
          "        if byPlayer == 6 then\n            Debug.Log(\"right6\")\n        end\n    end\nend\n");
    // Only a mouse button: its chain alone.
    CHECK(lua(blockScript({}, {{blk("on_button_press", "MOUSE_LEFT"), log("m")}})) ==
          "function onButtonPress(self, button, byPlayer)\n"
          "    if button == Input.MOUSE_LEFT and Input.GetDevice(byPlayer) == \"mouse\" then\n        "
          "Debug.Log(\"m\")\n    end\nend\n");
    // A filtered stack that waits: its task inside the test.
    const std::string waits = lua(
        blockScript({}, {{bplayer(blk("on_button_press", "CIRCLE"), "3"), blk("wait", "", {bnum("1")}), log("w")}}));
    CHECK(waits.find("function onButtonPress(self, button, byPlayer)\n    if button == Input.CIRCLE then\n        if "
                     "byPlayer == 3 then\n"
                     "            startTask(\"onButtonPress_CIRCLE\", function()\n") != std::string::npos &&
          waits.find("            end)\n        end\n    end\nend\n") != std::string::npos &&
          waits.find("resumeTask(\"onButtonPress_CIRCLE\", dt)") != std::string::npos);
    CHECK(splash::blockNameError("byPlayer") == "\"byPlayer\" is reserved");

    // The file: version 2 with a player, 1 without; parse(save) gives it back, byte-stable.
    const splash::BlockScript withP =
        blockScript({}, {{bplayer(blk("on_button_press", "CROSS"), "4"),
                          blk("if", "", {bplayer(blk("button_held", "MOUSE_LEFT"), "2")}, {{log("y")}})}});
    const std::string saved = splash::saveBlocks(withP);
    CHECK(saved.find("\"version\": 2,") != std::string::npos && saved.find("\"player\": \"4\"") != std::string::npos &&
          saved.find("\"player\": \"2\"") != std::string::npos);
    CHECK(splash::parseBlocks(saved, "p.blocks") == withP &&
          splash::saveBlocks(splash::parseBlocks(saved, "p.blocks")) == saved);
    const splash::BlockScript noP =
        blockScript({}, {{blk("on_button_press", "MOUSE_LEFT"), blk("if", "", {blk("device_is", "mouse")}, {{}})}});
    const std::string saved1 = splash::saveBlocks(noP);
    CHECK(saved1.find("\"version\": 1,") != std::string::npos && saved1.find("player") == std::string::npos &&
          splash::parseBlocks(saved1, "p.blocks") == noP);
    bool threw = false;
    try {
        splash::parseBlocks(
            "{\"format\":\"splashedit-blocks\",\"version\":2,\"stacks\":[{\"blocks\":[{\"op\":\"mouse_x\",\"player\":3}"
            "]}]}",
            "p.blocks");
    } catch (const std::exception& e) {
        threw = std::string(e.what()) == "p.blocks: stacks[0].blocks[0].player: not a string";
    }
    CHECK(threw);

    // Names, lists, defaults.
    CHECK(splash::blockButtonLabel("MOUSE_LEFT") == "mouse left" &&
          splash::blockButtonLabel("MOUSE_RIGHT") == "mouse right" && splash::blockButtonLabel("L1") == "L1");
    CHECK(splash::blockDevices().size() == 4 && splash::blockDevices().front() == "pad" &&
          splash::blockSticks().size() == 4 && splash::blockSticks().back() == "right y");
    CHECK(splash::blockTakesPlayer(*splash::findBlockSpec("on_button_press")) &&
          splash::blockTakesPlayer(*splash::findBlockSpec("mouse_y")) &&
          !splash::blockTakesPlayer(*splash::findBlockSpec("on_create")) &&
          !splash::blockTakesPlayer(*splash::findBlockSpec("hide")));
    int controllers = 0;
    for (const splash::BlockSpec& sp : splash::blockCatalogue()) controllers += sp.category == "Controllers";
    CHECK(controllers == 6 && splash::findBlockSpec("button_held")->category == "Input" &&
          splash::findBlockSpec("device_is")->field == splash::BlockField::Device &&
          splash::findBlockSpec("stick")->field == splash::BlockField::Stick);
    CHECK(eb::newBlock("device_is").field == "mouse" && eb::newBlock("stick").field == "left x" &&
          eb::newBlock("mouse_x").field.empty() && eb::newBlock("button_pressed").field == "CROSS" &&
          eb::newBlock("button_held").player.empty());

    // The player's well: text, choices, and setPlayer keeping the default as nothing.
    const splash::BlockSpec* hat = splash::findBlockSpec("on_button_press");
    const splash::BlockSpec* held = splash::findBlockSpec("button_held");
    CHECK(eb::playerText(blk("on_button_press", "CROSS"), hat) == "anyone" &&
          eb::playerText(bplayer(blk("on_button_press", "CROSS"), "3"), hat) == "player 3" &&
          eb::playerText(blk("button_held", "CROSS"), held) == "1" &&
          eb::playerText(bplayer(blk("button_held", "CROSS"), "6"), held) == "6");
    CHECK(eb::playerChoices(*hat).size() == 9 && eb::playerChoices(*hat).front() == "any" &&
          eb::playerChoices(*held).size() == 8 && eb::playerChoices(*held).front() == "1" &&
          eb::playerChoices(*held).back() == "8");
    const splash::BlockScript one =
        blockScript({}, {{blk("on_button_press", "CROSS"), blk("if", "", {blk("button_held", "CROSS")}, {{}})}});
    const eb::Path hatP = eb::parsePath("s0.b0"), heldP = eb::parsePath("s0.b1.a0"), ifP = eb::parsePath("s0.b1");
    auto playerAt = [&](const std::optional<splash::BlockScript>& sc, const eb::Path& p) {
        return sc ? eb::blockAt(*sc, p)->player : std::string("<none>");
    };
    CHECK(playerAt(eb::setPlayer(one, hatP, "4"), hatP) == "4" &&
          playerAt(eb::setPlayer(*eb::setPlayer(one, hatP, "4"), hatP, "any"), hatP) == "");
    CHECK(playerAt(eb::setPlayer(one, heldP, "8"), heldP) == "8" &&
          playerAt(eb::setPlayer(*eb::setPlayer(one, heldP, "8"), heldP, "1"), heldP) == "");
    CHECK(!eb::setPlayer(one, heldP, "9") && !eb::setPlayer(one, heldP, "any") && !eb::setPlayer(one, hatP, "0") &&
          !eb::setPlayer(one, ifP, "2"));

    // Layout: the well is the block's, the pointer on it hits it, and "%p?" puts the "?" right after it.
    // blockScript puts every stack at 0, 0: the hat goes below, off the boolean.
    splash::BlockScript loose =
        blockScript({}, {{bplayer(blk("button_held", "MOUSE_LEFT"), "2")}, {blk("on_button_press", "CROSS")}});
    loose.stacks[1].y = 200;
    const eb::Layout l = eb::layout(loose, blkWidth);
    const eb::BlockBox* hb = l.find(eb::parsePath("s0.b0"));
    const eb::BlockBox* tb = l.find(eb::parsePath("s1.b0"));
    CHECK(hb && hb->hasPlayer && hb->hasField && blkInside(hb->player, hb->rect) && hb->field.x1 < hb->player.x0);
    CHECK(tb && tb->hasPlayer && blkInside(tb->player, tb->rect) && tb->field.x1 < tb->player.x0);
    bool glued = false, fieldText = false;
    if (hb)
        for (size_t i = 0; i + 1 < hb->pieces.size(); i++) {
            if (hb->pieces[i].player)
                glued = hb->pieces[i].text == "2" && hb->pieces[i + 1].text == "?" &&
                        hb->pieces[i + 1].rect.x0 == hb->pieces[i].rect.x1;
            if (hb->pieces[i].kind == eb::Piece::Field && !hb->pieces[i].player)
                fieldText = hb->pieces[i].text == "mouse left";
        }
    CHECK(glued && fieldText);
    if (hb) {
        const eb::Hit onPlayer =
            eb::hitTest(l, (hb->player.x0 + hb->player.x1) * 0.5f, (hb->player.y0 + hb->player.y1) * 0.5f);
        const eb::Hit onField =
            eb::hitTest(l, (hb->field.x0 + hb->field.x1) * 0.5f, (hb->field.y0 + hb->field.y1) * 0.5f);
        CHECK(onPlayer.kind == eb::Hit::Field);
        CHECK(onPlayer.player && onPlayer.path == eb::parsePath("s0.b0"));
        CHECK(onField.kind == eb::Hit::Field);
        CHECK(!onField.player && onField.path == eb::parsePath("s0.b0"));
    }

    // Every block script in the tree (fixtures, templates) reads back as it was saved,
    // and one without a player stays version 1.
    int files = 0, same = 0, v1 = 0;
    std::error_code ec;
    namespace fs = std::filesystem;
    for (const fs::path dir :
         {fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "blocks", fs::path(SPLASHEDIT_SOURCE_DIR) / "templates"})
        for (auto it = fs::recursive_directory_iterator(dir, ec); it != fs::recursive_directory_iterator();
             it.increment(ec)) {
            if (it->path().extension() != ".blocks" || it->path().filename() == "bad.blocks") continue;
            std::ifstream in(it->path(), std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            files++;
            try {
                const splash::BlockScript sc = splash::parseBlocks(text, it->path().string());
                const std::string again = splash::saveBlocks(sc);
                same += splash::parseBlocks(again, "again.blocks") == sc &&
                        splash::saveBlocks(splash::parseBlocks(again, "again.blocks")) == again;
                bool players = false;
                for (const splash::BlockStack& st : sc.stacks)
                    for (const Block& b : st.blocks) players = players || !b.player.empty();
                v1 += players || again.find("\"version\": 1,") != std::string::npos;
            } catch (const std::exception& e) {
                std::fprintf(stderr, "  blocks: %s\n", e.what());
            }
        }
    CHECK(files >= 8 && same == files && v1 == files);

    const int compiled = compiledBlocks(generated);
    CHECK(generated.size() >= 20 && compiled == int(generated.size()));
}

void testSeqRenameBlocks() {
    using editor::SeqKind;
    const splash::BlockScript s =
        blockScript({}, {{blk("on_interact"), blk("play_cutscene", "intro"),
                          blk("if", "", {blk("bool", "true")}, {{blk("play_cutscene", "intro")}}),
                          blk("play_cutscene", "outro"), blk("log", "", {blk("text", "intro")})}});
    const std::string text = splash::saveBlocks(s);
    int n = -1;
    const std::string out = editor::renameSeqInBlocks(text, SeqKind::Cutscene, "intro", "opening", &n);
    splash::BlockScript want = s;
    want.stacks[0].blocks[1].field = "opening";
    want.stacks[0].blocks[2].bodies[0][0].field = "opening";
    CHECK(n == 2 && out == splash::saveBlocks(want));  // the text block that says "intro" is no cutscene
    // Animations have no block; nothing named: the text as it was, byte for byte.
    CHECK(editor::renameSeqInBlocks(text, SeqKind::Animation, "intro", "opening", &n) == text && n == 0);
    const std::string compact =
        "{\"format\":\"splashedit-blocks\",\"version\":1,\"stacks\":[{\"blocks\":[{\"op\":\"on_create\"}]}]}";
    CHECK(editor::renameSeqInBlocks(compact, SeqKind::Cutscene, "intro", "opening", &n) == compact && n == 0);
    // Not a block script: left alone.
    CHECK(editor::renameSeqInBlocks("{", SeqKind::Cutscene, "intro", "opening", &n) == "{" && n == 0);
    CHECK(editor::renameSeqInBlocks("Cutscene.Play(\"intro\")", SeqKind::Cutscene, "intro", "opening", &n) ==
              "Cutscene.Play(\"intro\")" &&
          n == 0);

    // renameSequence sends a .blocks scene script through it, on disk and in its undo.
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "seq_rename_blocks";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "scripts", ec);
    auto get = [&](const char* p) { return fileBytes(dir / p); };
    std::ofstream(dir / "scripts/door.blocks", std::ios::binary) << text;
    std::ofstream(dir / "scripts/bad.blocks", std::ios::binary) << "{ \"intro\"";
    splash::Scene sc;
    splash::Object door, bad;
    door.name = "Door";
    door.script = splash::ScriptComponent{"scripts/door.blocks", {}};
    bad.name = "Bad";
    bad.script = splash::ScriptComponent{"scripts/bad.blocks", {}};
    sc.objects = {door, bad};
    splash::Cutscene c;
    c.name = "intro";
    sc.cutscenes.push_back(c);
    editor::Document d;
    d.reset(sc, dir, "s");
    editor::ScriptRenames sr;
    CHECK(editor::renameSequence(d, {SeqKind::Cutscene, 0}, "opening", &sr));
    CHECK(sr.refs == 2 && (sr.files == std::vector<std::string>{"scripts/door.blocks"}) && sr.leftovers.empty() &&
          sr.failed.empty());
    CHECK(get("scripts/door.blocks") == splash::saveBlocks(want) && get("scripts/bad.blocks") == "{ \"intro\"");
    CHECK(d.undo() && get("scripts/door.blocks") == text);
    fs::remove_all(dir, ec);
}

}  // namespace

// The Project panel's model: listing, classification, filters, references
// across scenes and the rename/delete rules.
// Convert to Lua: a blocks script becomes <stem>.lua (numbered when taken)
// holding the exporter's Lua, every reference following, as one undo step
// that brings the blocks back byte for byte. An errored script is refused.
void testBlocksConvert() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path proj = g_outDir / "blocksconvert" / "game";
    fs::remove_all(proj.parent_path(), ec);
    fs::create_directories(proj / "scripts", ec);
    auto write = [&](const std::string& rel, const std::string& text) {
        std::ofstream(proj / rel, std::ios::binary) << text;
    };
    auto slurp = [](const fs::path& p) { return fileBytes(p); };
    const std::string door =
        splash::saveBlocks(blockScript({{"opened", "0"}}, {{blk("on_create"), blk("log", "", {bnum("1")})}}));
    const std::string broken = splash::saveBlocks(blockScript({}, {{blk("on_create"), blk("hide")}}));
    const splash::LuaGen gen = splash::blocksToLua(splash::parseBlocks(door, "scripts/door.blocks"));
    CHECK(gen.errors.empty() && !gen.lua.empty());
    write("scripts/door.blocks", door);
    write("scripts/gate.blocks", door);
    write("scripts/gate.lua", "-- the gate's own Lua\n");
    write("scripts/bad.blocks", broken);

    // The open scene uses door.blocks as a Script; another scene file as a
    // trigger and as its scene script.
    splash::Scene sc;
    splash::Object a = named("Door");
    a.script.emplace();
    a.script->lua = "scripts/door.blocks";
    splash::Object g = named("Gate");
    g.script.emplace();
    g.script->lua = "scripts/gate.blocks";
    splash::Object b = named("Bad");
    b.script.emplace();
    b.script->lua = "scripts/bad.blocks";
    sc.objects = {a, g, b};
    splash::saveScene(sc, proj / "game.scene");
    {
        splash::Scene other;
        other.settings.script = "scripts/door.blocks";
        splash::Object t = named("Zone");
        t.trigger.emplace();
        t.trigger->lua = "scripts/door.blocks";
        other.objects.push_back(t);
        splash::saveScene(other, proj / "other.scene");
    }
    const std::string otherBefore = slurp(proj / "other.scene");

    editor::AssetIndex index;
    index.scan(proj);
    editor::Document doc;
    doc.reset(sc, proj, "game");
    editor::takeAssetMoves();

    // An errored script is refused, nothing touched.
    {
        editor::AssetOp op = editor::convertBlocksToLua(doc, index, "game.scene", "scripts/bad.blocks");
        CHECK(op.error.rfind("Can't convert: ", 0) == 0 && op.error.find("no object chosen") != std::string::npos);
        CHECK(slurp(proj / "scripts/bad.blocks") == broken && !fs::exists(proj / "scripts/bad.lua"));
        CHECK(doc.object({2})->script->lua == "scripts/bad.blocks" && !doc.canUndo() &&
              editor::takeAssetMoves().empty());
    }

    // Convert: the Lua the exporter makes, every reference follows.
    editor::AssetOp op = editor::convertBlocksToLua(doc, index, "game.scene", "scripts/door.blocks");
    CHECK(op.error.empty() && op.path == "scripts/door.lua");
    CHECK(!fs::exists(proj / "scripts/door.blocks") && slurp(proj / "scripts/door.lua") == gen.lua);
    CHECK(doc.object({0})->script->lua == "scripts/door.lua");
    {
        splash::Scene other = splash::loadScene(proj / "other.scene");
        CHECK(other.settings.script == "scripts/door.lua" && other.objects[0].trigger->lua == "scripts/door.lua");
        CHECK(op.scenes == std::vector<std::string>{"other.scene"} && op.references == 3);
        auto moved = editor::takeAssetMoves();
        CHECK(moved.size() == 1 && moved[0].first == proj / "scripts/door.blocks" &&
              moved[0].second == proj / "scripts/door.lua");
    }

    // Undo: the blocks back byte for byte, every reference with them.
    CHECK(doc.undo());
    CHECK(slurp(proj / "scripts/door.blocks") == door && !fs::exists(proj / "scripts/door.lua"));
    CHECK(doc.object({0})->script->lua == "scripts/door.blocks" && slurp(proj / "other.scene") == otherBefore);
    {
        auto moved = editor::takeAssetMoves();
        CHECK(moved.size() == 1 && moved[0].first == proj / "scripts/door.lua" &&
              moved[0].second == proj / "scripts/door.blocks");
    }
    CHECK(editor::takeAssetHistoryError().empty());
    // Redo converts again.
    CHECK(doc.redo());
    CHECK(!fs::exists(proj / "scripts/door.blocks") && slurp(proj / "scripts/door.lua") == gen.lua);
    CHECK(doc.object({0})->script->lua == "scripts/door.lua" &&
          splash::loadScene(proj / "other.scene").objects[0].trigger->lua == "scripts/door.lua");
    CHECK(editor::takeAssetHistoryError().empty());
    editor::takeAssetMoves();

    // A taken name: gate.lua is there, so gate.blocks becomes gate_2.lua.
    index.scan(proj);
    op = editor::convertBlocksToLua(doc, index, "game.scene", "scripts/gate.blocks");
    CHECK(op.error.empty() && op.path == "scripts/gate_2.lua");
    CHECK(slurp(proj / "scripts/gate.lua") == "-- the gate's own Lua\n" &&
          slurp(proj / "scripts/gate_2.lua") == gen.lua);
    CHECK(!fs::exists(proj / "scripts/gate.blocks") && doc.object({1})->script->lua == "scripts/gate_2.lua");
    CHECK(doc.undo() && slurp(proj / "scripts/gate.blocks") == door &&
          doc.object({1})->script->lua == "scripts/gate.blocks");
    CHECK(slurp(proj / "scripts/gate.lua") == "-- the gate's own Lua\n" && !fs::exists(proj / "scripts/gate_2.lua"));
    // Not a blocks script: refused.
    index.scan(proj);
    CHECK(editor::convertBlocksToLua(doc, index, "game.scene", "scripts/gate.lua").error.rfind("Can't convert: ", 0) ==
          0);
    editor::takeAssetMoves();
}

TEST(Blocks, testBlocksNewBlock) { testBlocksNewBlock(); }
TEST(Blocks, testBlocksPlayers) { testBlocksPlayers(); }
TEST(Blocks, testSeqRenameBlocks) { testSeqRenameBlocks(); }
TEST(Blocks, testBlocksConvert) { testBlocksConvert(); }
