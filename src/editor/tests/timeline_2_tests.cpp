#include "test_helpers.hh"
#include "timelineevents.hh"

using namespace edtest;

// Lua plays a sequence by name: renameSeqInLua rewrites the calls that name
// it with a plain string literal, for the right kind, and nothing else.
void testSeqRenameLua() {
    using editor::SeqKind;
    const std::string cs =
        "Cutscene.Play(\"intro\")\n"
        "Cutscene.Play('intro', {loop = true})\n"
        "Cutscene.Play \"intro\"\n"
        "Cutscene . Play (\r\n  \"intro\" )\n"
        "Cutscene.Play(\"intro2\") Cutscene.Play(\"Intro\") Cutscene.Stop() Cutscene.IsPlaying()\n"
        "-- Cutscene.Play(\"intro\")\n"
        "--[==[ Cutscene.Play(\"intro\") ]==]\n"
        "local s = \"Cutscene.Play(\\\"intro\\\")\" .. [[Cutscene.Play(\"intro\")]]\n"
        "Animation.Play(\"intro\") foo.Cutscene.Play(\"intro\") Cutscene.Play(name) Cutscene.Play(\"in\\116ro\")\n";
    int n = -1;
    const std::string out = editor::renameSeqInLua(cs, SeqKind::Cutscene, "intro", "opening", &n);
    CHECK(n == 4);
    CHECK(out ==
          "Cutscene.Play(\"opening\")\n"
          "Cutscene.Play('opening', {loop = true})\n"
          "Cutscene.Play \"opening\"\n"
          "Cutscene . Play (\r\n  \"opening\" )\n" +
              cs.substr(cs.find("Cutscene.Play(\"intro2\")")));
    // Animations: every function takes the name; a cutscene or a
    // skinned clip of the same name is someone else's.
    const std::string an =
        "Animation.Play('walk') Animation.Stop(\"walk\") Animation.IsPlaying ( 'walk' )\n"
        "Animation.Pause('walk') Animation.Resume(\"walk\") Animation.IsPaused('walk')\n"
        "Animation.Play(\"walk\", {loop = true, onComplete = function() Animation.Stop() end})\n"
        "Cutscene.Play(\"walk\") SkinnedAnim.Play(\"walk\", \"walk\") Animation.Find(\"walk\")\n";
    CHECK(editor::renameSeqInLua(an, SeqKind::Animation, "walk", "run", &n) ==
              "Animation.Play('run') Animation.Stop(\"run\") Animation.IsPlaying ( 'run' )\n"
              "Animation.Pause('run') Animation.Resume(\"run\") Animation.IsPaused('run')\n"
              "Animation.Play(\"run\", {loop = true, onComplete = function() Animation.Stop() end})\n"
              "Cutscene.Play(\"walk\") SkinnedAnim.Play(\"walk\", \"walk\") Animation.Find(\"walk\")\n" &&
          n == 7);
    CHECK(editor::renameSeqInLua(an, SeqKind::Cutscene, "walk", "run", &n).find("Cutscene.Play(\"run\")") !=
              std::string::npos &&
          n == 1);
    // The new name is quoted for the literal it lands in.
    CHECK(editor::renameSeqInLua("Animation.Play('walk')", SeqKind::Animation, "walk", "it's", &n) ==
          "Animation.Play('it\\'s')");
    CHECK(editor::renameSeqInLua("x = 1 -- nothing\n", SeqKind::Animation, "walk", "run", &n) == "x = 1 -- nothing\n" &&
          n == 0);
}

// Renaming a sequence rewrites the scene's scripts on disk in the same undo
// step; undo and redo follow, and a file edited since is left alone.
void testSeqRenameScripts() {
    namespace fs = std::filesystem;
    using editor::SeqKind;
    const fs::path dir = g_outDir / "seq_rename";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "scripts", ec);
    auto put = [&](const char* p, const std::string& text) { std::ofstream(dir / p, std::ios::binary) << text; };
    auto get = [&](const char* p) { return fileBytes(dir / p); };
    const std::string obj = "function onCreate(self)\r\n  Cutscene.Play(\"intro\")\r\nend\r\n";
    const std::string trig = "function onTriggerEnter(e) Cutscene.Play('intro') Animation.Play('intro') end\n";
    const std::string scn = "function onSceneCreationEnd() Animation.Play(\"spin\") end\n";
    const std::string other = "Cutscene.Play(\"intro\")\n";  // not the scene's: left alone
    put("scripts/obj.lua", obj);
    put("scripts/trig.lua", trig);
    put("scene.lua", scn);
    put("scripts/other.lua", other);
    splash::Scene sc;
    splash::Object parent, child, door;
    parent.name = "Parent";
    child.name = "Child";
    child.script = splash::ScriptComponent{"scripts/obj.lua", {}};
    parent.children.push_back(child);
    door.name = "Door";
    door.trigger = splash::TriggerComponent{};
    door.trigger->lua = "scripts/trig.lua";
    door.script = splash::ScriptComponent{"scripts/obj.lua", {}};  // the same file twice: rewritten once
    sc.objects = {parent, door};
    sc.settings.script = "scene.lua";
    splash::Cutscene c;
    c.name = "intro";
    sc.cutscenes.push_back(c);
    splash::Animation a;
    a.name = "spin";
    sc.animations.push_back(a);
    editor::Document d;
    d.reset(sc, dir, "s");
    CHECK((editor::sceneScripts(d) == std::vector<std::string>{"scripts/obj.lua", "scripts/trig.lua", "scene.lua"}));

    const size_t h = d.historySize();
    const unsigned assets = d.assetsId();
    editor::ScriptRenames sr;
    CHECK(editor::renameSequence(d, {SeqKind::Cutscene, 0}, "opening", &sr));
    CHECK(d.historySize() == h + 1 && *editor::seqName(d, {SeqKind::Cutscene, 0}) == "opening");
    CHECK(sr.refs == 2 && sr.failed.empty() &&
          (sr.files == std::vector<std::string>{"scripts/obj.lua", "scripts/trig.lua"}));
    CHECK(get("scripts/obj.lua") == "function onCreate(self)\r\n  Cutscene.Play(\"opening\")\r\nend\r\n");
    CHECK(get("scripts/trig.lua") ==
          "function onTriggerEnter(e) Cutscene.Play('opening') Animation.Play('intro') end\n");
    CHECK(get("scene.lua") == scn && get("scripts/other.lua") == other);
    CHECK(d.assetsId() != assets);  // open script tabs reload from this
    // One step: undo puts the name and the files back, redo again.
    CHECK(d.undo() && *editor::seqName(d, {SeqKind::Cutscene, 0}) == "intro");
    CHECK(get("scripts/obj.lua") == obj && get("scripts/trig.lua") == trig);
    CHECK(d.redo() && get("scripts/obj.lua").find("\"opening\"") != std::string::npos &&
          get("scripts/trig.lua").find("'opening'") != std::string::npos);
    // A file changed since the step is not overwritten by its undo.
    put("scripts/trig.lua", "-- mine now\n");
    CHECK(d.undo() && *editor::seqName(d, {SeqKind::Cutscene, 0}) == "intro");
    CHECK(get("scripts/trig.lua") == "-- mine now\n" && get("scripts/obj.lua") == obj);
    // An animation rename touches Animation calls only.
    CHECK(editor::renameSequence(d, {SeqKind::Animation, 0}, "turn", &sr) && sr.refs == 1 &&
          (sr.files == std::vector<std::string>{"scene.lua"}));
    CHECK(get("scene.lua") == "function onSceneCreationEnd() Animation.Play(\"turn\") end\n");
    // No references: the rename is still one step and says so.
    put("scene.lua", scn);
    CHECK(editor::renameSequence(d, {SeqKind::Animation, 0}, "twirl", &sr) && sr.refs == 0 && sr.files.empty());
    fs::remove_all(dir, ec);
}

