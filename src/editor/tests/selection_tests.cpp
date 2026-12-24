#include "test_helpers.hh"

using namespace edtest;

void testEditMany() {
    editor::Document d;
    d.reset(sample());
    CHECK(d.editMany({{0}, {1, 0}, {9}}, [](splash::Object& o) { o.transform.position.y = 5; }) == 2);
    CHECK(d.object({0})->transform.position.y == 5 && d.object({1, 0})->transform.position.y == 5);
    CHECK(d.object({1})->transform.position.y == 0 && d.object({1})->children.size() == 1);
    CHECK(d.undo());
    CHECK(d.object({0})->transform.position.y == 0 && d.object({1, 0})->transform.position.y == 0);
    CHECK(!d.undo());
    CHECK(d.redo() && d.object({1, 0})->transform.position.y == 5);
    CHECK(d.editMany({}, [](splash::Object&) {}) == 0);
    // A keyed editMany (an inspector scrub over several objects) merges into one step.
    const size_t hist = d.historySize();
    for (float y : {1.f, 2.f, 3.f}) d.editMany({{0}, {2}}, [y](splash::Object& o) { o.transform.position.y = y; }, "scrub");
    d.endMerge();
    CHECK(d.historySize() == hist + 1);
    CHECK(d.object({0})->transform.position.y == 3 && d.object({2})->transform.position.y == 3);
    CHECK(d.undo() && d.object({0})->transform.position.y == 5 && d.object({2})->transform.position.y == 0);
    CHECK(d.redo());
    // Other paths under the same key start a new step.
    d.editMany({{0}, {2}}, [](splash::Object& o) { o.transform.position.y = 7; }, "scrub");
    d.editMany({{0}}, [](splash::Object& o) { o.transform.position.y = 8; }, "scrub");
    d.endMerge();
    CHECK(d.undo() && d.object({0})->transform.position.y == 7);
    // editEach: each object told which it is.
    CHECK(d.editEach({{0}, {2}}, [](const editor::ObjectPath& p, splash::Object& o) { o.transform.position.z = float(p[0]); }) == 2);
    CHECK(d.object({0})->transform.position.z == 0 && d.object({2})->transform.position.z == 2);
}

// The multi-object selection (#263): a primary plus the rest.
void testMultiSelection() {
    editor::Document d;
    d.reset(sample());
    d.select(editor::ObjectPath{0});
    CHECK(d.selectionCount() == 1 && d.moreSelected().empty());
    d.toggleSelected({2});  // Ctrl+click C: C primary, A kept
    CHECK(d.selection() == editor::ObjectPath({2}) && d.selectionCount() == 2 && d.isSelected({0}) && d.isSelected({2}));
    CHECK(!d.isSelected({1}));
    CHECK(d.selectedPaths() == std::vector<editor::ObjectPath>({{0}, {2}}));
    d.toggleSelected({1, 0});
    CHECK(d.selection() == editor::ObjectPath({1, 0}) && d.selectionCount() == 3);
    d.toggleSelected({1, 0});  // the primary leaves: the one before takes over
    CHECK(d.selection() == editor::ObjectPath({2}) && d.selectionCount() == 2);
    d.toggleSelected({0});  // one of the rest leaves
    CHECK(d.selection() == editor::ObjectPath({2}) && d.selectionCount() == 1);
    d.toggleSelected({2});
    CHECK(!d.selection() && d.selectionCount() == 0);
    d.toggleSelected({9});  // no such object
    CHECK(!d.selection());
    // A plain select drops the rest.
    d.selectMany(editor::ObjectPath{2}, {{0}, {0}, {2}, {7}, {1, 0}});
    CHECK(d.selectionCount() == 3 && d.moreSelected() == std::vector<editor::ObjectPath>({{0}, {1, 0}}));
    d.select(editor::ObjectPath{1});
    CHECK(d.selectionCount() == 1);
    // Inserts and removes keep every selected path on its object.
    d.selectMany(editor::ObjectPath{2}, {{0}, {1, 0}});
    CHECK(d.insertObject({0}, named("New", 9)));  // selects the new object alone, as before
    CHECK(d.selectionCount() == 1 && d.selection() == editor::ObjectPath({0}));
    d.selectMany(editor::ObjectPath{3}, {{1}, {2, 0}});  // C, A, B1
    CHECK(d.removeObject({0}));
    CHECK(d.selection() == editor::ObjectPath({2}) && d.moreSelected() == std::vector<editor::ObjectPath>({{0}, {1, 0}}));
    CHECK(d.object(*d.selection())->name == "C");
    // The primary removed: the one selected before it takes over.
    CHECK(d.removeObject({2}));
    CHECK(d.selection() == editor::ObjectPath({1, 0}) && d.selectionCount() == 2);
    // A parent removed takes its selected child with it.
    CHECK(d.removeObject({1}));
    CHECK(d.selection() == editor::ObjectPath({0}) && d.selectionCount() == 1);
    d.reset(sample());
    CHECK(d.selectionCount() == 0);
}

