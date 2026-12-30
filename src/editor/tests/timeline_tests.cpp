#include "test_helpers.hh"

using namespace edtest;

void testTimelineSample() {
    using splash::Interp;
    using splash::TrackType;
    // Curves, as psxsplash's applyCurve at 0.12 fixed point.
    CHECK(editor::applyCurve(0.25f, Interp::Linear) == 0.25f);
    CHECK(editor::applyCurve(0.75f, Interp::Step) == 0.0f);
    CHECK(std::fabs(editor::applyCurve(0.5f, Interp::EaseIn) - 0.25f) < 1e-6f);
    CHECK(std::fabs(editor::applyCurve(0.5f, Interp::EaseOut) - 0.75f) < 1e-6f);
    CHECK(std::fabs(editor::applyCurve(0.25f, Interp::EaseInOut) - 0.15625f) < 1e-6f);
    for (Interp m : {Interp::Linear, Interp::EaseIn, Interp::EaseOut, Interp::EaseInOut})
        CHECK(std::fabs(editor::applyCurve(1.0f, m) - 1.0f) < 1e-6f && editor::applyCurve(0.0f, m) == 0.0f);

    // Linear between keys; holds after the last; the first key from frame 0.
    splash::CutsceneTrack lin = trackOf(TrackType::ObjectPosition, {{0, 0}, {10, 10}, {20, 30}});
    CHECK(near3(editor::sample(lin, 5), 5, 10, 0));
    CHECK(near3(editor::sample(lin, 15), 20, 40, 0));
    CHECK(near3(editor::sample(lin, 10), 10, 20, 0));
    CHECK(near3(editor::sample(lin, 7.5f), 7.5f, 15, 0));  // sub-frame
    CHECK(near3(editor::sample(lin, 99), 30, 60, 0));
    CHECK(near3(editor::sample(lin, 0), 0, 0, 0));

    // A segment takes the later key's curve: Step on key 1 holds key 0 up to it.
    splash::CutsceneTrack st = lin;
    st.keyframes[1].interp = Interp::Step;
    CHECK(near3(editor::sample(st, 9), 0, 0, 0));
    CHECK(near3(editor::sample(st, 10), 10, 20, 0));
    CHECK(near3(editor::sample(st, 15), 20, 40, 0));  // key 2 is still linear
    splash::CutsceneTrack ease = lin;
    ease.keyframes[1].interp = Interp::EaseIn;
    CHECK(near3(editor::sample(ease, 5), 2.5f, 5, 0));
    ease.keyframes[1].interp = Interp::EaseOut;
    CHECK(near3(editor::sample(ease, 5), 7.5f, 15, 0));

    // Before a first key past frame 0: blend from the initial state with its curve.
    splash::CutsceneTrack late = trackOf(TrackType::ObjectPosition, {{10, 10}, {20, 20}});
    CHECK(near3(editor::sample(late, 5, {0, 0, 4}), 5, 10, 2));
    CHECK(near3(editor::sample(late, 0, {0, 0, 4}), 0, 0, 4));
    late.keyframes[0].interp = Interp::Step;
    CHECK(near3(editor::sample(late, 9, {1, 1, 1}), 1, 1, 1));
    // Unsorted keys sample as the pack sorts them.
    splash::CutsceneTrack shuffled = trackOf(TrackType::ObjectPosition, {{20, 30}, {0, 0}, {10, 10}});
    CHECK(near3(editor::sample(shuffled, 15), 20, 40, 0));
    // No keys: the target is left as it was.
    CHECK(near3(editor::sample(trackOf(TrackType::ObjectPosition, {}), 3, {7, 8, 9}), 7, 8, 9));

    // On/off tracks hold the last key at or before the whole frame; initial before the first.
    splash::CutsceneTrack act = trackOf(TrackType::ObjectActive, {{5, 1}, {10, 0}});
    CHECK(editor::sample(act, 4.9f, {0, 0, 0})[0] == 0);
    CHECK(editor::sample(act, 5, {0, 0, 0})[0] == 1);
    CHECK(editor::sample(act, 9.9f)[0] == 1);
    CHECK(editor::sample(act, 10)[0] == 0);
    CHECK(editor::sample(trackOf(TrackType::RumbleSmall, {{0, 1}}), 3)[0] == 1);
    // ...and the large motor interpolates.
    CHECK(std::fabs(editor::sample(trackOf(TrackType::RumbleLarge, {{0, 0}, {10, 200}}), 5)[0] - 100) < 1e-4f);
    CHECK(editor::isDiscrete(TrackType::LightEnabled) && !editor::isDiscrete(TrackType::LightIntensity));
}

