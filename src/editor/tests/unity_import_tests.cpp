#include "project_file.hh"
#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

void testUnityYaml() {
    using namespace splash::unity;
    const char* text =
        "%YAML 1.1\n"
        "%TAG !u! tag:unity3d.com,2011:\n"
        "--- !u!1 &100\n"
        "GameObject:\n"
        "  m_Component:\n"
        "  - component: {fileID: 101}\n"
        "  - component: {fileID: 102}\n"
        "  m_Name: 'It''s here'\n"
        "  m_IsActive: 1\n"
        "--- !u!4 &-7001 stripped\n"
        "Transform:\n"
        "  m_CorrespondingSourceObject: {fileID: 9002, guid: d1000000000000000000000000000001, type: 3}\n"
        "  m_PrefabInstance: {fileID: 700}\n"
        "--- !u!114 &102\n"
        "MonoBehaviour:\n"
        "  m_Mesh: {fileID: 10202, guid: 0000000000000000e000000000000000, type: 0}\n"
        "  nested: {a: {x: 1, y: [2, 3]}, b: \"q, }\"}\n"
        "  flatVertexColor:\n"
        "    serializedVersion: 2\n"
        "    rgba: 4278223103\n"
        "  FogColor: {r: 0.25, g: 0.5, b: 0.75, a: 1}\n"
        "  cells: 01000000ffffffff020000\n"
        "  text: \"Hello,\n"
        "    world\\n!\"\n"
        "  list:\n"
        "    - plain\n"
        "    - - inner\n"
        "  empty:\n"
        "  after: 7\n";
    const std::vector<YDoc> docs = parseYaml(text);
    CHECK(docs.size() == 3);
    if (docs.size() != 3) return;
    // Headers: class, fileID (negative too), stripped.
    CHECK(docs[0].classId == 1 && docs[0].fileId == 100 && !docs[0].stripped && docs[0].type == "GameObject");
    CHECK(docs[1].classId == 4 && docs[1].fileId == -7001 && docs[1].stripped && docs[1].type == "Transform");
    CHECK(docs[2].classId == 114 && docs[2].fileId == 102);
    // A block sequence at the key's indent, of mappings holding flow maps.
    const YNode& comps = docs[0].body["m_Component"];
    CHECK(comps.kind == YNode::Seq && comps.seq.size() == 2);
    CHECK(comps.seq.size() == 2 && refOf(comps.seq[1]["component"]).fileId == 102);
    CHECK(docs[0].body["m_Name"].str() == "It's here");
    CHECK(docs[0].body["m_IsActive"].flag(false));
    // Flow maps: references, nesting, a quoted value holding , and }.
    const Ref src = refOf(docs[1].body["m_CorrespondingSourceObject"]);
    CHECK(src.fileId == 9002 && src.guid == "d1000000000000000000000000000001" && src.type == 3);
    const Ref mesh = refOf(docs[2].body["m_Mesh"]);
    CHECK(mesh.fileId == 10202 && mesh.guid == kBuiltinGuid && mesh.type == 0);
    const YNode& nested = docs[2].body["nested"];
    CHECK(nested["a"]["x"].integer() == 1 && nested["a"]["y"].seq.size() == 2 &&
          nested["a"]["y"].seq[1].integer() == 3);
    CHECK(nested["b"].str() == "q, }");
    // Colours: packed rgba (r in the low byte) and {r, g, b, a}.
    const auto rgba = unpackRgba(4278223103u);
    CHECK(rgba[0] == 255 && rgba[1] == 128 && rgba[2] == 0 && rgba[3] == 255);
    const auto packed = colorOf(docs[2].body["flatVertexColor"]);
    CHECK(packed[0] == 1.f && std::fabs(packed[1] - 128 / 255.f) < 1e-6f && packed[2] == 0.f);
    const auto fog = colorOf(docs[2].body["FogColor"]);
    CHECK(fog[0] == 0.25f && fog[1] == 0.5f && fog[2] == 0.75f && fog[3] == 1.f);
    CHECK(colorOf(docs[2].body["nothing"], {0.5f, 0.5f, 0.6f, 1})[2] == 0.6f);
    // Hex int arrays: little-endian int32s, a partial group dropped.
    const std::vector<int32_t> cells = hexInts(docs[2].body["cells"].str());
    CHECK(cells.size() == 2 && cells[0] == 1 && cells[1] == -1);
    // A double-quoted scalar over two lines: folded, escapes read.
    CHECK(docs[2].body["text"].str() == "Hello, world\n!");
    const YNode& list = docs[2].body["list"];
    CHECK(list.seq.size() == 2 && list.seq[0].str() == "plain" && list.seq[1].kind == YNode::Seq &&
          list.seq[1].seq[0].str() == "inner");
    CHECK(docs[2].body["empty"].isNull() && docs[2].body["after"].integer() == 7);
    // A file without headers (a .meta) is one document.
    const std::vector<YDoc> meta = parseYaml("fileFormatVersion: 2\nguid: abc\n");
    CHECK(meta.size() == 1 && meta[0].body["guid"].str() == "abc");
    CHECK(parseFlow("[]").kind == YNode::Seq && parseFlow("{}").kind == YNode::Map);
}