// Dragging a multi-selection in the Scene tree (#263): every selected
// top-level object moves, in tree order, as one undo step; all or none.
void testMoveObjects() {
    using P = editor::ObjectPath;
    using Ps = std::vector<editor::ObjectPath>;
    auto roots = [](const editor::Document& d) {
        std::string out;
        for (const splash::Object& o : d.scene().objects) {
            out += o.name;
            if (!o.children.empty()) {
                out += "(";
                for (const splash::Object& c : o.children) out += c.name;
                out += ")";
            }
            out += " ";
        }
        return out;
    };
    auto fresh = [] {
        splash::Scene s = sample();  // A, B (B1), C
        s.objects.push_back(named("D", 5));
        s.objects.push_back(named("E", 6));
        return s;
    };
    editor::Document d;
    d.reset(fresh());
    const std::string start = roots(d);
    CHECK(start == "A B(B1) C D E ");

    // Down within the root: A and C to after D (index 4 counts them in place).
    d.selectMany(P{2}, {{0}});  // A, C primary
    size_t steps = d.historySize();
    auto to = d.moveObjects(d.selectedPaths(), {}, 4);
    CHECK(to && *to == Ps({{2}, {3}}));
    CHECK(roots(d) == "B(B1) D A C E ");
    CHECK(d.historySize() == steps + 1);
    CHECK(d.selection() == P({3}) && d.moreSelected() == Ps({{2}}));  // C still primary
    CHECK(d.undo());
    CHECK(roots(d) == start);
    CHECK(d.selection() == P({2}) && d.moreSelected() == Ps({{0}}));
    CHECK(d.redo() && roots(d) == "B(B1) D A C E " && d.selection() == P({3}));
    CHECK(d.undo());

    // Up: D and E to the front, between them dropped on one of the set's own gaps.
    d.selectMany(P{3}, {{4}});
    to = d.moveObjects(d.selectedPaths(), {}, 0);
    CHECK(to && *to == Ps({{0}, {1}}));
    CHECK(roots(d) == "D E A B(B1) C ");
    CHECK(d.selection() == P({0}) && d.moreSelected() == Ps({{1}}));
    CHECK(d.undo() && roots(d) == start);
    // An index inside the set (between A and C, the dragged ones) closes the gap.
    d.selectMany(P{2}, {{0}});
    to = d.moveObjects(d.selectedPaths(), {}, 2);
    CHECK(to && *to == Ps({{1}, {2}}));
    CHECK(roots(d) == "B(B1) A C D E ");
    CHECK(d.undo() && roots(d) == start);

    // Reparent: A, C and E into B, after B1, keeping where they are in the world.
    d.selectMany(P{4}, {{0}, {2}});
    to = d.moveObjects(d.selectedPaths(), {1}, 1);
    CHECK(to && *to == Ps({{0, 1}, {0, 2}, {0, 3}}));
    CHECK(roots(d) == "B(B1ACE) D ");
    for (const splash::FlatObject& fo : splash::flatten(d.scene())) {
        if (fo.object->name == "A") CHECK(near(fo.worldPosition.x, 1));
        if (fo.object->name == "C") CHECK(near(fo.worldPosition.x, 4));
        if (fo.object->name == "E") CHECK(near(fo.worldPosition.x, 6));
    }
    CHECK(d.object({0, 1})->transform.position.x == 1 - 2);  // local to B (at x 2)
    CHECK(d.selection() == P({0, 3}) && d.moreSelected() == Ps({{0, 1}, {0, 2}}));
    CHECK(d.undo() && roots(d) == start);
    CHECK(d.object({0})->transform.position.x == 1);

    // Mixed parents: B1 (inside B) and D out to the front of the root.
    d.selectMany(P{1, 0}, {{3}});
    to = d.moveObjects(d.selectedPaths(), {}, 0);
    CHECK(to && *to == Ps({{0}, {1}}));
    CHECK(roots(d) == "B1 D A B C E ");
    CHECK(d.selection() == P({0}) && d.moreSelected() == Ps({{1}}));
    CHECK(d.undo() && roots(d) == start);

    // A selected child rides along with its selected parent and stays selected.
    d.selectMany(P{1}, {{1, 0}, {4}});  // B1, E, B primary
    to = d.moveObjects(d.selectedPaths(), {}, 0);
    CHECK(to && *to == Ps({{0}, {1}}));
    CHECK(roots(d) == "B(B1) E A C D ");
    CHECK(d.selection() == P({0}) && d.moreSelected() == Ps({{0, 0}, {1}}));
    CHECK(d.undo() && roots(d) == start);
    CHECK(d.selection() == P({1}) && d.moreSelected() == Ps({{1, 0}, {4}}));

    // Refused, with no change and no step: into one of them or inside one.
    d.selectMany(P{1}, {{0}});
    steps = d.historySize();
    CHECK(!d.moveObjects(d.selectedPaths(), {1}, 0));
    CHECK(!d.moveObjects(d.selectedPaths(), {1, 0}, 0));
    CHECK(!d.moveObjects(d.selectedPaths(), {0}, 0));
    CHECK(!d.moveObjects({{9}}, {}, 0));
    CHECK(!d.moveObjects(d.selectedPaths(), {7}, 0));
    CHECK(!d.moveObjects(d.selectedPaths(), {}, -1));
    CHECK(roots(d) == start && d.historySize() == steps);
    CHECK(d.selection() == P({1}) && d.moreSelected() == Ps({{0}}));

    // Already in place (A and B dropped between them, before or after them): no step.
    for (int i : {0, 1, 2}) {
        to = d.moveObjects(d.selectedPaths(), {}, i);
        CHECK(to && *to == Ps({{0}, {1}}));
    }
    CHECK(roots(d) == start && d.historySize() == steps);
    CHECK(d.selection() == P({1}) && d.moreSelected() == Ps({{0}}));
}