void testTimelineEdit() {
    using splash::Interp;
    using splash::TrackType;
    splash::Scene sc;
    sc.objects.push_back(named("Crate", 3));
    splash::Cutscene cs;
    cs.name = "intro";
    sc.cutscenes.push_back(cs);
    editor::Document d;
    d.reset(sc);
    const editor::SeqRef ref{editor::SeqKind::Cutscene, 0};
    CHECK(editor::valid(d, ref) && !editor::valid(d, {editor::SeqKind::Animation, 0}));
    CHECK(editor::seqLength(d, ref) == 90 && *editor::seqName(d, ref) == "intro");

    // Tracks: one undo step each; duplicates, missing targets and camera tracks in animations refused.
    size_t h = d.historySize();
    CHECK(editor::addTrack(d, ref, TrackType::ObjectPosition, "Crate") == 0);
    CHECK(d.historySize() == h + 1 && d.dirty());
    CHECK(editor::addTrack(d, ref, TrackType::ObjectPosition, "Crate") == -1);
    CHECK(editor::addTrack(d, ref, TrackType::ObjectRotation, "") == -1);
    CHECK(editor::addTrack(d, ref, TrackType::CameraPosition, "ignored") == 1);
    CHECK(editor::seqTracks(d, ref)->at(1).target.empty());
    CHECK(editor::trackLabel(editor::seqTracks(d, ref)->at(0)) == "Crate: Position");
    CHECK(editor::trackLabel(editor::seqTracks(d, ref)->at(1)) == "Camera: Position");
    CHECK(d.historySize() == h + 2);
    CHECK(d.undo() && editor::seqTracks(d, ref)->size() == 1);
    // A cutscene holds 16 tracks (psxsplash cutscene.hh MAX_TRACKS): the seventeenth is refused,
    // by add and by duplicate alike.
    for (int i = 0; i < 15; ++i)
        CHECK(editor::addTrack(d, ref, TrackType::ObjectActive, "o" + std::to_string(i)) == i + 1);
    CHECK(editor::seqTracks(d, ref)->size() == 16);
    CHECK(editor::addTrack(d, ref, TrackType::ObjectActive, "seventeenth") == -1);
    CHECK(editor::duplicateTrack(d, ref, 1, "seventeenth") == -1);
    CHECK(editor::seqTracks(d, ref)->size() == 16);
    // The order by hand (#522): the first to third, the ones between up by one. One undo step.
    auto names = [&] {
        std::vector<std::string> v;
        for (const auto& t : *editor::seqTracks(d, ref)) v.push_back(t.target);
        return std::vector<std::string>(v.begin(), v.begin() + 4);
    };
    const std::vector<std::string> order = names();
    const editor::TrackIds idsBefore = editor::trackIds(*editor::seqTracks(d, ref));
    h = d.historySize();
    CHECK(editor::moveTrack(d, ref, 0, 2) &&
          (names() == std::vector<std::string>{order[1], order[2], order[0], order[3]}));
    CHECK(d.historySize() == h + 1);
    CHECK(!editor::moveTrack(d, ref, 1, 1) && !editor::moveTrack(d, ref, 0, 16) && !editor::moveTrack(d, ref, -1, 0) &&
          d.historySize() == h + 1);
    // Selected keys follow their track there and back.
    const editor::TrackIds idsAfter = editor::trackIds(*editor::seqTracks(d, ref));
    const editor::Selection picked{{{0, 1}, {1, 0}, {3, 2}}, {4}, {}};
    const editor::Selection there = editor::followTracks(picked, idsBefore, idsAfter);
    CHECK((there == editor::Selection{{{2, 1}, {0, 0}, {3, 2}}, {4}, {}}));
    CHECK(editor::followTracks(there, idsAfter, idsBefore) == picked);
    CHECK(d.undo() && names() == order);
    // Those of a removed track go, one pointed at another target keeps its own, and one just added keeps the key picked
    // in it.
    using Ids = editor::TrackIds;
    const TrackType pos = TrackType::ObjectPosition;
    CHECK((editor::followTracks({{{0, 0}, {1, 0}}, {}, {}}, Ids{{pos, "a"}, {pos, "b"}}, Ids{{pos, "b"}}) ==
           editor::Selection{{{0, 0}}, {}, {}}));
    CHECK((editor::followTracks({{{0, 5}}, {}, {}}, Ids{{pos, "a"}, {pos, "b"}}, Ids{{pos, "c"}, {pos, "b"}}) ==
           editor::Selection{{{0, 5}}, {}, {}}));
    CHECK((editor::followTracks({{{1, 0}}, {}, {}}, Ids{{pos, "a"}}, Ids{{pos, "a"}, {pos, "b"}}) ==
           editor::Selection{{{1, 0}}, {}, {}}));
    for (int i = 0; i < 15; ++i) CHECK(editor::removeTrack(d, ref, 1));
    CHECK(!editor::removeTrack(d, ref, 5));
    CHECK(editor::seqTracks(d, ref)->size() == 1);

    // Keys: added sorted; with no value they take the sampled one (the object's
    // world position before any key), so adding one leaves the motion as it was.
    h = d.historySize();
    auto k0 = editor::addKey(d, ref, 0, 30);
    CHECK(k0 && *k0 == (editor::KeyRef{0, 0}));
    CHECK(near3(editor::key(d, ref, *k0)->value, 3, 0, 0));
    CHECK(editor::addKey(d, ref, 0, 0, editor::KeyValue{0, 0, 0}) == (editor::KeyRef{0, 0}));
    CHECK(editor::addKey(d, ref, 0, 60, editor::KeyValue{6, 0, 0}) == (editor::KeyRef{0, 2}));
    CHECK(!editor::addKey(d, ref, 0, 60));  // the frame has a key
    CHECK(!editor::addKey(d, ref, 3, 10));  // no such track
    CHECK(d.historySize() == h + 3);
    auto added = editor::addKey(d, ref, 0, 45);
    CHECK(added && near3(editor::key(d, ref, *added)->value, 4.5f, 0, 0));  // between 3 at 30 and 6 at 60
    CHECK(d.undo() && editor::seqTracks(d, ref)->at(0).keyframes.size() == 3);
    CHECK(editor::addKey(d, ref, 0, 99999, editor::KeyValue{1, 1, 1})->key == 3);
    CHECK(editor::seqTracks(d, ref)->at(0).keyframes.back().frame == editor::kMaxTimelineFrame);
    CHECK(d.undo());

    // Move: re-sorts and reports the new addresses; collisions and range refused.
    auto moved = editor::moveKeys(d, ref, {{0, 0}}, 40);  // 0 -> 40, past the key at 30
    CHECK(moved && moved->size() == 1 && (*moved)[0] == (editor::KeyRef{0, 1}));
    CHECK(editor::seqTracks(d, ref)->at(0).keyframes[0].frame == 30);
    CHECK(editor::seqTracks(d, ref)->at(0).keyframes[1].frame == 40);
    CHECK(!editor::moveKeys(d, ref, {{0, 1}}, 20));         // onto 60
    CHECK(!editor::moveKeys(d, ref, {{0, 0}}, -31));        // below frame 0
    CHECK(editor::moveKeys(d, ref, {{0, 1}, {0, 2}}, 20));  // both move: 40->60 is free while 60 moves
    CHECK(editor::seqTracks(d, ref)->at(0).keyframes[2].frame == 80);
    CHECK(d.undo() && d.undo() && editor::seqTracks(d, ref)->at(0).keyframes[0].frame == 0);

    // A drag merges into one step until endMerge.
    editor::KeyRef drag{0, 1};
    for (int i = 0; i < 5; ++i) {
        auto r = editor::moveKeys(d, ref, {drag}, 1, "drag");
        CHECK(r.has_value());
        if (r) drag = (*r)[0];
    }
    d.endMerge();
    // One step: nothing to redo after it, and one undo takes the whole drag back.
    CHECK(!d.canRedo() && editor::key(d, ref, drag)->frame == 35);
    CHECK(d.undo() && editor::seqTracks(d, ref)->at(0).keyframes[1].frame == 30);

    // Value, curve and length.
    CHECK(editor::setKeyValue(d, ref, {0, 1}, {1, 2, 3}));
    CHECK(!editor::setKeyValue(d, ref, {0, 1}, {1, 2, 3}));  // no change, no step
    CHECK(editor::setKeyInterp(d, ref, {0, 1}, Interp::EaseInOut));
    CHECK(editor::key(d, ref, {0, 1})->interp == Interp::EaseInOut);
    CHECK(editor::setLength(d, ref, 120) && editor::seqLength(d, ref) == 120);
    CHECK(editor::setLength(d, ref, 0) && editor::seqLength(d, ref) == 1);
    CHECK(d.undo() && d.undo() && editor::seqLength(d, ref) == 90);
    CHECK(d.undo() && editor::key(d, ref, {0, 1})->interp == Interp::Linear);
    CHECK(d.undo() && near3(editor::key(d, ref, {0, 1})->value, 3, 0, 0));

    // Delete several at once, one step.
    CHECK(editor::deleteKeys(d, ref, {{0, 0}, {0, 2}, {0, 9}}) == 2);
    CHECK(editor::seqTracks(d, ref)->at(0).keyframes.size() == 1);
    CHECK(editor::seqTracks(d, ref)->at(0).keyframes[0].frame == 30);
    CHECK(d.undo() && editor::seqTracks(d, ref)->at(0).keyframes.size() == 3);
    CHECK(editor::deleteKeys(d, ref, {}) == 0 && d.canRedo());  // refused: the redo is still there

    // Sequences: unique names; animations refuse camera tracks.
    auto anim = editor::addSequence(d, editor::SeqKind::Animation, "spin");
    CHECK(anim && anim->index == 0 && d.scene().animations.size() == 1);
    CHECK(editor::addTrack(d, *anim, TrackType::CameraRotation, "") == -1);
    CHECK(editor::addTrack(d, *anim, TrackType::ObjectRotation, "Crate") == 0);
    auto again = editor::addSequence(d, editor::SeqKind::Cutscene, "intro");
    CHECK(again && *editor::seqName(d, *again) == "intro (2)");
    CHECK(editor::allSequences(d).size() == 3);
    CHECK(d.undo() && d.undo() && d.undo() && d.scene().animations.empty());

    // The edits survive a save and load.
    const std::filesystem::path dir = g_outDir / "timeline";
    std::filesystem::create_directories(dir);
    splash::saveScene(d.scene(), dir / "t.scene");
    splash::Scene back = splash::loadScene(dir / "t.scene");
    CHECK(back.cutscenes.size() == 1 && back.cutscenes[0].tracks.size() == 1);
    CHECK(back.cutscenes[0].tracks[0].keyframes.size() == 3 && back.cutscenes[0].tracks[0].keyframes[2].frame == 60);
}

