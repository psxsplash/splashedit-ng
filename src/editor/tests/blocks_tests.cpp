#include "test_helpers.hh"

using namespace edtest;

namespace {

splash::Block bvar(const char* v) { return blk("var", v); }

void testBlocks() {
    using splash::Block;
    std::vector<std::string> generated;  // every output must compile
    auto gen = [&](const splash::BlockScript& s) {
        splash::LuaGen g = splash::blocksToLua(s);
        if (g.errors.empty()) generated.push_back(g.lua);
        return g;
    };
    auto lua = [&](const splash::BlockScript& s) {
        splash::LuaGen g = gen(s);
        for (const std::string& e : g.errors) std::fprintf(stderr, "  blocks: %s\n", e.c_str());
        return g.errors.empty() ? g.lua : std::string("<errors>");
    };
    // One error, exactly.
    auto error = [&](const splash::BlockScript& s) {
        splash::LuaGen g = gen(s);
        return g.errors.size() == 1 ? g.errors[0] : "<" + std::to_string(g.errors.size()) + " errors>";
    };
    // `x = <e>` in onCreate, with a, b, c, x declared.
    auto expr = [&](Block e) {
        std::string out = lua(blockScript({{"a", "1"}, {"b", "2"}, {"c", "3"}, {"x", "0"}},
                                          {{blk("on_create"), blk("set_var", "x", {std::move(e)})}}));
        const std::string head =
            "local a = 1\nlocal b = 2\nlocal c = 3\nlocal x = 0\n\nfunction onCreate(self)\n    x = ";
        if (out.rfind(head, 0) != 0 || out.size() < head.size() + 5) return out;
        return out.substr(head.size(), out.size() - head.size() - 5);  // "\nend\n"
    };
    Block a = bvar("a"), b = bvar("b"), c = bvar("c");

    // The door example.
    CHECK(lua(blockScript({{"opened", "false"}},
                          {{blk("on_interact"), blk("if", "", {blk("not", "", {bvar("opened")})},
                                                    {{blk("set_var", "opened", {blk("bool", "true")}),
                                                      blk("hide", "Door"), blk("play_sound", "creak")}})}})) ==
          "local opened = false\n\nfunction onInteract(self)\n    if not opened then\n        opened = true\n"
          "        Entity.SetActive(Entity.Find(\"Door\"), false)\n        Audio.Play(\"creak\")\n    end\nend\n");

    // Statements.
    CHECK(lua(blockScript({{"n", "0"}, {"t", "hi"}},
                          {{blk("on_create"), blk("change_var", "n", {bnum("2")}), blk("change_var", "n", {bnum("-1")}),
                            blk("set_var", "t", {blk("text", "a\"b\\c\nd\te")}), blk("show", "self"),
                            blk("hide", "Lamp"), blk("move_by", "self", {bnum("1"), bnum("0"), bnum("-2")}),
                            blk("go_to", "Crate", {bnum("0"), bnum("0.5"), bnum("3")}), blk("play_cutscene", "intro"),
                            blk("load_scene", "", {bnum("2")}), blk("log", "", {bvar("t")}), blk("stop")}})) ==
          "local n = 0\nlocal t = \"hi\"\n\nfunction onCreate(self)\n"
          "    n = n + 2\n    n = n - 1\n    t = \"a\\\"b\\\\c\\nd\\te\"\n    Entity.SetActive(self, true)\n"
          "    Entity.SetActive(Entity.Find(\"Lamp\"), false)\n"
          "    Entity.SetPosition(self, Vec3.add(Entity.GetPosition(self), Vec3.new(1, 0, -2)))\n"
          "    Entity.SetPosition(Entity.Find(\"Crate\"), Vec3.new(0, FixedPoint.new(1) / 2, 3))\n"
          "    Cutscene.Play(\"intro\")\n    Scene.Load(2)\n    Debug.Log(t)\n    return\nend\n");
    CHECK(lua(blockScript({{"n", "0"}, {"t", "hi"}},
                          {{blk("on_create"), blk("change_var", "n", {blk("sub", "", {bvar("n"), bnum("1")})})}})) ==
          "local n = 0\nlocal t = \"hi\"\n\nfunction onCreate(self)\n    n = n + (n - 1)\nend\n");
    // CD music: the track, looping or not, and stopping it.
    CHECK(lua(blockScript({{"n", "3"}},
                          {{blk("on_create"), blk("play_cdda", "true", {bnum("2")}),
                            blk("play_cdda", "false", {blk("add", "", {bvar("n"), bnum("1")})}), blk("stop_cdda")}})) ==
          "local n = 3\n\nfunction onCreate(self)\n    Audio.PlayCDDA(2, true)\n    Audio.PlayCDDA(n + 1, false)\n"
          "    Audio.StopCDDA()\nend\n");
    CHECK(error(blockScript({}, {{blk("on_create"), blk("play_cdda", "maybe", {bnum("2")})}})) ==
          "stack 1, block 2 (play_cdda): \"maybe\" is not true or false");
    // C blocks and loop variables by depth.
    CHECK(
        lua(blockScript(
            {{"n", "0"}},
            {{blk("on_update"),
              blk("repeat", "", {bnum("3")},
                  {{blk("repeat", "", {bvar("n")}, {{blk("change_var", "n", {bnum("1")})}})}}),
              blk("repeat", "", {bnum("2")}, {{}}),
              blk("if_else", "", {blk("gt", "", {bvar("n"), bnum("5")})},
                  {{blk("set_var", "n", {bnum("0")})}, {blk("log", "", {blk("text", "small")})}}),
              blk("while", "", {blk("lt", "", {bvar("n"), bnum("3")})}, {{blk("change_var", "n", {bnum("1")})}}),
              blk("repeat_until", "", {blk("eq", "", {bvar("n"), bnum("9")})}, {{}}),
              blk("repeat_until", "", {blk("button_held", "CROSS")}, {{}}), blk("if", "", {blk("bool", "true")})}})) ==
        "local n = 0\n\nfunction onUpdate(self, dt)\n    for i = 1, 3 do\n        for j = 1, n do\n"
        "            n = n + 1\n        end\n    end\n    for i = 1, 2 do\n    end\n    if n > 5 then\n        n = 0\n"
        "    else\n        Debug.Log(\"small\")\n    end\n    while n < 3 do\n        n = n + 1\n    end\n"
        "    while not (n == 9) do\n    end\n    while not Input.IsHeldPlayer1(Input.CROSS) do\n    end\n"
        "    if true then\n    end\nend\n");
    // A variable named like a loop variable is skipped.
    CHECK(lua(blockScript({{"i", "0"}}, {{blk("on_create"),
                                          blk("repeat", "", {bnum("2")}, {{blk("change_var", "i", {bnum("1")})}})}})) ==
          "local i = 0\n\nfunction onCreate(self)\n    for j = 1, 2 do\n        i = i + 1\n    end\nend\n");

    // Reporters.
    CHECK(expr(blk("random", "", {bnum("1"), bnum("6")})) == "Random.Range(1, 6)");
    CHECK(expr(blk("frame_count")) == "Timer.GetFrameCount()");
    CHECK(expr(blk("position_x", "self")) == "Entity.GetPosition(self).x");
    CHECK(expr(blk("position_z", "Crate")) == "Entity.GetPosition(Entity.Find(\"Crate\")).z");
    CHECK(expr(blk("button_held", "R3")) == "Input.IsHeldPlayer1(Input.R3)");
    CHECK(expr(blk("text", "")) == "\"\"");
    CHECK(expr(blk("bool", "false")) == "false");
    CHECK(expr(blk("mod", "", {a, b})) == "a % b");
    CHECK(expr(blk("div", "", {a, b})) == "a / b");

    // Precedence: parentheses only where Lua needs them.
    CHECK(expr(blk("sub", "", {a, blk("sub", "", {b, c})})) == "a - (b - c)");
    CHECK(expr(blk("sub", "", {blk("sub", "", {a, b}), c})) == "a - b - c");
    CHECK(expr(blk("mul", "", {blk("add", "", {a, b}), c})) == "(a + b) * c");
    CHECK(expr(blk("add", "", {a, blk("mul", "", {b, c})})) == "a + b * c");
    CHECK(expr(blk("div", "", {a, blk("mul", "", {b, c})})) == "a / (b * c)");
    CHECK(expr(blk("not", "", {blk("eq", "", {a, b})})) == "not (a == b)");
    CHECK(expr(blk("not", "", {blk("not", "", {a})})) == "not not a");
    CHECK(expr(blk("join", "", {a, blk("join", "", {b, c})})) == "a .. b .. c");
    CHECK(expr(blk("join", "", {blk("join", "", {a, b}), c})) == "(a .. b) .. c");
    CHECK(expr(blk("join", "", {blk("add", "", {a, b}), c})) == "a + b .. c");
    CHECK(expr(blk("or", "", {blk("and", "", {a, b}), c})) == "a and b or c");
    CHECK(expr(blk("and", "", {blk("or", "", {a, b}), c})) == "(a or b) and c");
    CHECK(expr(blk("lt", "", {blk("add", "", {a, b}), blk("join", "", {b, c})})) == "a + b < b .. c");
    CHECK(expr(blk("eq", "", {blk("eq", "", {a, b}), c})) == "a == b == c");
    CHECK(expr(blk("mul", "", {bnum("0.5"), a})) == "FixedPoint.new(1) / 2 * a");
    CHECK(expr(blk("div", "", {a, bnum("0.5")})) == "a / (FixedPoint.new(1) / 2)");
    CHECK(expr(blk("add", "", {a, bnum("-0.5")})) == "a + FixedPoint.new(-1) / 2");
    CHECK(expr(blk("sub", "", {a, bnum("-3")})) == "a - -3");
    CHECK(expr(blk("mul", "", {bnum("-3"), a})) == "-3 * a");

    // Decimals: integer-only psxlua takes them as fixed-point fractions.
    CHECK(expr(bnum("0.5")) == "FixedPoint.new(1) / 2");
    CHECK(expr(bnum("1.25")) == "FixedPoint.new(5) / 4");
    CHECK(expr(bnum("0.1")) == "FixedPoint.new(1) / 10");
    CHECK(expr(bnum("-0.5")) == "FixedPoint.new(-1) / 2");
    CHECK(expr(bnum("2.50")) == "FixedPoint.new(5) / 2");
    CHECK(expr(bnum("3")) == "3");
    CHECK(expr(bnum("-3")) == "-3");
    CHECK(expr(bnum("3.0")) == "3");
    CHECK(expr(bnum("007")) == "7");
    CHECK(expr(bnum("52428.7")) == "FixedPoint.new(524287) / 10");
    CHECK(expr(bnum("-104857.6")) == "FixedPoint.new(-524288) / 5");
    CHECK(expr(bnum("104857.4")) == "FixedPoint.new(524287) / 5");
    auto oneExpr = [&](Block e) {
        return error(blockScript({{"x", "0"}}, {{blk("on_create"), blk("set_var", "x", {std::move(e)})}}));
    };
    CHECK(oneExpr(bnum("52428.9")) ==
          "stack 1, block 2 (set_var), input 1 (number): number 52428.9 is out of range (decimals go from -524288 to "
          "524287)");
    CHECK(oneExpr(bnum("104857.8")) ==
          "stack 1, block 2 (set_var), input 1 (number): number 104857.8 is out of range (decimals go from -524288 to "
          "524287)");
    CHECK(oneExpr(bnum("524287.5")) ==
          "stack 1, block 2 (set_var), input 1 (number): number 524287.5 is out of range (decimals go from -524288 to "
          "524287)");
    CHECK(oneExpr(bnum("2147483648")) ==
          "stack 1, block 2 (set_var), input 1 (number): number 2147483648 is out of range");
    CHECK(oneExpr(bnum("0.1234567891")) ==
          "stack 1, block 2 (set_var), input 1 (number): number 0.1234567891 has more than 9 decimal places");
    CHECK(oneExpr(bnum("1e3")) == "stack 1, block 2 (set_var), input 1 (number): \"1e3\" is not a number");
    CHECK(oneExpr(bnum(".5")) == "stack 1, block 2 (set_var), input 1 (number): \".5\" is not a number");
    CHECK(oneExpr(bnum("")) == "stack 1, block 2 (set_var), input 1 (number): no number");
    CHECK(oneExpr(blk("bool", "yes")) == "stack 1, block 2 (set_var), input 1 (bool): \"yes\" is not true or false");
    // Variable values: integer, decimal, bool, else text.
    CHECK(lua(blockScript({{"p", "-4"}, {"q", "0.75"}, {"r", "true"}, {"s", "1.2.3"}, {"u", ""}}, {})) ==
          "local p = -4\nlocal q = FixedPoint.new(3) / 4\nlocal r = true\nlocal s = \"1.2.3\"\nlocal u = \"\"\n");
    CHECK(error(blockScript({{"p", "999999.5"}}, {})) ==
          "variable 1 (p): number 999999.5 is out of range (decimals go from -524288 to 524287)");

    // Hats: one function per event in catalogue order, stacks merged in
    // stack order; button hats become one if/elseif chain.
    CHECK(lua(blockScript({}, {{blk("on_interact"), blk("log", "", {bnum("1")})},
                               {blk("on_create")},
                               {blk("on_interact"), blk("log", "", {bnum("2")})},
                               {blk("on_interact")},
                               {blk("on_interact"), blk("log", "", {bnum("3")})}})) ==
          "function onCreate(self)\nend\n\nfunction onInteract(self)\n    Debug.Log(1)\n\n    Debug.Log(2)\n\n"
          "    Debug.Log(3)\nend\n");
    CHECK(lua(blockScript({}, {{blk("on_button_press", "START"), blk("log", "", {bnum("1")})},
                               {blk("on_button_release", "CROSS")},
                               {blk("on_button_press", "CROSS"), blk("log", "", {bnum("2")})},
                               {blk("on_button_press", "START"), blk("log", "", {bnum("3")})}})) ==
          "function onButtonPress(self, button)\n    if button == Input.CROSS then\n        Debug.Log(2)\n"
          "    elseif button == Input.START then\n        Debug.Log(1)\n\n        Debug.Log(3)\n    end\nend\n\n"
          "function onButtonRelease(self, button)\n    if button == Input.CROSS then\n    end\nend\n");
    std::string allHats;
    std::vector<std::vector<Block>> hatStacks;
    for (auto it = splash::blockCatalogue().rbegin(); it != splash::blockCatalogue().rend(); ++it)
        if (it->kind == splash::BlockKind::Hat) hatStacks.push_back({blk(std::string(it->op).c_str(), "L1")});
    CHECK(lua(blockScript({}, hatStacks)) ==
          "function onCreate(self)\nend\n\nfunction onUpdate(self, dt)\nend\n\nfunction "
          "onCollideWithPlayer(self)\nend\n\n"
          "function onInteract(self)\nend\n\nfunction onInteractEnter(self)\nend\n\nfunction "
          "onInteractExit(self)\nend\n\n"
          "function onCollision(self)\nend\n\nfunction onCollisionEnd(self)\nend\n\nfunction "
          "onLeaveWalkable(self)\nend\n\n"
          "function onButtonPress(self, button)\n    if button == Input.L1 then\n    end\nend\n\n"
          "function onButtonRelease(self, button)\n    if button == Input.L1 then\n    end\nend\n\n"
          "function onEnable(self)\nend\n\nfunction onDisable(self)\nend\n\n"
          "function onSceneCreationEnd()\nend\n\nfunction onTriggerEnter(index)\nend\n\nfunction "
          "onTriggerExit(index)\nend\n\n"
          "function onTimelineEvent(eventId, eventNumber)\n    if eventId == TimelineEvents.L1 then\n    end\nend\n");
    // psxsplash never calls onDestroy: no hat offers it, and a saved stack
    // under the old hat is an error rather than a silently loose stack.
    CHECK(!splash::findBlockSpec("on_destroy"));
    CHECK(error(blockScript({}, {{blk("on_create")}, {blk("on_destroy"), blk("log", "", {bnum("1")})}})) ==
          "stack 2, block 1 (on_destroy): \"when destroyed\" never runs, psxsplash does not destroy objects; move "
          "these blocks under another event");
    CHECK(splash::blockNameError("onDestroy").empty());
    // Loose stacks make nothing and are not checked.
    CHECK(lua(blockScript({}, {{blk("log", "", {bnum("1")})}, {}, {blk("nonsense")}, {blk("on_create")}})) ==
          "function onCreate(self)\nend\n");
    CHECK(lua(blockScript({}, {})).empty());

    // Errors, each located.
    auto stmt = [&](Block s) { return error(blockScript({{"n", "0"}}, {{blk("on_create"), std::move(s)}})); };
    CHECK(stmt(blk("move_by", "self", {bnum("1"), bnum("2")})) == "stack 1, block 2 (move_by): missing input 3");
    CHECK(stmt(blk("move_by", "self", {bnum("1"), blk(""), bnum("1")})) ==
          "stack 1, block 2 (move_by): missing input 2");
    CHECK(stmt(blk("log", "", {bnum("1"), bnum("2")})) == "stack 1, block 2 (log): too many inputs");
    CHECK(stmt(blk("log", "", {bnum("1")}, {{}})) == "stack 1, block 2 (log): too many bodies");
    CHECK(stmt(blk("teleport")) == "stack 1, block 2 (teleport): unknown block");
    CHECK(stmt(blk("")) == "stack 1, block 2 (empty): empty block");
    CHECK(stmt(blk("add", "", {bnum("1"), bnum("2")})) ==
          "stack 1, block 2 (add): a reporter block cannot be a statement");
    CHECK(stmt(blk("on_create")) == "stack 1, block 2 (on_create): a hat block can only start a stack");
    CHECK(stmt(blk("log", "", {blk("stop")})) ==
          "stack 1, block 2 (log), input 1 (stop): a statement block cannot be an input");
    CHECK(stmt(blk("set_var", "q", {bnum("1")})) == "stack 1, block 2 (set_var): undeclared variable \"q\"");
    CHECK(stmt(blk("change_var", "", {bnum("1")})) == "stack 1, block 2 (change_var): no variable chosen");
    CHECK(stmt(blk("log", "", {bvar("q")})) == "stack 1, block 2 (log), input 1 (var): undeclared variable \"q\"");
    CHECK(stmt(blk("if", "", {bnum("1")}, {{blk("set_var", "q", {bnum("1")})}})) ==
          "stack 1, block 2 (if), body 1, block 1 (set_var): undeclared variable \"q\"");
    CHECK(stmt(blk("if_else", "", {bnum("1")},
                   {{},
                    {
                        blk("log"),
                    }})) == "stack 1, block 2 (if_else), body 2, block 1 (log): missing input 1");
    CHECK(stmt(blk("log", "", {blk("add", "", {bnum("1")})})) ==
          "stack 1, block 2 (log), input 1 (add): missing input 2");
    CHECK(stmt(blk("hide")) == "stack 1, block 2 (hide): no object chosen");
    CHECK(stmt(blk("play_sound")) == "stack 1, block 2 (play_sound): no sound chosen");
    CHECK(stmt(blk("play_cutscene")) == "stack 1, block 2 (play_cutscene): no cutscene chosen");
    CHECK(stmt(blk("log", "", {blk("button_held", "X")})) ==
          "stack 1, block 2 (log), input 1 (button_held): unknown button \"X\"");
    CHECK(error(blockScript({}, {{blk("on_button_press", "")}})) ==
          "stack 1, block 1 (on_button_press): no button chosen");
    CHECK(error(blockScript({}, {{blk("on_button_release", "cross")}})) ==
          "stack 1, block 1 (on_button_release): unknown button \"cross\"");
    CHECK(error(blockScript({}, {{blk("on_scene_start"), blk("show", "self")}})) ==
          "stack 1, block 2 (show): self is not available in on_scene_start");
    CHECK(error(blockScript({}, {{blk("on_trigger_enter"), blk("log", "", {blk("position_y", "self")})}})) ==
          "stack 1, block 2 (log), input 1 (position_y): self is not available in on_trigger_enter");
    CHECK(error(blockScript({}, {{blk("on_create"), blk("stop"), blk("log", "", {bnum("1")})}})) ==
          "stack 1, block 2 (stop): nothing can follow stop");
    // A stop returns from the merged function, so only the last stack may stop.
    CHECK(
        error(blockScript({}, {{blk("on_create"), blk("if", "", {bnum("1")}, {{blk("stop")}})}, {blk("on_create")}})) ==
        "stack 1, block 2 (if), body 1, block 1 (stop): stop would also skip stack 2, which has the same hat");
    CHECK(lua(blockScript({}, {{blk("on_create")}, {blk("on_create"), blk("stop")}})) ==
          "function onCreate(self)\n    return\nend\n");
    CHECK(error(blockScript({{"end", "1"}}, {})) == "variable 1 (end): \"end\" is reserved");
    CHECK(error(blockScript({{"self", "1"}}, {})) == "variable 1 (self): \"self\" is reserved");
    CHECK(error(blockScript({{"dt", "1"}}, {})) == "variable 1 (dt): \"dt\" is reserved");
    CHECK(error(blockScript({{"Entity", "1"}}, {})) == "variable 1 (Entity): \"Entity\" is reserved");
    CHECK(error(blockScript({{"onCreate", "1"}}, {})) == "variable 1 (onCreate): \"onCreate\" is reserved");
    CHECK(error(blockScript({{"2x", "1"}}, {})) ==
          "variable 1 (2x): not a name (letters, digits and _, not starting with a digit)");
    CHECK(error(blockScript({{"my var", "1"}}, {})) ==
          "variable 1 (my var): not a name (letters, digits and _, not starting with a digit)");
    CHECK(error(blockScript({{"", "1"}}, {})) == "variable 1 (): no name");
    CHECK(error(blockScript({{"n", "1"}, {"n", "2"}}, {})) == "variable 2 (n): declared twice");
    CHECK(lua(blockScript({{"_n2", "1"}}, {})) == "local _n2 = 1\n");
    // wait: a stack that waits runs as a task resumed from onUpdate; others stay plain.
    {
        const std::string noWait = lua(blockScript({}, {{blk("on_create"), blk("log", "", {blk("text", "hi")})}}));
        CHECK(noWait == "function onCreate(self)\n    Debug.Log(\"hi\")\nend\n");
        const std::string w = lua(blockScript({}, {{blk("on_create"), blk("wait", "", {bnum("2")}), blk("stop")},
                                                   {blk("on_create"), blk("wait_until", "", {blk("bool", "true")})},
                                                   {blk("on_create"), blk("log", "", {blk("text", "now")})}}));
        CHECK(w.find("local function startTask(name, fn)") != std::string::npos);
        CHECK(w.find("local function wait(seconds)") != std::string::npos);
        CHECK(w.find("function onCreate(self)\n    startTask(\"onCreate_1\", function()\n        wait(2)\n        "
                     "return\n    end)\n\n"
                     "    startTask(\"onCreate_2\", function()\n        while not true do\n            "
                     "coroutine.yield()\n        end\n"
                     "    end)\n\n    Debug.Log(\"now\")\nend\n") != std::string::npos);
        CHECK(w.find("function onUpdate(self, dt)\n    if tasks.onCreate_1 then\n        resumeTask(\"onCreate_1\", "
                     "dt)\n    end\n"
                     "    if tasks.onCreate_2 then") != std::string::npos);
        // wait until alone needs no wait helper.
        const std::string u =
            lua(blockScript({}, {{blk("on_interact"), blk("wait_until", "", {blk("bool", "true")})}}));
        CHECK(u.find("startTask(\"onInteract\"") != std::string::npos &&
              u.find("local function wait(") == std::string::npos);
        // A waiting every-frame stack is itself a task, started after the resumes.
        const std::string f = lua(blockScript({}, {{blk("on_update"), blk("wait", "", {bnum("1")})}}));
        CHECK(f.find("function onUpdate(self, dt)\n    if tasks.onUpdate then\n        resumeTask(\"onUpdate\", dt)\n  "
                     "  end\n\n"
                     "    startTask(\"onUpdate\", function()\n        wait(1)\n    end)\nend\n") != std::string::npos);
        CHECK(error(blockScript({}, {{blk("on_scene_start"), blk("wait", "", {bnum("1")})}})) ==
              "stack 1, block 2 (wait): wait only works in object scripts: the scene and trigger events get no frames");
        CHECK(error(blockScript({}, {{blk("on_trigger_enter"), blk("wait_until", "", {blk("bool", "true")})}})) ==
              "stack 1, block 2 (wait_until): wait only works in object scripts: the scene and trigger events get no "
              "frames");
        CHECK(error(blockScript({}, {{blk("on_create"), blk("wait")}})) == "stack 1, block 2 (wait): missing input 1");
        CHECK(error(blockScript({{"wait", "1"}}, {})) == "variable 1 (wait): \"wait\" is reserved");
        CHECK(error(blockScript({{"tasks", "1"}}, {})) == "variable 1 (tasks): \"tasks\" is reserved");
    }
    // Lights, Persist and my name: the engine calls they make, and what they refuse.
    {
        CHECK(lua(blockScript({}, {{blk("on_interact"), blk("light_on", "Beacon \"1\""), blk("light_off", "Lamp")}})) ==
              "function onInteract(self)\n    Light.SetEnabled(Light.Find(\"Beacon \\\"1\\\"\"), true)\n"
              "    Light.SetEnabled(Light.Find(\"Lamp\"), false)\nend\n");
        CHECK(error(blockScript({}, {{blk("on_create"), blk("light_on")}})) ==
              "stack 1, block 2 (light_on): no light chosen");
        // Triggers by their object's name, from a trigger's own script too.
        CHECK(lua(blockScript(
                  {}, {{blk("on_trigger_enter"), blk("trigger_off", "Door"), blk("trigger_on", "Back yard")}})) ==
              "function onTriggerEnter(index)\n    Trigger.SetEnabled(TriggerBoxes.Door, false)\n"
              "    Trigger.SetEnabled(TriggerBoxes[\"Back yard\"], true)\nend\n");
        CHECK(expr(blk("in_trigger", "Door")) == "Trigger.IsInside(TriggerBoxes.Door)");
        CHECK(expr(blk("in_trigger", "end")) == "Trigger.IsInside(TriggerBoxes[\"end\"])");
        CHECK(expr(blk("in_range", "self")) == "Interact.IsInside(self)");
        CHECK(error(blockScript({}, {{blk("on_create"), blk("trigger_on")}})) ==
              "stack 1, block 2 (trigger_on): no trigger chosen");
        CHECK(splash::blockNameError("Trigger") == "\"Trigger\" is reserved" &&
              splash::blockNameError("TriggerBoxes") == "\"TriggerBoxes\" is reserved");
        // Timeline events: an arm per event, in the order of their first stack.
        CHECK(lua(blockScript({}, {{blk("on_timeline_event", "Door"), blk("trigger_off", "Door")},
                                   {blk("on_timeline_event", "Bell"), blk("log", "", {blk("event_number")})},
                                   {blk("on_timeline_event", "Door"), blk("trigger_on", "Door")}})) ==
              "function onTimelineEvent(eventId, eventNumber)\n    if eventId == TimelineEvents.Door then\n"
              "        Trigger.SetEnabled(TriggerBoxes.Door, false)\n\n        Trigger.SetEnabled(TriggerBoxes.Door, "
              "true)\n"
              "    elseif eventId == TimelineEvents.Bell then\n        Debug.Log(eventNumber)\n    end\nend\n");
        CHECK(error(blockScript({}, {{blk("on_timeline_event")}})) ==
              "stack 1, block 1 (on_timeline_event): no event chosen");
        CHECK(error(blockScript({}, {{blk("on_timeline_event", "Back yard")}})) ==
              "stack 1, block 1 (on_timeline_event): \"Back yard\" is not an event's name");
        CHECK(
            error(blockScript({}, {{blk("on_create"), blk("log", "", {blk("event_number")})}})) ==
            "stack 1, block 2 (log), input 1 (event_number): the event's number is only there under a timeline event");
        CHECK(splash::blockNameError("eventNumber") == "\"eventNumber\" is reserved");
        // Scene scripts can switch lights too: Light.Find needs no self.
        CHECK(lua(blockScript({}, {{blk("on_scene_start"), blk("light_off", "Lamp")}})) ==
              "function onSceneCreationEnd()\n    Light.SetEnabled(Light.Find(\"Lamp\"), false)\nend\n");
        CHECK(lua(blockScript({{"n", "2"}}, {{blk("on_scene_start"),
                                              blk("remember", "score", {blk("add", "", {bvar("n"), bnum("1")})}),
                                              blk("set_var", "n", {blk("remembered", "score")})}})) ==
              "local n = 2\n\nfunction onSceneCreationEnd()\n    Persist.Set(\"score\", n + 1)\n    n = "
              "(Persist.Get(\"score\") or 0)\nend\n");
        CHECK(expr(blk("lt", "", {blk("remembered", "best"), bnum("3")})) == "(Persist.Get(\"best\") or 0) < 3");
        CHECK(expr(blk("add", "", {blk("remembered", "best"), bnum("1")})) == "(Persist.Get(\"best\") or 0) + 1");
        CHECK(error(blockScript({}, {{blk("on_create"), blk("remember", "", {bnum("1")})}})) ==
              "stack 1, block 2 (remember): no name to remember it by");
        CHECK(error(blockScript({}, {{blk("on_create"), blk("remember", "k")}})) ==
              "stack 1, block 2 (remember): missing input 1");
        const std::string k31(31, 'k');
        CHECK(lua(blockScript({}, {{blk("on_create"), blk("remember", k31.c_str(), {bnum("1")})}}))
                  .find("Persist.Set(\"" + k31 + "\", 1)") != std::string::npos);
        CHECK(error(blockScript({}, {{blk("on_create"), blk("remember", (k31 + "k").c_str(), {bnum("1")})}})) ==
              "stack 1, block 2 (remember): the name is longer than 31 bytes, more than the game keeps");
        for (splash::Block v : {blk("bool", "true"), blk("text", "3"), bnum("0.5"), blk("position_x", "self"),
                                blk("my_name"), blk("gt", "", {bnum("1"), bnum("2")})})
            CHECK(error(blockScript({}, {{blk("on_create"), blk("remember", "k", {v})}})) ==
                  "stack 1, block 2 (remember): only whole numbers can be remembered");
        CHECK(lua(blockScript({}, {{blk("on_create"), blk("remember", "k", {bnum("-7")})}}))
                  .find("Persist.Set(\"k\", -7)") != std::string::npos);
        CHECK(error(blockScript({}, {{blk("on_create"), blk("log", "", {blk("remembered")})}})) ==
              "stack 1, block 2 (log), input 1 (remembered): no name to remember it by");
        CHECK(lua(blockScript({}, {{blk("on_create"), blk("log", "", {blk("my_name")})}})) ==
              "function onCreate(self)\n    Debug.Log(Actor.GetName(self))\nend\n");
        CHECK(error(blockScript({}, {{blk("on_trigger_enter"), blk("log", "", {blk("my_name")})}})) ==
              "stack 1, block 2 (log), input 1 (my_name): my name is not available in on_trigger_enter");
        CHECK(splash::findBlockSpec("light_on")->field == splash::BlockField::Light &&
              splash::findBlockSpec("remember")->field == splash::BlockField::Key &&
              splash::findBlockSpec("remembered")->kind == splash::BlockKind::Reporter &&
              splash::findBlockSpec("my_name")->field == splash::BlockField::None);
        CHECK(!splash::blockNameError("Light").empty() && !splash::blockNameError("Persist").empty() &&
              !splash::blockNameError("Actor").empty());
    }
    // Several errors are all reported; the file form throws the first.
    CHECK(splash::blocksToLua(blockScript({}, {{blk("on_create"), blk("hide"), blk("teleport")}})).errors.size() == 2);
    std::string thrown;
    try {
        splash::blocksFileToLua(splash::saveBlocks(blockScript({}, {{blk("on_create"), blk("hide"), blk("teleport")}})),
                                "scripts/x.blocks");
    } catch (const std::runtime_error& e) {
        thrown = e.what();
    }
    CHECK(thrown == "scripts/x.blocks: stack 1, block 2 (hide): no object chosen");

    // File format: stable key order, fields left out when empty.
    splash::BlockScript round =
        blockScript({{"opened", "false"}, {"name", "Door \"A\""}},
                    {{blk("on_interact"), blk("if_else", "", {blk("not", "", {bvar("opened")})},
                                              {{blk("move_by", "self", {bnum("0.5"), blk(""), bnum("-1")})}, {}})},
                     {blk("log", "", {blk("text", "loose \xc3\xa9")})}});
    round.stacks[0].x = 12.5f;
    round.stacks[0].y = -3;
    round.stacks[1].x = 300;
    const std::string saved = splash::saveBlocks(round);
    CHECK(splash::parseBlocks(saved, "r.blocks") == round);
    CHECK(splash::saveBlocks(splash::parseBlocks(saved, "r.blocks")) == saved);
    CHECK(saved.rfind("{\n  \"format\": \"splashedit-blocks\",\n  \"version\": 1,\n  \"variables\": [\n    {\n"
                      "      \"name\": \"opened\",\n      \"value\": \"false\"\n    },",
                      0) == 0);
    CHECK(saved.find("\"x\": 12.5,\n      \"y\": -3,\n      \"blocks\"") != std::string::npos);
    CHECK(saved.find("{\n          \"op\": \"on_interact\"\n        }") != std::string::npos);
    CHECK(saved.find("\"op\": \"var\",\n                  \"field\": \"opened\"\n") != std::string::npos);
    CHECK(saved.find("\"op\": \"\"\n") != std::string::npos);
    CHECK(saved.size() > 2 && saved.substr(saved.size() - 2) == "}\n");
    CHECK(splash::saveBlocks({}) ==
          "{\n  \"format\": \"splashedit-blocks\",\n  \"version\": 1,\n  \"variables\": [],\n"
          "  \"stacks\": []\n}\n");
    CHECK(splash::parseBlocks("{\"format\":\"splashedit-blocks\",\"version\":1}", "e.blocks") == splash::BlockScript{});
    // An unknown op loads (a newer editor's block) and fails at codegen.
    CHECK(splash::parseBlocks(
              "{\"format\":\"splashedit-blocks\",\"version\":1,\"stacks\":[{\"blocks\":[{\"op\":\"on_create\"},"
              "{\"op\":\"fly\"}]}]}",
              "f.blocks")
              .stacks[0]
              .blocks[1]
              .op == "fly");
    auto parseError = [](const std::string& text) {
        try {
            splash::parseBlocks(text, "p.blocks");
        } catch (const std::runtime_error& e) {
            return std::string(e.what());
        }
        return std::string("<no error>");
    };
    CHECK(parseError("{").rfind("p.blocks: ", 0) == 0);
    CHECK(parseError("[]") == "p.blocks: not a block script");
    CHECK(parseError("{\"format\":\"splashedit-ng/scene\",\"version\":1}") ==
          "p.blocks: not a splashedit block script");
    CHECK(parseError("{\"format\":\"splashedit-blocks\"}") == "p.blocks: missing or invalid \"version\"");
    CHECK(parseError("{\"format\":\"splashedit-blocks\",\"version\":3}") ==
          "p.blocks: format version 3, this build reads up to 2");
    CHECK(parseError("{\"format\":\"splashedit-blocks\",\"version\":1,\"stack\":[]}") ==
          "p.blocks: file: unknown key \"stack\"");
    CHECK(parseError("{\"format\":\"splashedit-blocks\",\"version\":1,\"variables\":[{\"name\":\"a\",\"value\":1}]}") ==
          "p.blocks: variables[0].value: not a string");
    CHECK(parseError("{\"format\":\"splashedit-blocks\",\"version\":1,\"stacks\":[{\"blocks\":[{\"op\":\"if\","
                     "\"bodies\":[[{\"op\":3}]]}]}]}") ==
          "p.blocks: stacks[0].blocks[0].bodies[0][0].op: not a string");
    CHECK(parseError("{\"format\":\"splashedit-blocks\",\"version\":1,\"stacks\":[{\"x\":\"1\"}]}") ==
          "p.blocks: stacks[0].x: not a number");
    CHECK(parseError("{\"format\":\"splashedit-blocks\",\"version\":1,\"stacks\":[{\"blocks\":[{\"op\":\"log\",\"arg\":"
                     "[]}]}]}") == "p.blocks: stacks[0].blocks[0]: unknown key \"arg\"");

    // The catalogue: unique ops, labels naming each input, hats first.
    std::set<std::string> ops;
    int hats = 0;
    bool labelsOk = true, hatsFirst = true;
    for (const splash::BlockSpec& s : splash::blockCatalogue()) {
        ops.insert(std::string(s.op));
        if (s.kind == splash::BlockKind::Hat) hatsFirst = hatsFirst && hats == int(ops.size()) - 1, hats++;
        for (int i = 1; i <= 9; i++)
            labelsOk =
                labelsOk && (std::string(s.label).find("%" + std::to_string(i)) != std::string::npos) == (i <= s.args);
        labelsOk =
            labelsOk && (std::string(s.label).find("%f") != std::string::npos) == (s.field != splash::BlockField::None);
        labelsOk = labelsOk && (s.kind == splash::BlockKind::CBlock) == (s.bodies > 0);
    }
    CHECK(ops.size() == splash::blockCatalogue().size() && hats == 17 && hatsFirst && labelsOk);
    CHECK(splash::findBlockSpec("move_by") && splash::findBlockSpec("move_by")->args == 3 &&
          !splash::findBlockSpec("fly"));
    CHECK(splash::blockButtons().size() == 18 && splash::blockButtons().front() == "CROSS" &&
          splash::blockButtons().back() == "MOUSE_RIGHT");

    // Every script generated above compiles for the PS1.
    const int compiled = compiledBlocks(generated);
    CHECK(generated.size() >= 50 && compiled == int(generated.size()));
}

// on interact: hide Door; if not opened then show self, stop; move self by 1 2 3. Then a loose log "hi".
splash::BlockScript blkDoor() {
    splash::BlockScript s =
        blockScript({{"opened", "false"}},
                    {{blk("on_interact"), blk("hide", "Door"),
                      blk("if", "", {blk("not", "", {bvar("opened")})}, {{blk("show", "self"), blk("stop")}}),
                      blk("move_by", "self", {bnum("1"), bnum("2"), bnum("3")})}});
    s.stacks[0].x = 40;
    s.stacks[0].y = 30;
    s.stacks.push_back({300, 50, {blk("log", "", {blk("text", "hi")})}});
    return s;
}

void testBlocksLayout() {
    namespace eb = editor::blk;
    const eb::Metrics m;
    const splash::BlockScript s = blkDoor();
    const eb::Layout l = eb::layout(s, blkWidth, m);
    auto box = [&](const char* p) { return l.find(eb::parsePath(p)); };
    const eb::BlockBox *hat = box("s0.b0"), *hide = box("s0.b1"), *iff = box("s0.b2"), *move = box("s0.b3");
    CHECK(hat && hide && iff && move);
    if (!hat || !hide || !iff || !move) return;
    // A stack's blocks one under another from the stack's corner.
    CHECK(hat->rect.x0 == 40 && hat->rect.y0 == 30 && hat->rect.h() == m.row + m.hatTop && hide->rect.h() == m.row);
    CHECK(hide->rect.x0 == 40 && hide->rect.y0 == hat->rect.y1 && iff->rect.y0 == hide->rect.y1 &&
          move->rect.y0 == iff->rect.y1);
    CHECK(l.stacks.size() == 2 && l.stacks[0].hat && !l.stacks[1].hat && l.stacks[0].bottomX == 40 &&
          l.stacks[0].bottomY == move->rect.y1 && l.stacks[1].rect.x0 == 300 && l.stacks[1].rect.y0 == 50);
    CHECK(eb::stackSize(s.stacks[0], blkWidth, m).second == move->rect.y1 - 30);
    // A C block's mouth under its header row, indented; its blocks fill it; the arm under it.
    CHECK(iff->mouths.size() == 1);
    const eb::Rect mouth = iff->mouths.empty() ? eb::Rect{} : iff->mouths[0];
    const eb::BlockBox *show = box("s0.b2.d0.b0"), *stop = box("s0.b2.d0.b1");
    CHECK(show && stop && !iff->parts.empty());
    if (!show || !stop || iff->parts.empty()) return;
    CHECK(mouth.x0 == 40 + m.mouthIndent && mouth.y0 == iff->parts[0].y1 && mouth.y0 > iff->rect.y0);
    CHECK(show->rect.x0 == mouth.x0 && show->rect.y0 == mouth.y0 && stop->rect.y0 == show->rect.y1 &&
          mouth.y1 == stop->rect.y1);
    CHECK(iff->rect.y1 == mouth.y1 + m.arm && iff->parts.back().y0 == mouth.y1);
    // An empty mouth still has room; if_else has two, the second under the else row.
    splash::BlockScript e;
    e.stacks.push_back({0, 0, {eb::newBlock("if_else")}});
    const eb::Layout el = eb::layout(e, blkWidth, m);
    const eb::BlockBox* ie = el.find(eb::parsePath("s0.b0"));
    CHECK(ie && ie->mouths.size() == 2 && ie->mouths[0].h() == m.mouthMin &&
          ie->mouths[1].y0 == ie->mouths[0].y1 + m.row && ie->pieces.back().text == "else" &&
          ie->pieces.back().rect.y0 >= ie->mouths[0].y1);
    // Inputs sit inside their block, left to right; a reporter in one is laid out in its rect.
    CHECK(move->slots.size() == 3);
    bool slotsOk = move->slots.size() == 3;
    for (size_t i = 0; slotsOk && i < 3; i++) {
        const eb::BlockBox* lit = l.find(eb::parsePath("s0.b3").then('a', int(i)));
        slotsOk = blkInside(move->slots[i], move->rect) && lit && lit->rect == move->slots[i] &&
                  (i == 0 || move->slots[i - 1].x1 < move->slots[i].x0);
    }
    CHECK(slotsOk);
    const eb::BlockBox *no = box("s0.b2.a0"), *opened = box("s0.b2.a0.a0");
    CHECK(no && opened && !iff->slots.empty() && no->rect == iff->slots[0] && blkInside(no->rect, iff->parts[0]) &&
          blkInside(opened->rect, no->rect) && no->depth == 1 && opened->depth == 2);
    // A field's well fits its text and sits in its block.
    CHECK(hide->hasField && hide->field.w() == 4 * 7 + 2 * m.wellPad && hide->field.h() == m.slotH &&
          blkInside(hide->field, hide->rect));
    // Parents come before what they hold.
    auto order = [&](const eb::BlockBox* b) { return b - l.blocks.data(); };
    CHECK(order(iff) < order(no) && order(no) < order(opened) && order(iff) < order(show));
    // An empty field shows what goes there.
    splash::BlockScript ph;
    ph.stacks.push_back({0, 0, {blk("play_sound")}});
    const eb::Layout pl = eb::layout(ph, blkWidth, m);
    CHECK(pl.blocks.size() == 1 && pl.blocks[0].pieces.size() == 2 && pl.blocks[0].pieces[1].placeholder &&
          pl.blocks[0].pieces[1].text == "sound");
    // turn light [light] on; remember [0] as [name].
    splash::BlockScript lp;
    lp.stacks.push_back({0, 0, {blk("light_on"), eb::newBlock("remember")}});
    const eb::Layout ll = eb::layout(lp, blkWidth, m);
    auto fieldText = [&](const char* path) {
        if (const eb::BlockBox* bb = ll.find(eb::parsePath(path)))
            for (const eb::Piece& p : bb->pieces)
                if (p.kind == eb::Piece::Field) return (p.placeholder ? "?" : "") + p.text;
        return std::string("<none>");
    };
    CHECK(fieldText("s0.b0") == "?light" && fieldText("s0.b1") == "?name");
    // Paths, as control names spell them.
    CHECK(eb::parsePath("s0.b2.d0.b1").str() == "s0.b2.d0.b1" && eb::parsePath("s12.b3.a1").stack == 12);
    CHECK(eb::parsePath("s0.x1").empty() && eb::parsePath("b1").empty() && eb::parsePath("s0.b").empty());
    CHECK(eb::parsePath("s0.b2.d0.b1").parent().str() == "s0.b2" &&
          eb::parsePath("s0.b1.a0").parent().str() == "s0.b1" && eb::parsePath("s0.b1").parent().empty());
}

void testBlocksHitTest() {
    namespace eb = editor::blk;
    splash::BlockScript s = blkDoor();
    s.stacks.push_back({600, 40, {eb::newBlock("if")}});
    const eb::Layout l = eb::layout(s, blkWidth);
    auto box = [&](const char* p) { return l.find(eb::parsePath(p)); };
    auto at = [&](float x, float y) {
        const eb::Hit h = eb::hitTest(l, x, y);
        return std::to_string(int(h.kind)) + ":" + (h.path.empty() ? "-" : h.path.str()) + ":" + std::to_string(h.slot);
    };
    const eb::BlockBox *hide = box("s0.b1"), *iff = box("s0.b2"), *move = box("s0.b3"), *show = box("s0.b2.d0.b0"),
                       *opened = box("s0.b2.a0.a0"), *no = box("s0.b2.a0"), *empty = box("s2.b0");
    CHECK(hide && iff && move && show && opened && no && empty);
    if (!hide || !iff || !move || !show || !opened || !no || !empty) return;
    const float hy = (hide->rect.y0 + hide->rect.y1) * 0.5f;
    CHECK(at(hide->rect.x0 + 3, hy) == "1:s0.b1:-1");                             // the block
    CHECK(at(hide->field.x0 + 2, hide->field.y0 + 2) == "3:s0.b1:-1");            // its field
    CHECK(at(move->slots[1].x0 + 2, move->slots[1].y0 + 2) == "3:s0.b3.a1:-1");   // a literal in an input: its field
    CHECK(at(opened->field.x0 + 1, opened->field.y0 + 1) == "3:s0.b2.a0.a0:-1");  // innermost: the variable's field
    CHECK(at(no->rect.x0 + 3, (no->rect.y0 + no->rect.y1) * 0.5f) == "1:s0.b2.a0:-1");
    CHECK(at(show->rect.x0 + 2, show->rect.y0 + 2) == "1:s0.b2.d0.b0:-1");  // a body block, not its C block
    CHECK(at(iff->rect.x0 + 2, show->rect.y0 + 2) == "1:s0.b2:-1");         // the C block's arm
    CHECK(show->rect.x1 + 2 < iff->mouths[0].x1);
    CHECK(at(show->rect.x1 + 1, show->rect.y0 + 2) == "0:-:-1");               // the mouth past the body: nothing
    CHECK(at(empty->slots[0].x0 + 2, empty->slots[0].y0 + 2) == "2:s2.b0:0");  // an empty input
    CHECK(at(5, 5) == "0:-:-1");
}

void testBlocksEdits() {
    namespace eb = editor::blk;
    using T = eb::Target;
    const splash::BlockScript s = blkDoor();
    auto P = [](const char* p) { return eb::parsePath(p); };
    auto frag = [](std::vector<splash::Block> bs) { return splash::BlockStack{0, 0, std::move(bs)}; };
    // Take: the block and every block under it.
    std::optional<eb::Taken> t = eb::takeStack(s, P("s0.b2"));
    CHECK(t && t->fragment.blocks.size() == 2 && t->fragment.blocks[0].op == "if" &&
          t->fragment.blocks[1].op == "move_by" && t->rest.stacks.size() == 2 && t->rest.stacks[0].blocks.size() == 2 &&
          t->rest.stacks[0].blocks[1].op == "hide");
    t = eb::takeStack(s, P("s0.b2.d0.b1"));
    CHECK(t && t->fragment.blocks.size() == 1 && t->fragment.blocks[0].op == "stop" &&
          t->rest.stacks[0].blocks[2].bodies[0].size() == 1);
    // The first block takes its stack; the stacks after move up.
    t = eb::takeStack(s, P("s0.b0"));
    CHECK(t && t->fragment.blocks.size() == 4 && t->rest.stacks.size() == 1 && t->rest.stacks[0].blocks[0].op == "log");
    // A reporter out of an input leaves the input empty.
    t = eb::takeStack(s, P("s0.b2.a0"));
    CHECK(t && t->fragment.blocks.size() == 1 && t->fragment.blocks[0].op == "not" &&
          t->rest.stacks[0].blocks[2].args.size() == 1 && t->rest.stacks[0].blocks[2].args[0] == splash::Block{});
    CHECK(!eb::takeStack(s, P("s0.b9")) && !eb::takeStack(s, P("s5.b0")) && !eb::takeStack(s, P("s0.b2.d0")));
    std::optional<splash::BlockScript> d = eb::deleteFragment(s, P("s0.b1"));
    CHECK(d && d->stacks[0].blocks.size() == 1 && d->stacks[0].blocks[0].op == "on_interact");

    // Drops.
    const splash::BlockStack hide = frag({blk("hide", "Crate")});
    eb::Path placed;
    d = eb::dropStack(s, hide, {T::After, P("s0.b0")}, &placed);
    CHECK(d && d->stacks[0].blocks.size() == 5 && d->stacks[0].blocks[1].field == "Crate" &&
          d->stacks[0].blocks[2].field == "Door" && placed.str() == "s0.b1");
    d = eb::dropStack(s, hide, {T::BodyTop, P("s0.b2"), 0}, &placed);
    CHECK(d && d->stacks[0].blocks[2].bodies[0].size() == 3 && d->stacks[0].blocks[2].bodies[0][0].field == "Crate" &&
          placed.str() == "s0.b2.d0.b0");
    d = eb::dropStack(s, hide, {T::Canvas, {}, 0, 500, 420}, &placed);
    CHECK(d && d->stacks.size() == 3 && d->stacks[2].x == 500 && d->stacks[2].y == 420 && placed.str() == "s2.b0");
    d = eb::dropStack(s, hide, {T::StackTop, P("s1"), 0, 300, 18}, &placed);
    CHECK(d && d->stacks[1].blocks.size() == 2 && d->stacks[1].blocks[0].op == "hide" && d->stacks[1].y == 18 &&
          placed.str() == "s1.b0");
    // A hat over a loose stack makes it run.
    d = eb::dropStack(s, frag({blk("on_create")}), {T::StackTop, P("s1"), 0, 300, 6});
    CHECK(d && d->stacks[1].blocks[0].op == "on_create" &&
          splash::blocksToLua(*d).lua.find("Debug.Log(\"hi\")") != std::string::npos);
    // A reporter into an input: a literal there gives way, any other reporter pops out.
    d = eb::dropStack(s, frag({blk("add", "", {bnum("1"), bnum("2")})}), {T::Slot, P("s0.b3"), 0, 10, 10}, &placed);
    CHECK(d && d->stacks.size() == 2 && d->stacks[0].blocks[3].args[0].op == "add" && placed.str() == "s0.b3.a0");
    d = eb::dropReporter(s, blk("eq", "", {bnum("1"), bnum("1")}), P("s0.b2"), 0, 77, 88);
    CHECK(d && d->stacks.size() == 3 && d->stacks[0].blocks[2].args[0].op == "eq" && d->stacks[2].blocks.size() == 1 &&
          d->stacks[2].blocks[0].op == "not" && d->stacks[2].blocks[0].args[0].field == "opened" &&
          d->stacks[2].x == 77 && d->stacks[2].y == 88);
    // An empty input is filled.
    t = eb::takeStack(s, P("s0.b2.a0"));
    d = t ? eb::dropStack(t->rest, t->fragment, {T::Slot, P("s0.b2"), 0, 0, 0}) : std::nullopt;
    CHECK(d && *d == s);

    // The kind rules.
    const splash::BlockStack hat = frag({blk("on_create")}), rep = frag({bvar("opened")}),
                             boolean = frag({blk("bool", "true")});
    const splash::BlockStack stop = frag({blk("stop")});
    CHECK(eb::canDrop(s, hat, {T::Canvas, {}, 0, 0, 0}));
    CHECK(!eb::canDrop(s, hat, {T::After, P("s0.b1")}) && !eb::canDrop(s, hat, {T::BodyTop, P("s0.b2"), 0}));
    CHECK(!eb::canDrop(s, hat, {T::StackTop, P("s0")}));  // that stack has a hat
    CHECK(eb::canDrop(s, hat, {T::StackTop, P("s1")}));
    CHECK(!eb::dropStack(s, hat, {T::After, P("s0.b0")}));
    CHECK(!eb::canDrop(s, hide, {T::Slot, P("s0.b3"), 0}));  // a statement is no input
    CHECK(!eb::canDrop(s, rep, {T::After, P("s0.b1")}) && !eb::canDrop(s, rep, {T::BodyTop, P("s0.b2"), 0}));
    CHECK(!eb::canDrop(s, rep, {T::StackTop, P("s1")}) && eb::canDrop(s, rep, {T::Canvas, {}, 0, 0, 0}));
    // A condition: a Boolean, or a variable (it may hold true or false), not any other reporter.
    CHECK(!eb::canDrop(s, frag({blk("add", "", {bnum("1"), bnum("2")})}), {T::Slot, P("s0.b2"), 0}) &&
          eb::canDrop(s, boolean, {T::Slot, P("s0.b2"), 0}) && eb::canDrop(s, rep, {T::Slot, P("s0.b2"), 0}));
    CHECK(!eb::canDrop(s, frag({blk("number", "1")}), {T::Slot, P("s0.b2"), 0}));
    CHECK(eb::canDrop(s, rep, {T::Slot, P("s0.b3"), 2}) && !eb::canDrop(s, rep, {T::Slot, P("s0.b3"), 3}));
    CHECK(!eb::canDrop(s, hide, {T::After, P("s0.b2.d0.b1")}));  // nothing under a stop
    CHECK(!eb::canDrop(s, stop, {T::After, P("s0.b1")}) && eb::canDrop(s, stop, {T::After, P("s0.b3")}));
    CHECK(!eb::canDrop(s, stop, {T::BodyTop, P("s0.b2"), 0}) && !eb::canDrop(s, stop, {T::StackTop, P("s1")}));
    CHECK(!eb::canDrop(s, hide, {T::After, P("s0.b3.a0")}));  // in an input, not a list
    CHECK(!eb::canDrop(s, hide, {T::BodyTop, P("s0.b1"), 0}) && !eb::canDrop(s, hide, {T::BodyTop, P("s0.b2"), 1}));
    splash::BlockScript loose = s;
    loose.stacks.push_back({0, 400, {bnum("5")}});
    CHECK(!eb::canDrop(loose, hide, {T::After, P("s2.b0")}) && !eb::canDrop(loose, hide, {T::StackTop, P("s2")}));
    CHECK(!eb::canDrop(s, frag({}), {T::Canvas, {}, 0, 0, 0}) && !eb::canDrop(s, hide, T{}));

    // Fields.
    d = eb::setField(s, P("s0.b1"), "Crate");
    CHECK(d && d->stacks[0].blocks[1].field == "Crate");
    d = eb::setField(s, P("s0.b3.a2"), "9");
    CHECK(d && d->stacks[0].blocks[3].args[2].field == "9");
    CHECK(!eb::setField(s, P("s0.b2"), "x") && !eb::setField(s, P("s0.b7"), "x"));
}

void testBlocksSnap() {
    namespace eb = editor::blk;
    using T = eb::Target;
    const eb::Metrics m;
    const splash::BlockScript s = blkDoor();
    const eb::Layout l = eb::layout(s, blkWidth, m);
    const eb::BlockBox *hat = l.find(eb::parsePath("s0.b0")), *iff = l.find(eb::parsePath("s0.b2")),
                       *move = l.find(eb::parsePath("s0.b3"));
    CHECK(hat && iff && move);
    if (!hat || !iff || !move) return;
    const splash::BlockStack hide{0, 0, {blk("hide", "Crate")}};
    auto near = [&](const splash::BlockStack& f, float x, float y) {
        return eb::findTarget(s, l, f, x, y, blkWidth, m);
    };
    // Under the hat: near its bottom edge.
    T t = near(hide, hat->rect.x0 + 6, hat->rect.y1 + 5);
    CHECK(t.kind == T::After && t.path.str() == "s0.b0");
    // Into the mouth, past the end of the stack, and too far from anything.
    t = near(hide, iff->mouths[0].x0 + 3, iff->mouths[0].y0 + 2);
    CHECK(t.kind == T::BodyTop && t.path.str() == "s0.b2" && t.index == 0);
    t = near(hide, move->rect.x0 + 2, move->rect.y1 + 3);
    CHECK(t.kind == T::After && t.path.str() == "s0.b3");
    CHECK(near(hide, 900, 900).kind == T::None);
    // Over the loose stack: the fragment's bottom at its top; the stack moves up to make room.
    const float fh = eb::stackSize(hide, blkWidth, m).second;
    t = near(hide, 302, 50 - fh - 4);
    CHECK(t.kind == T::StackTop && t.path.str() == "s1" && t.x == 300 && t.y == 50 - fh);
    // A hat snaps only over a loose stack.
    const splash::BlockStack hat2{0, 0, {blk("on_create")}};
    CHECK(near(hat2, hat->rect.x0, hat->rect.y1).kind == T::None);
    const float hh = eb::stackSize(hat2, blkWidth, m).second;
    t = near(hat2, 300, 50 - hh);
    CHECK(t.kind == T::StackTop && t.path.str() == "s1");
    // A reporter snaps to the input its left edge is at; a condition only takes a Boolean or a variable.
    const splash::BlockStack var{0, 0, {bvar("opened")}}, cond{0, 0, {blk("bool", "true")}};
    const eb::Rect& y = move->slots[1];
    const float vh = eb::stackSize(var, blkWidth, m).second;
    t = near(var, y.x0 + 2, (y.y0 + y.y1) * 0.5f - vh * 0.5f);
    CHECK(t.kind == T::Slot && t.path.str() == "s0.b3" && t.index == 1);
    const eb::Rect& c = iff->slots[0];
    t = near(cond, c.x0, c.y0);
    CHECK(t.kind == T::Slot && t.path.str() == "s0.b2" && t.index == 0);
    // A variable may hold true or false: it snaps there too; a sum does not.
    t = near(var, c.x0, c.y0);
    CHECK(t.kind == T::Slot && t.path.str() == "s0.b2" && t.index == 0);
    const splash::BlockStack sum{0, 0, {blk("add", "", {bnum("1"), bnum("2")})}};
    CHECK(near(sum, c.x0, c.y0).kind != T::Slot || near(sum, c.x0, c.y0).path.str() != "s0.b2");
    // The snap is what dropStack takes.
    std::optional<splash::BlockScript> d = eb::dropStack(s, hide, near(hide, hat->rect.x0 + 6, hat->rect.y1 + 5));
    CHECK(d && d->stacks[0].blocks[1].field == "Crate");
}

void testBlocksHistory() {
    namespace eb = editor::blk;
    const splash::BlockScript a = blkDoor();
    const splash::BlockScript b = *eb::setField(a, eb::parsePath("s0.b1"), "Crate");
    const splash::BlockScript c = *eb::deleteFragment(b, eb::parsePath("s1.b0"));
    eb::History h(a);
    CHECK(!h.canUndo() && !h.canRedo() && h.current() == a);
    CHECK(!h.commit(a));  // nothing changed: no step
    CHECK(h.commit(b) && h.commit(c) && h.current() == c && h.canUndo());
    CHECK(h.undo() && h.current() == b && h.canRedo());
    CHECK(h.undo() && h.current() == a && !h.undo() && h.current() == a);
    CHECK(h.redo() && h.current() == b && h.redo() && h.current() == c && !h.redo());
    CHECK(h.undo() && h.commit(a) && !h.canRedo() && h.current() == a);  // a new edit drops the redo
    CHECK(h.undo() && h.current() == b);
    h.reset(c);
    CHECK(h.current() == c && !h.canUndo() && !h.canRedo());
}

void testBlocksVariables() {
    namespace eb = editor::blk;
    // opened in a field of the if's not (an input), of a set_var in a body,
    // of a change_var in a loose stack; "count" in nothing; a text "opened" is no use.
    splash::BlockScript s = blockScript(
        {{"opened", "false"}, {"count", "0"}},
        {{blk("on_interact"),
          blk("if", "", {blk("not", "", {bvar("opened")})}, {{blk("set_var", "opened", {blk("bool", "true")})}}),
          blk("log", "", {blk("text", "opened")})}});
    s.stacks.push_back({200, 10, {blk("change_var", "opened", {bnum("1")})}});
    CHECK(eb::variableUses(s, "opened") == 3 && eb::variableUses(s, "count") == 0 && eb::variableUses(s, "nope") == 0);
    CHECK(eb::usedBy(1) == "used by 1 block" && eb::usedBy(3) == "used by 3 blocks");

    // Add: the first free my_variable name, value 0.
    std::string name;
    splash::BlockScript a = eb::addVariable(s, &name);
    CHECK(name == "my_variable" && a.variables.size() == 3 &&
          a.variables[2] == (splash::BlockVariable{"my_variable", "0"}) && a.stacks == s.stacks);
    a = eb::addVariable(a, &name);
    CHECK(name == "my_variable2" && a.variables.size() == 4 && splash::blockNameError(name).empty());
    a = eb::addVariable(*eb::renameVariable(a, "my_variable", "x"), &name);
    CHECK(name == "my_variable" && a.variables.size() == 5);

    // Rename: every field naming it follows; the text literal does not.
    std::string why;
    std::optional<splash::BlockScript> r = eb::renameVariable(s, "opened", "is_open", &why);
    CHECK(r && r->variables[0].name == "is_open" && eb::variableUses(*r, "is_open") == 3 &&
          eb::variableUses(*r, "opened") == 0);
    CHECK(r && r->stacks[0].blocks[1].args[0].args[0].field == "is_open" &&
          r->stacks[0].blocks[1].bodies[0][0].field == "is_open" && r->stacks[1].blocks[0].field == "is_open" &&
          r->stacks[0].blocks[2].args[0].field == "opened");
    CHECK(r && splash::blocksToLua(*r).errors.empty());
    // Refused: not a name, reserved, an event function, taken, no such variable.
    CHECK(!eb::renameVariable(s, "opened", "1bad", &why) && why.find("not a name") != std::string::npos);
    CHECK(!eb::renameVariable(s, "opened", "end", &why) && why == "\"end\" is reserved");
    CHECK(!eb::renameVariable(s, "opened", "onInteract", &why) && why == "\"onInteract\" is reserved");
    CHECK(!eb::renameVariable(s, "opened", "", &why) && why == "no name");
    CHECK(!eb::renameVariable(s, "opened", "count", &why) && why.find("already") != std::string::npos);
    CHECK(!eb::renameVariable(s, "nope", "fine", &why) && why.find("no variable") != std::string::npos);
    CHECK(eb::renameVariable(s, "opened", "opened") == s);

    // Value.
    r = eb::setVariableValue(s, 1, "5");
    CHECK(r && r->variables[1].value == "5" && r->variables[0] == s.variables[0] && r->stacks == s.stacks);
    CHECK(!eb::setVariableValue(s, 2, "5") && !eb::setVariableValue(s, -1, "5"));

    // Delete: refused while a block names it.
    CHECK(!eb::deleteVariable(s, 0, &why) && why == "used by 3 blocks");
    r = eb::deleteVariable(s, 1, &why);
    CHECK(r && r->variables.size() == 1 && r->variables[0].name == "opened" && r->stacks == s.stacks);
    CHECK(!eb::deleteVariable(s, 2, &why) && !eb::deleteVariable(s, -1, &why));
    // Once its blocks are gone, it goes.
    splash::BlockScript bare = s;
    bare.stacks.clear();
    r = eb::deleteVariable(bare, 0, &why);
    CHECK(r && r->variables.size() == 1 && r->variables[0].name == "count");

    // The codegen's own check is the one exposed.
    CHECK(splash::blockNameError("ok_name2").empty() && !splash::blockNameError("self").empty() &&
          !splash::blockNameError("a-b").empty());
}

}  // namespace

TEST(Blocks, testBlocks) { testBlocks(); }
TEST(Blocks, testBlocksLayout) { testBlocksLayout(); }
TEST(Blocks, testBlocksHitTest) { testBlocksHitTest(); }
TEST(Blocks, testBlocksEdits) { testBlocksEdits(); }
TEST(Blocks, testBlocksSnap) { testBlocksSnap(); }
TEST(Blocks, testBlocksHistory) { testBlocksHistory(); }
TEST(Blocks, testBlocksVariables) { testBlocksVariables(); }