// A name held in a variable: the literal assigned to it is rewritten when the
// same variable (Lua scope) is passed to a call of the right kind; any other
// literal spelling the old name is left and listed, path:line.
void testSeqRenameScriptVars() {
    namespace fs = std::filesystem;
    using editor::SeqKind;
    const fs::path dir = g_outDir / "seq_rename_vars";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "scripts", ec);
    auto put = [&](const char* p, const std::string& text) { std::ofstream(dir / p, std::ios::binary) << text; };
    auto get = [&](const char* p) { return fileBytes(dir / p); };
    const std::string scn =
        "local seq = \"intro\"\n"  // 1 local, played: rewritten
        "Cutscene.Play(seq)\n"     // 2
        "current = 'intro'\n"      // 3 global, played: rewritten
        "function onSceneCreationEnd() Cutscene.Play(current) end\n"
        "local said = \"intro\" -- dialogue\n"  // 5 never played: left
        "print(said)\n"
        "local spin = \"intro\"\n"  // 7 an animation's: left
        "Animation.Play(spin)\n"
        "local a, b = 1, \"intro\"\n"  // 9 second of two: rewritten
        "Cutscene.Play(b, {loop = true})\n"
        "local t = {name = \"intro\"}\n"  // 11 a table field: left
        "Cutscene.Play(t.name)\n"
        "do local cue = \"intro\" print(cue) end\n"  // 13 another variable of that name: left
        "cue = \"intro\"\n"                          // 14 the global played: rewritten
        "Cutscene.Play(cue)\n"
        "Cutscene.Play(\"intro\")\n"           // 16 a literal call: rewritten
        "local joined = \"intro\" .. \"!\"\n"  // 17 not the whole value: left
        "Cutscene.Play(joined)\n"
        "print(\"caf\xc3\xa9\") Animation.Play(\"intro\")\n"  // 19 an animation's: left, not listed
        "if Animation.IsPlaying(\"intro\") then end\n";       // 20 an animation's: left, not listed
    std::string want = scn;
    for (const char* line : {"local seq = \"", "current = '", "local a, b = 1, \"", "\ncue = \"", "Cutscene.Play(\""}) {
        const size_t at = want.find(line) + std::strlen(line);
        CHECK(want.compare(at, 5, "intro") == 0);
        want.replace(at, 5, "opening");
    }
    const std::string obj = "local s = \"intro\"\r\nCutscene.Play(s)\r\nprint(\"intro\")\r\n";
    put("scene.lua", scn);
    put("scripts/obj.lua", obj);
    // The string rewrite alone: the variables count with the calls.
    int n = -1;
    CHECK(editor::renameSeqInLua(scn, SeqKind::Cutscene, "intro", "opening", &n) == want && n == 5);
    // An animation rename takes the Animation variable, and none of the cutscene's.
    const std::string anim = editor::renameSeqInLua(scn, SeqKind::Animation, "intro", "turn", &n);
    CHECK(n == 3 && anim.find("local spin = \"turn\"\n") != std::string::npos &&
          anim.find("local seq = \"intro\"") != std::string::npos);

    splash::Scene sc;
    splash::Object o;
    o.name = "Thing";
    o.script = splash::ScriptComponent{"scripts/obj.lua", {}};
    sc.objects = {o};
    sc.settings.script = "scene.lua";
    splash::Cutscene c;
    c.name = "intro";
    sc.cutscenes.push_back(c);
    splash::Animation an;
    an.name = "intro";
    sc.animations.push_back(an);
    editor::Document d;
    d.reset(sc, dir, "s");
    editor::ScriptRenames sr;
    CHECK(editor::renameSequence(d, {SeqKind::Cutscene, 0}, "opening", &sr));
    CHECK(sr.refs == 6 && sr.failed.empty() && (sr.files == std::vector<std::string>{"scripts/obj.lua", "scene.lua"}));
    CHECK(get("scene.lua") == want);
    CHECK(get("scripts/obj.lua") == "local s = \"opening\"\r\nCutscene.Play(s)\r\nprint(\"intro\")\r\n");
    // Lines 7, 19 and 20 name the animation "intro": not listed.
    CHECK((sr.leftovers == std::vector<std::string>{"scripts/obj.lua:3", "scene.lua:5", "scene.lua:11", "scene.lua:13",
                                                    "scene.lua:17"}));
    // Undo puts both files back, redo again.
    CHECK(d.undo() && get("scene.lua") == scn && get("scripts/obj.lua") == obj);
    CHECK(d.redo() && get("scene.lua") == want);
    CHECK(d.undo() && get("scene.lua") == scn);
    // Renaming the animation lists none of the cutscene's literals (lines 1, 3,
    // 9, 14, 16 and obj.lua:1), only the unattributed ones.
    CHECK(editor::renameSequence(d, {SeqKind::Animation, 0}, "turn", &sr));
    CHECK(sr.refs == 3 && (sr.files == std::vector<std::string>{"scene.lua"}) && get("scene.lua") == anim);
    CHECK((sr.leftovers == std::vector<std::string>{"scripts/obj.lua:3", "scene.lua:5", "scene.lua:11", "scene.lua:13",
                                                    "scene.lua:17"}));
    CHECK(d.undo() && get("scene.lua") == scn);
    fs::remove_all(dir, ec);
}

// A UI position track starts where psxsplash starts it: the element's
// resolved screen position (UISystem::getPosition: anchor byte * res >> 8
// plus the stored offset, clamped at 0), less the anchor correction
// writeSequences adds to each key. At 320x240 an anchor of 1.0 is byte 255,
// pixel 318 (x) and 239 (y), so the correction is 2 and 1.
void testTimelineUiPositionStart() {
    using editor::SeqKind;
    using splash::TrackType;
    splash::UICanvas cv;
    cv.name = "hud";
    splash::UIElement bar, mid, neg, line;
    bar.name = "bar";
    bar.anchorMin = bar.anchorMax = {1, 1};
    bar.rect = {-40, -20, 32, 8};
    mid.name = "mid";
    mid.anchorMin = mid.anchorMax = {0.5f, 0.5f};
    mid.rect = {-10, 4, 20, 8};
    neg.name = "neg";
    neg.rect = {-5, 3, 16, 16};
    line.name = "line";
    line.type = splash::UIElementType::Line;
    line.from = {7, 9};
    cv.elements = {bar, mid, neg, line};
    CHECK((splash::uiPositionTrackStart(bar) == std::array<int, 2>{278, 219}));  // on screen at 280, 220
    CHECK((splash::uiPositionTrackStart(mid) == std::array<int, 2>{150, 124}));
    CHECK((splash::uiPositionTrackStart(neg) == std::array<int, 2>{0, 3}));  // the runtime clamps at 0
    CHECK((splash::uiPositionTrackStart(line) == std::array<int, 2>{7, 9}));

    splash::Scene sc;
    sc.canvases.push_back(cv);
    splash::Cutscene c;
    c.name = "intro";
    c.durationFrames = 60;
    splash::CutsceneTrack t;
    t.type = TrackType::UIPosition;
    t.target = "hud/bar";
    c.tracks.push_back(t);
    t.target = "hud/mid";
    splash::Keyframe k;
    k.frame = 30;
    k.value = {0, 0, 0};
    t.keyframes.push_back(k);
    c.tracks.push_back(t);
    sc.cutscenes.push_back(c);
    editor::Document d;
    d.reset(sc);
    const editor::SeqRef ref{SeqKind::Cutscene, 0};
    CHECK((editor::initialValue(d, d.scene().cutscenes[0].tracks[0]) == editor::KeyValue{278, 219, 0}));
    // The start key on an empty track is where the element sits: exported
    // as 278 + 2, 219 + 1, the position the runtime starts from, no jump.
    auto key = editor::addKey(d, ref, 0, 10);
    CHECK(key && (editor::key(d, ref, *key)->value == editor::KeyValue{278, 219, 0}));
    // The lane value (and preview) before the first key starts at the element.
    CHECK((editor::sampleAt(d, ref, 1, 0) == editor::KeyValue{150, 124, 0}));
    CHECK((editor::sampleAt(d, ref, 1, 15) == editor::KeyValue{75, 62, 0}));
    CHECK((editor::sampleAt(d, ref, 1, 30) == editor::KeyValue{0, 0, 0}));
}

// UI visible, progress and colour tracks start from the element as the scene
// has it (psxsplash's CutscenePlayer reads the UI system when a track starts),
// so the first key added to an empty track is the element's current value.
void testTimelineUiStartValues() {
    using splash::TrackType;
    splash::UICanvas cv;
    cv.name = "hud";
    splash::UIElement bar, label;
    bar.name = "bar";
    bar.type = splash::UIElementType::Progress;
    bar.value = 65;
    bar.visible = false;
    bar.color = {0.25f, 0.5f, 1.0f};
    label.name = "label";
    label.type = splash::UIElementType::Text;
    label.value = 40;  // not a progress bar: the runtime's getProgress gives 0
    cv.elements = {bar, label};
    splash::Scene sc;
    sc.canvases.push_back(cv);
    splash::Cutscene c;
    c.name = "intro";
    c.durationFrames = 60;
    sc.cutscenes.push_back(c);
    editor::Document d;
    d.reset(sc);
    const editor::SeqRef ref{editor::SeqKind::Cutscene, 0};
    const int vis = editor::addTrack(d, ref, TrackType::UIElementVisible, "hud/bar");
    const int prog = editor::addTrack(d, ref, TrackType::UIProgress, "hud/bar");
    const int col = editor::addTrack(d, ref, TrackType::UIColor, "hud/bar");
    const int other = editor::addTrack(d, ref, TrackType::UIProgress, "hud/label");
    CHECK(vis == 0 && prog == 1 && col == 2 && other == 3);
    const auto& tr = *editor::seqTracks(d, ref);
    CHECK((editor::initialValue(d, tr[0]) == editor::KeyValue{0, 0, 0}));
    CHECK((editor::initialValue(d, tr[1]) == editor::KeyValue{65, 0, 0}));
    CHECK((editor::initialValue(d, tr[2]) == editor::KeyValue{0.25f, 0.5f, 1.0f}));
    CHECK((editor::initialValue(d, tr[3]) == editor::KeyValue{0, 0, 0}));
    // The lane shows the element's value before any key.
    CHECK(near3(editor::sampleAt(d, ref, prog, 0), 65, 0, 0));
    // The first key of each track is the element's value, not 0.
    auto kp = editor::addKey(d, ref, prog, 20);
    CHECK(kp && near3(editor::key(d, ref, *kp)->value, 65, 0, 0));
    auto kc = editor::addKey(d, ref, col, 20);
    CHECK(kc && near3(editor::key(d, ref, *kc)->value, 0.25f, 0.5f, 1.0f));
    // The bar starts hidden: its first visible key is off.
    auto kv = editor::addKey(d, ref, vis, 20);
    CHECK(kv && editor::key(d, ref, *kv)->value[0] < 0.5f);
    // A shown element starts on.
    splash::Scene shown = d.scene();
    shown.canvases[0].elements[0].visible = true;
    d.reset(shown);
    CHECK(editor::initialValue(d, d.scene().cutscenes[0].tracks[0])[0] == 1.0f);
}

