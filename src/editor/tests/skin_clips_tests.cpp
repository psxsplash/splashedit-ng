#include "test_helpers.hh"

using namespace edtest;

namespace {

// The loop an imported clip starts with comes from its name: a word starting
// with idle, walk, run, ... loops; anything else plays once.
void testDefaultClipLoop() {
    for (const char* n :
         {"Walk", "idle", "IDLE_2", "Run", "Running", "jog", "Loop", "walk_cycle", "WalkCycle", "Patrol", "Swim",
          "Flying", "Breathe", "Hover", "Armature|Idle", "mixamo.com|Walk", "attackIdle", "Rune"})
        if (!splash::defaultClipLoop(n)) {
            std::fprintf(stderr, "  defaultClipLoop(%s) should loop\n", n);
            CHECK(false);
        }
    for (const char* n : {"Attack", "Death", "Jump", "Wave", "Nod_Big", "Prune", "Overrun", "Open", "",
                          "Armature|mixamo.com|Layer0", "Hit_Reaction", "Throw"})
        if (splash::defaultClipLoop(n)) {
            std::fprintf(stderr, "  defaultClipLoop(%s) should play once\n", n);
            CHECK(false);
        }
}

// tests/skinimport/rig.gltf with its clips renamed Walk and Attack: the
// import writes Walk.anim looping and Attack.anim playing once. Flipping
// Attack's loop in the editor rewrites the file as one undo step, keeping the
// rest of the clip; undo brings the file back byte for byte.
void testClipLoopImportAndEdit() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = g_outDir / "cliploop";
    fs::remove_all(dir, ec);
    fs::path proj = dir / "game";
    fs::create_directories(proj, ec);
    std::string gltf;
    {
        std::ifstream in(fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "skinimport" / "rig.gltf", std::ios::binary);
        gltf.assign(std::istreambuf_iterator<char>(in), {});
    }
    auto rename = [&](const std::string& from, const std::string& to) {
        const size_t at = gltf.find("\"name\": \"" + from + "\"");
        CHECK(at != std::string::npos);
        if (at != std::string::npos) gltf.replace(at, from.size() + 10, "\"name\": \"" + to + "\"");
    };
    rename("Wave", "Walk");
    rename("Nod/Big", "Attack");
    std::ofstream(dir / "rig.gltf", std::ios::binary) << gltf;
    editor::Document doc;
    doc.reset(splash::Scene{}, proj, "game");
    editor::PlacedModel p = editor::placeModel(doc, dir / "rig.gltf", std::nullopt, {0}, {0, 0, 0});
    CHECK(p.error.empty() && p.model.clips.size() == 2);
    const fs::path walk = proj / "meshes" / "rig" / "Walk.anim", attack = proj / "meshes" / "rig" / "Attack.anim";
    CHECK(fs::exists(walk) && fs::exists(attack));
    if (!fs::exists(walk) || !fs::exists(attack)) return;
    CHECK(splash::loadAnim(walk).loop && !splash::loadAnim(attack).loop);

    auto bytes = [](const fs::path& f) { return fileBytes(f); };
    const std::string before = bytes(attack);
    const splash::AnimClip was = splash::loadAnim(attack);
    const size_t steps = doc.historySize();
    const unsigned rev = doc.revision();
    CHECK(editor::setAnimLoop(doc, "meshes/rig/Attack.anim", true).empty());
    const splash::AnimClip now = splash::loadAnim(attack);
    CHECK(now.loop && now.name == was.name && now.length == was.length && now.channels.size() == was.channels.size());
    bool same = now.channels.size() == was.channels.size();
    for (size_t i = 0; same && i < now.channels.size(); i++)
        same = now.channels[i].joint == was.channels[i].joint && now.channels[i].times == was.channels[i].times &&
               now.channels[i].values == was.channels[i].values;
    CHECK(same);
    CHECK(doc.historySize() == steps + 1 && doc.revision() != rev);
    // Already looping: nothing to do, no step.
    CHECK(editor::setAnimLoop(doc, "meshes/rig/Attack.anim", true).empty() && doc.historySize() == steps + 1);
    CHECK(doc.undo() && !splash::loadAnim(attack).loop && bytes(attack) == before);
    CHECK(doc.redo() && splash::loadAnim(attack).loop);
    CHECK(doc.undo() && bytes(attack) == before);
    CHECK(editor::takeAssetHistoryError().empty());
    // A file that is not a clip is refused, untouched, with no step.
    std::ofstream(proj / "bad.anim") << "{";
    CHECK(!editor::setAnimLoop(doc, "bad.anim", true).empty() && bytes(proj / "bad.anim") == "{" &&
          doc.historySize() == steps + 1);
    CHECK(!editor::setAnimLoop(doc, "missing.anim", true).empty());
    // No temporary left beside the clip.
    int files = 0;
    for (const auto& e : fs::directory_iterator(proj / "meshes" / "rig"))
        files += e.path().extension() == ".anim" ? 0 : e.path().filename().string()[0] == '.';
    CHECK(files == 0);
}