void testUnityGuidIndex() {
    using namespace splash::unity;
    using unitytest::kMini;
    const GuidIndex idx = indexGuids(kMini);
    CHECK(idx.path("a1000000000000000000000000000001") == "Assets/Lua/cube.lua");
    CHECK(idx.path("d1000000000000000000000000000001") == "Assets/Prefabs/Lamp.prefab");
    CHECK(idx.path("ffffffffffffffffffffffffffffffff").empty());
    CHECK(std::filesystem::is_regular_file(idx.file("b1000000000000000000000000000001")));
    // Class: by m_EditorClassIdentifier, the known SplashEdit guids, then the project's .cs.
    YNode byId = parseFlow(
        "{m_EditorClassIdentifier: 'net.psxsplash.splashedit.Runtime::SplashEdit.RuntimeCode.PSXRoom', "
        "m_Script: {fileID: 11500000, guid: 5c000000000000000000000000000001, type: 3}}");
    CHECK(monoClass(byId, idx) == "PSXRoom");
    YNode byGuid = parseFlow(
        "{m_EditorClassIdentifier: , m_Script: {fileID: 11500000, guid: dc481397cd94e03409e462478df09d58, type: 3}}");
    CHECK(monoClass(byGuid, idx) == "PSXCanvas");
    YNode byFile = parseFlow("{m_Script: {fileID: 11500000, guid: 5c000000000000000000000000000001, type: 3}}");
    CHECK(monoClass(byFile, idx) == "Spinner");
    CHECK(knownScriptGuids().at("a192e0a30d827ba40be5c99d32a83a12") == "PSXObjectExporter");
    // Scenes: Build Settings' first, then by name; only exporter scenes by default.
    const std::vector<SceneEntry> all = listScenes(kMini, idx);
    CHECK(all.size() == 2 && all[0].name == "Mini" && all[0].inBuildSettings && all[0].hasExporter);
    CHECK(all.size() == 2 && all[1].name == "Empty" && !all[1].hasExporter);
    const std::vector<SceneEntry> def = defaultScenes(all);
    CHECK(def.size() == 1 && def[0].path == "Assets/Scenes/Mini.unity");
}

void testUnityHierarchy() {
    using namespace unitytest;
    splash::unity::ImportReport r;
    const splash::Scene s = mini(r, "unity-hier");
    // Roots in file order (the exporter's own object left out, the canvas's 3D
    // object where the canvas was), not by fileID.
    CHECK((names(s.objects) == std::vector<std::string>{"Parent", "Cube", "Quad", "RenamedLamp", "Marker",
                                                        "Main Camera", "Tri", "Tiles", "Beep", "Sprites"}));
    // Children in m_Children order, not file order.
    const splash::Object* parent = findObj(s.objects, "Parent");
    CHECK(parent && (names(parent->children) == std::vector<std::string>{"ChildB", "ChildA"}));
    if (parent && parent->children.size() == 2) {
        CHECK(!parent->children[1].active && parent->children[0].active);
        CHECK(parent->children[0].transform.position.y == 2);
    }
    // Scene settings from the PSXSceneExporter; FogDensity is missing, so 5.
    CHECK(s.settings.gteScaling == 150 && s.settings.sceneType == splash::SceneType::Interior);
    CHECK(s.settings.fog.enabled && s.settings.fog.color[2] == 0.75f && s.settings.fog.density == 5);
    CHECK(s.settings.networkId == "mini/main" && s.settings.script == "scripts/scene.lua");
    CHECK(s.settings.memCard.enabled && s.settings.memCard.region == "BE" &&
          s.settings.memCard.product == "SLES-01234");
    CHECK(s.settings.memCard.icons.size() == 1 && s.settings.memCard.icons[0] == "textures/checker.png");
    // The object exporter: start-active, mesh fields, collider, script.
    const splash::Object* cube = findObj(s.objects, "Cube");
    CHECK(cube && !cube->startActive && cube->active);
    CHECK(cube && cube->transform.rotation.y == 0.38268343f && cube->transform.rotation.w == 0.9238795f);
    CHECK(cube && cube->mesh && cube->mesh->mesh == "meshes/unity_cube.mesh" &&
          cube->mesh->bitDepth == splash::BitDepth::Bpp4);
    CHECK(cube && cube->mesh && cube->mesh->vertexColors == splash::VertexColorMode::Flat &&
          (cube->mesh->flatColor == std::array<uint8_t, 3>{255, 128, 0}) && !cube->mesh->smoothNormals &&
          cube->mesh->dynamicLighting == splash::DynamicLighting::Off);
    CHECK(cube && cube->collider && cube->collider->kind == splash::ColliderKind::Static);
    CHECK(cube && cube->script && cube->script->lua == "scripts/cube.lua");
    // A material's texture and colour.
    const splash::Object* quad = findObj(s.objects, "Quad");
    CHECK(quad && quad->mesh && quad->mesh->materials.size() == 1 &&
          quad->mesh->materials[0].texture == "textures/checker.png" && quad->mesh->materials[0].color[1] == 0.5f);
    CHECK(std::filesystem::is_regular_file(g_outDir / "unity-hier" / "textures" / "checker.png"));
    // A model file the MeshFilter names: imported, its node's mesh used.
    const splash::Object* tri = findObj(s.objects, "Tri");
    CHECK(tri && tri->mesh && tri->mesh->mesh.rfind("meshes/tri/", 0) == 0 && tri->mesh->materials.size() == 1);
    CHECK(tri && tri->mesh && std::filesystem::is_regular_file(g_outDir / "unity-hier" / tri->mesh->mesh));
}