// psxsplash's CutscenePlayer::play captures the camera when a cutscene starts
// and a camera track whose first key is after frame 0 blends from there into
// it (lerpKeyframesSub, key 0's curve); a first key at frame 0 cuts. The
// camera follows the player until then, so the preview starts at the player's
// eye and its start rotation as the export writes it (#375).
void testTimelineCameraStartValues() {
    using splash::TrackType;
    auto near = [](const editor::KeyValue& v, float x, float y, float z, float tol) {
        return std::fabs(v[0] - x) < tol && std::fabs(v[1] - y) < tol && std::fabs(v[2] - z) < tol;
    };
    splash::Scene sc;
    splash::Object player;
    player.name = "Player";
    player.player = splash::PlayerComponent{};
    player.player->playerHeight = 1.8f;
    player.transform.position = {1.6f, 0, -2.2f};
    player.transform.rotation = editor::quatEuler({0, -35, 0});
    sc.objects.push_back(player);
    splash::Cutscene c;
    c.name = "intro";
    c.durationFrames = 60;
    splash::CutsceneTrack pos;
    pos.type = TrackType::CameraPosition;
    splash::Keyframe k;
    k.frame = 30;
    k.value = {-4, 5, -6};
    pos.keyframes.push_back(k);
    splash::CutsceneTrack rot;
    rot.type = TrackType::CameraRotation;
    k.value = {30, 30, 0};
    rot.keyframes.push_back(k);
    c.tracks = {pos, rot};
    sc.cutscenes.push_back(c);
    editor::Document d;
    d.reset(sc);
    const editor::SeqRef ref{editor::SeqKind::Cutscene, 0};
    const auto& tr = *editor::seqTracks(d, ref);
    // The player's eye, and its yaw as Unity's 0..360 Euler (-35 is 325).
    CHECK(near(editor::initialValue(d, tr[0]), 1.6f, 1.8f, -2.2f, 1e-4f));
    CHECK(near(editor::initialValue(d, tr[1]), 0, 325, 0, 1e-2f));
    // First key at 30: frame 0 is the player's view, 15 halfway, 30 the key.
    CHECK(near(editor::sampleAt(d, ref, 0, 0), 1.6f, 1.8f, -2.2f, 0.02f));
    CHECK(near(editor::sampleAt(d, ref, 0, 15), -1.2f, 3.4f, -4.1f, 0.03f));
    CHECK(near(editor::sampleAt(d, ref, 0, 30), -4, 5, -6, 0.02f));
    CHECK(near(editor::sampleAt(d, ref, 1, 0), 0, 325, 0, 0.2f));
    // The runtime wraps camera angles (lerpCameraRotationSub), so 325 to 30
    // turns the short way round, through 0: halfway is 357.5, not 177.5.
    CHECK(near(editor::sampleAt(d, ref, 1, 15), 15, 357.5f, 0, 0.3f));
    CHECK(near(editor::sampleAt(d, ref, 1, 30), 30, 30, 0, 0.2f));
    CHECK(editor::samplePreview(d, ref, 0).cameraPosition &&
          near({editor::samplePreview(d, ref, 0).cameraPosition->x, editor::samplePreview(d, ref, 0).cameraPosition->y,
                editor::samplePreview(d, ref, 0).cameraPosition->z},
               1.6f, 1.8f, -2.2f, 0.02f));
    CHECK(editor::cameraStartHint(tr[0]) ==
          "Blends in from where the camera is when the cutscene starts to the first key at frame 30.");

    // First key at 0: the cutscene cuts to it.
    splash::Scene cut = d.scene();
    cut.cutscenes[0].tracks[0].keyframes[0].frame = 0;
    d.reset(cut);
    CHECK(near(editor::sampleAt(d, ref, 0, 0), -4, 5, -6, 0.02f));
    CHECK(near(editor::sampleAt(d, ref, 0, 15), -4, 5, -6, 0.02f));
    CHECK(editor::cameraStartHint(d.scene().cutscenes[0].tracks[0]) ==
          "Cuts to the first key at frame 0. Key it later to blend in from where the camera is.");
    CHECK(editor::cameraStartHint(splash::CutsceneTrack{}).empty());  // object position: no hint

    // Without a player the camera starts at the origin, unrotated.
    splash::Scene none = d.scene();
    none.objects.clear();
    d.reset(none);
    CHECK(near(editor::initialValue(d, d.scene().cutscenes[0].tracks[0]), 0, 0, 0, 1e-6f));
    CHECK(near(editor::initialValue(d, d.scene().cutscenes[0].tracks[1]), 0, 0, 0, 1e-6f));
}

void testTimelineRetarget() {
    using splash::TrackType;
    splash::Scene sc;
    for (const char* n : {"Crate", "Barrel", "Ghost"}) {
        splash::Object o = named(n);
        if (std::string(n) != "Ghost") o.mesh = splash::MeshComponent{};
        sc.objects.push_back(o);
    }
    splash::Object lamp = named("Lamp");
    lamp.light = splash::LightComponent{};
    lamp.light->runtime = true;
    sc.objects.push_back(lamp);
    splash::Cutscene cs;
    cs.name = "intro";
    sc.cutscenes.push_back(cs);
    editor::Document d;
    d.reset(sc);
    const editor::SeqRef ref{editor::SeqKind::Cutscene, 0};
    CHECK(editor::addTrack(d, ref, TrackType::ObjectPosition, "Crate") == 0);
    CHECK(editor::addTrack(d, ref, TrackType::ObjectPosition, "Barrel") == 1);
    CHECK(editor::addTrack(d, ref, TrackType::ObjectRotation, "Crate") == 2);
    CHECK(editor::addTrack(d, ref, TrackType::CameraPosition, "") == 3);
    CHECK(editor::addKey(d, ref, 2, 10, editor::KeyValue{0, 90, 0}));
    CHECK((editor::targetsFor(d, TrackType::ObjectPosition) == std::vector<std::string>{"Crate", "Barrel"}));
    CHECK((editor::targetsFor(d, TrackType::LightColor) == std::vector<std::string>{"Lamp"}));
    CHECK(editor::targetsFor(d, TrackType::CameraPosition).empty());

    size_t h = d.historySize();
    CHECK(editor::setTrackTarget(d, ref, 2, "Barrel"));
    CHECK(d.historySize() == h + 1 && d.scene().cutscenes[0].tracks[2].target == "Barrel");
    CHECK(d.scene().cutscenes[0].tracks[2].keyframes.size() == 1 &&
          d.scene().cutscenes[0].tracks[2].keyframes[0].value[1] == 90);
    CHECK(d.undo() && d.scene().cutscenes[0].tracks[2].target == "Crate");
    h = d.historySize();
    CHECK(!editor::setTrackTarget(d, ref, 0, "Barrel"));  // Barrel already has a position track
    CHECK(!editor::setTrackTarget(d, ref, 0, "Crate"));   // unchanged
    CHECK(!editor::setTrackTarget(d, ref, 0, ""));
    CHECK(!editor::setTrackTarget(d, ref, 3, "Crate"));  // the camera has no target
    CHECK(!editor::setTrackTarget(d, ref, 9, "Crate"));
    CHECK(d.historySize() == h);
}