// The Scene view's preview: a sequence posed at a frame, drawn from a copy;
// the document, its history and the saved scene stay as they were.
// Sequences renamed and deleted, one undo step each; names held to the
// exporter's rule (1..24 UTF-16 units, unique within the kind).
void testTimelineRenameDelete() {
    using editor::SeqKind;
    splash::Scene sc;
    for (const char* n : {"intro", "outro"}) {
        splash::Cutscene c;
        c.name = n;
        sc.cutscenes.push_back(c);
    }
    splash::Animation a;
    a.name = "spin";
    sc.animations.push_back(a);
    editor::Document d;
    d.reset(sc);
    const editor::SeqRef intro{SeqKind::Cutscene, 0}, outro{SeqKind::Cutscene, 1}, spin{SeqKind::Animation, 0};
    size_t h = d.historySize();
    CHECK(editor::renameSequence(d, intro, "opening") && *editor::seqName(d, intro) == "opening");
    CHECK(d.historySize() == h + 1);
    CHECK(d.undo() && *editor::seqName(d, intro) == "intro" && d.redo() && *editor::seqName(d, intro) == "opening");
    h = d.historySize();
    // Refused: empty, taken by the same kind, too long, unchanged. No step.
    CHECK(!editor::renameSequence(d, intro, ""));
    CHECK(!editor::renameSequence(d, intro, "outro") && !editor::seqNameProblem(d, intro, "outro").empty());
    CHECK(!editor::renameSequence(d, intro, std::string(25, 'x')));
    CHECK(!editor::renameSequence(d, intro, "opening"));
    CHECK(d.historySize() == h && *editor::seqName(d, intro) == "opening");
    // 24 units is fine; an astral character counts two (String.Substring).
    CHECK(editor::seqNameProblem(d, intro, std::string(24, 'x')).empty());
    CHECK(!editor::seqNameProblem(d, intro, std::string(23, 'x') + "\xF0\x9F\x8E\xAC").empty());
    CHECK(editor::seqNameProblem(d, intro, std::string(22, 'x') + "\xF0\x9F\x8E\xAC").empty());
    CHECK(editor::seqNameProblem(d, intro, std::string(23, 'x') + "\xC3\xA9").empty());
    // Another kind may share the name: the exporter checks each kind on its own.
    CHECK(editor::renameSequence(d, spin, "outro") && *editor::seqName(d, spin) == "outro");

    // Delete: one step, the later ones move down, undo brings it back in place.
    h = d.historySize();
    CHECK(editor::removeSequence(d, intro));
    CHECK(d.historySize() == h + 1 && d.scene().cutscenes.size() == 1 && *editor::seqName(d, intro) == "outro");
    CHECK(!editor::removeSequence(d, {SeqKind::Cutscene, 5}) && d.historySize() == h + 1);
    CHECK(d.undo() && d.scene().cutscenes.size() == 2 && *editor::seqName(d, intro) == "opening" &&
          *editor::seqName(d, outro) == "outro");
    CHECK(editor::removeSequence(d, spin) && d.scene().animations.empty() && d.scene().cutscenes.size() == 2);
}

// Issue #358: a new animation picked in the timeline and deleted from its
// picker left the timeline on an index past the end, read in the same frame
// (a crash). What it shows after a delete is always a sequence or none.
void testTimelineShownAfterRemove() {
    using editor::SeqKind;
    splash::Scene sc;
    splash::Cutscene c;
    c.name = "intro";
    sc.cutscenes.push_back(c);
    for (const char* n : {"animation", "animation (2)"}) {
        splash::Animation a;
        a.name = n;
        sc.animations.push_back(a);
    }
    editor::Document d;
    d.reset(sc);
    const editor::SeqRef intro{SeqKind::Cutscene, 0}, anim{SeqKind::Animation, 0}, anim2{SeqKind::Animation, 1};
    // The open one, the last of its kind: on to the first sequence, not index 1 of one animation.
    CHECK(editor::removeSequence(d, anim2));
    editor::SeqRef shown = editor::shownAfterRemove(d, anim2, anim2);
    CHECK(editor::valid(d, shown) && shown == intro);
    // The open one with one after it: that one, slid into its place.
    CHECK(d.undo());
    CHECK(editor::removeSequence(d, anim));
    shown = editor::shownAfterRemove(d, anim, anim);
    CHECK(shown == anim && *editor::seqName(d, shown) == "animation (2)");
    // One before the open one: the open one, an index lower.
    CHECK(d.undo());
    CHECK(editor::removeSequence(d, anim));
    shown = editor::shownAfterRemove(d, anim2, anim);
    CHECK(shown == anim && *editor::seqName(d, shown) == "animation (2)");
    // Another kind: unchanged.
    CHECK(d.undo());
    CHECK(editor::removeSequence(d, intro));
    CHECK(editor::shownAfterRemove(d, anim2, intro) == anim2);
    // The last sequence of all: none.
    CHECK(editor::removeSequence(d, anim2) && editor::removeSequence(d, anim));
    shown = editor::shownAfterRemove(d, anim, anim);
    CHECK(!editor::valid(d, shown) && shown == editor::SeqRef{});
}