// Delete, duplicate, copy, cut and paste over a multi-selection (#263): one undo step each.
void testMultiObjectCommands() {
    editor::Document d;
    d.reset(sample());  // A, B (B1), C
    const size_t hist = d.historySize();
    // B1 is inside B: it goes with B and is not counted on its own.
    CHECK(d.topLevel({{2}, {1, 0}, {0}, {1}, {9}}) == std::vector<editor::ObjectPath>({{0}, {1}, {2}}));
    d.selectMany(editor::ObjectPath{2}, {{0}, {1, 0}});
    CHECK(d.removeObjects(d.selectedPaths()) == 3);
    CHECK(d.scene().objects.size() == 1 && d.object({0})->name == "B" && d.object({0})->children.empty());
    CHECK(d.selectionCount() == 0 && d.historySize() == hist + 1);
    CHECK(d.undo());  // one step: all back, with the selection
    CHECK(d.scene().objects.size() == 3 && d.object({1, 0}) && d.object({1, 0})->name == "B1");
    CHECK(d.selection() == editor::ObjectPath({2}) && d.moreSelected() == std::vector<editor::ObjectPath>({{0}, {1, 0}}));
    CHECK(d.redo() && d.scene().objects.size() == 1 && d.selectionCount() == 0);
    CHECK(d.undo());

    // Duplicate A and C: copies right after each, selected, C's copy primary.
    d.selectMany(editor::ObjectPath{2}, {{0}});
    const size_t h2 = d.historySize();
    std::vector<editor::ObjectPath> copies = d.duplicateObjects(d.selectedPaths());
    CHECK(d.historySize() == h2);  // one step, in place of the undone one
    CHECK(copies == std::vector<editor::ObjectPath>({{1}, {4}}));
    CHECK(d.scene().objects.size() == 5 && d.object({1})->name == "A (2)" && d.object({4})->name == "C (2)");
    CHECK(d.selection() == editor::ObjectPath({4}) && d.moreSelected() == std::vector<editor::ObjectPath>({{1}}));
    CHECK(d.undo() && d.scene().objects.size() == 3);
    CHECK(d.selection() == editor::ObjectPath({2}) && d.moreSelected() == std::vector<editor::ObjectPath>({{0}}));
    CHECK(d.redo() && d.selection() == editor::ObjectPath({4}) && d.selectionCount() == 2);
    CHECK(d.undo());

    // Copy two, paste after C: both pasted, both selected, one step.
    const std::string text = d.copyObjects({{2}, {0}});
    CHECK(!text.empty());
    d.select(editor::ObjectPath{2});
    const size_t h3 = d.historySize();
    std::optional<editor::ObjectPath> last = d.pasteObjects(text, editor::ObjectPath{2});
    CHECK(last == editor::ObjectPath({4}) && d.historySize() == h3);
    CHECK(d.object({3})->name == "A (2)" && d.object({4})->name == "C (2)");
    CHECK(d.selection() == editor::ObjectPath({4}) && d.moreSelected() == std::vector<editor::ObjectPath>({{3}}));
    CHECK(d.undo() && d.scene().objects.size() == 3 && d.selection() == editor::ObjectPath({2}) && d.selectionCount() == 1);

    // Cut two: gone in one step, the text pastes them back.
    const size_t h4 = d.historySize();
    const std::string cut = d.cutObjects({{0}, {2}});
    CHECK(!cut.empty() && d.scene().objects.size() == 1 && d.historySize() == h4);
    CHECK(d.pasteObjects(cut, editor::ObjectPath{0}) && d.scene().objects.size() == 3 && d.selectionCount() == 2);
}