// Duplicate to: the track and its keys copied onto another target as a new
// track at the end, the original untouched, one undo step; refused where
// Drive instead would refuse the target.
void testTimelineDuplicateTrack() {
    using splash::TrackType;
    splash::Scene sc;
    for (const char* n : {"Crate", "Barrel", "Box"}) {
        splash::Object o = named(n);
        o.mesh = splash::MeshComponent{};
        sc.objects.push_back(o);
    }
    splash::Cutscene cs;
    cs.name = "intro";
    sc.cutscenes.push_back(cs);
    editor::Document d;
    d.reset(sc);
    const editor::SeqRef ref{editor::SeqKind::Cutscene, 0};
    CHECK(editor::addTrack(d, ref, TrackType::ObjectRotation, "Crate") == 0);
    CHECK(editor::addTrack(d, ref, TrackType::ObjectPosition, "Barrel") == 1);
    CHECK(editor::addTrack(d, ref, TrackType::CameraPosition, "") == 2);
    CHECK(editor::addKey(d, ref, 0, 10, editor::KeyValue{0, 90, 0}));
    CHECK(editor::addKey(d, ref, 0, 30, editor::KeyValue{0, 180, 0}));

    size_t h = d.historySize();
    CHECK(editor::duplicateTrack(d, ref, 0, "Barrel") == 3);
    CHECK(d.historySize() == h + 1);
    const std::vector<splash::CutsceneTrack>& tr = d.scene().cutscenes[0].tracks;
    CHECK(tr.size() == 4);
    CHECK(tr[0].target == "Crate" && tr[0].keyframes.size() == 2);
    CHECK(tr.size() == 4 && tr[3].type == TrackType::ObjectRotation && tr[3].target == "Barrel");
    CHECK(tr.size() == 4 && tr[3].keyframes.size() == 2 && tr[3].keyframes[0].frame == 10 &&
          tr[3].keyframes[0].value[1] == 90 && tr[3].keyframes[1].frame == 30 && tr[3].keyframes[1].value[1] == 180);
    // The copy is its own: a key added to it leaves the original as it was.
    CHECK(editor::addKey(d, ref, 3, 50, editor::KeyValue{0, 10, 0}));
    const std::vector<splash::CutsceneTrack>& after = d.scene().cutscenes[0].tracks;
    CHECK(after[0].keyframes.size() == 2 && after.size() == 4 && after[3].keyframes.size() == 3);
    CHECK(d.undo() && d.undo() && d.scene().cutscenes[0].tracks.size() == 3);
    CHECK(d.scene().cutscenes[0].tracks[0].target == "Crate");

    h = d.historySize();
    CHECK(editor::duplicateTrack(d, ref, 1, "Barrel") == -1);  // its own target
    CHECK(editor::duplicateTrack(d, ref, 0, "Crate") == -1);
    CHECK(editor::duplicateTrack(d, ref, 0, "") == -1);
    CHECK(editor::duplicateTrack(d, ref, 2, "Crate") == -1);  // the camera has no target
    CHECK(editor::duplicateTrack(d, ref, 9, "Crate") == -1);
    CHECK(editor::addTrack(d, ref, TrackType::ObjectRotation, "Box") == 3);
    h = d.historySize();
    CHECK(editor::duplicateTrack(d, ref, 0, "Box") == -1);  // Box already has a rotation track
    CHECK(d.historySize() == h && d.scene().cutscenes[0].tracks.size() == 4);
}

// Sampling as the console does it: keys packed to fixed point, then
// interpolation.cpp's integer blend. The float curve misses by a step.
void testTimelineFixedSample() {
    using splash::Interp;
    using splash::TrackType;
    // x 0 -> -1, y 0 -> -2 (packed with Y negated) over frames 0..3, GTE scaling 100.
    splash::CutsceneTrack t = trackOf(TrackType::ObjectPosition, {{0, 0.0f}, {3, -1.0f}});
    CHECK((editor::encodeValue(TrackType::ObjectPosition, {-1, -2, 0}, 100) == editor::FixedValue{-41, 82, 0}));
    // Frame 1: t = 4096 / 3 = 1365; x: -41 * 1365 >> 12 = -14 (floor), y: 82 * 1365 >> 12 = 27.
    CHECK((editor::sampleFixedRaw(t, 1, {0, 0, 0}, 100) == editor::FixedValue{-14, 27, 0}));
    const editor::KeyValue v = editor::sampleFixed(t, 1, {0, 0, 0}, 100);
    CHECK(near3(v, -14 * 100 / 4096.0f, -27 * 100 / 4096.0f, 0));
    // The float curve says -1/3: more than a tenth of a fixed-point step off.
    CHECK(std::fabs(editor::sample(t, 1)[0] - v[0]) > 0.1f * 100 / 4096);
    // Through the document: sampleAt is the console's value.
    splash::Scene sc;
    sc.objects.push_back(named("A"));
    splash::Cutscene cs;
    cs.name = "intro";
    cs.tracks.push_back(t);
    sc.cutscenes.push_back(cs);
    editor::Document d;
    d.reset(sc);
    CHECK(near3(editor::sampleAt(d, {editor::SeqKind::Cutscene, 0}, 0, 1), v[0], v[1], v[2]));
    // Sub-frames: frame 1.5 is 4096 + 2048 into a 3-frame span.
    CHECK(editor::sampleFixedRaw(t, 1.5f, {0, 0, 0}, 100)[0] == int16_t((-41 * int32_t((4096 + 2048) / 3)) >> 12));
    // The ease curves in 0.12: EaseInOut at t = 1024 is (3 * 1024^2 - 2 * (1024^3 >> 12)) >> 12 = 640.
    splash::CutsceneTrack e = trackOf(TrackType::ObjectPosition, {{0, 0.0f}, {4, 100.0f}}, Interp::EaseInOut);
    CHECK(editor::sampleFixedRaw(e, 1, {0, 0, 0}, 100)[0] == int16_t((4096 * 640) >> 12));
    // Before the first key: from the initial value, packed the same way.
    splash::CutsceneTrack late = trackOf(TrackType::ObjectPosition, {{10, 1.0f}});
    CHECK(editor::sampleFixedRaw(late, 5, {0, 0, 1}, 100)[2] == int16_t(41 + ((0 - 41) * 2048 >> 12)));
    // On the keys and past the end: the keys' packed values exactly.
    CHECK(editor::sampleFixedRaw(t, 3, {0, 0, 0}, 100)[0] == -41 &&
          editor::sampleFixedRaw(t, 9, {0, 0, 0}, 100)[0] == -41);
    CHECK(editor::sampleFixedRaw(t, 0, {0, 0, 0}, 100)[0] == 0);
    // Angles: degrees * 1024 / 180, X negated; colours to 0..255.
    CHECK((editor::encodeValue(TrackType::ObjectRotation, {90, 45, 0}, 100) == editor::FixedValue{-512, 256, 0}));
    CHECK((editor::encodeValue(TrackType::LightColor, {1, 0.5f, 0}, 100) == editor::FixedValue{255, 128, 0}));
    CHECK(near3(editor::decodeValue(TrackType::ObjectRotation, {-512, 256, 0}, 100), 90, 45, 0));
}

// A camera rotation blends the short way round, as psxsplash's
// lerpCameraRotationSub (lerpAnglesSub) does: yaw 325 -> 30 turns 65 degrees
// through 0, not 295 through 180. Raw units: 2048 = 360 degrees.
void testTimelineCameraRotationWrap() {
    using splash::TrackType;
    auto fold = [](int32_t a) {
        a = ((a % 2048) + 2048) % 2048;
        return a > 1024 ? a - 2048 : a;
    };
    auto camTrack = [](std::initializer_list<std::pair<int, float>> yaws) {
        splash::CutsceneTrack t;
        t.type = TrackType::CameraRotation;
        for (auto [f, y] : yaws) {
            splash::Keyframe k;
            k.frame = f;
            k.value = {20, y, 0};
            t.keyframes.push_back(k);
        }
        return t;
    };
    // 325 packs to 1849, 30 to 171; pitch 20 packs negated to -114 on both keys.
    const splash::CutsceneTrack fwd = camTrack({{0, 325.0f}, {30, 30.0f}});
    CHECK((editor::encodeValue(TrackType::CameraRotation, {20, 325, 0}, 100) == editor::FixedValue{-114, 1849, 0}));
    // Mid-blend: 1849 + ((370 * 2048) >> 12) = 2034 (357.5 degrees), the engine's value bit for bit.
    CHECK((editor::sampleFixedRaw(fwd, 15, {0, 0, 0}, 100) == editor::FixedValue{-114, 2034, 0}));
    for (int f = 0; f <= 30; ++f) {
        const int32_t y = fold(editor::sampleFixedRaw(fwd, float(f), {0, 0, 0}, 100)[1]);
        CHECK(y >= -199 && y <= 171);
    }
    // The other way: 171 + ((-370 * 2048) >> 12) = -14.
    const splash::CutsceneTrack back = camTrack({{0, 30.0f}, {30, 325.0f}});
    CHECK(editor::sampleFixedRaw(back, 15, {0, 0, 0}, 100)[1] == -14);
    // Blending in from the player's start yaw (325) to a first key at frame 30.
    const splash::CutsceneTrack late = camTrack({{30, 30.0f}});
    CHECK(editor::sampleFixedRaw(late, 15, {20, 325, 0}, 100)[1] == 2034);
    // Decoded for the preview: 357.5 degrees, not 177.5.
    const float yaw = editor::sampleFixed(fwd, 15, {0, 0, 0}, 100)[1];
    CHECK(std::fabs(std::fmod(yaw + 360.0f, 360.0f) - 357.5f) < 0.2f);
    // The float curve (what addKey stores mid-blend) agrees: 325 + 65 / 2.
    CHECK(std::fabs(std::fmod(editor::sample(fwd, 15)[1] + 360.0f, 360.0f) - 357.5f) < 0.01f);
    CHECK(std::fabs(std::fmod(editor::sample(late, 15, {20, 325, 0})[1] + 360.0f, 360.0f) - 357.5f) < 0.01f);
    // No wrap: 10 -> 80 (57 -> 455) is the plain lerp, 57 + ((398 * 2048) >> 12) = 256.
    const splash::CutsceneTrack plain = camTrack({{0, 10.0f}, {30, 80.0f}});
    CHECK(editor::sampleFixedRaw(plain, 15, {0, 0, 0}, 100)[1] == 256);
    // Object rotation is not wrapped (the engine's ObjectRotation uses the plain lerp).
    splash::CutsceneTrack obj = fwd;
    obj.type = TrackType::ObjectRotation;
    CHECK(editor::sampleFixedRaw(obj, 15, {0, 0, 0}, 100)[1] == int16_t(1849 + ((-1678 * 2048) >> 12)));
}