// A skin with 20 clips (psxsplash keeps 32 since splashpack v31): the scene
// saves and loads them all, the export writes v31 with the 168-byte v30
// header and all 20 clips with the joint tail after the last one, an agent
// may name clip 19, and a skin with 16 clips still exports as v27.
void testSkinClips32() {
    namespace fs = std::filesystem;
    const fs::path src = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "skin";
    const fs::path dir = g_outDir / "skinclips32";
    fs::remove_all(dir);
    fs::create_directories(dir);
    for (const char* n : {"arm.mesh", "play.lua"}) fs::copy_file(src / n, dir / n);
    std::vector<std::string> clips;
    for (int i = 0; i < 20; i++) {
        char name[8];
        std::snprintf(name, sizeof name, "c%02d", i);
        const double half = i * 8.0 * 3.14159265358979 / 360.0;
        std::ofstream(dir / (std::string(name) + ".anim"))
            << "{\"format\": \"splashedit-ng/anim\", \"version\": 1, \"name\": \"" << name
            << "\", \"length\": 1.0, \"loop\": true, \"channels\": [{\"joint\": \"elbow\", \"property\": \"rotation\","
            << " \"interpolation\": \"linear\", \"times\": [0, 1.0], \"values\": [0, 0, " << std::sin(half) << ", "
            << std::cos(half) << ", 0, 0, " << std::sin(half) << ", " << std::cos(half) << "]}]}";
        clips.push_back(std::string(name) + ".anim");
    }
    splash::Scene base = splash::loadScene(src / "skin.scene");
    CHECK(base.objects.size() == 1 && base.objects[0].skin);
    if (base.objects.empty() || !base.objects[0].skin) return;
    base.objects[0].skin->clips = clips;
    splash::saveScene(base, dir / "s.scene");
    splash::Scene scene;
    try {
        scene = splash::loadScene(dir / "s.scene");
    } catch (const std::exception& e) {
        std::fprintf(stderr, "skinclips32: %s\n", e.what());
    }
    CHECK(scene.objects.size() == 1 && scene.objects[0].skin && scene.objects[0].skin->clips == clips);
    if (scene.objects.size() != 1 || !scene.objects[0].skin) return;

    const splash::ExportResult r = splash::exportSplashpack(scene, dir, dir / "s.splashpack");
    for (const std::string& e : r.errors) std::fprintf(stderr, "skinclips32 export: %s\n", e.c_str());
    CHECK(r.ok() && r.stats.skins.size() == 1 && r.stats.skins[0].clips.size() == 20);
    if (!r.ok() || r.stats.skins.size() != 1) return;
    std::ifstream in(dir / "s.splashpack", std::ios::binary);
    const std::vector<unsigned char> b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto u16 = [&](size_t p) { return p + 2 <= b.size() ? size_t(b[p] | b[p + 1] << 8) : size_t(0); };
    auto u32 = [&](size_t p) { return p + 4 <= b.size() ? u16(p) | u16(p + 2) << 16 : size_t(0); };
    // v31 has the v30 header: shadow, background and shine offsets at 156,
    // 160 and 164, all 0 here, and the Lua table at 168.
    CHECK(u16(2) == 31);
    CHECK(u32(156) == 0 && u32(160) == 0 && u32(164) == 0);
    CHECK(u16(4) == 1 && u32(168) > 168 && u32(168) < b.size());
    CHECK(u16(112) == 1);
    const size_t doff = u32(u32(116));
    CHECK(doff + 4 <= b.size() && b[doff + 3] == 20);
    if (doff + 4 > b.size()) return;
    const size_t bones = b[doff + 2];
    size_t p = (doff + 4 + r.stats.skins[0].triangles * 3 + 3) & ~size_t(3);
    std::vector<std::string> names;
    for (int c = 0; c < b[doff + 3] && p < b.size(); c++) {
        const size_t len = b[p];
        names.emplace_back(reinterpret_cast<const char*>(&b[p + 1]), len);
        p = (p + 1 + len + 1 + 2 + 1) & ~size_t(1);
        p += 2 + u16(p) * bones * 24;
    }
    CHECK(names.size() == 20 && names.front() == "c00" && names.back() == "c19");
    // v26 tail: 2-aligned bind positions, then the joint names.
    p = ((p + 1) & ~size_t(1)) + bones * 6;
    CHECK(p + 9 <= b.size() && b[p] == 8 && std::string(reinterpret_cast<const char*>(&b[p + 1]), 8) == "shoulder");

    // An agent may play clip 19 of a 20-clip skin.
    splash::AgentComponent ag;
    ag.stateClips[0] = 19;
    splash::Object agentObj = named("Walker");
    agentObj.agent = ag;
    splash::Scene withAgent;
    withAgent.objects.push_back(agentObj);
    splash::saveScene(withAgent, dir / "agent.scene");
    int readBack = -2;
    try {
        const splash::Scene back = splash::loadScene(dir / "agent.scene");
        if (!back.objects.empty() && back.objects[0].agent) readBack = back.objects[0].agent->stateClips[0];
    } catch (const std::exception& e) {
        std::fprintf(stderr, "skinclips32 agent: %s\n", e.what());
    }
    CHECK(readBack == 19);
    CHECK(splash::agentRecord(ag, 0, 20, 100.f).bytes[16] == 19);

    // 16 clips stay v27, the pack as it was before v31, with its 156-byte
    // header: the same Lua record at 156 that the v31 pack has at 168.
    scene.objects[0].skin->clips.resize(16);
    const splash::ExportResult r16 = splash::exportSplashpack(scene, dir, dir / "s16.splashpack");
    std::ifstream in16(dir / "s16.splashpack", std::ios::binary);
    unsigned char h[164] = {};
    in16.read(reinterpret_cast<char*>(h), sizeof h);
    auto h32 = [&](size_t q) { return size_t(h[q] | h[q + 1] << 8 | h[q + 2] << 16 | size_t(h[q + 3]) << 24); };
    CHECK(r16.ok() && in16.gcount() == sizeof h && (h[2] | h[3] << 8) == 27);
    CHECK(h32(160) == u32(172) && h32(156) > 156);
}