// A track pointed at another target: one step, keys kept; refused where the
// export could not tell the tracks apart or the track has no target.
// Box selections: keys on several lanes and events move together and
// delete together, one undo step each; refused moves change nothing.
void testTimelineSelection() {
    using splash::TrackType;
    splash::Scene sc;
    splash::Cutscene cs;
    cs.name = "intro";
    cs.tracks.push_back(trackOf(TrackType::ObjectPosition, {{0, 0}, {30, 1}, {60, 2}}));
    cs.tracks.push_back(trackOf(TrackType::ObjectRotation, {{10, 0}, {40, 1}}));
    cs.audioEvents.push_back({});
    cs.audioEvents[0].frame = 20;
    cs.audioEvents[0].clip = "bell";
    cs.skinEvents.push_back({});
    cs.skinEvents[0].frame = 5;
    cs.skinEvents[0].object = "Arm";
    cs.skinEvents[0].clip = "bend";
    sc.cutscenes.push_back(cs);
    editor::Document d;
    d.reset(sc);
    const editor::SeqRef ref{editor::SeqKind::Cutscene, 0};
    auto frames = [&](int t) {
        std::vector<int> f;
        for (const auto& k : editor::seqTracks(d, ref)->at(size_t(t)).keyframes) f.push_back(k.frame);
        return f;
    };

    // Keys on two lanes and both events, moved +5 as one step.
    editor::Selection sel;
    sel.keys = {{0, 1}, {1, 0}, {1, 1}};
    sel.audio = {0};
    sel.skin = {0};
    size_t h = d.historySize();
    auto moved = editor::moveSelection(d, ref, sel, 5);
    CHECK(moved && d.historySize() == h + 1);
    CHECK(frames(0) == std::vector<int>({0, 35, 60}) && frames(1) == std::vector<int>({15, 45}));
    CHECK(editor::seqAudio(d, ref)->at(0).frame == 25 && editor::seqSkin(d, ref)->at(0).frame == 10);
    CHECK(moved && moved->keys == sel.keys && moved->audio == sel.audio && moved->skin == sel.skin);
    // A drag merges; past frame 0 (the skin event at 10 cannot go -11) or onto a resting key is refused whole.
    CHECK(!editor::moveSelection(d, ref, *moved, -11));
    CHECK(!editor::moveSelection(d, ref, {{{0, 1}}, {}, {}}, 25));  // 35 -> 60, taken
    CHECK(d.historySize() == h + 1 && frames(1) == std::vector<int>({15, 45}));
    editor::Selection cur = *moved;
    for (int i = 0; i < 3; ++i) {
        auto r = editor::moveSelection(d, ref, cur, 1, "box");
        CHECK(r.has_value());
        if (r) cur = *r;
    }
    d.endMerge();
    CHECK(d.historySize() == h + 2 && frames(0) == std::vector<int>({0, 38, 60}));
    CHECK(d.undo() && d.undo() && frames(0) == std::vector<int>({0, 30, 60}) &&
          editor::seqAudio(d, ref)->at(0).frame == 20);
    // An index past the end refuses the move.
    CHECK(!editor::moveSelection(d, ref, {{}, {3}, {}}, 1));

    // Delete keys from both lanes and both events: one step, all back with one undo.
    CHECK(!d.canUndo());  // back to the scene as loaded
    CHECK(editor::deleteSelection(d, ref, sel) == 5);
    CHECK(d.historySize() == 1 && frames(0) == std::vector<int>({0, 60}) && frames(1).empty());
    CHECK(editor::seqAudio(d, ref)->empty() && editor::seqSkin(d, ref)->empty());
    CHECK(editor::deleteSelection(d, ref, {}) == 0 && d.historySize() == 1);
    CHECK(d.undo() && !d.canUndo() && frames(1) == std::vector<int>({10, 40}) && editor::seqAudio(d, ref)->size() == 1);

    // Animations have no audio: a selection naming one is refused.
    splash::Animation an;
    an.name = "spin";
    an.tracks.push_back(trackOf(TrackType::ObjectRotation, {{0, 0}}));
    sc.animations.push_back(an);
    d.reset(sc);
    const editor::SeqRef aref{editor::SeqKind::Animation, 0};
    CHECK(!editor::seqAudio(d, aref) && editor::seqSkin(d, aref)->empty());
    CHECK(!editor::moveSelection(d, aref, {{{0, 0}}, {0}, {}}, 1));
    CHECK(editor::moveSelection(d, aref, {{{0, 0}}, {}, {}}, 1));
}

// A double-click on a lane keys the frame under the mouse (#375), not the
// scrub head: frameUnder reads the lanes' view back to the nearest whole
// frame, and keyAtOrAdd adds a key there or gives the one already there.
void testTimelineKeyAtClick() {
    using splash::TrackType;
    // Frame 20 at pixel 500, 4 pixels a frame: 600 is frame 45, 601 still 45, 603 46.
    CHECK(editor::frameUnder(600, 500, 20, 4) == 45);
    CHECK(editor::frameUnder(601, 500, 20, 4) == 45 && editor::frameUnder(603, 500, 20, 4) == 46);
    CHECK(editor::frameUnder(400, 500, 20, 4) == 0);  // left of frame 0: frame 0
    CHECK(editor::frameUnder(1e9f, 500, 20, 4) == editor::kMaxTimelineFrame);
    CHECK(editor::frameUnder(530, 500, 0, 0.2f) == 150);  // zoomed out

    splash::Scene sc;
    splash::Cutscene cs;
    cs.name = "intro";
    cs.tracks.push_back(trackOf(TrackType::ObjectPosition, {{0, 0}, {60, 6}}));
    sc.cutscenes.push_back(cs);
    editor::Document d;
    d.reset(sc);
    const editor::SeqRef ref{editor::SeqKind::Cutscene, 0};
    const auto& ks = editor::seqTracks(d, ref)->at(0).keyframes;

    // Clicked at frame 45 (the scrub head elsewhere): a key at 45 with the curve's value there, one step.
    const auto k = editor::keyAtOrAdd(d, ref, 0, editor::frameUnder(600, 500, 20, 4));
    CHECK(k && k->track == 0 && k->key == 1 && ks.size() == 3 && ks[1].frame == 45);
    CHECK(std::fabs(ks[1].value[0] - 4.5f) < 1e-4f && d.historySize() == 1);
    // On a frame that has one: that key, no step.
    const auto again = editor::keyAtOrAdd(d, ref, 0, 60);
    CHECK(again && again->key == 2 && ks.size() == 3 && d.historySize() == 1);
    CHECK(!editor::keyAtOrAdd(d, ref, 1, 10) && !editor::keyAtOrAdd(d, ref, -1, 10));
    CHECK(editor::keyAtOrAdd(d, ref, 0, 99999)->key == 3 && ks.back().frame == editor::kMaxTimelineFrame);
}