// Light, UV offset and camera H tracks in the Scene view's preview.
void testTimelinePreviewMore() {
    using splash::TrackType;
    splash::Scene sc;
    splash::Object lamp = named("Lamp", 1);
    lamp.light = splash::LightComponent{};
    lamp.light->runtime = true;
    lamp.light->color = {1, 1, 1};
    lamp.light->intensity = 1;
    lamp.light->range = 10;
    sc.objects.push_back(lamp);
    splash::Object crate = named("Crate", 2);
    crate.mesh = splash::MeshComponent{};
    sc.objects.push_back(crate);
    splash::Cutscene cs;
    cs.name = "intro";
    auto track = [](TrackType ty, const char* target, int f, editor::KeyValue v) {
        splash::CutsceneTrack t;
        t.type = ty;
        t.target = target;
        splash::Keyframe k;
        k.frame = f;
        k.value = v;
        t.keyframes.push_back(k);
        return t;
    };
    cs.tracks.push_back(track(TrackType::LightColor, "Lamp", 10, {0, 0, 1}));
    cs.tracks.push_back(track(TrackType::LightIntensity, "Lamp", 0, {2, 0, 0}));
    cs.tracks.push_back(track(TrackType::LightEnabled, "Lamp", 4, {0, 0, 0}));
    cs.tracks.push_back(track(TrackType::LightPosition, "Lamp", 0, {0, 5, 0}));
    cs.tracks.push_back(track(TrackType::LightRadius, "Lamp", 0, {4, 0, 0}));
    cs.tracks.push_back(track(TrackType::ObjectUVOffset, "Crate", 0, {8, 16, 0}));
    cs.tracks.push_back(track(TrackType::CameraH, "", 10, {240, 0, 0}));
    sc.cutscenes.push_back(cs);
    editor::Document d;
    d.reset(sc);
    const editor::SeqRef ref{editor::SeqKind::Cutscene, 0};
    const editor::Preview p = editor::samplePreview(d, ref, 5);
    CHECK(p.lights.size() == 1 && p.lights.count("Lamp"));
    const editor::LightPose& lp = p.lights.at("Lamp");
    // Halfway into the first colour key, from the light's own white: 255 + (-255 * 2048 >> 12) = 127, not 127.5.
    CHECK(lp.color && std::fabs((*lp.color)[0] - 127 / 255.0f) < 1e-6f && (*lp.color)[2] == 1.0f);
    CHECK(lp.intensity && *lp.intensity == 2.0f && lp.enabled == false && lp.radius &&
          std::fabs(*lp.radius - 4) < 0.025f);
    CHECK(lp.position && std::fabs(lp.position->y - 5) < 0.025f);
    CHECK(p.objects.at("Crate").uvOffset && (*p.objects.at("Crate").uvOffset == std::array<float, 2>{8, 16}));
    // Camera H blends from the runtime's 120.
    CHECK(p.cameraH && *p.cameraH == 180.0f);
    splash::Scene posed = d.scene();
    editor::applyPreview(posed, p);
    const splash::LightComponent& l = *posed.objects[0].light;
    CHECK(!l.enabled && l.intensity == 2.0f && std::fabs(l.range - 4) < 0.025f &&
          std::fabs(posed.objects[0].transform.position.y - 5) < 0.025f);
    CHECK(d.scene().objects[0].light->enabled && d.scene().objects[0].light->intensity == 1.0f);
    CHECK(editor::samplePreview(d, ref, 3).lights.at("Lamp").enabled == true);
}

// Screen effect tracks (psxsplash TrackType 19-23) and blocks: names, encodings
// as the exporter packs them, stepped fade colour, the Scene view's preview,
// the cutscene-only rule, and the Screen blocks' Lua.
void testScreenFx() {
    namespace fs = std::filesystem;
    using splash::TrackType;
    namespace eb = editor::blk;
    // Encodings: fade 0..1 -> 0..255, colour 0..1 -> 0..255, bars and shake in pixels (clamped), trail on/off.
    CHECK(editor::encodeValue(TrackType::ScreenFade, {0.5f, 0, 0}, 100)[0] == 128);
    CHECK(editor::encodeValue(TrackType::ScreenFade, {2, 0, 0}, 100)[0] == 255);
    CHECK((editor::encodeValue(TrackType::ScreenFadeColor, {1, 0.5f, 0}, 100) == editor::FixedValue{255, 128, 0}));
    CHECK(editor::encodeValue(TrackType::Letterbox, {300, 0, 0}, 100)[0] == 120);
    CHECK(editor::encodeValue(TrackType::Shake, {100, 0, 0}, 100)[0] == 64);
    CHECK(editor::encodeValue(TrackType::Trail, {0.7f, 0, 0}, 100)[0] == 1);
    CHECK(std::fabs(editor::decodeValue(TrackType::ScreenFade, {255, 0, 0}, 100)[0] - 1) < 1e-6f);
    // Kinds: no target, cutscenes only, trail on/off, the fade colour held key to key.
    for (int t = 19; t <= 23; t++) {
        CHECK(splash::isScreenTrack(TrackType(t)) && !editor::needsTarget(TrackType(t)));
        CHECK(editor::allowedIn(editor::SeqKind::Cutscene, TrackType(t)) &&
              !editor::allowedIn(editor::SeqKind::Animation, TrackType(t)));
    }
    CHECK(!splash::isScreenTrack(TrackType::LightEnabled));
    CHECK(editor::isDiscrete(TrackType::Trail) && !editor::isDiscrete(TrackType::ScreenFadeColor));
    CHECK(editor::isStepped(TrackType::ScreenFadeColor) && !editor::isStepped(TrackType::ScreenFade));
    CHECK(editor::valueCount(TrackType::ScreenFadeColor) == 3 && editor::valueCount(TrackType::Letterbox) == 1);
    auto keyed = [](TrackType type, std::initializer_list<std::pair<int, std::array<float, 3>>> keys) {
        splash::CutsceneTrack t;
        t.type = type;
        for (auto [f, v] : keys) {
            splash::Keyframe k;
            k.frame = f;
            k.value = v;
            t.keyframes.push_back(k);
        }
        return t;
    };
    CHECK(editor::trackLabel(keyed(TrackType::Letterbox, {})) == "Screen: Letterbox");
    splash::Cutscene cs;
    cs.name = "intro";
    cs.tracks.push_back(keyed(TrackType::ScreenFade, {{0, {0, 0, 0}}, {20, {1, 0, 0}}}));
    cs.tracks.push_back(keyed(TrackType::ScreenFadeColor, {{0, {1, 0, 0}}, {20, {0, 0, 1}}}));
    cs.tracks.push_back(keyed(TrackType::Letterbox, {{10, {32, 0, 0}}}));
    cs.tracks.push_back(keyed(TrackType::Shake, {{0, {8, 0, 0}}, {10, {0, 0, 0}}}));
    cs.tracks.push_back(keyed(TrackType::Trail, {{5, {1, 0, 0}}}));
    splash::Scene sc;
    sc.cutscenes.push_back(cs);
    editor::Document d;
    d.reset(sc);
    const editor::SeqRef ref{editor::SeqKind::Cutscene, 0};
    const editor::Preview p = editor::samplePreview(d, ref, 10);
    // Half way: 255 * 2048 >> 12 = 127 of 255.
    CHECK(p.screen.fade && std::fabs(*p.screen.fade - 127 / 255.0f) < 1e-6f);
    // The colour holds its key until the next (no blend to purple).
    CHECK(p.screen.fadeColor && (*p.screen.fadeColor == std::array<float, 3>{1, 0, 0}));
    CHECK(p.screen.letterbox && *p.screen.letterbox == 32 && p.screen.shake && *p.screen.shake == 0);
    CHECK(p.screen.trail == true && !p.empty());
    CHECK(editor::samplePreview(d, ref, 4).screen.trail == false);  // the runtime's initial value: off
    CHECK((*editor::samplePreview(d, ref, 20).screen.fadeColor == std::array<float, 3>{0, 0, 1}));
    CHECK(editor::samplePreview(d, ref, 5).screen.letterbox &&
          *editor::samplePreview(d, ref, 5).screen.letterbox == 16);

    // The export: a cutscene with screen tracks packs, an animation with one is an error.
    const fs::path project = g_outDir / "screenfx";
    fs::remove_all(project);
    fs::create_directories(project);
    splash::Scene ex;
    ex.cutscenes.push_back(cs);
    splash::ExportOptions dry;
    dry.dryRun = true;
    CHECK(splash::exportSplashpack(ex, project, project / "a.splashpack", dry).ok());
    splash::Animation an;
    an.name = "wobble";
    an.tracks.push_back(keyed(TrackType::Shake, {{0, {4, 0, 0}}}));
    ex.animations.push_back(an);
    splash::ExportResult bad = splash::exportSplashpack(ex, project, project / "b.splashpack", dry);
    CHECK(!bad.ok() && std::any_of(bad.errors.begin(), bad.errors.end(), [](const std::string& e) {
        return e.find("screen effect tracks only play in cutscenes") != std::string::npos;
    }));

    // Blocks: the colour field, its defaults and the Lua.
    int r = 0, g = 0, b = 0;
    CHECK(splash::parseBlockColor("#10a0FF", r, g, b) && r == 16 && g == 160 && b == 255);
    CHECK(!splash::parseBlockColor("#10a0F", r, g, b) && !splash::parseBlockColor("10a0FF0", r, g, b) &&
          !splash::parseBlockColor("#GG0000", r, g, b) && !splash::parseBlockColor("", r, g, b));
    CHECK(eb::newBlock("fade_out").field == "#000000" && eb::newBlock("flash").field == "#FFFFFF");
    CHECK(splash::findBlockSpec("screen_fading")->kind == splash::BlockKind::Boolean);
    splash::Block fo = eb::newBlock("fade_out");
    fo.field = "#10a0FF";
    const splash::LuaGen lg = splash::blocksToLua(blockScript(
        {}, {{eb::newBlock("on_create"), fo, eb::newBlock("fade_in"), eb::newBlock("flash"), eb::newBlock("shake"),
              eb::newBlock("letterbox"), eb::newBlock("trail_on"), eb::newBlock("trail_off")}}));
    CHECK(lg.errors.empty());
    for (const char* want : {"Screen.FadeOut(16, 160, 255, 30)", "Screen.FadeIn(30)", "Screen.Flash(255, 255, 255, 30)",
                             "Screen.Shake(8, 15)", "Screen.Letterbox(24, 15)", "Screen.Trail(1)", "Screen.Trail(0)"})
        CHECK(lg.lua.find(want) != std::string::npos);
    splash::Block nocolour = eb::newBlock("flash");
    nocolour.field.clear();
    CHECK(!splash::blocksToLua(blockScript({}, {{eb::newBlock("on_create"), nocolour}})).errors.empty());
    CHECK(!splash::blockNameError("Screen").empty());  // a variable may not hide the API table
}