// Clips from other model files on a skin (#237): tests/skinimport/rig_host.gltf
// (Wave) placed, then rig_nod.gltf (Nod/Big on the bare armature, plus a Tail
// joint the host lacks) and rig_alien.gltf (other joint names) added to Body's
// skin. Names given in the editor survive importing either file again.
void testSkinClipSources() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = g_outDir / "skinclipsources";
    fs::remove_all(dir, ec);
    fs::path proj = dir / "game";
    fs::create_directories(proj, ec);
    const fs::path rigs = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "skinimport";
    for (const char* n : {"rig_host.gltf", "rig_nod.gltf", "rig_alien.gltf"}) fs::copy_file(rigs / n, dir / n, ec);
    auto bytes = [](const fs::path& f) { return fileBytes(f); };
    auto nameOf = [&](const std::string& rel) {
        try {
            return splash::loadAnim(proj / rel).name;
        } catch (const std::exception&) {
            return std::string("(unreadable)");
        }
    };
    editor::Document doc;
    doc.reset(splash::Scene{}, proj, "game");
    editor::PlacedModel p = editor::placeModel(doc, dir / "rig_host.gltf", std::nullopt, {0}, {0, 0, 0});
    CHECK(p.error.empty());
    const editor::ObjectPath body{0, 0, 1};
    const std::string wave = "meshes/rig_host/Wave.anim", nod = "meshes/rig_host/clips/rig_nod_gltf/Nod_Big.anim";
    const fs::path host = proj / "models" / "rig_host.gltf", side = splash::importSettingsPath(host);
    CHECK(doc.object(body) && doc.object(body)->skin &&
          doc.object(body)->skin->clips == std::vector<std::string>{wave});
    if (!doc.object(body) || !doc.object(body)->skin) return;

    // Wave renamed to the name the added clip would take: that one is numbered.
    CHECK(editor::renameSkinClip(doc, body, 0, "Nod_Big").empty() && nameOf(wave) == "Nod_Big");
    const size_t steps = doc.historySize();
    editor::AddedClips a = editor::addClipSources(doc, body, {dir / "rig_nod.gltf", dir / "rig_alien.gltf"});
    CHECK(a.error.empty() && a.left == 0 && a.clips == std::vector<std::string>{nod});
    CHECK(a.refused.size() == 1 && a.refused[0].rfind("rig_alien.gltf shares no joint with the skeleton", 0) == 0);
    for (const std::string& r : a.refused) std::fprintf(stderr, "  refused: %s\n", r.c_str());
    // One warning for the left-out joint (and the cubic-spline one Nod/Big always has).
    int notJoint = 0;
    for (const std::string& w : a.warnings)
        notJoint += w.find("not a joint") != std::string::npos
                        ? (w.find("1 animated node is not a joint") != std::string::npos &&
                                   w.find("'Tail'") != std::string::npos
                               ? 1
                               : 100)
                        : 0;
    CHECK(notJoint == 1 && a.warnings.size() == 2);
    CHECK(!fs::exists(proj / "models" / "rig_alien.gltf") &&
          !fs::exists(proj / "models" / "rig_alien.gltf.import.json"));
    const splash::SkinComponent* sk = &*doc.object(body)->skin;
    CHECK(sk->clips == std::vector<std::string>({wave, nod}) &&
          sk->clipSources == std::vector<std::string>{"models/rig_nod.gltf"});
    CHECK(nameOf(nod) == "Nod_Big_2");
    CHECK(doc.historySize() == steps + 1 && editor::isClipSource(doc, proj / "models" / "rig_nod.gltf") &&
          !editor::isClipSource(doc, host));
    // The file it came from, for ModelWatcher.
    CHECK(fs::path(splash::loadImportSettings(proj / "models" / "rig_nod.gltf").source) ==
          fs::absolute(dir / "rig_nod.gltf"));
    CHECK(doc.undo() && doc.object(body)->skin->clips == std::vector<std::string>{wave} &&
          doc.object(body)->skin->clipSources.empty());
    CHECK(doc.redo() && doc.object(body)->skin->clips == std::vector<std::string>({wave, nod}));

    // Rename: checked, then kept in the .anim and the host's sidecar, one undo step.
    CHECK(editor::renameSkinClip(doc, body, 0, "abcdefghijklmnopqrstuvwxy") ==
          "'abcdefghijklmnopqrstuvwxy' is longer than 24 characters, the most psxsplash keeps");
    CHECK(editor::renameSkinClip(doc, body, 0, "NOD_big_2") == "another clip of this skin is named 'Nod_Big_2'");
    CHECK(!editor::renameSkinClip(doc, body, 0, "   ").empty() && nameOf(wave) == "Nod_Big");
    CHECK(editor::renameSkinClip(doc, body, 0, "abcdefghijklmnopqrstuvwx").empty());  // 24 is fine
    const std::string waveBefore = bytes(proj / wave), sideBefore = bytes(side);
    CHECK(editor::renameSkinClip(doc, body, 0, " wave_in ").empty() && nameOf(wave) == "wave_in");
    CHECK((splash::loadImportSettings(host).clipNames == std::map<std::string, std::string>{{"Wave", "wave_in"}}));
    CHECK(doc.undo() && bytes(proj / wave) == waveBefore && bytes(side) == sideBefore);
    CHECK(doc.redo() && nameOf(wave) == "wave_in");
    CHECK(editor::renameSkinClip(doc, body, 1, "nod").empty() && nameOf(nod) == "nod");
    CHECK((splash::loadImportSettings(host).clipNames ==
           std::map<std::string, std::string>({{"Wave", "wave_in"}, {"clips/rig_nod_gltf/Nod_Big", "nod"}})));

    // Importing the host again keeps both names and the added clips.
    editor::Reimported re = editor::reimportModel(doc, host);
    CHECK(re.error.empty() && doc.object(body)->skin->clips == std::vector<std::string>({wave, nod}));
    CHECK(nameOf(wave) == "wave_in" && nameOf(nod) == "nod");
    // So does importing the clip source again.
    std::vector<std::string> problems;
    editor::refreshClipSources(doc, proj / "models" / "rig_nod.gltf", &problems);
    CHECK(problems.empty() && doc.object(body)->skin->clips == std::vector<std::string>({wave, nod}) &&
          nameOf(nod) == "nod");
    // The host's settings reach the added clips: Z up turns their keys too.
    const std::string nodBefore = bytes(proj / nod);
    splash::ImportSettings hs = splash::loadImportSettings(host);
    hs.up = splash::UpAxis::ZUp;
    splash::saveImportSettings(host, hs);
    re = editor::reimportModel(doc, host);
    CHECK(re.error.empty() && bytes(proj / nod) != nodBefore && nameOf(nod) == "nod" &&
          doc.object(body)->skin->clips == std::vector<std::string>({wave, nod}));

    // A clip added by hand: renamed in its .anim alone.
    fs::create_directories(proj / "anims", ec);
    fs::copy_file(fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "skin" / "raise.anim", proj / "anims" / "raise.anim", ec);
    doc.edit(body, [](splash::Object& o) { o.skin->clips.push_back("anims/raise.anim"); });
    const std::string sideNow = bytes(side);
    CHECK(editor::renameSkinClip(doc, body, 2, "lift").empty() && nameOf("anims/raise.anim") == "lift" &&
          bytes(side) == sideNow);
    CHECK(editor::renameSkinClip(doc, body, 2, "lift").empty());  // already so named: no step
    CHECK(doc.undo() && nameOf("anims/raise.anim") == "raise");
    // It stays through a reimport of the host, after the model's clips.
    re = editor::reimportModel(doc, host);
    CHECK(re.error.empty() &&
          doc.object(body)->skin->clips == std::vector<std::string>({wave, nod, "anims/raise.anim"}));

    // The clip cap: a skin full of clips takes none, and says how many it left.
    doc.edit(body, [](splash::Object& o) {
        while (o.skin->clips.size() < size_t(splash::kSkinMaxClips)) o.skin->clips.push_back("anims/raise.anim");
        o.skin->clips.erase(o.skin->clips.begin() + 1);  // the source's clip out
        o.skin->clips.push_back("anims/raise.anim");
    });
    a = editor::addClipSources(doc, body, {dir / "rig_nod.gltf"});
    CHECK(a.error.empty() && a.left == 1 && a.clips.empty() &&
          doc.object(body)->skin->clips.size() == size_t(splash::kSkinMaxClips));
    CHECK(doc.object(body)->skin->clipSources == std::vector<std::string>{"models/rig_nod.gltf"});
    // The source's clips gone from the list: pruning drops the source, nothing else.
    splash::SkinComponent pruned = *doc.object(body)->skin;
    CHECK(editor::pruneClipSources(proj, doc.object(body)->mesh->mesh, pruned) && pruned.clipSources.empty() &&
          pruned.clips == doc.object(body)->skin->clips);
    pruned.clips.push_back(nod);
    pruned.clipSources = {"models/rig_nod.gltf"};
    CHECK(!editor::pruneClipSources(proj, doc.object(body)->mesh->mesh, pruned) && pruned.clipSources.size() == 1);
    // A mesh no model wrote has no settings to follow.
    doc.edit(body, [](splash::Object& o) { o.mesh->mesh = "hand.mesh"; });
    a = editor::addClipSources(doc, body, {dir / "rig_nod.gltf"});
    CHECK(a.error.find("was not imported from a model file") != std::string::npos);
}