void testUnityPrefab() {
    using namespace unitytest;
    splash::unity::ImportReport r;
    const splash::Scene s = mini(r, "unity-prefab");
    // Unpacked: the root renamed and moved by the instance's overrides, the
    // prefab's child, then the object the scene added under the root.
    const splash::Object* lamp = findObj(s.objects, "RenamedLamp");
    CHECK(lamp != nullptr);
    if (!lamp) return;
    CHECK(lamp->prefab.empty());
    CHECK(lamp->transform.position.x == 3 && lamp->transform.position.y == 1.5f && lamp->transform.position.z == 0);
    CHECK((names(lamp->children) == std::vector<std::string>{"Bulb", "Extra"}));
    CHECK(lamp->light && lamp->light->kind == splash::LightKind::Point && lamp->light->range == 6 &&
          lamp->light->runtime);
    const splash::Object* bulb = findObj(lamp->children, "Bulb");
    // A component field overridden on the instance (bitDepth 15 = 16 bpp).
    CHECK(bulb && bulb->mesh && bulb->mesh->bitDepth == splash::BitDepth::Bpp16);
    CHECK(bulb && bulb->transform.scale.x == 0.25f && bulb->transform.position.y == 0.5f);
    CHECK(bulb && bulb->mesh && bulb->mesh->mesh == "meshes/unity_sphere.mesh");
    // The prefab file itself is not touched by an instance's overrides: a second import of it is the same.
    splash::unity::ImportReport r2;
    const splash::Scene s2 = mini(r2, "unity-prefab2");
    const splash::Object* lamp2 = findObj(s2.objects, "RenamedLamp");
    CHECK(lamp2 && lamp2->children.size() == 2);
}

// Exporters added to models placed in a scene (#223): Unity 6 leaves the
// model's internalIDToNameTable empty, the scene names the model's objects
// by hashed IDs. Fixture: tests/fixtures/unity-models, saved by Unity 6000.3.
void testUnityModelIds() {
    using namespace splash::unity;
    using namespace unitytest;
    CHECK(xxh64("") == 0xEF46DB3751D8E999ull);
    CHECK(xxh64("abc") == 0x44BC2CF5AD770999ull);
    // IDs Unity wrote: the root and its Transform, a node and its renderer
    // (URP's SandBoxModel.fbx), nested, a lone top-level node's child, skinned.
    CHECK(modelObjectId("GameObject", "//RootNode/root") == 919132149155446097LL);
    CHECK(modelObjectId("Transform", "//RootNode/root/Transform") == -8679921383154817045LL);
    CHECK(modelObjectId("GameObject", "//RootNode/root/Circle2") == 3650834566929780429LL);
    CHECK(modelObjectId("MeshRenderer", "//RootNode/root/Circle2/MeshRenderer") == 5912129206897006233LL);
    CHECK(modelObjectId("GameObject", "//RootNode/root/Base/Arm") == -1537605290578348017LL);
    CHECK(modelObjectId("GameObject", "//RootNode/root/Tip") == -8469990867830010200LL);
    CHECK(modelObjectId("SkinnedMeshRenderer", "//RootNode/root/Body/SkinnedMeshRenderer") == 1630794972795428178LL);

    const fs::path proj = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "fixtures" / "unity-models";
    const fs::path dest = g_outDir / "unity-model-ids";
    fs::remove_all(dest);
    fs::create_directories(dest);
    ImportReport r;
    const splash::Scene s = convertScene(proj, indexGuids(proj), proj / "Assets" / "Scenes" / "models.unity", dest, r);
    std::function<const splash::Object*(const std::vector<splash::Object>&, const std::string&)> at =
        [&](const std::vector<splash::Object>& objs, const std::string& path) -> const splash::Object* {
        const size_t slash = path.find('/');
        const splash::Object* o = findObj(objs, path.substr(0, slash));
        return !o || slash == std::string::npos ? o : at(o->children, path.substr(slash + 1));
    };
    auto meshed = [&](const char* path) {
        const splash::Object* o = at(s.objects, path);
        return o && o->mesh && !o->mesh->mesh.empty();
    };
    const char* noExporter = "has a mesh but no PSXObjectExporter";
    // solo.fbx: its one top-level node is the root, its child under it.
    CHECK(meshed("solo") && meshed("solo/Tip"));
    CHECK(at(s.objects, "solo") && at(s.objects, "solo")->children.size() == 1);
    // multi.fbx: a nested node and a top-level one carry the added exporter.
    CHECK(meshed("multi/Base/Arm") && meshed("multi/Lamp"));
    CHECK(!meshed("multi/Base") && !meshed("multi/Base/Arm/Hand"));
    CHECK(hasItem(r, ReportItem::LeftOut, "multi/Base", noExporter) &&
          hasItem(r, ReportItem::LeftOut, "multi/Base/Arm/Hand", noExporter));
    // rig.fbx: the skinned child holds its PSXSkinnedObjectExporter, and
    // draws; neither it nor its model has a clip, so it gets no skin.
    CHECK(meshed("rig/Prop") && meshed("rig/Body"));
    CHECK(!hasItem(r, ReportItem::Later, "rig/Body", "PSXSkinnedObjectExporter"));
    CHECK(at(s.objects, "rig/Body") && !at(s.objects, "rig/Body")->skin);
    CHECK(hasItem(r, ReportItem::LeftOut, "rig/Body", "no animation clip, and its model has none"));
    for (const char* p : {"solo", "solo/Tip", "multi", "multi/Base/Arm", "multi/Lamp", "rig/Prop", "rig/Body"})
        CHECK(!hasItem(r, ReportItem::LeftOut, p, noExporter));
    // The instances' root overrides land on the root.
    CHECK(at(s.objects, "rig") && at(s.objects, "rig")->transform.position.x == 6);
    CHECK(at(s.objects, "multi") && at(s.objects, "multi")->transform.position.x == 3);
    if (g_failures)
        for (const auto& it : r.items)
            std::fprintf(stderr, "  item %d %s: %s\n", int(it.kind), it.object.c_str(), it.what.c_str());
}