// Particle tracks (psxsplash TrackType 24): the editor's facts about the type,
// what Add track offers in a cutscene and an animation, a new key, and the
// export writing the emitter's particle table index in the track's fourth
// byte with the action and a burst's count as the key's values.
// Fixture: tests/particles/particles.scene (Fountain is emitter 0, Sparks 1).
void testParticleTrack() {
    namespace fs = std::filesystem;
    using roomtest::rd16;
    using roomtest::rd32;
    using splash::Interp;
    using splash::TrackType;
    const TrackType pt = TrackType::ParticleEvent;
    CHECK(int(pt) == 24 && std::string(editor::trackTypeName(pt)) == "Particles");
    CHECK(editor::isEventTrack(pt) && editor::isStepped(pt) && !editor::isDiscrete(pt) && editor::valueCount(pt) == 2);
    CHECK(editor::needsTarget(pt) && !splash::isScreenTrack(pt) && !splash::isLightTrack(pt));
    CHECK(editor::allowedIn(editor::SeqKind::Cutscene, pt) && editor::allowedIn(editor::SeqKind::Animation, pt));
    CHECK(!editor::isEventTrack(TrackType::LightEnabled));
    CHECK(std::string(editor::particleActionName(2)) == "Burst" && std::string(editor::particleActionName(7)) == "?");
    // Encoded as the export writes it: the count only for a burst.
    CHECK((editor::encodeValue(pt, {2, 5, 9}, 100) == editor::FixedValue{2, 5, 0}));
    CHECK((editor::encodeValue(pt, {1, 5, 0}, 100) == editor::FixedValue{1, 0, 0}));

    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "particles";
    const fs::path dir = g_outDir / "particletrack";
    fs::remove_all(dir);
    fs::create_directories(dir);
    splash::Scene sc = splash::loadScene(project / "particles.scene");
    splash::Cutscene cs;
    cs.name = "pop";
    cs.durationFrames = 40;
    sc.cutscenes.push_back(cs);
    splash::Animation an;
    an.name = "puff";
    an.durationFrames = 20;
    sc.animations.push_back(an);
    editor::Document d;
    d.reset(sc);
    // Targets: the emitters, in the export's particle table order; not the crate.
    CHECK((editor::targetsFor(d, pt) == std::vector<std::string>{"Fountain", "Sparks"}));
    CHECK((editor::particleEmitters(d) == std::vector<std::string>{"Fountain", "Sparks"}));
    const editor::SeqRef cut{editor::SeqKind::Cutscene, 0}, anim{editor::SeqKind::Animation, 0};
    const int ct = editor::addTrack(d, cut, pt, "Sparks");
    const int at = editor::addTrack(d, anim, pt, "Sparks");
    CHECK(ct == 0 && at == 0);
    CHECK(editor::addTrack(d, cut, pt, "Sparks") < 0);  // one per emitter
    CHECK(editor::trackLabel((*editor::seqTracks(d, cut))[0]) == "Sparks: Particles");
    // A new key plays, written as Step; Burst takes a count.
    const std::optional<editor::KeyRef> k1 = editor::addKey(d, cut, ct, 10);
    CHECK(k1 && editor::key(d, cut, *k1)->value[0] == 1.0f && editor::key(d, cut, *k1)->interp == Interp::Step);
    const std::optional<editor::KeyRef> k2 = editor::addKey(d, cut, ct, 25);
    CHECK(k2.has_value());
    if (!k1 || !k2) return;
    CHECK(editor::setKeysComponent(d, cut, {*k2}, 0, {2.0f}));
    CHECK(editor::setKeysComponent(d, cut, {*k2}, 1, {7.0f}));
    // A stray count and curve on the play key: the pack drops both.
    CHECK(editor::setKeysComponent(d, cut, {*k1}, 1, {4.0f}));
    CHECK(editor::setKeysInterp(d, cut, {*k1}, Interp::Linear));
    CHECK(editor::addKey(d, anim, at, 3, editor::KeyValue{3, 0, 0}).has_value());
    // The Scene view gets the commands, and the frame to run them to.
    {
        const editor::Preview p = editor::samplePreview(d, cut, 30.5f);
        CHECK(p.empty() && p.frame == 30 && p.particles.size() == 1);
        CHECK((p.particles.at("Sparks") == std::vector<splash::particles::Command>{{10, 1, 4}, {25, 2, 7}}));
    }

    // The scene file keeps it.
    splash::saveScene(d.scene(), dir / "a.scene");
    const splash::Scene back = splash::loadScene(dir / "a.scene");
    CHECK(back.cutscenes.size() == 1 && back.cutscenes[0].tracks.size() == 1 &&
          back.cutscenes[0].tracks[0].type == pt && back.cutscenes[0].tracks[0].target == "Sparks" &&
          back.animations[0].tracks[0].type == pt);

    // Export: track type 24, the index byte is Sparks' table index (1), no name.
    splash::ExportResult res = splash::exportSplashpack(d.scene(), project, dir / "p.splashpack");
    CHECK(res.ok());
    if (!res.ok()) {
        for (const std::string& e : res.errors) std::fprintf(stderr, "  %s\n", e.c_str());
        return;
    }
    const std::string b = fileBytes(dir / "p.splashpack");
    // The first track of the one cutscene or animation (sequence entry: u32
    // data offset; data: u16 frames, u8 track count, u8, u32 tracks offset).
    auto firstTrack = [&](size_t countAt, size_t tableAt) -> size_t {
        if (rd16(b, countAt) != 1) return 0;
        const size_t data = size_t(rd32(b, rd32(b, tableAt)));
        CHECK(b[data + 2] == 1);
        return size_t(rd32(b, data + 4));
    };
    for (bool animation : {false, true}) {
        const size_t tr = firstTrack(animation ? 104 : 84, animation ? 108 : 88);
        CHECK(tr != 0);
        if (!tr) continue;
        CHECK(uint8_t(b[tr]) == 24);
        CHECK(uint8_t(b[tr + 3]) == 1);  // Sparks, the second emitter
        CHECK(uint8_t(b[tr + 2]) == 0 && rd32(b, tr + 4) == 0);
        const size_t keys = size_t(rd32(b, tr + 8));
        if (!animation) {
            CHECK(uint8_t(b[tr + 1]) == 2);
            CHECK(rd16(b, keys) == ((1 << 13) | 10) && rd16(b, keys + 2) == 1 && rd16(b, keys + 4) == 0);
            CHECK(rd16(b, keys + 8) == ((1 << 13) | 25) && rd16(b, keys + 10) == 2 && rd16(b, keys + 12) == 7);
        } else {
            CHECK(uint8_t(b[tr + 1]) == 1 && rd16(b, keys) == ((1 << 13) | 3) && rd16(b, keys + 2) == 3);
        }
    }
    // An emitter the export does not ship is refused, as an unknown light is.
    {
        splash::Scene bad = d.scene();
        bad.cutscenes[0].tracks[0].target = "Crate";
        splash::ExportResult r = splash::exportSplashpack(bad, project, dir / "bad.splashpack");
        CHECK(!r.ok() && !r.errors.empty() &&
              r.errors[0].find("no particle emitter named 'Crate'") != std::string::npos);
        bad.cutscenes[0].tracks[0].target = "Sparks";
        bad.cutscenes[0].tracks[0].keyframes[0].value[0] = 5;
        r = splash::exportSplashpack(bad, project, dir / "bad.splashpack");
        CHECK(!r.ok() && !r.errors.empty() && r.errors[0].find("action 5") != std::string::npos);
    }
}

