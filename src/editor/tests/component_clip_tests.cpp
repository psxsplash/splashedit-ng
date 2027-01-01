#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;
using editor::ComponentKind;

// An object that has `k`, and what `k` needs, with its name and values its own.
static splash::Object with(ComponentKind k) {
    splash::Object o;
    o.name = "From";
    if (k == ComponentKind::Collider || k == ComponentKind::Skin) o.mesh.emplace().mesh = "meshes/from.mesh";
    CHECK(editor::addComponent(o, k));
    if (o.mesh && o.mesh->mesh.empty() && k == ComponentKind::Mesh) o.mesh->mesh = "meshes/from.mesh";
    if (k == ComponentKind::Script) o.script->lua = "scripts/a.lua";
    if (k == ComponentKind::Light) o.light->range = 7;
    if (k == ComponentKind::Audio) o.audio->clip = "audio/a.wav";
    if (k == ComponentKind::Skin) o.skin->clips = {"models/a.anim"};
    return o;
}

static splash::Object only(const splash::Object& o, ComponentKind k) {
    const std::optional<editor::ComponentClip> c = editor::readComponentText(editor::copyComponentText(o, k));
    CHECK(c && c->kind == k);
    return c ? c->from : splash::Object{};
}

// Every component: what is pasted is what was copied, and the object keeps the rest.
static void testComponentCopyPaste() {
    for (const editor::ComponentInfo& info : editor::components()) {
        const ComponentKind k = info.kind;
        const splash::Object from = with(k);
        const std::string text = editor::copyComponentText(from, k);
        const std::optional<editor::ComponentClip> clip = editor::readComponentText(text);
        CHECK(clip && clip->kind == k);
        if (!clip) continue;

        splash::Object to;
        to.name = "To";
        to.transform.position = {1, 2, 3};
        if (k == ComponentKind::Collider || k == ComponentKind::Skin) {
            CHECK(editor::cannotPaste(to, *clip) == "Needs a Mesh" && !editor::pasteComponent(to, *clip));
            CHECK(!editor::hasComponent(to, k));
            to.mesh.emplace().mesh = "meshes/to.mesh";
        }
        CHECK(editor::cannotPaste(to, *clip).empty() && editor::pasteComponent(to, *clip));
        splash::Object wantOnly = only(from, k), gotOnly = only(to, k);
        wantOnly.name = gotOnly.name = "";
        CHECK(splash::writeObjectsText({wantOnly}) == splash::writeObjectsText({gotOnly}));
        CHECK(to.name == "To" && to.transform.position.y == 2);
        if (k == ComponentKind::Collider || k == ComponentKind::Skin) CHECK(to.mesh->mesh == "meshes/to.mesh");
        // Once more replaces it.
        CHECK(editor::cannotAdd(to, k) == "Already added" && editor::cannotPaste(to, *clip).empty() &&
              editor::pasteComponent(to, *clip));
    }
}

static void testComponentTextOthers() {
    const splash::Object light = with(ComponentKind::Light);
    CHECK(editor::copyComponentText(light, ComponentKind::Mesh).empty());
    for (const char* t : {"", "hello", "[]", "{\"splashedit-component\":2}", "{\"splashedit-component\":1}",
                          "{\"splashedit-component\":1,\"component\":\"Light\",\"object\":\"{}\"}"})
        CHECK(!editor::readComponentText(t));
    // Neither clipboard text reads as the other.
    CHECK(!editor::readComponentText(splash::writeObjectsText({light})));
    CHECK(!splash::readObjectsText(editor::copyComponentText(light, ComponentKind::Light)));
}