// PSXSkinnedObjectExporters (#223): the mesh of the SkinnedMeshRenderer on or
// under the exporter, and a skin playing its AnimationClips. Fixture:
// unity-models' skinned.unity and dancer.fbx (takes Walk, Wave), saved by Unity 6000.
void testUnitySkinned() {
    using namespace splash::unity;
    using namespace unitytest;
    // Clip IDs Unity wrote: per take, counting clips cut from the same take.
    CHECK(modelObjectId("AnimationClip", "Walk") == 2667949614841947897LL);
    CHECK(modelObjectId("AnimationClip", "Wave") == -57793324751458776LL);
    CHECK(modelObjectId("AnimationClip", "Walk", 1) == 6027449108108357778LL);

    const fs::path proj = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "fixtures" / "unity-models";
    const fs::path dest = g_outDir / "unity-skinned";
    fs::remove_all(dest);
    fs::create_directories(dest);
    ImportReport r;
    const splash::Scene s = convertScene(proj, indexGuids(proj), proj / "Assets" / "Scenes" / "skinned.unity", dest, r);
    auto clips = [&](const splash::Object* o) {
        std::vector<std::string> out;
        if (o && o->skin)
            for (const std::string& c : o->skin->clips) {
                const splash::AnimClip a = splash::loadAnim(dest / c);
                out.push_back(a.name + (a.loop ? " loop" : ""));
            }
        return out;
    };
    for (const auto& it : r.items) CHECK(it.what.find("PSXSkinnedObjectExporter not imported") == std::string::npos);
    // dancer: the exporter on the instance root draws its child Body's mesh;
    // both clips resolve by fileID, with Unity's names and no loop (no clip settings).
    const splash::Object* dancer = findObj(s.objects, "dancer");
    CHECK(dancer && dancer->mesh && !dancer->mesh->mesh.empty() && dancer->skin);
    if (!dancer || !dancer->mesh || !dancer->skin) return;
    CHECK((clips(dancer) == std::vector<std::string>{"Wave", "Walk"}));
    CHECK(dancer->skin->fps == 24 && dancer->mesh->bitDepth == splash::BitDepth::Bpp4);
    CHECK(splash::loadMesh(dest / dancer->mesh->mesh).skin.has_value());
    // Its child's PSXObjectExporter is skipped, as Unity skips it, with no item.
    const splash::Object* body = findObj(dancer->children, "Body");
    CHECK(body && !body->mesh && !body->skin);
    for (const auto& it : r.items) CHECK(it.object != "dancer" && it.object != "dancer/Body");
    // clipped: the .meta's clip settings rename the clips and loop them; the
    // standalone .anim asset is named in the report.
    const splash::Object* clipped = findObj(s.objects, "clipped");
    CHECK((clips(clipped) == std::vector<std::string>{"WaveCut loop", "WalkCut loop"}));
    CHECK(clipped && clipped->skin && clipped->skin->fps == 15);
    CHECK(clipped && clipped->mesh && clipped->mesh->vertexColors == splash::VertexColorMode::Flat);
    CHECK(hasItem(r, ReportItem::LeftOut, "clipped", "Assets/Anims/loose.anim"));
    // idle: no clips listed, so the model's own play, and the report says so.
    const splash::Object* idle = findObj(s.objects, "idle");
    CHECK(idle && idle->mesh && idle->skin && idle->skin->clips.size() == 2);
    CHECK(hasItem(r, ReportItem::Changed, "idle", "lists no animation clip"));
    if (g_failures)
        for (const auto& it : r.items)
            std::fprintf(stderr, "  item %d %s: %s\n", int(it.kind), it.object.c_str(), it.what.c_str());
}

// Materials on placed models (#223): plane_2x2 (8) has a project material
// dragged onto it in the scene (an m_Materials.Array.data[0] modification on
// the model's MeshRenderer); plane_remap gets it from its model's .meta. Fixture: unity-models' materials.unity, saved
// by Unity 6000.3; both instances carry TEX_4BIT, smooth normals, Flat Color 100 grey.
void testUnityPlacedMaterial() {
    using namespace splash::unity;
    using namespace unitytest;
    const fs::path proj = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "fixtures" / "unity-models";
    const fs::path dest = g_outDir / "unity-placed-material";
    fs::remove_all(dest);
    fs::create_directories(dest);
    ImportReport r;
    const splash::Scene s =
        convertScene(proj, indexGuids(proj), proj / "Assets" / "Scenes" / "materials.unity", dest, r);
    auto textured = [&](const char* name) {
        const splash::Object* o = findObj(s.objects, name);
        return o && o->mesh && o->mesh->materials.size() == 1 &&
               o->mesh->materials[0].texture == "textures/wall_stone.png" &&
               fs::is_regular_file(dest / o->mesh->materials[0].texture);
    };
    CHECK(textured("plane_2x2 (8)"));
    // plane_remap: the model's material plane_mat is remapped to the same
    // project material in its .meta's externalObjects.
    CHECK(textured("plane_remap"));
    for (const char* name : {"plane_2x2 (8)", "plane_remap"}) {
        const splash::Object* o = findObj(s.objects, name);
        CHECK(o && o->mesh && o->mesh->bitDepth == splash::BitDepth::Bpp4 && o->mesh->smoothNormals &&
              o->mesh->vertexColors == splash::VertexColorMode::Flat &&
              (o->mesh->flatColor == std::array<uint8_t, 3>{100, 100, 100}));
    }
    if (g_failures)
        for (const auto& it : r.items)
            std::fprintf(stderr, "  item %d %s: %s\n", int(it.kind), it.object.c_str(), it.what.c_str());
}