// Room and Lua event tracks (psxsplash TrackType 25 and 26): the editor's
// facts about the types, Add track in a cutscene and an animation, new keys,
// the scene's named events (ids explicit, so not their list positions), the
// scene file, the export writing each key's room/visible/force and id/arg,
// the generated TimelineEvents constants, and what the export refuses.
// Fixture: roomtest::twoRooms ("Room A" is room 0, "Room B" room 1).
void testRoomAndLuaEventTracks() {
    namespace fs = std::filesystem;
    using roomtest::rd16;
    using roomtest::rd32;
    using roomtest::rdi16;
    using splash::Interp;
    using splash::TrackType;
    const TrackType rt = TrackType::RoomVisible, lt = TrackType::LuaEvent;
    CHECK(int(rt) == 25 && int(lt) == 26);
    CHECK(std::string(editor::trackTypeName(rt)) == "Room Visibility" &&
          std::string(editor::trackTypeName(lt)) == "Lua Event");
    for (TrackType t : {rt, lt}) {
        CHECK(splash::isCommandTrack(t) && editor::isEventTrack(t) && editor::isStepped(t) && !editor::isDiscrete(t));
        CHECK(!editor::needsTarget(t) && !splash::isScreenTrack(t) && !splash::isLightTrack(t));
        CHECK(editor::allowedIn(editor::SeqKind::Cutscene, t) && editor::allowedIn(editor::SeqKind::Animation, t));
    }
    CHECK(splash::isCommandTrack(TrackType::ParticleEvent) && !splash::isCommandTrack(TrackType::Trail));
    CHECK(editor::valueCount(rt) == 3 && editor::valueCount(lt) == 2);
    // Encoded as the export writes them.
    CHECK((editor::encodeValue(rt, {1, 0.9f, 0.2f}, 100) == editor::FixedValue{1, 1, 0}));
    CHECK((editor::encodeValue(lt, {3, -5, 9}, 100) == editor::FixedValue{3, -5, 0}));

    // The constants: Lua names, ids as given, in list order.
    CHECK(splash::isLuaName("Door") && splash::isLuaName("_x9") && !splash::isLuaName("9x") &&
          !splash::isLuaName("end") && !splash::isLuaName("a-b") && !splash::isLuaName(""));
    std::vector<splash::TimelineEvent> evs = {{"Door", 3, {}}, {"Alarm", 1, {}}};
    CHECK(splash::timelineEventsLua(evs).find("_G.TimelineEvents = {\n    Door = 3,\n    Alarm = 1,\n}\n") !=
          std::string::npos);
    CHECK(splash::timelineEventsLua({}).empty());
    CHECK(splash::timelineEventProblems(evs).empty());
    CHECK(splash::nextTimelineEventId(evs) == 4 && splash::nextTimelineEventId({}) == 1);

    const fs::path dir = g_outDir / "roomluatrack";
    fs::remove_all(dir);
    const fs::path project = dir / "proj";
    splash::Scene sc = roomtest::twoRooms(project);
    { std::ofstream(project / "scene.lua") << "function onTimelineEvent(id, arg) end\n"; }
    sc.settings.script = "scene.lua";
    sc.timelineEvents = evs;
    splash::Cutscene cs;
    cs.name = "doors";
    cs.durationFrames = 40;
    sc.cutscenes.push_back(cs);
    splash::Animation an;
    an.name = "ping";
    an.durationFrames = 20;
    sc.animations.push_back(an);
    editor::Document d;
    d.reset(sc);
    CHECK((editor::roomNames(d) == std::vector<std::string>{"Room A", "Room B"}));
    const editor::SeqRef cut{editor::SeqKind::Cutscene, 0}, anim{editor::SeqKind::Animation, 0};
    const int ct = editor::addTrack(d, cut, rt, "");
    const int at = editor::addTrack(d, anim, lt, "");
    CHECK(ct == 0 && at == 0);
    CHECK(editor::trackLabel((*editor::seqTracks(d, cut))[0]) == "Rooms: Visibility");
    CHECK(editor::trackLabel((*editor::seqTracks(d, anim))[0]) == "Lua: Event");
    // New keys: room 0 hidden; the first named event (Door, id 3), arg 0. Step.
    const std::optional<editor::KeyRef> r1 = editor::addKey(d, cut, ct, 10);
    CHECK(r1 && (editor::key(d, cut, *r1)->value == editor::KeyValue{0, 0, 0}) &&
          editor::key(d, cut, *r1)->interp == Interp::Step);
    const std::optional<editor::KeyRef> l1 = editor::addKey(d, anim, at, 4);
    CHECK(l1 && (editor::key(d, anim, *l1)->value == editor::KeyValue{3, 0, 0}) &&
          editor::key(d, anim, *l1)->interp == Interp::Step);
    if (!r1 || !l1) return;
    // Room 1 hidden but forced at 10 (force without visible still hides), room 0
    // shown at 20: visible and force differ in each key, so a swap shows.
    CHECK(editor::setKeysComponent(d, cut, {*r1}, 0, {1.0f}));
    CHECK(editor::setKeysComponent(d, cut, {*r1}, 2, {1.0f}));
    CHECK(editor::addKey(d, cut, ct, 20, editor::KeyValue{0, 1, 0}).has_value());
    CHECK(editor::setKeysComponent(d, anim, {*l1}, 1, {-5.0f}));
    // A new event takes the next id after the largest; a bad or taken name is refused.
    CHECK(editor::addTimelineEvent(d, "Bell") == std::optional<int>(4));
    CHECK(!editor::addTimelineEvent(d, "Door") && !editor::addTimelineEvent(d, "9lives") &&
          !editor::addTimelineEvent(d, "end"));
    CHECK(d.scene().timelineEvents.size() == 3 && d.scene().timelineEvents[2].name == "Bell");
    CHECK(d.undo() && d.scene().timelineEvents.size() == 2);
    CHECK(editor::addTimelineEvent(d, "Bell") == std::optional<int>(4));
    CHECK(editor::addKey(d, anim, at, 12, editor::KeyValue{4, 300, 0}).has_value());
    // Nothing for the Scene view to pose.
    CHECK(editor::samplePreview(d, cut, 30).empty());

    // The scene file keeps the tracks and the events.
    splash::saveScene(d.scene(), dir / "a.scene");
    const splash::Scene back = splash::loadScene(dir / "a.scene");
    CHECK(back.cutscenes.size() == 1 && back.cutscenes[0].tracks.size() == 1 &&
          back.cutscenes[0].tracks[0].type == rt && back.cutscenes[0].tracks[0].target.empty() &&
          back.animations[0].tracks[0].type == lt);
    CHECK(back.timelineEvents.size() == 3 && back.timelineEvents[0].name == "Door" && back.timelineEvents[0].id == 3 &&
          back.timelineEvents[2].name == "Bell" && back.timelineEvents[2].id == 4);
    CHECK(roomtest::readAll(dir / "a.scene").find("\"type\": \"roomVisible\"") != std::string::npos &&
          roomtest::readAll(dir / "a.scene").find("\"type\": \"luaEvent\"") != std::string::npos);

    splash::ExportResult res = splash::exportSplashpack(d.scene(), project, dir / "p.splashpack");
    CHECK(res.ok());
    if (!res.ok()) {
        for (const std::string& e : res.errors) std::fprintf(stderr, "  %s\n", e.c_str());
        return;
    }
    const std::string b = fileBytes(dir / "p.splashpack");
    auto firstTrack = [&](size_t countAt, size_t tableAt) -> size_t {
        if (rd16(b, countAt) != 1) return 0;
        const size_t data = size_t(rd32(b, rd32(b, tableAt)));
        CHECK(b[data + 2] == 1);
        return size_t(rd32(b, data + 4));
    };
    {
        const size_t tr = firstTrack(84, 88);
        CHECK(tr != 0);
        if (tr) {
            // Type 25, two keys, no name, no index byte.
            CHECK(uint8_t(b[tr]) == 25 && uint8_t(b[tr + 1]) == 2 && uint8_t(b[tr + 2]) == 0 &&
                  uint8_t(b[tr + 3]) == 0 && rd32(b, tr + 4) == 0);
            const size_t keys = size_t(rd32(b, tr + 8));
            CHECK(rd16(b, keys) == ((1 << 13) | 10) && rd16(b, keys + 2) == 1 && rd16(b, keys + 4) == 0 &&
                  rd16(b, keys + 6) == 1);
            CHECK(rd16(b, keys + 8) == ((1 << 13) | 20) && rd16(b, keys + 10) == 0 && rd16(b, keys + 12) == 1 &&
                  rd16(b, keys + 14) == 0);
        }
    }
    {
        const size_t tr = firstTrack(104, 108);
        CHECK(tr != 0);
        if (tr) {
            CHECK(uint8_t(b[tr]) == 26 && uint8_t(b[tr + 1]) == 2 && uint8_t(b[tr + 2]) == 0 &&
                  uint8_t(b[tr + 3]) == 0);
            const size_t keys = size_t(rd32(b, tr + 8));
            CHECK(rd16(b, keys) == ((1 << 13) | 4) && rdi16(b, keys + 2) == 3 && rdi16(b, keys + 4) == -5 &&
                  rdi16(b, keys + 6) == 0);
            CHECK(rd16(b, keys + 8) == ((1 << 13) | 12) && rdi16(b, keys + 10) == 4 && rdi16(b, keys + 12) == 300);
        }
    }
    // The generated constants ride in the pack as a Lua file of their own.
    CHECK(b.find("_G.TimelineEvents = {\n    Door = 3,\n    Alarm = 1,\n    Bell = 4,\n}\n") != std::string::npos);

    // What the export refuses.
    auto refused = [&](const splash::Scene& s, const std::string& part) {
        const splash::ExportResult r = splash::exportSplashpack(s, project, dir / "bad.splashpack");
        const bool ok = !r.ok() && roomtest::hasError(r, part);
        if (!ok) {
            std::fprintf(stderr, "  wanted an error with '%s', got:\n", part.c_str());
            for (const std::string& e : r.errors) std::fprintf(stderr, "    %s\n", e.c_str());
        }
        return ok;
    };
    {
        splash::Scene bad = d.scene();
        bad.cutscenes[0].tracks[0].keyframes[0].value[0] = 2;  // two rooms: 0 and 1
        CHECK(refused(bad, "names room 2, the scene's rooms are 0..1"));
    }
    {
        splash::Scene bad = d.scene();
        bad.animations[0].tracks[0].keyframes[0].value[0] = 2;  // no event has id 2
        CHECK(refused(bad, "fires event id 2, which is not one of the scene's timeline events"));
        bad.animations[0].tracks[0].keyframes[0].value[0] = 40000;
        CHECK(refused(bad, "has id 40000, outside -32768..32767"));
        bad.animations[0].tracks[0].keyframes[0].value[0] = 3;
        bad.animations[0].tracks[0].keyframes[0].value[1] = -40000;
        CHECK(refused(bad, "has arg -40000, outside -32768..32767"));
    }
    {
        splash::Scene bad = d.scene();
        bad.timelineEvents[1].name = "end";
        CHECK(refused(bad, "timeline event 'end': the name must be a Lua identifier"));
        bad.timelineEvents[1].name = "Door";
        CHECK(refused(bad, "two timeline events are named 'Door'"));
        bad.timelineEvents[1].name = "Alarm";
        bad.timelineEvents[1].id = 3;
        CHECK(refused(bad, "id 3 is used by another event"));
        bad.timelineEvents[1].id = 70000;
        CHECK(refused(bad, "id 70000 is outside -32768..32767"));
    }
}