// The zoom buttons and Ctrl+wheel (#375): zoomView keeps the frame under
// the anchor pixel where it is and holds the zoom range; panView moves the
// view by pixels and keeps view0 in -pad/ppf..kMaxTimelineFrame.
void testTimelineZoomPan() {
    using editor::TimelineView;
    auto near = [](float a, float b) { return std::fabs(a - b) < 1e-3f; };
    // Frame 20 at pixel 500, 4 pixels a frame: frame 45 at 600. Zoom x2 about 600: still 45 there.
    const TimelineView z = editor::zoomView({20, 4}, 2, 600, 500, 12);
    CHECK(near(z.ppf, 8) && near(z.view0 + (600 - 500) / z.ppf, 45));
    // Zoom out about the same pixel: back where it was.
    const TimelineView back = editor::zoomView(z, 0.5f, 600, 500, 12);
    CHECK(near(back.ppf, 4) && near(back.view0, 20));
    // The range holds at both ends.
    CHECK(near(editor::zoomView({0, 30}, 10, 500, 500, 12).ppf, editor::kMaxTimelinePpf));
    CHECK(near(editor::zoomView({0, 0.3f}, 0.01f, 500, 500, 12).ppf, editor::kMinTimelinePpf));
    // Zooming out about a pixel near frame 0 cannot put the view far left of frame 0: -pad/ppf at most.
    const TimelineView left = editor::zoomView({0, 4}, 0.5f, 900, 500, 12);
    CHECK(near(left.ppf, 2) && near(left.view0, -6));
    // Pan: 40 pixels right at 4 a frame is 10 frames; left of frame 0 stops at -pad/ppf, the end at the max frame.
    CHECK(near(editor::panView({20, 4}, 40, 12).view0, 30) && near(editor::panView({20, 4}, 40, 12).ppf, 4));
    CHECK(near(editor::panView({20, 4}, -4000, 12).view0, -3));
    CHECK(near(editor::panView({8000, 4}, 4000, 12).view0, float(editor::kMaxTimelineFrame)));
    // A fit past the zoom range keeps its zoom when panned.
    CHECK(near(editor::panView({0, 60}, 60, 12).ppf, 60) && near(editor::panView({0, 60}, 60, 12).view0, 1));
}

// The Player view follows the cutscene open in the timeline (#375):
// previewEye takes the camera tracks' eye, look and H at the scrub head, the
// player's start eye and the project's H for what no track drives, and
// nothing when the sequence has no camera track.
void testTimelinePreviewEye() {
    auto near = [](splash::Vec3 a, splash::Vec3 b) {
        return std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z) < 1e-4f;
    };
    const splash::Vec3 start{1, 2, 3}, look{0, 0, 1};
    editor::Preview p;
    p.objects["Cube"] = {};
    CHECK(!editor::previewEye(p, start, look, 120));  // no camera track
    p.cameraPosition = splash::Vec3{5, 6, 7};
    auto e = editor::previewEye(p, start, look, 150);
    CHECK(e && near(e->eye, {5, 6, 7}) && near(e->forward, look) && e->h == 150);
    // Yaw 90: looking down +X; the eye stays the track's.
    p.cameraRotation = splash::Vec3{0, 90, 0};
    e = editor::previewEye(p, start, look, 120);
    CHECK(e && near(e->forward, {1, 0, 0}) && near(e->eye, {5, 6, 7}));
    // Rotation alone: the player's start eye. H rounds and clamps to the engine's range.
    p.cameraPosition.reset();
    p.cameraH = 200.4f;
    e = editor::previewEye(p, start, look, 120);
    CHECK(e && near(e->eye, start) && e->h == 200);
    p.cameraH = 5000;
    e = editor::previewEye(p, start, look, 120);
    CHECK(e && e->h == 1024);
    p.cameraH = 0.2f;
    e = editor::previewEye(p, start, look, 120);
    CHECK(e && e->h == 1);

    // From a cutscene: a camera position track sampled at the scrub head.
    splash::Scene sc;
    splash::Cutscene cs;
    cs.name = "intro";
    cs.tracks.push_back(trackOf(splash::TrackType::CameraPosition, {{0, 0}, {60, 6}}));
    sc.cutscenes.push_back(cs);
    editor::Document d;
    d.reset(sc);
    const auto pe = editor::previewEye(editor::samplePreview(d, {editor::SeqKind::Cutscene, 0}, 30), start, look, 120);
    CHECK(pe && std::fabs(pe->eye.x - 3) < 1e-2f && near(pe->forward, look) && pe->h == 120);
}