// Dropping a skinned model (tests/skinimport/rig.gltf): the object drawing the
// skinned mesh gets a skin component playing the model's clips, the scene
// exports with it, and a reimport keeps a clip added by hand.
void testPlaceSkinnedModel() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = g_outDir / "placeskinned";
    fs::remove_all(dir, ec);
    fs::path proj = dir / "game";
    fs::create_directories(proj, ec);
    const fs::path rig = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "skinimport" / "rig.gltf";
    editor::Document doc;
    doc.reset(splash::Scene{}, proj, "game");

    editor::PlacedModel p = editor::placeModel(doc, rig, std::nullopt, {0}, {0, 0, 0});
    CHECK(p.error.empty() && p.model.clips.size() == 2);
    const splash::Object* root = doc.object({0});
    CHECK(root && root->name == "rig" && root->children.size() == 1 && !root->skin);
    // Armature holding Upper (holding Lower) and Body, the skinned mesh.
    const splash::Object* arm = doc.object({0, 0});
    CHECK(arm && arm->name == "Armature" && arm->children.size() == 2);
    const splash::Object* body = doc.object({0, 0, 1});
    CHECK(body && body->name == "Body" && body->mesh && body->mesh->mesh == "meshes/rig/Body.mesh");
    CHECK(body && body->skin &&
          body->skin->clips == std::vector<std::string>({"meshes/rig/Wave.anim", "meshes/rig/Nod_Big.anim"}));
    const splash::Object* upper = doc.object({0, 0, 0});
    CHECK(upper && upper->name == "Upper" && !upper->mesh && !upper->skin);
    CHECK(doc.fileExists("meshes/rig/Wave.anim") && doc.fileExists("meshes/rig/Nod_Big.anim"));
    bool warned = false;
    for (const std::string& w : p.model.warnings) warned |= w.find("the heaviest joint wins") != std::string::npos;
    CHECK(warned);

    // The scene exports with the skin: one skinned mesh, no errors.
    splash::ExportResult r = splash::exportSplashpack(doc.scene(), proj, dir / "scene.splashpack");
    CHECK(r.ok());
    for (const std::string& e : r.errors) std::fprintf(stderr, "  export error: %s\n", e.c_str());

    // Merged: the root object draws the baked mesh and holds the skin.
    splash::ImportSettings merged;
    merged.mergeMeshes = true;
    splash::Object m = editor::modelObject(p.model, "rig", merged);
    CHECK(m.mesh && m.mesh->mesh == "meshes/rig/rig.mesh" && m.skin && m.skin->clips.size() == 2);

    // A clip added by hand stays through a reimport; the model's are rewritten.
    doc.edit({0, 0, 1}, [](splash::Object& o) {
        if (o.skin) o.skin->clips.push_back("anims/extra.anim");
    });
    editor::Reimported re = editor::reimportModel(doc, proj / "models" / "rig.gltf");
    CHECK(re.error.empty());
    body = doc.object({0, 0, 1});
    CHECK(body && body->skin && body->skin->clips.size() == 3 && body->skin->clips[2] == "anims/extra.anim");
    // A skin taken off by hand stays off.
    doc.edit({0, 0, 1}, [](splash::Object& o) { o.skin.reset(); });
    re = editor::reimportModel(doc, proj / "models" / "rig.gltf");
    body = doc.object({0, 0, 1});
    CHECK(re.error.empty() && body && !body->skin);

    // Merge meshes turned on: the instance becomes one object with the baked
    // mesh and a skin; off again: the node objects, the skin back on Body.
    splash::ImportSettings st = splash::loadImportSettings(proj / "models" / "rig.gltf");
    st.mergeMeshes = true;
    splash::saveImportSettings(proj / "models" / "rig.gltf", st);
    re = editor::reimportModel(doc, proj / "models" / "rig.gltf", false);
    root = doc.object({0});
    CHECK(re.error.empty() && root && root->children.empty() && root->mesh &&
          root->mesh->mesh == "meshes/rig/rig.mesh" && root->skin && root->skin->clips.size() == 2);
    st.mergeMeshes = false;
    splash::saveImportSettings(proj / "models" / "rig.gltf", st);
    re = editor::reimportModel(doc, proj / "models" / "rig.gltf", true);
    root = doc.object({0});
    body = doc.object({0, 0, 1});
    CHECK(re.error.empty() && root && !root->mesh && !root->skin && body && body->skin &&
          body->skin->clips.size() == 2);
}

}  // namespace