// Convert Units (the .meta's useFileScale) and globalScale, as Unity 6000.3
// sizes them (#223): the file's unit goes into vertices and node positions,
// node scales stay. Fixture: unity-models' units.unity and Assets/Units, cm
// FBXs (unit_cm and unit_skin with node scale 1, unit_node100 Blender's
// default 100). World sizes are Unity's, from each mesh's vertices.
void testUnityUnitScale() {
    using namespace splash::unity;
    using namespace unitytest;
    const fs::path proj = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "fixtures" / "unity-models";
    const fs::path dest = g_outDir / "unity-unit-scale";
    fs::remove_all(dest);
    fs::create_directories(dest);
    ImportReport r;
    const splash::Scene s = convertScene(proj, indexGuids(proj), proj / "Assets" / "Scenes" / "units.unity", dest, r);
    // The world-space bounds size of an object's meshes, children included.
    struct M {
        float m[3][3];
        splash::Vec3 t;
    };
    std::function<void(const splash::Object&, const M&, splash::Vec3&, splash::Vec3&)> walk =
        [&](const splash::Object& o, const M& p, splash::Vec3& lo, splash::Vec3& hi) {
            M w;
            const splash::Transform& tr = o.transform;
            const splash::Vec3 ax[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
            const float sc[3] = {tr.scale.x, tr.scale.y, tr.scale.z};
            float l[3][3];
            for (int c = 0; c < 3; c++) {
                const splash::Vec3 col = splash::rotate(tr.rotation, ax[c]);
                l[0][c] = col.x * sc[c], l[1][c] = col.y * sc[c], l[2][c] = col.z * sc[c];
            }
            for (int i = 0; i < 3; i++)
                for (int c = 0; c < 3; c++) w.m[i][c] = p.m[i][0] * l[0][c] + p.m[i][1] * l[1][c] + p.m[i][2] * l[2][c];
            const float t[3] = {tr.position.x, tr.position.y, tr.position.z};
            float wt[3];
            for (int i = 0; i < 3; i++) wt[i] = p.m[i][0] * t[0] + p.m[i][1] * t[1] + p.m[i][2] * t[2] + p.t[i];
            w.t = {wt[0], wt[1], wt[2]};
            if (o.mesh && !o.mesh->mesh.empty())
                for (const splash::Vec3& v : splash::loadMesh(dest / o.mesh->mesh).positions) {
                    float q[3];
                    for (int i = 0; i < 3; i++) q[i] = w.m[i][0] * v.x + w.m[i][1] * v.y + w.m[i][2] * v.z + w.t[i];
                    lo = {std::min(lo.x, q[0]), std::min(lo.y, q[1]), std::min(lo.z, q[2])};
                    hi = {std::max(hi.x, q[0]), std::max(hi.y, q[1]), std::max(hi.z, q[2])};
                }
            for (const splash::Object& c : o.children) walk(c, w, lo, hi);
        };
    auto sized = [&](const char* name, float x, float y, float z) {
        const splash::Object* o = findObj(s.objects, name);
        if (!o) return false;
        splash::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        walk(*o, M{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, {}}, lo, hi);
        const float want[3] = {x, y, z}, got[3] = {hi.x - lo.x, hi.y - lo.y, hi.z - lo.z};
        bool ok = true;
        for (int i = 0; i < 3; i++) ok = ok && std::fabs(got[i] - want[i]) <= 1e-3f * want[i];
        if (!ok) std::fprintf(stderr, "  %s: %g %g %g, Unity %g %g %g\n", name, got[0], got[1], got[2], x, y, z);
        return ok;
    };
    // A cm file at node scale 1, its lone node merged into the root: 0.01
    // with Convert Units, the file's numbers without; globalScale on top.
    CHECK(sized("unit_cm_on1", 0.01f, 0.03f, 0.02f));
    CHECK(sized("unit_cm_off1", 1, 3, 2));
    CHECK(sized("unit_cm_on05", 0.005f, 0.015f, 0.01f));
    // Blender's default export: cm and a node scale of 100, which the root keeps.
    CHECK(sized("unit_node100_on1", 1, 3, 2));
    CHECK(sized("unit_node100_off1", 100, 300, 200));
    const splash::Object* n100 = findObj(s.objects, "unit_node100_on1");
    CHECK(n100 && std::fabs(n100->transform.scale.x - 100) < 1e-3f);
    // Skinned, two top-level nodes (Mixamo's layout): mesh and joints alike.
    CHECK(sized("unit_skin_on1", 0.01f, 0.04f, 0.01f));
    CHECK(sized("unit_skin_off1", 1, 4, 1));
    auto spineY = [&](const char* name) {
        const splash::Object* o = findObj(s.objects, name);
        o = o ? findObj(o->children, "Rig") : nullptr;
        o = o ? findObj(o->children, "Hips") : nullptr;
        o = o ? findObj(o->children, "Spine") : nullptr;
        return o ? o->transform.position.y : -1.0f;
    };
    CHECK(std::fabs(spineY("unit_skin_on1") - 0.02f) < 1e-5f);
    CHECK(std::fabs(spineY("unit_skin_off1") - 2) < 1e-4f);
    // A plain object whose MeshFilter uses a model's mesh: the mesh as Unity
    // imported it.
    CHECK(sized("meshfilter_on1", 0.01f, 0.02f, 0.03f));
    CHECK(sized("meshfilter_on05", 0.005f, 0.01f, 0.015f));
    if (g_failures)
        for (const auto& it : r.items)
            std::fprintf(stderr, "  item %d %s: %s\n", int(it.kind), it.object.c_str(), it.what.c_str());

    // Without a .meta (a model dropped into the editor) units convert, as
    // with Unity's default; a sidecar can turn that off, and keeps it.
    const fs::path proj2 = g_outDir / "fbx-units";
    fs::remove_all(proj2);
    fs::create_directories(proj2);
    auto extent = [&](const splash::ImportedModel& im) {
        splash::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (const splash::Vec3& v : splash::loadMesh(proj2 / im.mesh).positions)
            lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)},
            hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)};
        return splash::Vec3{hi.x - lo.x, hi.y - lo.y, hi.z - lo.z};
    };
    const fs::path cm = proj / "Assets" / "Units" / "unit_cm_on1.fbx";
    const splash::Vec3 conv = extent(splash::importModel(cm, proj2));
    CHECK(std::fabs(conv.x - 0.01f) < 1e-5f && std::fabs(conv.y - 0.03f) < 1e-5f && std::fabs(conv.z - 0.02f) < 1e-5f);
    splash::ImportSettings raw;
    raw.convertUnits = false;
    const splash::Vec3 kept = extent(splash::importModel(cm, proj2, raw, "raw.fbx"));
    CHECK(std::fabs(kept.x - 1) < 1e-4f && std::fabs(kept.y - 3) < 1e-4f && std::fabs(kept.z - 2) < 1e-4f);
    const fs::path side = proj2 / "side.fbx";
    splash::saveImportSettings(side, raw);
    CHECK(!splash::loadImportSettings(side).convertUnits);
    splash::saveImportSettings(side, {});
    CHECK(splash::loadImportSettings(side).convertUnits);
}