// Copy, cut and paste of objects as clipboard text.
void testClipboard() {
    editor::Document d;
    d.reset(sample());
    const std::string text = d.copyObject({1});  // B with child B1
    CHECK(!text.empty());
    CHECK(d.copyObject({9}).empty());

    // Paste after the original: numbered, children carried, selected, one undo step.
    size_t hist = d.historySize();
    auto p = d.pasteObjects(text, editor::ObjectPath{1});
    CHECK(p && *p == editor::ObjectPath({2}));
    CHECK(d.historySize() == hist + 1);
    CHECK(d.selection() == p);
    const splash::Object* pasted = d.object({2});
    CHECK(pasted && pasted->name == "B (2)");
    CHECK(pasted && pasted->children.size() == 1 && pasted->children[0].name == "B1");
    CHECK(d.object({3}) && d.object({3})->name == "C");
    CHECK(d.objectCount() == 6);
    // Moved one grid step along X off the original it would cover.
    CHECK(pasted && pasted->transform.position.x == 2.25f);
    if (pasted) {
        splash::Object same = *pasted;
        same.name = "B";
        same.transform.position.x = 2;
        CHECK(splash::writeObjectsText({same}) == text);  // equal to the original but for the name and place
    }
    CHECK(d.undo());
    CHECK(d.scene().objects.size() == 3 && d.object({2})->name == "C" && d.objectCount() == 4);
    CHECK(d.redo() && d.object({2})->name == "B (2)" && d.object({2, 0}));
    CHECK(d.undo());

    // Several objects at the end of the top level: a free name is kept, a
    // taken one numbered, and the whole paste undoes as one step.
    splash::Object z = named("Z", 7);
    z.children.push_back(named("Z1"));
    auto q = d.pasteObjects(splash::writeObjectsText({named("A"), z}), std::nullopt);
    CHECK(q && *q == editor::ObjectPath({4}));
    CHECK(d.scene().objects.size() == 5 && d.object({3})->name == "A (2)" && d.object({4})->name == "Z");
    CHECK(d.object({4, 0}) && d.object({4, 0})->name == "Z1");
    CHECK(d.selection() == q);
    CHECK(d.undo());
    CHECK(d.scene().objects.size() == 3 && d.objectCount() == 4);
    CHECK(!d.canUndo());

    // Into a child level, after B1; asset paths stay as they were.
    splash::Object m = named("B1");
    m.mesh = splash::MeshComponent{};
    m.mesh->mesh = "meshes/crate.mesh";
    m.script = splash::ScriptComponent{};
    m.script->lua = "scripts/crate.lua";
    auto r = d.pasteObjects(splash::writeObjectsText({m}), editor::ObjectPath{1, 0});
    CHECK(r && *r == editor::ObjectPath({1, 1}));
    const splash::Object* mo = d.object({1, 1});
    CHECK(mo && mo->name == "B1 (2)" && mo->mesh && mo->mesh->mesh == "meshes/crate.mesh");
    CHECK(mo && mo->script && mo->script->lua == "scripts/crate.lua");
    CHECK(d.undo());

    // Text that is not ours changes nothing.
    const unsigned rev = d.revision();
    hist = d.historySize();
    d.select(editor::ObjectPath{0});
    const std::string truncated = text.substr(0, text.size() / 2);
    for (const std::string& t : {std::string(), std::string("Crate"), std::string("{}"), std::string("[1, 2]"),
                                 std::string(R"({"splashedit-objects": 2, "objects": [{"name": "X"}]})"),
                                 std::string(R"({"splashedit-objects": "1", "objects": [{"name": "X"}]})"),
                                 std::string(R"({"splashedit-objects": 1, "objects": []})"),
                                 std::string(R"({"splashedit-objects": 1, "objects": [{"nom": "X"}]})"),
                                 std::string(R"({"splashedit-objects": 1, "objects": [{"name": "X"}, 3]})"),
                                 std::string(R"({"format": "splashedit-ng/scene", "objects": [{"name": "X"}]})"),
                                 truncated})
        CHECK(!d.pasteObjects(t, editor::ObjectPath{0}));
    CHECK(d.revision() == rev && d.historySize() == hist);
    CHECK(d.scene().objects.size() == 3 && d.objectCount() == 4);
    CHECK(d.selection() == editor::ObjectPath({0}));

    // Cut: the copy's text, the object gone in one step; undo brings it back.
    d.reset(sample());
    d.select(editor::ObjectPath{1});
    CHECK(d.cutObject({1}) == text);
    CHECK(d.scene().objects.size() == 2 && d.object({1})->name == "C" && !d.selection());
    CHECK(d.historySize() == 1);
    CHECK(d.undo());
    CHECK(d.object({1})->name == "B" && d.object({1, 0}) && d.object({1, 0})->name == "B1");
    CHECK(!d.canUndo());
    CHECK(d.cutObject({9}).empty() && d.historySize() == 1);
    // Cut and paste elsewhere keeps the name when it is free there.
    CHECK(d.redo());
    auto s = d.pasteObjects(text, editor::ObjectPath{1});
    CHECK(s && *s == editor::ObjectPath({2}) && d.object({2})->name == "B" && d.object({2, 0}));
}