// Several keys of one track edit together in the key row (#375): keysShown
// marks each field mixed where they differ, a typed "+3" works on each key's
// value and frame from its own, and each edit is one undo step. Keys across
// tracks have no shared row.
void testTimelineMultiKeyEdit() {
    using editor::KeyRef;
    using splash::TrackType;
    splash::Scene sc;
    splash::Cutscene cs;
    cs.name = "intro";
    cs.tracks.push_back(trackOf(TrackType::ObjectPosition, {{10, 1}, {20, 2}, {30, 3}}));
    cs.tracks.push_back(trackOf(TrackType::ObjectPosition, {{10, 5}}));
    sc.cutscenes.push_back(cs);
    editor::Document d;
    d.reset(sc);
    const editor::SeqRef ref{editor::SeqKind::Cutscene, 0};
    const auto& ks = editor::seqTracks(d, ref)->at(0).keyframes;

    CHECK(editor::keysTrack({{0, 0}, {0, 2}}) == 0 && editor::keysTrack({{0, 0}, {1, 0}}) == -1 &&
          editor::keysTrack({}) == -1);
    CHECK(!editor::keysShown(d, ref, {{0, 0}, {1, 0}}));
    const std::vector<KeyRef> sel{{0, 0}, {0, 2}};
    auto shown = editor::keysShown(d, ref, sel);
    CHECK(shown && shown->frame == 10 && shown->frameMixed && shown->value[0] == 1);
    CHECK(shown->valueMixed[0] && shown->valueMixed[1] && !shown->valueMixed[2] && !shown->interpMixed);
    const auto one = editor::keysShown(d, ref, {{0, 1}});
    CHECK(one && one->frame == 20 && !one->frameMixed && !one->valueMixed[0]);

    // "+3" typed into the mixed X field: 1 and 3 become 4 and 6, one step.
    float typed = 0;
    ui::Relative rel;
    CHECK(ui::evalNumber("+3", shown->value[0], typed, &rel) && rel.on);
    std::vector<float> xs;
    for (const KeyRef& k : sel) xs.push_back(ui::relativeTo(editor::key(d, ref, k)->value[0], rel, -1e9f, 1e9f, false));
    CHECK(editor::setKeysComponent(d, ref, sel, 0, xs, "timeline.value.0"));
    d.endMerge();
    CHECK(ks[0].value[0] == 4 && ks[2].value[0] == 6 && ks[1].value[0] == 2 && ks[0].value[1] == 2 &&
          d.historySize() == 1);
    // The same values again: no change, no step.
    CHECK(!editor::setKeysComponent(d, ref, sel, 0, xs));
    CHECK(d.historySize() == 1);

    // "+3" into the mixed frame field: 10 and 30 become 13 and 33, one step.
    std::vector<int> fs;
    for (const KeyRef& k : sel)
        fs.push_back(
            int(ui::relativeTo(float(editor::key(d, ref, k)->frame), rel, 0, editor::kMaxTimelineFrame, true)));
    auto moved = editor::setKeyFrames(d, ref, sel, fs, "timeline.kframe");
    d.endMerge();
    CHECK(moved && *moved == sel && ks[0].frame == 13 && ks[2].frame == 33 && ks[1].frame == 20 &&
          d.historySize() == 2);
    // A drag merges: frames step by step under one merge key are one step.
    CHECK(editor::setKeyFrames(d, ref, sel, {14, 34}, "timeline.kframe") &&
          editor::setKeyFrames(d, ref, sel, {15, 35}, "timeline.kframe"));
    d.endMerge();
    CHECK(ks[0].frame == 15 && ks[2].frame == 35 && d.historySize() == 3);
    // Past the key that stays: the order changes, the addresses follow.
    moved = editor::setKeyFrames(d, ref, sel, {25, 35});
    CHECK(moved && (*moved == std::vector<KeyRef>{{0, 1}, {0, 2}}) && ks[0].frame == 20 && ks[1].frame == 25 &&
          ks[1].value[0] == 4);
    CHECK(d.historySize() == 4);
    // Refused, no step: onto the key that stays, two on one frame, out of range.
    CHECK(!editor::setKeyFrames(d, ref, *moved, {20, 40}) && !editor::setKeyFrames(d, ref, *moved, {40, 40}));
    CHECK(!editor::setKeyFrames(d, ref, *moved, {-1, 35}) && !editor::setKeyFrames(d, ref, *moved, {25, 35}));
    CHECK(d.historySize() == 4 && ks[1].frame == 25 && ks[2].frame == 35);

    // One curve for them all, one step; then not mixed.
    CHECK(editor::setKeysInterp(d, ref, *moved, splash::Interp::Step) && d.historySize() == 5);
    CHECK(ks[1].interp == splash::Interp::Step && ks[2].interp == splash::Interp::Step &&
          ks[0].interp == splash::Interp::Linear);
    shown = editor::keysShown(d, ref, *moved);
    CHECK(shown && !shown->interpMixed && shown->interp == splash::Interp::Step);
    const auto mix = editor::keysShown(d, ref, {{0, 0}, {0, 1}});  // Linear and Step
    CHECK(mix && mix->interpMixed);
    // Undo takes the whole multi-key edits back one at a time.
    CHECK(d.undo() && ks[1].interp == splash::Interp::Linear && ks[2].interp == splash::Interp::Linear);
}

// Copy and paste at the scrub head: keys land in the track with their type
// and target, events come along, one step; limits refuse the whole paste.
void testTimelineClipboard() {
    using splash::TrackType;
    splash::Scene sc;
    splash::Cutscene cs;
    cs.name = "intro";
    cs.tracks.push_back(trackOf(TrackType::ObjectPosition, {{10, 1}, {20, 2}}));
    cs.tracks.push_back(trackOf(TrackType::ObjectRotation, {{15, 3}, {100, 4}}));
    cs.audioEvents.push_back({});
    cs.audioEvents[0].frame = 12;
    cs.audioEvents[0].clip = "bell";
    cs.audioEvents[0].volume = 80;
    sc.cutscenes.push_back(cs);
    splash::Cutscene other;
    other.name = "outro";
    other.tracks.push_back(trackOf(TrackType::ObjectRotation, {}));
    sc.cutscenes.push_back(other);
    editor::Document d;
    d.reset(sc);
    const editor::SeqRef ref{editor::SeqKind::Cutscene, 0};

    editor::Selection sel{{{0, 0}, {0, 1}, {1, 0}}, {0}, {}};
    const editor::TimelineClipboard clip = editor::copySelection(d, ref, sel);
    CHECK(clip.keys.size() == 3 && clip.audio.size() == 1 && clip.skin.empty());
    CHECK(clip.keys[0].key.frame == 0 && clip.keys[1].key.frame == 10 && clip.keys[2].key.frame == 5);
    CHECK(clip.audio[0].frame == 2 && clip.audio[0].volume == 80);

    size_t h = d.historySize();
    int skipped = -1;
    auto pasted = editor::pasteClipboard(d, ref, clip, 50, &skipped);
    CHECK(pasted && skipped == 0 && d.historySize() == h + 1);
    CHECK(pasted && pasted->size() == 4);
    const auto& t0 = editor::seqTracks(d, ref)->at(0).keyframes;
    CHECK(t0.size() == 4 && t0[2].frame == 50 && t0[3].frame == 60 && near3(t0[3].value, 2, 4, 0));
    CHECK(editor::seqTracks(d, ref)->at(1).keyframes[1].frame == 55);
    CHECK(editor::seqAudio(d, ref)->size() == 2 && editor::seqAudio(d, ref)->at(1).frame == 52);
    // The pasted keys are the selection afterwards.
    for (const editor::KeyRef& k : pasted->keys) CHECK(editor::key(d, ref, k) && editor::key(d, ref, k)->frame >= 50);
    // On a frame that has a key, the pasted key replaces it.
    CHECK(d.undo());
    auto over = editor::pasteClipboard(d, ref, clip, 90);  // the rotation key lands on 95; position on 90, 100
    CHECK(over && editor::seqTracks(d, ref)->at(1).keyframes.size() == 3);
    CHECK(d.undo());
    auto onto = editor::pasteClipboard(d, ref, clip, 95);  // rotation key at 100 replaced
    CHECK(onto && editor::seqTracks(d, ref)->at(1).keyframes.size() == 2 &&
          near3(editor::seqTracks(d, ref)->at(1).keyframes[1].value, 3, 6, 0));
    CHECK(d.undo());
    // Past the last frame: refused, no step.
    h = d.historySize();
    CHECK(!editor::pasteClipboard(d, ref, clip, editor::kMaxTimelineFrame - 5) && d.historySize() == h);
    // Into another cutscene: the rotation key goes to its rotation track (the
    // position keys get a track of their own: testTimelinePasteAddsTrack).
    const editor::SeqRef out{editor::SeqKind::Cutscene, 1};
    auto there = editor::pasteClipboard(d, out, clip, 0, &skipped);
    CHECK(there && skipped == 0 && there->keys.size() == 3 && there->audio.size() == 1);
    CHECK(editor::seqTracks(d, out)->at(0).keyframes.size() == 1 &&
          editor::seqTracks(d, out)->at(0).keyframes[0].frame == 5);
    CHECK(d.undo());
    // A track at 64 keys takes no more.
    for (int i = 0; i < editor::kMaxTimelineKeys - 2; ++i)
        CHECK(editor::addKey(d, ref, 0, 200 + i, editor::KeyValue{0, 0, 0}));
    h = d.historySize();
    CHECK(!editor::pasteClipboard(d, ref, clip, 1000) && d.historySize() == h);
}