void testUnityPrimitives() {
    using namespace splash::unity;
    auto outward = [](const splash::Mesh& m) {
        // Every triangle faces the way its corners' normals do (Unity: clockwise from the front).
        for (size_t t = 0; t + 2 < m.submeshes[0].size(); t += 3) {
            const int a = m.submeshes[0][t], b = m.submeshes[0][t + 1], c = m.submeshes[0][t + 2];
            const splash::Vec3 n = splash::cross(m.positions[size_t(b)] - m.positions[size_t(a)],
                                                 m.positions[size_t(c)] - m.positions[size_t(a)]);
            const splash::Vec3 vn = m.normals[size_t(a)] + m.normals[size_t(b)] + m.normals[size_t(c)];
            if (splash::dot(n, vn) <= 0) return false;
        }
        return true;
    };
    const std::optional<Primitive> cube = builtinMesh(10202);
    CHECK(cube && cube->exact && cube->name == "cube");
    if (cube) {
        CHECK(cube->mesh.positions.size() == 24 && cube->mesh.normals.size() == 24 && cube->mesh.uv.size() == 24);
        CHECK(cube->mesh.submeshes.size() == 1 && cube->mesh.submeshes[0].size() == 36);
        const splash::Bounds b = cube->mesh.bounds();
        CHECK(b.min() == (splash::Vec3{-0.5f, -0.5f, -0.5f}) && b.max() == (splash::Vec3{0.5f, 0.5f, 0.5f}));
        CHECK(outward(cube->mesh));
    }
    const std::optional<Primitive> quad = builtinMesh(10210);
    CHECK(quad && quad->exact && quad->mesh.positions.size() == 4 && quad->mesh.submeshes[0].size() == 6 &&
          outward(quad->mesh));
    const std::optional<Primitive> plane = builtinMesh(10209);
    CHECK(plane && plane->exact && plane->mesh.positions.size() == 121 && plane->mesh.submeshes[0].size() == 600 &&
          outward(plane->mesh));
    if (plane) CHECK(plane->mesh.bounds().size() == (splash::Vec3{10, 0, 10}));
    // UVs as Unity 6000.3's own meshes have them (Mesh.uv dumped from the editor,
    // and every triangle's UVs equal in a SplashEdit 2.4.0 splashpack).
    auto uvAt = [](const splash::Mesh& m, splash::Vec3 p) -> std::optional<splash::Vec2> {
        for (size_t i = 0; i < m.positions.size(); i++)
            if (m.positions[i] == p) return m.uv[i];
        return std::nullopt;
    };
    auto uvIs = [&](const std::optional<Primitive>& prim, splash::Vec3 p, float u, float v) {
        const std::optional<splash::Vec2> got = prim ? uvAt(prim->mesh, p) : std::nullopt;
        return got && std::fabs(got->x - u) < 1e-6f && std::fabs(got->y - v) < 1e-6f;
    };
    CHECK(uvIs(plane, {5, 0, 5}, 0, 0) && uvIs(plane, {-5, 0, 5}, 1, 0) && uvIs(plane, {5, 0, -5}, 0, 1) &&
          uvIs(plane, {-5, 0, -5}, 1, 1));
    CHECK(uvIs(plane, {4, 0, 5}, 0.1f, 0));
    CHECK(uvIs(quad, {-0.5f, -0.5f, 0}, 0, 0) && uvIs(quad, {0.5f, -0.5f, 0}, 1, 0) &&
          uvIs(quad, {-0.5f, 0.5f, 0}, 0, 1) && uvIs(quad, {0.5f, 0.5f, 0}, 1, 1));
    for (long long id : {10207LL, 10206LL, 10208LL}) {
        const std::optional<Primitive> p = builtinMesh(id);
        CHECK(p && !p->exact && outward(p->mesh));
        if (!p) continue;
        const splash::Vec3 size = p->mesh.bounds().size();
        CHECK(std::fabs(size.x - 1) < 1e-3f && std::fabs(size.z - 1) < 1e-3f);
        CHECK(std::fabs(size.y - (id == 10207 ? 1.f : 2.f)) < 1e-3f);
    }
    CHECK(!builtinMesh(10200));
}