// Paste moves a copy off the object it would cover, one grid step along X per
// copy already there; a cut object pastes back where it was.
void testPasteOffset() {
    editor::Document d;
    d.reset(sample());
    const std::string text = d.copyObject({1});  // B at x 2, child B1 at x 3
    const float step = editor::Document::kPasteStep;
    CHECK(step == 0.25f);

    // Pasting three times: three different places, each one undo step.
    std::vector<float> xs;
    for (int i = 0; i < 3; ++i) {
        const size_t hist = d.historySize();
        auto p = d.pasteObjects(text, editor::ObjectPath{1});
        CHECK(p && d.historySize() == hist + 1);
        if (p && d.object(*p)) xs.push_back(d.object(*p)->transform.position.x);
    }
    CHECK(xs == std::vector<float>({2 + step, 2 + 2 * step, 2 + 3 * step}));
    CHECK(d.object({1})->transform.position.x == 2);  // the original stays
    // Children keep their place in the moved parent.
    for (int i = 2; i <= 4; ++i) CHECK(d.object({i, 0}) && d.object({i, 0})->transform.position.x == 3);
    // Undo takes the last paste back in one step; pasting again fills its place.
    CHECK(d.undo());
    CHECK(d.scene().objects.size() == 5);
    auto again = d.pasteObjects(text, editor::ObjectPath{1});
    CHECK(again && d.object(*again)->transform.position.x == 2 + 3 * step);
    CHECK(d.undo() && d.undo() && d.undo() && !d.canUndo());
    CHECK(d.scene().objects.size() == 3);

    // The step is the caller's to give.
    auto wide = d.pasteObjects(text, editor::ObjectPath{1}, 1.0f);
    CHECK(wide && d.object(*wide)->transform.position.x == 3);
    CHECK(d.undo());

    // Only a copy of the same object counts: another object where C sits
    // (x 4), one with a mesh or one turned another way, stays where it is.
    splash::Object m = named("M", 4);
    m.mesh = splash::MeshComponent{};
    m.mesh->mesh = "meshes/crate.mesh";
    auto pm = d.pasteObjects(splash::writeObjectsText({m}), std::nullopt);
    CHECK(pm && d.object(*pm)->transform.position.x == 4);
    splash::Object turned = named("T", 4);
    turned.transform.rotation = {0, 0.70710678f, 0, 0.70710678f};
    auto pt = d.pasteObjects(splash::writeObjectsText({turned}), std::nullopt);
    CHECK(pt && d.object(*pt)->transform.position.x == 4);
    auto other = d.pasteObjects(splash::writeObjectsText({named("Other", 4)}), std::nullopt);
    CHECK(other && d.object(*other)->transform.position.x == 4);
    CHECK(d.undo());
    // M again, on the first M: moved.
    auto pm2 = d.pasteObjects(splash::writeObjectsText({m}), std::nullopt);
    CHECK(pm2 && d.object(*pm2)->transform.position.x == 4 + step);
    CHECK(d.undo() && d.undo() && d.undo());

    // Several objects move together, by the same steps, keeping their layout.
    auto two = d.pasteObjects(splash::writeObjectsText({named("A", 1), named("Q", 9)}), std::nullopt);
    CHECK(two && d.scene().objects.size() == 5);
    CHECK(d.object({3})->transform.position.x == 1 + step && d.object({4})->transform.position.x == 9 + step);
    CHECK(d.undo());

    // Into a child level: checked against the new siblings there.
    auto child = d.pasteObjects(d.copyObject({1, 0}), editor::ObjectPath{1, 0});
    CHECK(child && *child == editor::ObjectPath({1, 1}) && d.object({1, 1})->transform.position.x == 3 + step);
    CHECK(d.undo());

    // Cut then paste moves the object: nothing is left to cover, no offset.
    // A second paste of the same text is a copy, and steps off it.
    CHECK(d.cutObject({1}) == text);
    auto back = d.pasteObjects(text, editor::ObjectPath{0});
    CHECK(back && *back == editor::ObjectPath({1}) && d.object({1})->name == "B" && d.object({1})->transform.position.x == 2);
    CHECK(d.historySize() == 2);
    auto copy = d.pasteObjects(text, editor::ObjectPath{1});
    CHECK(copy && d.object(*copy)->transform.position.x == 2 + step);
    CHECK(d.undo() && d.undo());
    CHECK(d.scene().objects.size() == 2 && !d.object({2}));
    CHECK(d.undo() && d.object({1})->name == "B" && d.object({1})->transform.position.x == 2 && !d.canUndo());
}

TEST(Selection, testEditMany) { testEditMany(); }
TEST(Selection, testMultiSelection) { testMultiSelection(); }
TEST(Selection, testMultiObjectCommands) { testMultiObjectCommands(); }
TEST(Selection, testMoveObjects) { testMoveObjects(); }
TEST(Selection, testClipboard) { testClipboard(); }
TEST(Selection, testPasteOffset) { testPasteOffset(); }
