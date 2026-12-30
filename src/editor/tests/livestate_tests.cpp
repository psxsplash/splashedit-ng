#include "background.hh"
#include "editor/livestate.hh"
#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

static splash::Object named(const char* name, bool mesh) {
    splash::Object o;
    o.name = name;
    if (mesh) o.mesh = splash::MeshComponent();
    return o;
}

// Which object the game is asked for: by name, and by place among the objects
// of that name the export keeps.
static void testLiveWant() {
    splash::Scene s;
    s.objects = {named("Crate", true), named("Crate", false), named("Crate", true), named("Off", true),
                 named("Start", false)};
    s.objects[3].active = false;
    s.objects[0].children = {named("Crate", true)};
    s.objects[4].player = splash::PlayerComponent();
    CHECK(editor::liveWantFor(s, &s.objects[0])->line() == "object 0 Crate");
    CHECK(editor::liveWantFor(s, &s.objects[0].children[0])->line() == "object 1 Crate");
    CHECK(!editor::liveWantFor(s, &s.objects[1]));  // nothing on it: not in the game
    CHECK(editor::liveWantFor(s, &s.objects[2])->line() == "object 2 Crate");
    CHECK(!editor::liveWantFor(s, &s.objects[3]));
    CHECK(editor::liveWantFor(s, &s.objects[4])->line() == "player");
    CHECK(!editor::liveWantFor(s, nullptr));
    // The pack cuts names at 24 characters.
    s.objects = {named("A crate with a long name, one", true), named("A crate with a long name, two", true)};
    CHECK(editor::liveWantFor(s, &s.objects[1])->line() == "object 1 A crate with a long name");
}

static void testLiveState() {
    editor::LiveState l;
    CHECK(editor::parseLiveState(
        "for object 0 Big Crate\nstate 2 1 17\nobject 4096 -2048 0 4096 0 0 0 4096 0 0 0 4096 65545\nplayer 1 2 -3\n",
        &l));
    CHECK(l.wanted == "object 0 Big Crate" && l.error.empty() && l.loads == 2 && l.scene == 1 && l.objects == 17);
    CHECK(l.object && l.object->active() && l.object->flags == 65545 && l.object->position[1] == -2048 &&
          l.object->rotation[8] == 4096);
    CHECK(l.player && (*l.player)[2] == -3);
    CHECK(editor::parseLiveState("for player\nstate 1 0 17\nplayer 1 2 3\n", &l) && !l.object && l.wanted == "player");
    CHECK(editor::parseLiveState("error no block\n", &l) && l.error == "no block");
    CHECK(!editor::parseLiveState("", &l) && !editor::parseLiveState("for player\nstate 1", &l));
    CHECK(!editor::parseLiveState("state 1 0 17\nobject 1 2 3\n", &l));

    // The engine's numbers and back: metres, Y up.
    const splash::Vec3 at = editor::livePosition({4096, -2048, 41}, 100);
    CHECK(nearV(at, {100, 50, 1.001f}, 1e-3f));
    CHECK((editor::livePositionRaw(at, 100) == std::array<int32_t, 3>{4096, -2048, 41}));
    // A rotation comes back out of the matrix the export writes, all four ways of reading it.
    for (const splash::Quat q : {splash::Quat{0, 0, 0, 1}, splash::Quat{0.1f, 0.7f, -0.2f, 0.678233f},
                                 splash::Quat{0.99f, 0.1f, 0.05f, 0.0866f}, splash::Quat{0.05f, 0.99f, 0.1f, 0.0866f},
                                 splash::Quat{0.1f, 0.05f, 0.99f, 0.0866f}}) {
        const splash::Quat r = editor::liveRotation(splash::psxRotation(q));
        const float dot = std::fabs(q.x * r.x + q.y * r.y + q.z * r.z + q.w * r.w);
        CHECK(dot > 0.9995f);
    }
}

static void testLiveFiles() {
    const fs::path dir = g_outDir / "live";
    fs::create_directories(dir);
    editor::LiveState l;
    CHECK(!editor::readLiveState(dir, &l));
    const editor::LiveWant want{"Big Crate", 1};
    CHECK(editor::writeLiveWant(dir, want) && fileBytes(dir / "live.want") == "object 1 Big Crate\n");
    editor::LiveChange c{{std::nullopt, -2, 3}, 1, 0};
    CHECK(editor::sendLiveChange(dir, want, &c) && c.empty() &&
          fileBytes(dir / "live.set") == "1 - -2 3 1 0 Big Crate\n");
    // Not over one the game has not taken; nothing for the player, or for no change.
    c.position[0] = 5;
    CHECK(!editor::sendLiveChange(dir, want, &c) && !c.empty());
    fs::remove(dir / "live.set");
    CHECK(!editor::sendLiveChange(dir, editor::LiveWant{}, &c) && editor::sendLiveChange(dir, want, &c));
    CHECK(fileBytes(dir / "live.set") == "1 5 - - 0 0 Big Crate\n" && !editor::sendLiveChange(dir, want, &c));
    CHECK(editor::writeLiveWant(dir, std::nullopt) && !fs::exists(dir / "live.want"));
    editor::removeLiveFiles(dir);
    CHECK(!fs::exists(dir / "live.set") && fs::is_empty(dir));
}

TEST(LiveState, testLiveWant) { testLiveWant(); }
TEST(LiveState, testLiveState) { testLiveState(); }
TEST(LiveState, testLiveFiles) { testLiveFiles(); }