// Pasting a key into a sequence without its track adds the track in the same
// undo step; a camera key has no track to go to in an animation; the tracks
// stay within the runtime's limit (eight for an animation).
void testTimelinePasteAddsTrack() {
    using splash::TrackType;
    splash::Scene sc;
    splash::Cutscene cs;
    cs.name = "intro";
    cs.tracks.push_back(trackOf(TrackType::ObjectPosition, {{10, 1}, {20, 2}}));
    splash::CutsceneTrack cam = trackOf(TrackType::CameraPosition, {{30, 5}});
    cam.target = "";
    cs.tracks.push_back(cam);
    sc.cutscenes.push_back(cs);
    splash::Cutscene empty;
    empty.name = "outro";
    sc.cutscenes.push_back(empty);
    splash::Animation an;
    an.name = "wave";
    sc.animations.push_back(an);
    editor::Document d;
    d.reset(sc);
    const editor::SeqRef ref{editor::SeqKind::Cutscene, 0};
    const editor::SeqRef out{editor::SeqKind::Cutscene, 1};
    const editor::SeqRef anim{editor::SeqKind::Animation, 0};
    const editor::TimelineClipboard clip = editor::copySelection(d, ref, {{{0, 0}, {0, 1}, {1, 0}}, {}, {}});
    CHECK(clip.keys.size() == 3);

    // An empty cutscene: both tracks are added, keys in place, one step.
    size_t h = d.historySize();
    int skipped = -1;
    auto pasted = editor::pasteClipboard(d, out, clip, 40, &skipped);
    CHECK(pasted && skipped == 0 && pasted->keys.size() == 3 && d.historySize() == h + 1);
    const auto* tracks = editor::seqTracks(d, out);
    CHECK(tracks->size() == 2);
    if (tracks->size() == 2) {
        CHECK(tracks->at(0).type == TrackType::ObjectPosition && tracks->at(0).target == "A");
        CHECK(tracks->at(0).keyframes.size() == 2 && tracks->at(0).keyframes[0].frame == 40 &&
              tracks->at(0).keyframes[1].frame == 50);
        CHECK(near3(tracks->at(0).keyframes[1].value, 2, 4, 0));
        CHECK(tracks->at(1).type == TrackType::CameraPosition && tracks->at(1).target.empty());
        CHECK(tracks->at(1).keyframes.size() == 1 && tracks->at(1).keyframes[0].frame == 60);
    }
    for (const editor::KeyRef& k : pasted ? pasted->keys : std::vector<editor::KeyRef>())
        CHECK(editor::key(d, out, k) && editor::key(d, out, k)->frame >= 40);
    // One undo takes the keys and the added tracks back.
    CHECK(d.undo() && editor::seqTracks(d, out)->empty());
    // Pasting again finds the tracks the first paste added.
    CHECK(d.redo() && editor::pasteClipboard(d, out, clip, 100) && editor::seqTracks(d, out)->size() == 2 &&
          editor::seqTracks(d, out)->at(0).keyframes.size() == 4);

    // An animation has no camera tracks: the position track is added, the camera key skipped.
    auto inAnim = editor::pasteClipboard(d, anim, clip, 0, &skipped);
    CHECK(inAnim && skipped == 1 && inAnim->keys.size() == 2);
    CHECK(editor::seqTracks(d, anim)->size() == 1 &&
          editor::seqTracks(d, anim)->at(0).type == TrackType::ObjectPosition);
    CHECK(d.undo());
    // Only a camera key: nothing can land, refused with no step.
    editor::TimelineClipboard camOnly;
    camOnly.keys = {clip.keys[2]};
    h = d.historySize();
    CHECK(!editor::pasteClipboard(d, anim, camOnly, 0, &skipped) && skipped == 1 && d.historySize() == h);

    // An animation stays at the runtime's eight tracks (animation.hh MAX_ANIM_TRACKS) while a
    // cutscene takes sixteen: a full one takes no ninth by paste, refused with no step.
    CHECK(editor::maxTracks(editor::SeqKind::Animation) == 8 && editor::maxTracks(editor::SeqKind::Cutscene) == 16);
    for (int i = 0; i < 8; ++i) CHECK(editor::addTrack(d, anim, TrackType::ObjectActive, "T" + std::to_string(i)) == i);
    CHECK(editor::addTrack(d, anim, TrackType::ObjectActive, "T8") == -1);
    h = d.historySize();
    CHECK(!editor::pasteClipboard(d, anim, clip, 0) && d.historySize() == h && editor::seqTracks(d, anim)->size() == 8);
}

// A skin event whose object or clip is gone is a problem the export refuses,
// and the timeline draws it red with that problem in its tooltip.
void testTimelineSkinEventProblem() {
    namespace fs = std::filesystem;
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "skin";
    splash::Scene sc = splash::loadScene(project / "skin.scene");
    editor::Document d;
    d.reset(sc, project);
    std::vector<editor::SkinTarget> targets = editor::skinTargets(d);
    CHECK(targets.size() == 1);
    splash::SkinAnimEvent e;
    e.object = "Arm";
    e.clip = "raise";
    CHECK(editor::skinEventProblem(targets, e).empty());
    e.clip = "wave";
    const std::string noClip = editor::skinEventProblem(targets, e);
    CHECK(noClip.find("'Arm' has no clip named 'wave'") != std::string::npos);
    e.clip = "raise";
    e.object = "Leg";
    CHECK(editor::skinEventProblem(targets, e).find("No active skinned object is named 'Leg'") != std::string::npos);
    // The object deleted (or made inactive): what was fine is now missing.
    e.object = "Arm";
    splash::Scene gone = sc;
    for (splash::Object& o : gone.objects)
        if (o.name == "Arm") o.active = false;
    d.reset(gone, project);
    CHECK(editor::skinEventProblem(editor::skinTargets(d), e).find("No active skinned object is named 'Arm'") !=
          std::string::npos);
    // Two of that name: the export cannot tell them apart.
    targets.push_back(targets[0]);
    CHECK(editor::skinEventProblem(targets, e).find("Two skinned objects are named 'Arm'") != std::string::npos);
}