// The scene's events renamed, in its scripts too, and removed.
void testTimelineEventEdits() {
    namespace fs = std::filesystem;
    int n = 0;
    CHECK(editor::renameEventInLua("if id == TimelineEvents.Door or id == _G.TimelineEvents[\"Door\"] then\n"
                                   "  local s = 'TimelineEvents.Door' -- TimelineEvents.Door\n"
                                   "  my.TimelineEvents.Door = TimelineEvents.Doorbell\nend",
                                   "Door", "Gate", &n) ==
          "if id == TimelineEvents.Gate or id == _G.TimelineEvents[\"Gate\"] then\n"
          "  local s = 'TimelineEvents.Door' -- TimelineEvents.Door\n"
          "  my.TimelineEvents.Door = TimelineEvents.Doorbell\nend");
    CHECK(n == 2);
    const std::vector<splash::TableRef> refs =
        splash::tableRefs("x = TimelineEvents.Door\ny = TimelineEvents.Dor\nz = TimelineEvents.Dor", "TimelineEvents");
    const std::vector<std::string> warned = splash::timelineEventRefWarnings("a.lua", refs, {{"Door", 3, {}}});
    CHECK(warned.size() == 1 &&
          warned[0].rfind("a.lua line 2: TimelineEvents.Dor: the scene has no Timeline event named 'Dor'", 0) == 0);

    const fs::path dir = g_outDir / "eventedits";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const std::string before = "function onTimelineEvent(id, arg)\n    if id == TimelineEvents.Door then end\nend\n";
    std::ofstream(dir / "scene.lua", std::ios::binary) << before;
    splash::Scene sc;
    sc.settings.script = "scene.lua";
    sc.timelineEvents = {{"Door", 3, {}}, {"Alarm", 1, {}}};
    splash::Animation an;
    an.name = "ping";
    an.durationFrames = 20;
    splash::CutsceneTrack t;
    t.type = splash::TrackType::LuaEvent;
    t.keyframes.resize(1);
    t.keyframes[0].value[0] = 3;
    an.tracks.push_back(t);
    sc.animations.push_back(an);
    splash::saveScene(sc, dir / "a.scene");
    editor::Document d;
    CHECK(!d.load(dir, dir / "a.scene"));
    CHECK(editor::timelineEventUses(d, 3) == 1 && editor::timelineEventUses(d, 1) == 0);
    CHECK(!editor::renameTimelineEvent(d, 3, "Alarm") && !editor::renameTimelineEvent(d, 3, "Door") &&
          !editor::renameTimelineEvent(d, 3, "a b") && !editor::renameTimelineEvent(d, 9, "Gate"));
    editor::ScriptRenames sr;
    CHECK(editor::renameTimelineEvent(d, 3, "Gate", &sr) && sr.refs == 1 &&
          sr.files == std::vector<std::string>{"scene.lua"});
    CHECK(d.scene().timelineEvents[0].name == "Gate" && d.scene().timelineEvents[0].id == 3);
    CHECK(fileBytes(dir / "scene.lua").find("TimelineEvents.Gate") != std::string::npos);
    CHECK(d.undo() && d.scene().timelineEvents[0].name == "Door" && fileBytes(dir / "scene.lua") == before);
    // One a key fires stays.
    CHECK(!editor::removeTimelineEvent(d, 3) && !editor::removeTimelineEvent(d, 9));
    CHECK(editor::removeTimelineEvent(d, 1) && d.scene().timelineEvents.size() == 1 &&
          d.scene().timelineEvents[0].id == 3);
    CHECK(d.undo() && d.scene().timelineEvents.size() == 2);
}

TEST(Timeline, testScreenFx) { testScreenFx(); }
TEST(Timeline, testTimelineEventEdits) { testTimelineEventEdits(); }
TEST(Timeline, testParticleTrack) { testParticleTrack(); }
TEST(Timeline, testRoomAndLuaEventTracks) { testRoomAndLuaEventTracks(); }
TEST(Timeline, testTimelineRetarget) { testTimelineRetarget(); }
TEST(Timeline, testTimelineDuplicateTrack) { testTimelineDuplicateTrack(); }
TEST(Timeline, testTimelineFixedSample) { testTimelineFixedSample(); }
TEST(Timeline, testTimelineCameraRotationWrap) { testTimelineCameraRotationWrap(); }
TEST(Timeline, testTimelinePreviewMore) { testTimelinePreviewMore(); }
TEST(Timeline, testSeqRenameLua) { testSeqRenameLua(); }
TEST(Timeline, testSeqRenameScripts) { testSeqRenameScripts(); }
TEST(Timeline, testSeqRenameScriptVars) { testSeqRenameScriptVars(); }
TEST(Timeline, testTimelineUiPositionStart) { testTimelineUiPositionStart(); }
TEST(Timeline, testTimelineUiStartValues) { testTimelineUiStartValues(); }
TEST(Timeline, testTimelineCameraStartValues) { testTimelineCameraStartValues(); }