void testUnityReport() {
    using namespace unitytest;
    using K = splash::unity::ReportItem;
    splash::unity::ImportReport r;
    (void)mini(r, "unity-report");
    // The canvas converts; its 3D object and the renamed loading canvas are noted.
    for (const auto& it : r.items) CHECK(it.object != "HUD" && it.object != "HUD/Label");
    CHECK(hasItem(r, K::Changed, "HUD/Marker", "a 3D object under the canvas HUD"));
    CHECK(hasItem(r, K::Changed, "", "its canvas hud is named hud_loading here"));
    CHECK(hasItem(r, K::LeftOut, "Main Camera", "Camera, AudioListener"));
    CHECK(hasItem(r, K::LeftOut, "Cube", "script Spinner"));
    CHECK(hasItem(r, K::Changed, "RenamedLamp/Bulb", "sphere"));
    CHECK(r.skipped() == 2);
    CHECK(r.items.size() == 5);
    // The whole project: files, the summary, the report file.
    const fs::path dest = g_outDir / "unity-project";
    fs::remove_all(dest);
    const splash::unity::ImportReport p = splash::unity::importProject(kMini, dest);
    CHECK(p.ok());
    CHECK(p.scenes == std::vector<std::string>{"Mini.scene"});
    CHECK(p.summary() == "imported scenes=1 objects=14 meshes=4 scripts=2 textures=1 skipped=2");
    const std::string text = [&] {
        std::ifstream in(dest / "import-report.txt");
        return std::string(std::istreambuf_iterator<char>(in), {});
    }();
    CHECK(text.find("[left out] Mini / Main Camera: Camera, AudioListener (no PS1 equivalent)") != std::string::npos);
    CHECK(text.find(p.summary()) != std::string::npos);
    CHECK(editor::loadBuildList(dest).size() == 1);
    CHECK(splash::readProjectVram(dest).prohibited.size() == 1);
    const splash::Scene loaded = splash::loadScene(dest / "Mini.scene");
    CHECK(loaded.objects.size() == 10 && loaded.canvases.size() == 2 && loaded.tilemap && loaded.fonts.size() == 1);
    // A second import into the same folder is refused, the folder left as it was.
    const splash::unity::ImportReport again = splash::unity::importProject(kMini, dest);
    CHECK(!again.ok() && again.error.find("not empty") != std::string::npos);
    // A scene asked for by name that is not there; the default list when none is asked for.
    splash::unity::ImportOptions nope;
    nope.scenes = {"Nope"};
    const splash::unity::ImportReport none = splash::unity::importProject(kMini, g_outDir / "unity-none", nope);
    CHECK(!none.ok() && !fs::exists(g_outDir / "unity-none"));
    // Never into the Unity project.
    const splash::unity::ImportReport inside = splash::unity::importProject(kMini, kMini / "Assets" / "out");
    CHECK(!inside.ok() && !fs::exists(kMini / "Assets" / "out"));
}

