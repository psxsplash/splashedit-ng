#include "editor/tree_filter.hh"
#include "test_helpers.hh"

using namespace edtest;

namespace {

uint32_t typeBit(const std::string& label) {
    const std::vector<editor::FilterType>& t = editor::filterTypes();
    for (size_t i = 0; i < t.size(); ++i)
        if (t[i].label == label) return 1u << i;
    return 0;
}

uint32_t stateBit(editor::LoadState s) { return 1u << static_cast<unsigned>(s); }

}  // namespace

// Every component type is listed once, a light as baked and runtime, and each has a bit.
TEST(TreeFilter, types) {
    CHECK(editor::filterTypes().size() == editor::components().size() + 1);
    CHECK(editor::filterTypes().size() <= 32);
    splash::Object lamp = named("Lamp");
    editor::addComponent(lamp, editor::ComponentKind::Light);
    editor::TreeFilter baked, runtime;
    baked.types = typeBit("Baked light");
    runtime.types = typeBit("Runtime light");
    CHECK(baked.types && runtime.types);
    CHECK(baked.matches(lamp, false) && !runtime.matches(lamp, false));
    lamp.light->runtime = true;
    CHECK(!baked.matches(lamp, false) && runtime.matches(lamp, false));
    // Two types: either passes.
    editor::TreeFilter both;
    both.types = baked.types | runtime.types;
    CHECK(both.matches(lamp, false) && !both.matches(named("Empty"), false));
}

// An object under a switched-off one is left out with it, whatever its own flags.
TEST(TreeFilter, states) {
    splash::Object o = named("Door");
    CHECK(editor::loadState(o, false) == editor::LoadState::StartsActive);
    CHECK(editor::loadState(o, true) == editor::LoadState::LeftOut);
    o.startActive = false;
    CHECK(editor::loadState(o, false) == editor::LoadState::StartsInactive);
    o.active = false;
    CHECK(editor::loadState(o, false) == editor::LoadState::LeftOut);
    splash::Object pool = named("Bullet");
    pool.spawnPool = 4;  // a pool's copies wait for Scene.Spawn
    CHECK(editor::loadState(pool, false) == editor::LoadState::StartsInactive);
}

// Text, type and state all have to pass; a parent is kept for what is under it.
TEST(TreeFilter, combined) {
    splash::Object group = named("Lamps"), lamp = named("Street Lamp"), pole = named("Lamp pole");
    editor::addComponent(lamp, editor::ComponentKind::Light);
    group.active = false;
    group.children = {lamp, pole};
    editor::TreeFilter f;
    CHECK(f.empty() && f.matches(group, false));
    f.text = "lAMP";
    CHECK(!f.empty() && !f.narrowed() && f.matches(pole, true));
    f.types = typeBit("Baked light");
    CHECK(f.narrowed() && f.matches(lamp, true) && !f.matches(pole, true));
    CHECK(!f.matches(group, false) && f.matchesTree(group, false));
    f.states = stateBit(editor::LoadState::StartsActive);
    CHECK(!f.matchesTree(group, false));  // the group is off, so the lamp is left out
    f.states = stateBit(editor::LoadState::LeftOut);
    CHECK(f.matchesTree(group, false));
    f.text = "door";
    CHECK(!f.matchesTree(group, false));

    const editor::FilterCounts n = editor::filterCounts({group, named("Door")});
    CHECK(n.states[0] == 1 && n.states[1] == 0 && n.states[2] == 3);
    int total = 0;
    for (int c : n.types) total += c;
    CHECK(total == 1);
}