// What the skin section of the inspector shows (ExportStats::skins): one
// entry per skinned mesh with its bones, triangles and clips, and byte counts
// that match the skin table layout psxsplash reads (recomputed here from the
// format, not from the writer).
void testSkinInfo() {
    namespace fs = std::filesystem;
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "skin";
    const fs::path dir = g_outDir / "skininfo";
    fs::remove_all(dir);
    fs::create_directories(dir);
    splash::ExportOptions dry;
    dry.dryRun = true;
    const splash::Mesh mesh = splash::loadMesh(project / "arm.mesh");
    CHECK(mesh.skin.has_value());
    if (!mesh.skin) return;
    const size_t bones = mesh.skin->joints.size();
    auto pad = [](size_t n, size_t a) { return (n + a - 1) / a * a; };

    auto exportAt = [&](int fps) {
        splash::Scene sc = splash::loadScene(project / "skin.scene");
        for (splash::Object& o : sc.objects)
            if (o.skin) o.skin->fps = fps;
        return splash::exportSplashpack(sc, project, dir / ("skin" + std::to_string(fps) + ".splashpack"), dry);
    };
    auto checkLayout = [&](const splash::ExportResult& r, int fps) {
        CHECK(r.ok());
        CHECK(r.stats.skins.size() == 1);
        if (!r.ok() || r.stats.skins.size() != 1) return;
        const splash::ExportStats::SkinInfo& s = r.stats.skins[0];
        CHECK(s.object == "Arm");
        CHECK(size_t(s.bones) == bones);
        size_t meshTris = 0;
        for (const auto& sm : mesh.submeshes) meshTris += sm.size() / 3;
        CHECK(s.triangles > 0 && s.triangles == meshTris);
        CHECK(s.clips.size() == 2);
        if (s.clips.size() != 2) return;
        CHECK(s.clips[0].name == "bend" && s.clips[1].name == "raise");
        // The skin table starts 4-aligned and each entry is 12 bytes, so the
        // data block starts 4-aligned too: no padding before it.
        size_t expect = 12 + 4 + pad(s.triangles * 3, 4);
        size_t clipSum = 0;
        for (const auto& c : s.clips) {
            CHECK(c.fps == fps);
            CHECK(c.frames > 0);
            // name length, name, terminator, loop, fps; pad to 2; frame count; matrices
            const size_t head = pad(1 + c.name.size() + 1 + 1 + 1, 2) + 2;
            const size_t want = head + size_t(c.frames) * bones * 24;
            CHECK(c.bytes == want);
            if (c.bytes != want) std::printf("  clip %s bytes %zu want %zu\n", c.name.c_str(), c.bytes, want);
            clipSum += c.bytes;
            expect += want;  // every clip ends 2-aligned, so the next starts unpadded
        }
        CHECK(clipSum < s.bytes);
        expect = pad(expect, 2) + bones * 6;  // bind joint positions
        for (const splash::Joint& j : mesh.skin->joints) expect += 1 + j.name.size() + 1;
        expect += s.object.size() + 1;
        CHECK(s.bytes == expect);
        if (s.bytes != expect) std::printf("  skin bytes %zu want %zu\n", s.bytes, expect);
    };

    const splash::ExportResult r15 = exportAt(15);
    checkLayout(r15, 15);
    const splash::ExportResult r30 = exportAt(30);
    checkLayout(r30, 30);
    if (r15.stats.skins.size() != 1 || r30.stats.skins.size() != 1) return;
    const auto& a = r15.stats.skins[0];
    const auto& b = r30.stats.skins[0];
    CHECK(b.bytes > a.bytes);
    CHECK(a.clips.size() == b.clips.size());
    for (size_t i = 0; i < a.clips.size() && i < b.clips.size(); i++) {
        CHECK(b.clips[i].frames > a.clips[i].frames);
        CHECK(b.clips[i].bytes > a.clips[i].bytes);
    }
}