void testUnityUi() {
    using namespace unitytest;
    using splash::unity::parseFlow;
    // PSXUILayout.Bake by hand. One anchor point, centre pivot, scale 0.5:
    // x = 8*0.5 - 0.5*(32*0.5) = -4, y = -(-6*0.5) - (1-0.5)*16 = -5.
    splash::UIElement e;
    splash::unity::bakeLayout(
        parseFlow("{m_AnchorMin: {x: 0.5, y: 0.5}, m_AnchorMax: {x: 0.5, y: 0.5}, m_AnchoredPosition: {x: 8, y: -6}, "
                  "m_SizeDelta: {x: 32, y: 32}, m_Pivot: {x: 0.5, y: 0.5}}"),
        0.5f, 0.5f, e);
    CHECK((e.rect == std::array<int, 4>{-4, -5, 16, 16}));
    // Stretched along X at the bottom (Unity y 0 = 1 from the top): insets,
    // offsetMin = (20, 20), offsetMax = (-20, 44) -> x 10, y -22, w -20, h 12.
    splash::unity::bakeLayout(
        parseFlow("{m_AnchorMin: {x: 0, y: 0}, m_AnchorMax: {x: 1, y: 0}, m_AnchoredPosition: {x: 0, y: 20}, "
                  "m_SizeDelta: {x: -40, y: 24}, m_Pivot: {x: 0.5, y: 0}}"),
        0.5f, 0.5f, e);
    CHECK((e.rect == std::array<int, 4>{10, -22, -20, 12}));
    CHECK((e.anchorMin == std::array<float, 2>{0, 1}) && (e.anchorMax == std::array<float, 2>{1, 1}));
    // Halves round to even (Mathf.RoundToInt), a size under half a pixel is 1.
    splash::unity::bakeLayout(
        parseFlow("{m_AnchorMin: {x: 0, y: 1}, m_AnchorMax: {x: 0, y: 1}, m_AnchoredPosition: {x: 2.5, y: -3.5}, "
                  "m_SizeDelta: {x: 0.4, y: 4}, m_Pivot: {x: 0, y: 1}}"),
        1, 1, e);
    CHECK((e.rect == std::array<int, 4>{2, 4, 1, 4}));
    // The fixture's canvas, sheet, font, tilemap, audio and loading screen.
    splash::unity::ImportReport r;
    const splash::Scene s = mini(r, "unity-ui");
    CHECK(s.canvases.size() == 2);
    if (s.canvases.size() != 2) return;
    const splash::UICanvas& hud = s.canvases[0];
    CHECK(hud.name == "hud" && !hud.visible && hud.sortOrder == 3 && hud.defaultFont == "MiniFont");
    CHECK(hud.elements.size() == 3);
    if (hud.elements.size() == 3) {
        CHECK(hud.elements[0].type == splash::UIElementType::Text && hud.elements[0].name == "label" &&
              hud.elements[0].text == "Hello, world");
        CHECK((hud.elements[0].rect == std::array<int, 4>{5, 10, 50, 15}) && hud.elements[0].font.empty());
        CHECK(hud.elements[1].type == splash::UIElementType::Box &&
              (hud.elements[1].rect == std::array<int, 4>{10, -22, -20, 12}));
        // The inactive sprite is still an element; cell 9 clamped into the 4-cell sheet.
        const splash::UIElement& icon = hud.elements[2];
        CHECK(icon.type == splash::UIElementType::Image && icon.sheet == "icons" && icon.cell == 3 && icon.visible);
        CHECK(icon.color[0] == 0.5f && (icon.rect == std::array<int, 4>{-4, -5, 16, 16}));
    }
    CHECK(s.canvases[1].name == "hud_loading" && s.settings.loadingCanvas == "hud_loading");
    CHECK(s.canvases[1].elements.size() == 1 && s.canvases[1].elements[0].type == splash::UIElementType::Progress &&
          s.canvases[1].elements[0].value == 40);
    // One sheet, though the sprite, the UI sprite and the tilemap all use it.
    CHECK(s.spriteSheets.size() == 1);
    if (s.spriteSheets.size() == 1) {
        const splash::SpriteSheet& sh = s.spriteSheets[0];
        CHECK(sh.name == "icons" && sh.texture == "textures/checker.png" && sh.bitDepth == splash::BitDepth::Bpp8 &&
              sh.cellW == 8);
        CHECK(sh.anims.size() == 1 && sh.anims[0].name == "blink" && sh.anims[0].firstFrame == 1 && !sh.anims[0].loop);
    }
    CHECK(s.fonts.size() == 1 && s.fonts[0].bitmap == "fonts/minifont.png" && s.fonts[0].advances.size() == 96);
    if (s.fonts.size() == 1 && s.fonts[0].advances.size() == 96)
        CHECK(s.fonts[0].advances[0] == 3 && s.fonts[0].advances[95] == 3);
    CHECK(s.tilemap && s.tilemap->tileset == "icons" && s.tilemap->width == 3 && s.tilemap->height == 2);
    if (s.tilemap) {
        CHECK((s.tilemap->cells == std::vector<int>{0, 1, -1, 1, 1, 0}));
        CHECK(s.tilemap->brushes.size() == 2 && s.tilemap->brushes[1].kind == 1 && s.tilemap->brushes[1].id == 7 &&
              !s.tilemap->brushes[1].walkable);
    }
    const splash::Object* beep = findObj(s.objects, "Beep");
    CHECK(beep && beep->audio && beep->audio->clip == "audio/beep.wav" && beep->audio->clipName == "beep" &&
          beep->audio->loop && beep->audio->sampleRate == 11025 && beep->audio->defaultVolume == 90 &&
          beep->audio->trimLeadingSilence);
    // CD tracks: numbered from 2 without a gap; the list lands in the project file.
    const fs::path wav = kMini / "Assets" / "Audio" / "beep.wav";
    splash::unity::ImportOptions gap;
    gap.cdTracks = {{3, wav.string()}};
    const splash::unity::ImportReport bad = splash::unity::importProject(kMini, g_outDir / "unity-cd-bad", gap);
    CHECK(!bad.ok() && bad.error.find("not track 2") != std::string::npos && !fs::exists(g_outDir / "unity-cd-bad"));
    splash::unity::ImportOptions two;
    two.cdTracks = {{2, wav.string()}};
    fs::remove_all(g_outDir / "unity-cd");
    const splash::unity::ImportReport ok = splash::unity::importProject(kMini, g_outDir / "unity-cd", two);
    CHECK(ok.ok());
    CHECK((splash::readProjectDisc(g_outDir / "unity-cd").tracks == std::vector<std::string>{"audio/beep.wav"}));
}

TEST(UnityImport, testUnityYaml) { testUnityYaml(); }
TEST(UnityImport, testUnityGuidIndex) { testUnityGuidIndex(); }
TEST(UnityImport, testUnityHierarchy) { testUnityHierarchy(); }
TEST(UnityImport, testUnityPrefab) { testUnityPrefab(); }
TEST(UnityImport, testUnityModelIds) { testUnityModelIds(); }
TEST(UnityImport, testUnitySkinned) { testUnitySkinned(); }
TEST(UnityImport, testUnityPlacedMaterial) { testUnityPlacedMaterial(); }
TEST(UnityImport, testUnityUnitScale) { testUnityUnitScale(); }
TEST(UnityImport, testUnityPrimitives) { testUnityPrimitives(); }
TEST(UnityImport, testUnityReport) { testUnityReport(); }
TEST(UnityImport, testUnityUi) { testUnityUi(); }