// Audio and skin clip events: added, edited and limited as the exporter
// limits them (64 audio events in a cutscene, none in an animation, 16 skin
// events, volume 0..128, pan 0..127), one undo step each.
void testTimelineEvents() {
    namespace fs = std::filesystem;
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "skin";
    splash::Scene sc = splash::loadScene(project / "skin.scene");
    splash::Object bell = named("Bell");
    bell.audio = splash::AudioComponent{};
    bell.audio->clipName = "bell";
    sc.objects.push_back(bell);
    splash::Object off = named("Off");
    off.active = false;
    off.audio = splash::AudioComponent{};
    off.audio->clipName = "muted";
    sc.objects.push_back(off);
    splash::Cutscene cs;
    cs.name = "intro";
    sc.cutscenes.push_back(cs);
    splash::Animation an;
    an.name = "wave";
    sc.animations.push_back(an);
    editor::Document d;
    d.reset(sc, project);
    const editor::SeqRef ref{editor::SeqKind::Cutscene, 0};
    const editor::SeqRef aref{editor::SeqKind::Animation, 0};

    // What the add menus list: the export's clip table and skinned objects' clip names.
    CHECK(editor::audioClips(d) == std::vector<std::string>({"bell"}));
    const std::vector<editor::SkinTarget> skins = editor::skinTargets(d);
    CHECK(skins.size() == 1 && skins[0].object == "Arm" &&
          skins[0].clips == std::vector<std::string>({"bend", "raise"}));

    size_t h = d.historySize();
    CHECK(editor::addAudioEvent(d, ref, 30, "bell") == 0);
    CHECK(d.historySize() == h + 1);
    const splash::CutsceneAudioEvent& a = editor::seqAudio(d, ref)->at(0);
    CHECK(a.frame == 30 && a.clip == "bell" && a.volume == 100 && a.pan == 64);
    CHECK(editor::addAudioEvent(d, ref, 30, "") == -1);
    CHECK(editor::addAudioEvent(d, aref, 30, "bell") == -1);  // animations have no audio
    CHECK(editor::addAudioEvent(d, ref, 99999, "bell") == 1 &&
          editor::seqAudio(d, ref)->at(1).frame == editor::kMaxTimelineFrame);
    CHECK(d.undo() && editor::seqAudio(d, ref)->size() == 1);
    // Volume and pan are clamped to what the runtime reads; no change, no step.
    splash::CutsceneAudioEvent ev = editor::seqAudio(d, ref)->at(0);
    ev.volume = 500;
    ev.pan = -3;
    CHECK(editor::setAudioEvent(d, ref, 0, ev));
    CHECK(editor::seqAudio(d, ref)->at(0).volume == editor::kMaxEventVolume &&
          editor::seqAudio(d, ref)->at(0).pan == 0);
    h = d.historySize();
    CHECK(!editor::setAudioEvent(d, ref, 0, editor::seqAudio(d, ref)->at(0)) && d.historySize() == h);
    ev.clip = "";
    CHECK(!editor::setAudioEvent(d, ref, 0, ev) && !editor::setAudioEvent(d, ref, 4, editor::seqAudio(d, ref)->at(0)));
    CHECK(d.undo() && editor::seqAudio(d, ref)->at(0).volume == 100);
    // 64 at most.
    for (int i = 1; i < editor::kMaxAudioEvents; ++i) CHECK(editor::addAudioEvent(d, ref, i, "bell") == i);
    CHECK(editor::addAudioEvent(d, ref, 0, "bell") == -1);

    // Skin clip events, in cutscenes and animations; 16 at most.
    h = d.historySize();
    CHECK(editor::addSkinEvent(d, aref, 12, "Arm", "raise") == 0 && d.historySize() == h + 1);
    CHECK(editor::addSkinEvent(d, aref, 12, "", "raise") == -1 && editor::addSkinEvent(d, aref, 12, "Arm", "") == -1);
    splash::SkinAnimEvent se = editor::seqSkin(d, aref)->at(0);
    CHECK(se.frame == 12 && se.object == "Arm" && se.clip == "raise" && !se.loop);
    se.loop = true;
    se.clip = "bend";
    CHECK(editor::setSkinEvent(d, aref, 0, se) && editor::seqSkin(d, aref)->at(0).loop &&
          editor::seqSkin(d, aref)->at(0).clip == "bend");
    CHECK(!editor::setSkinEvent(d, aref, 0, se));
    CHECK(d.undo() && !editor::seqSkin(d, aref)->at(0).loop);
    for (int i = 0; i < editor::kMaxSkinEvents; ++i) CHECK(editor::addSkinEvent(d, ref, i, "Arm", "bend") == i);
    CHECK(editor::addSkinEvent(d, ref, 0, "Arm", "bend") == -1);
    // Moved with a selection and deleted, one step each, then saved and loaded back.
    auto moved = editor::moveSelection(d, ref, {{}, {0}, {3}}, 7);
    CHECK(moved && editor::seqAudio(d, ref)->at(0).frame == 37 && editor::seqSkin(d, ref)->at(3).frame == 10);
    CHECK(editor::deleteSelection(d, ref, {{}, {1, 2}, {0}}) == 3);
    const fs::path dir = g_outDir / "timeline_events";
    fs::create_directories(dir);
    splash::saveScene(d.scene(), dir / "t.scene");
    splash::Scene back = splash::loadScene(dir / "t.scene");
    CHECK(back.cutscenes[0].audioEvents.size() == size_t(editor::kMaxAudioEvents - 2));
    CHECK(back.cutscenes[0].audioEvents[0].frame == 37 && back.cutscenes[0].audioEvents[0].clip == "bell");
    CHECK(back.cutscenes[0].skinEvents.size() == size_t(editor::kMaxSkinEvents - 1) &&
          back.cutscenes[0].skinEvents[2].frame == 10);
    CHECK(back.animations[0].skinEvents.size() == 1 && back.animations[0].skinEvents[0].clip == "raise");
}

TEST(Timeline, testTimelineSample) { testTimelineSample(); }
TEST(Timeline, testTimelineEdit) { testTimelineEdit(); }
TEST(Timeline, testTimelineRenameDelete) { testTimelineRenameDelete(); }
TEST(Timeline, testTimelineShownAfterRemove) { testTimelineShownAfterRemove(); }
TEST(Timeline, testTimelineSelection) { testTimelineSelection(); }
TEST(Timeline, testTimelineKeyAtClick) { testTimelineKeyAtClick(); }
TEST(Timeline, testTimelineZoomPan) { testTimelineZoomPan(); }
TEST(Timeline, testTimelinePreviewEye) { testTimelinePreviewEye(); }
TEST(Timeline, testTimelineMultiKeyEdit) { testTimelineMultiKeyEdit(); }
TEST(Timeline, testTimelineClipboard) { testTimelineClipboard(); }
TEST(Timeline, testTimelineEvents) { testTimelineEvents(); }
TEST(Timeline, testTimelinePasteAddsTrack) { testTimelinePasteAddsTrack(); }
TEST(Timeline, testTimelineSkinEventProblem) { testTimelineSkinEventProblem(); }