static void testComponentPasteRules() {
    auto clip = [](const splash::Object& o, ComponentKind k) {
        return *editor::readComponentText(editor::copyComponentText(o, k));
    };
    splash::Object model = with(ComponentKind::Mesh), ground = with(ComponentKind::Terrain);
    CHECK(editor::cannotPaste(ground, clip(model, ComponentKind::Mesh)) == "Is a terrain");
    CHECK(editor::cannotPaste(model, clip(ground, ComponentKind::Terrain)) == "Has a model mesh");
    splash::Object skinned = with(ComponentKind::Skin);
    CHECK(editor::cannotPaste(skinned, clip(with(ComponentKind::Decal), ComponentKind::Decal)) ==
          "Not on a skinned mesh");
    splash::Object instance;
    instance.prefab = "prefabs/a.prefab";
    CHECK(editor::cannotPaste(instance, clip(model, ComponentKind::Mesh)) == "Part of a prefab");

    // The bake shows what the camera saw from where it stood.
    splash::Object cam = with(ComponentKind::FixedCamera);
    cam.fixedCamera->bake = "bakes/cam.bgbake";
    cam.fixedCamera->h = 200;
    splash::Object other;
    CHECK(editor::pasteComponent(other, clip(cam, ComponentKind::FixedCamera)));
    CHECK(other.fixedCamera->h == 200 && other.fixedCamera->bake.empty());
}

static void testDocumentPasteComponent() {
    splash::Scene s;
    for (const char* n : {"A", "B", "C"}) s.objects.emplace_back().name = n;
    s.objects[0].mesh.emplace().mesh = "meshes/a.mesh";
    s.objects[1].mesh.emplace().mesh = "meshes/b.mesh";
    s.objects[1].collider.emplace().kind = splash::ColliderKind::Dynamic;
    editor::Document doc;
    doc.reset(s);
    splash::Object from = with(ComponentKind::Collider);
    const editor::ComponentClip clip =
        *editor::readComponentText(editor::copyComponentText(from, ComponentKind::Collider));
    const editor::Document::ComponentPaste p = doc.componentPaste({{0}, {1}, {2}}, clip);
    CHECK(p.takes == (std::vector<editor::ObjectPath>{{0}, {1}}) && p.replaces == 1 && p.leftOut == 1 &&
          p.why == "Needs a Mesh");
    CHECK(doc.pasteComponent({{0}, {1}, {2}}, clip) == 2);
    CHECK(doc.object({0})->collider && doc.object({1})->collider->kind == splash::ColliderKind::Static &&
          !doc.object({2})->collider);
    // One undo step.
    CHECK(doc.undo());
    CHECK(!doc.object({0})->collider && doc.object({1})->collider->kind == splash::ColliderKind::Dynamic);
    CHECK(!doc.canUndo());
}

// Each pasted terrain gets a file of its own, holding the one copied from.
static void testPasteTerrain() {
    const fs::path proj = g_outDir / "terrain-component";
    fs::remove_all(proj);
    fs::create_directories(proj);
    splash::Scene s;
    s.objects.push_back(with(ComponentKind::Terrain));
    s.objects[0].terrain->heights[0] = 3;
    s.objects[0].mesh->materials.resize(2);
    for (const char* n : {"B", "C"}) s.objects.emplace_back().name = n;
    editor::Document doc;
    doc.reset(s, proj, "game");
    CHECK(doc.save() == std::nullopt);
    const std::string data = doc.object({0})->terrain->data;
    const editor::ComponentClip clip =
        *editor::readComponentText(editor::copyComponentText(*doc.object({0}), ComponentKind::Terrain));
    CHECK(doc.pasteComponent({{1}, {2}}, clip) == 2);
    const splash::Object &b = *doc.object({1}), &c = *doc.object({2});
    CHECK(b.terrain && c.terrain && b.terrain->data != data && c.terrain->data != data &&
          b.terrain->data != c.terrain->data);
    for (const splash::Object* o : {&b, &c}) {
        CHECK(splash::terrainLoaded(*o->terrain) && o->terrain->heights[0] == 3);
        CHECK(fs::exists(proj / o->terrain->data));
        CHECK(o->mesh && o->mesh->materials.size() == 2 && o->collider);
    }
}

TEST(ComponentClip, testComponentCopyPaste) { testComponentCopyPaste(); }
TEST(ComponentClip, testComponentTextOthers) { testComponentTextOthers(); }
TEST(ComponentClip, testComponentPasteRules) { testComponentPasteRules(); }
TEST(ComponentClip, testDocumentPasteComponent) { testDocumentPasteComponent(); }
TEST(ComponentClip, testPasteTerrain) { testPasteTerrain(); }