// The Game view's TV preview (editor/tv_preview.hh): safe areas on whole
// pixels, the frame 4:3 or square, and the S-video and composite looks.
// The Scene view's skin preview runs psxsplash's crossfade (skinpose.cpp)
// over the frames bakeClip writes (#244).
static void testSkinCrossfade() {
    const double kPi = 3.14159265358979323846;
    splash::MeshSkin skin;
    skin.joints.push_back({"root", -1, {0.5f, 0, 0}, {}, {1, 1, 1}});
    skin.vertexJoints = {{0, 0, 0, 0}};
    skin.vertexWeights = {{1, 0, 0, 0}};
    // A: the rest pose. B: 160 degrees about Z and the joint 1 up, which the
    // Y flip makes -160 in the PS1's space. The engine's quaternions of the
    // two 4.12 matrices (w, x, y, z) are about (1, 0, 0, 0) and
    // (-0.17, 0, 0, 0.98): a negative dot, so only the shortest-path flip
    // keeps the fade on the 160 degree arc instead of the 200 degree one.
    splash::AnimClip a{"a", 1, true, {}}, b{"b", 1, true, {}};
    const float h = float(80 * kPi / 180);
    b.channels.push_back({"root",
                          splash::AnimProperty::Rotation,
                          splash::AnimInterp::Linear,
                          {0, 1},
                          {0, 0, std::sin(h), std::cos(h), 0, 0, std::sin(h), std::cos(h)}});
    b.channels.push_back(
        {"root", splash::AnimProperty::Position, splash::AnimInterp::Linear, {0, 1}, {0.5f, 1, 0, 0.5f, 1, 0}});
    std::vector<std::string> errs;
    bool clamped = false;
    std::vector<splash::BakedClip> clips{splash::bakeClip(skin, a, 15, {1, 1, 1}, 1, errs, clamped),
                                         splash::bakeClip(skin, b, 15, {1, 1, 1}, 1, errs, clamped)};
    const auto bind = splash::bindPositions(skin, {1, 1, 1}, 1, errs, clamped);
    CHECK(errs.empty() && !clamped && clips[0].frameCount == 15 && clips[1].frameCount == 15);
    CHECK(bind.size() == 1 && bind[0][0] == 2048 && bind[0][1] == 0 && bind[0][2] == 0);

    splash::SkinPlay p;
    p.clip = 1;
    p.prevClip = 0;
    p.fadeLength = 8;
    std::vector<splash::BoneMatrix> out;
    // k = 0 is clip A's pose, byte for byte; k = N is clip B's.
    p.fadePos = 0;
    CHECK(splash::skinPose(clips, bind, p, out) && out.size() == 1 && out[0] == clips[0].frames[0]);
    p.fadePos = 8u << 12;
    CHECK(splash::skinPose(clips, bind, p, out) && out[0] == clips[1].frames[0]);
    CHECK(splash::skinFadeWeight(3u << 12, 8) == 3 * 4096 / 8 && splash::skinFadeWeight(0, 0) == 4096);
    // The same through the editor's pose: Play(b) with an 8 frame fade from a.
    editor::ObjectPose::Skin pose;
    pose.clip = 1, pose.fromClip = 0, pose.fadeFrames = 8;
    CHECK(splash::skinPose(clips, bind, editor::skinPlay(pose, clips), out) && out[0] == clips[0].frames[0]);
    pose.frames = 8;
    CHECK(splash::skinPose(clips, bind, editor::skinPlay(pose, clips), out) && out[0] == clips[1].frames[0]);
    // 8 frames at 30 fps is 4 baked frames at 15.
    CHECK(editor::skinPlay(pose, clips).frame == 4 && editor::skinPlay(pose, clips).subFrame == 0);

    // Midway, k = 4 of 8, against the nlerp by hand: A's (1, 0, 0, 0) and
    // B's quaternion on A's side, (cos -80, 0, 0, sin -80), averaged and
    // normalised, as a matrix (-80 degrees about Z).
    p.fadePos = 4u << 12;
    CHECK(splash::skinPose(clips, bind, p, out));
    const splash::BoneMatrix& m = out[0];
    double qw = (1 + std::cos(-80 * kPi / 180)) / 2, qz = std::sin(-80 * kPi / 180) / 2;
    const double qn = std::sqrt(qw * qw + qz * qz);
    qw /= qn, qz /= qn;
    const double c = (1 - 2 * qz * qz) * 4096, sn = 2 * qw * qz * 4096;
    const double want[9] = {c, -sn, 0, sn, c, 0, 0, 0, 4096};
    bool near = true;
    for (size_t i = 0; i < 9; i++) near = near && std::fabs(double(m[i]) - want[i]) <= 3;
    CHECK(near);
    if (!near)
        std::fprintf(
            stderr,
            "skin fade midpoint r = %d %d %d / %d %d %d / %d %d %d, want %.0f %.0f 0 / %.0f %.0f 0 / 0 0 4096\n", m[0],
            m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], want[0], want[1], want[3], want[4]);
    // The joint moves on the straight line between its two posed positions
    // (2048, 0, 0) and (2048, -4096, 0): halfway it is at y -2048.
    int32_t posed[3];
    for (int i = 0; i < 3; i++)
        posed[i] =
            int32_t(std::lround((double(m[size_t(i * 3)]) * bind[0][0] + double(m[size_t(i * 3 + 1)]) * bind[0][1] +
                                 double(m[size_t(i * 3 + 2)]) * bind[0][2]) /
                                4096.0)) +
            m[size_t(9 + i)];
    CHECK(std::abs(posed[0] - 2048) <= 1 && std::abs(posed[1] + 2048) <= 1 && std::abs(posed[2]) <= 1);

    // At a rest-pose frame a skinned vertex is where the rest mesh has it,
    // within one 4.12 GTE unit, under a non-uniform scale and a jointed rest.
    splash::MeshSkin rest;
    const float hx = float(15 * kPi / 180);
    rest.joints.push_back({"hip", -1, {0.2f, 0.3f, -0.1f}, {std::sin(hx), 0, 0, std::cos(hx)}, {1, 1, 1}});
    rest.joints.push_back({"knee", 0, {0, -0.4f, 0.05f}, {0, std::sin(hx), 0, std::cos(hx)}, {1, 1, 1}});
    rest.vertexJoints = {{1, 0, 0, 0}};
    rest.vertexWeights = {{1, 0, 0, 0}};
    const splash::Vec3 scale{2, 1, 1.5f};
    const float gte = 4;
    errs.clear();
    std::vector<splash::BakedClip> still{
        splash::bakeClip(rest, splash::AnimClip{"still", 1, false, {}}, 15, scale, gte, errs, clamped)};
    const auto restBind = splash::bindPositions(rest, scale, gte, errs, clamped);
    CHECK(errs.empty() && splash::dominantJoints(rest) == std::vector<int>{1});
    splash::SkinPlay sp;
    CHECK(splash::skinPose(still, restBind, sp, out) && out.size() == 2);
    const splash::Vec3 v{0.31f, -0.2f, 0.47f};
    const splash::Vec3 got = splash::skinVertex(out[1], v, scale, gte);
    const double d[3] = {(got.x - v.x) * scale.x / gte * 4096, (got.y - v.y) * scale.y / gte * 4096,
                         (got.z - v.z) * scale.z / gte * 4096};
    CHECK(std::fabs(d[0]) <= 1 && std::fabs(d[1]) <= 1 && std::fabs(d[2]) <= 1);
}

TEST(SkinClips, testSkinInfo) { testSkinInfo(); }
TEST(SkinClips, testPlaceSkinnedModel) { testPlaceSkinnedModel(); }
TEST(SkinClips, testDefaultClipLoop) { testDefaultClipLoop(); }
TEST(SkinClips, testClipLoopImportAndEdit) { testClipLoopImportAndEdit(); }
TEST(SkinClips, testSkinClips32) { testSkinClips32(); }
TEST(SkinClips, testSkinClipSources) { testSkinClipSources(); }
TEST(SkinClips, testSkinCrossfade) { testSkinCrossfade(); }
