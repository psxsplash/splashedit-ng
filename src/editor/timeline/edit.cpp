#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <span>

#include "blocks.hh"
#include "editor/document.hh"
#include "editor/gizmo.hh"
#include "editor/lua_editor.hh"
#include "editor/player_view.hh"
#include "editor/timeline.hh"
#include "editor/timeline/internal.hh"
#include "path.hh"
#include "splashpack.hh"
#include "timelineevents.hh"
#include "ui/list_reorder.hh"

namespace editor {

using namespace timeline_detail;
using splash::CutsceneTrack;
using splash::Interp;
using splash::Keyframe;
using splash::TrackType;

// Edits. Every one snapshots the scene's cutscenes and animations before and
// after; they are small (the runtime caps them at 16 x 16 tracks x 64 keys).

namespace {

// The fields a timeline edits; `audio` is null for an animation.
struct SeqMut {
    int* length;
    std::vector<CutsceneTrack>* tracks;
    std::vector<splash::CutsceneAudioEvent>* audio;
    std::vector<splash::SkinAnimEvent>* skin;
};

// Runs `fn` on a copy of the sequence; when it returns true the copy goes in as one step.
template <class F>
bool editSeq(Document& doc, SeqRef ref, F&& fn, const std::string& mergeKey = {}) {
    if (!valid(doc, ref)) return false;
    std::vector<splash::Cutscene> cs = doc.scene().cutscenes;
    std::vector<splash::Animation> as = doc.scene().animations;
    SeqMut m = ref.kind == SeqKind::Cutscene
                   ? SeqMut{&cs[size_t(ref.index)].durationFrames, &cs[size_t(ref.index)].tracks,
                            &cs[size_t(ref.index)].audioEvents, &cs[size_t(ref.index)].skinEvents}
                   : SeqMut{&as[size_t(ref.index)].durationFrames, &as[size_t(ref.index)].tracks, nullptr,
                            &as[size_t(ref.index)].skinEvents};
    if (!fn(m)) return false;
    doc.execute(std::make_unique<TimelineCommand>(doc.scene().cutscenes, doc.scene().animations, std::move(cs),
                                                  std::move(as), mergeKey),
                !mergeKey.empty());
    return true;
}

bool trackOk(const SeqMut& m, int track) { return track >= 0 && track < int(m.tracks->size()); }

bool keyOk(const SeqMut& m, KeyRef k) {
    return trackOk(m, k.track) && k.key >= 0 && k.key < int((*m.tracks)[size_t(k.track)].keyframes.size());
}

bool frameOk(int f) { return f >= 0 && f <= kMaxTimelineFrame; }

// Puts each of `keys` on its frame in `to` (as `keys`) in place; false (the
// copy half done, so dropped) when one leaves the frame range, two land on one
// frame or one lands on a key that stays. `result` gets the keys' new
// addresses in the order given.
bool placeKeysIn(SeqMut& m, const std::vector<KeyRef>& keys, const std::vector<int>& to, std::vector<KeyRef>& result) {
    if (to.size() != keys.size()) return false;
    std::map<KeyRef, int> moving;
    for (size_t j = 0; j < keys.size(); ++j) {
        if (!keyOk(m, keys[j])) return false;
        const auto [it, fresh] = moving.emplace(keys[j], to[j]);
        if (!fresh && it->second != to[j]) return false;
    }
    result.assign(keys.size(), KeyRef{});
    std::set<int> tracksTouched;
    for (const auto& [k, f] : moving) tracksTouched.insert(k.track);
    for (int ti : tracksTouched) {
        std::vector<Keyframe>& ks = (*m.tracks)[size_t(ti)].keyframes;
        // Each key with its old index, so the new order can be traced back.
        std::vector<std::pair<Keyframe, int>> tagged;
        std::multiset<int> frames;
        for (int i = 0; i < int(ks.size()); ++i) {
            Keyframe k = ks[size_t(i)];
            if (const auto it = moving.find({ti, i}); it != moving.end()) {
                k.frame = it->second;
                if (!frameOk(k.frame)) return false;
            }
            frames.insert(k.frame);
            tagged.push_back({std::move(k), i});
        }
        for (const auto& [k, i] : tagged)
            if (moving.count({ti, i}) && frames.count(k.frame) > 1) return false;
        std::stable_sort(tagged.begin(), tagged.end(),
                         [](const auto& a, const auto& b) { return a.first.frame < b.first.frame; });
        ks.clear();
        for (int n = 0; n < int(tagged.size()); ++n) {
            ks.push_back(tagged[size_t(n)].first);
            for (size_t j = 0; j < keys.size(); ++j)
                if (keys[j].track == ti && keys[j].key == tagged[size_t(n)].second) result[j] = {ti, n};
        }
    }
    return true;
}

// Moves `keys` by `delta` in place, as placeKeysIn().
bool moveKeysIn(SeqMut& m, const std::vector<KeyRef>& keys, int delta, std::vector<KeyRef>& result) {
    std::vector<int> to;
    for (const KeyRef& k : keys) {
        if (!keyOk(m, k)) return false;
        to.push_back((*m.tracks)[size_t(k.track)].keyframes[size_t(k.key)].frame + delta);
    }
    return placeKeysIn(m, keys, to, result);
}

// The selection's events that exist, each once.
std::set<int> eventsOk(const std::vector<int>& idx, size_t n) {
    std::set<int> out;
    for (int i : idx)
        if (i >= 0 && i < int(n)) out.insert(i);
    return out;
}

}  // namespace

std::optional<SeqRef> addSequence(Document& doc, SeqKind kind, const std::string& name) {
    auto taken = [&](const std::string& n) {
        if (kind == SeqKind::Cutscene)
            return std::any_of(doc.scene().cutscenes.begin(), doc.scene().cutscenes.end(),
                               [&](auto& c) { return c.name == n; });
        return std::any_of(doc.scene().animations.begin(), doc.scene().animations.end(),
                           [&](auto& a) { return a.name == n; });
    };
    const std::string base = name.empty() ? (kind == SeqKind::Cutscene ? "cutscene" : "animation") : name;
    std::string n = base;
    for (int i = 2; taken(n); ++i) n = base + " (" + std::to_string(i) + ")";
    std::vector<splash::Cutscene> cs = doc.scene().cutscenes;
    std::vector<splash::Animation> as = doc.scene().animations;
    SeqRef ref{kind, -1};
    if (kind == SeqKind::Cutscene) {
        cs.push_back({});
        cs.back().name = n;
        ref.index = int(cs.size()) - 1;
    } else {
        as.push_back({});
        as.back().name = n;
        ref.index = int(as.size()) - 1;
    }
    doc.execute(std::make_unique<TimelineCommand>(doc.scene().cutscenes, doc.scene().animations, std::move(cs),
                                                  std::move(as), std::string()));
    return ref;
}

// String.Substring's count, as splashpack.cpp's truncateUtf16: UTF-16 code
// units, so a character outside the BMP counts two.
static int utf16Units(const std::string& s) {
    int n = 0;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = uint8_t(s[i]);
        const size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        n += len == 4 ? 2 : 1;
        i += len;
    }
    return n;
}

std::string seqNameProblem(const Document& doc, SeqRef ref, const std::string& name) {
    if (!valid(doc, ref)) return "No such sequence";
    const bool cs = ref.kind == SeqKind::Cutscene;
    if (name.empty()) return "A name is needed: Lua plays it by name";
    if (utf16Units(name) > kMaxSeqName)
        return "At most " + std::to_string(kMaxSeqName) + " characters (the runtime's limit)";
    const int n = cs ? int(doc.scene().cutscenes.size()) : int(doc.scene().animations.size());
    for (int i = 0; i < n; ++i)
        if (i != ref.index && *seqName(doc, {ref.kind, i}) == name)
            return std::string("Another ") + (cs ? "cutscene" : "animation") + " is named '" + name + "'";
    return {};
}

int addTrack(Document& doc, SeqRef ref, TrackType type, const std::string& target) {
    int added = -1;
    editSeq(doc, ref, [&](SeqMut& m) {
        if (!allowedIn(ref.kind, type)) return false;
        if (needsTarget(type) && target.empty()) return false;
        if (int(m.tracks->size()) >= maxTracks(ref.kind)) return false;
        const std::string t = needsTarget(type) ? target : std::string();
        for (const CutsceneTrack& tr : *m.tracks)
            if (tr.type == type && tr.target == t) return false;
        CutsceneTrack tr;
        tr.type = type;
        tr.target = t;
        m.tracks->push_back(std::move(tr));
        added = int(m.tracks->size()) - 1;
        return true;
    });
    return added;
}

int addFollowPathTrack(Document& doc, SeqRef ref, const std::string& target, const std::string& path) {
    int added = -1;
    editSeq(doc, ref, [&](SeqMut& m) {
        if (ref.kind == SeqKind::Animation && target.empty()) return false;  // animations have no camera
        if (int(m.tracks->size()) >= maxTracks(ref.kind)) return false;
        for (const CutsceneTrack& tr : *m.tracks)
            if (tr.type == TrackType::FollowPath && tr.target == target) return false;
        CutsceneTrack tr;
        tr.type = TrackType::FollowPath;
        tr.target = target;
        tr.path = path;
        m.tracks->push_back(std::move(tr));
        added = int(m.tracks->size()) - 1;
        return true;
    });
    return added;
}

namespace timeline_detail {
bool replaceTrackAxes(Document& doc, SeqRef ref, int track, uint8_t keepAxes, bool relative, const KeyValue& shift) {
    return editSeq(doc, ref, [&](SeqMut& m) {
        if (!trackOk(m, track)) return false;
        CutsceneTrack& t = (*m.tracks)[size_t(track)];
        t.keepAxes = keepAxes;
        t.relative = relative;
        for (Keyframe& k : t.keyframes)
            for (size_t i = 0; i < 3; ++i) k.value[i] += shift[i];
        return true;
    });
}
}  // namespace timeline_detail

bool setTrackPath(Document& doc, SeqRef ref, int track, const std::string& path) {
    return editSeq(doc, ref, [&](SeqMut& m) {
        if (!trackOk(m, track)) return false;
        CutsceneTrack& t = (*m.tracks)[size_t(track)];
        if (t.type != TrackType::FollowPath || t.path == path) return false;
        t.path = path;
        return true;
    });
}

std::vector<std::string> pathNames(const Document& doc) {
    std::vector<std::string> out;
    for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
        if (fo.activeInHierarchy && fo.object->path) out.push_back(fo.object->name);
    return out;
}

bool removeTrack(Document& doc, SeqRef ref, int track) {
    return editSeq(doc, ref, [&](SeqMut& m) {
        if (!trackOk(m, track)) return false;
        m.tracks->erase(m.tracks->begin() + track);
        return true;
    });
}

bool moveTrack(Document& doc, SeqRef ref, int from, int to) {
    return editSeq(doc, ref, [&](SeqMut& m) { return ui::moveItem(*m.tracks, from, to); });
}

TrackIds trackIds(const std::vector<CutsceneTrack>& tracks) {
    TrackIds ids;
    for (const CutsceneTrack& t : tracks) ids.emplace_back(t.type, t.target);
    return ids;
}

Selection followTracks(Selection sel, const TrackIds& before, const TrackIds& after) {
    if (before == after) return sel;
    auto at = [&](int i) {
        if (i >= int(before.size())) return i;  // picked in a track added since
        const auto& id = before[size_t(i)];
        const bool inRange = i < int(after.size());
        if (inRange && after[size_t(i)] == id) return i;
        const auto it = std::find(after.begin(), after.end(), id);
        if (it != after.end()) return int(it - after.begin());
        // Not there: retargeted in place when what is there now is new, else gone.
        const bool retargeted = inRange && before.size() == after.size() &&
                                std::find(before.begin(), before.end(), after[size_t(i)]) == before.end();
        return retargeted ? i : -1;
    };
    for (KeyRef& k : sel.keys) k.track = at(k.track);
    std::erase_if(sel.keys, [](const KeyRef& k) { return k.track < 0; });
    return sel;
}

bool setTrackTarget(Document& doc, SeqRef ref, int track, const std::string& target) {
    return editSeq(doc, ref, [&](SeqMut& m) {
        if (!trackOk(m, track) || target.empty()) return false;
        CutsceneTrack& t = (*m.tracks)[size_t(track)];
        if (!needsTarget(t.type) || t.target == target) return false;
        for (const CutsceneTrack& o : *m.tracks)
            if (o.type == t.type && o.target == target) return false;
        t.target = target;
        return true;
    });
}

int duplicateTrack(Document& doc, SeqRef ref, int track, const std::string& target) {
    int added = -1;
    editSeq(doc, ref, [&](SeqMut& m) {
        if (!trackOk(m, track) || target.empty()) return false;
        if (int(m.tracks->size()) >= maxTracks(ref.kind)) return false;
        CutsceneTrack copy = (*m.tracks)[size_t(track)];
        if (!needsTarget(copy.type) || copy.target == target) return false;
        for (const CutsceneTrack& o : *m.tracks)
            if (o.type == copy.type && o.target == target) return false;
        copy.target = target;
        m.tracks->push_back(std::move(copy));
        added = int(m.tracks->size()) - 1;
        return true;
    });
    return added;
}

std::vector<std::string> targetsFor(const Document& doc, TrackType type) {
    std::vector<std::string> out;
    if (!needsTarget(type)) return out;
    const int ti = int(type);
    if (ti >= 5 && ti <= 9) {
        for (const splash::UICanvas& c : doc.scene().canvases) {
            if (type == TrackType::UICanvasVisible)
                out.push_back(c.name);
            else
                for (const splash::UIElement& e : c.elements) out.push_back(c.name + "/" + e.name);
        }
        return out;
    }
    if (type == TrackType::ParticleEvent) return particleEmitters(doc);
    const bool light = splash::isLightTrack(type);
    for (const splash::FlatObject& fo : splash::flatten(doc.scene())) {
        // What the export ships: nothing that is off or under an off parent.
        if (!fo.activeInHierarchy) continue;
        if (light ? (fo.object->light && fo.object->light->runtime) : bool(fo.object->mesh))
            out.push_back(fo.object->name);
    }
    return out;
}

std::optional<KeyRef> addKey(Document& doc, SeqRef ref, int track, int frame, std::optional<KeyValue> value) {
    frame = std::clamp(frame, 0, kMaxTimelineFrame);
    // Sampled before the edit: the value the track has there now.
    const std::vector<CutsceneTrack>* now = seqTracks(doc, ref);
    if (!now || track < 0 || track >= int(now->size())) return std::nullopt;
    // The authored curve, not the runtime's rounding of it: the new key reads
    // as the values the user typed (the export rounds it the same way anyway).
    const CutsceneTrack& cur = (*now)[size_t(track)];
    const bool event = isEventTrack(cur.type);
    // An event track's key is a command, not a value along a curve: a new one plays.
    const KeyValue v = value   ? *value
                       : event ? KeyValue(defaultCommandKey(doc, cur.type))
                               : authoredAt(doc, cur, float(frame));
    std::optional<KeyRef> added;
    editSeq(doc, ref, [&](SeqMut& m) {
        std::vector<Keyframe>& keys = (*m.tracks)[size_t(track)].keyframes;
        if (int(keys.size()) >= kMaxTimelineKeys) return false;
        if (std::any_of(keys.begin(), keys.end(), [&](const Keyframe& k) { return k.frame == frame; })) return false;
        Keyframe k;
        k.frame = frame;
        k.value = v;
        // On/off tracks have no curve; the runtime ignores it. Event keys are
        // written as Step, as the export packs them.
        k.interp = event ? Interp::Step : Interp::Linear;
        auto at =
            std::upper_bound(keys.begin(), keys.end(), frame, [](int f, const Keyframe& e) { return f < e.frame; });
        at = keys.insert(at, std::move(k));
        added = KeyRef{track, int(at - keys.begin())};
        return true;
    });
    return added;
}

std::optional<KeyRef> keyAtOrAdd(Document& doc, SeqRef ref, int track, int frame) {
    frame = std::clamp(frame, 0, kMaxTimelineFrame);
    const std::vector<CutsceneTrack>* tracks = seqTracks(doc, ref);
    if (!tracks || track < 0 || track >= int(tracks->size())) return std::nullopt;
    const std::vector<Keyframe>& ks = (*tracks)[size_t(track)].keyframes;
    for (int k = 0; k < int(ks.size()); ++k)
        if (ks[size_t(k)].frame == frame) return KeyRef{track, k};
    return addKey(doc, ref, track, frame);
}

std::optional<std::vector<KeyRef>> moveKeys(Document& doc, SeqRef ref, const std::vector<KeyRef>& keys, int delta,
                                            const std::string& mergeKey) {
    std::optional<std::vector<KeyRef>> out;
    editSeq(
        doc, ref,
        [&](SeqMut& m) {
            if (keys.empty()) return false;
            std::vector<KeyRef> result;
            if (!moveKeysIn(m, keys, delta, result)) return false;
            out = std::move(result);
            return true;
        },
        mergeKey);
    return out;
}

std::optional<Selection> moveSelection(Document& doc, SeqRef ref, const Selection& sel, int delta,
                                       const std::string& mergeKey) {
    std::optional<Selection> out;
    editSeq(
        doc, ref,
        [&](SeqMut& m) {
            if (sel.empty() || delta == 0) return false;
            Selection result = sel;
            if (!sel.keys.empty() && !moveKeysIn(m, sel.keys, delta, result.keys)) return false;
            if (!sel.audio.empty()) {
                if (!m.audio) return false;
                const std::set<int> ok = eventsOk(sel.audio, m.audio->size());
                if (ok.size() != std::set<int>(sel.audio.begin(), sel.audio.end()).size()) return false;
                for (int i : ok) {
                    int& f = (*m.audio)[size_t(i)].frame;
                    if (!frameOk(f + delta)) return false;
                    f += delta;
                }
            }
            if (!sel.skin.empty()) {
                const std::set<int> ok = eventsOk(sel.skin, m.skin->size());
                if (ok.size() != std::set<int>(sel.skin.begin(), sel.skin.end()).size()) return false;
                for (int i : ok) {
                    int& f = (*m.skin)[size_t(i)].frame;
                    if (!frameOk(f + delta)) return false;
                    f += delta;
                }
            }
            out = std::move(result);
            return true;
        },
        mergeKey);
    return out;
}

int deleteSelection(Document& doc, SeqRef ref, const Selection& sel) {
    int removed = 0;
    editSeq(doc, ref, [&](SeqMut& m) {
        std::set<KeyRef> gone;
        for (const KeyRef& k : sel.keys)
            if (keyOk(m, k)) gone.insert(k);
        const std::set<int> audio = m.audio ? eventsOk(sel.audio, m.audio->size()) : std::set<int>();
        const std::set<int> skin = eventsOk(sel.skin, m.skin->size());
        if (gone.empty() && audio.empty() && skin.empty()) return false;
        // Back to front, so earlier indices stay valid.
        for (auto it = gone.rbegin(); it != gone.rend(); ++it) {
            std::vector<Keyframe>& ks = (*m.tracks)[size_t(it->track)].keyframes;
            ks.erase(ks.begin() + it->key);
        }
        for (auto it = audio.rbegin(); it != audio.rend(); ++it) m.audio->erase(m.audio->begin() + *it);
        for (auto it = skin.rbegin(); it != skin.rend(); ++it) m.skin->erase(m.skin->begin() + *it);
        removed = int(gone.size() + audio.size() + skin.size());
        return true;
    });
    return removed;
}

TimelineClipboard copySelection(const Document& doc, SeqRef ref, const Selection& sel) {
    TimelineClipboard clip;
    const std::vector<CutsceneTrack>* tracks = seqTracks(doc, ref);
    if (!tracks) return clip;
    int first = std::numeric_limits<int>::max();
    for (const KeyRef& k : std::set<KeyRef>(sel.keys.begin(), sel.keys.end()))
        if (const Keyframe* kf = key(doc, ref, k)) {
            const CutsceneTrack& t = (*tracks)[size_t(k.track)];
            clip.keys.push_back({t.type, t.target, *kf, t.keepAxes, t.relative});
            first = std::min(first, kf->frame);
        }
    if (const auto* audio = seqAudio(doc, ref))
        for (int i : eventsOk(sel.audio, audio->size())) {
            clip.audio.push_back((*audio)[size_t(i)]);
            first = std::min(first, clip.audio.back().frame);
        }
    const auto* skin = seqSkin(doc, ref);
    for (int i : eventsOk(sel.skin, skin->size())) {
        clip.skin.push_back((*skin)[size_t(i)]);
        first = std::min(first, clip.skin.back().frame);
    }
    for (auto& k : clip.keys) k.key.frame -= first;
    for (auto& a : clip.audio) a.frame -= first;
    for (auto& s : clip.skin) s.frame -= first;
    return clip;
}

std::optional<Selection> pasteClipboard(Document& doc, SeqRef ref, const TimelineClipboard& clip, int frame,
                                        int* skipped) {
    std::optional<Selection> out;
    int skip = 0;
    editSeq(doc, ref, [&](SeqMut& m) {
        skip = 0;
        // Keys: into the track with the same type and target, replacing a key on that frame.
        std::vector<std::pair<int, int>> placed;  // track, frame
        for (const TimelineClipboard::Key& ck : clip.keys) {
            auto t = std::find_if(m.tracks->begin(), m.tracks->end(), [&](const CutsceneTrack& tr) {
                return tr.type == ck.type && tr.target == ck.target;
            });
            if (t == m.tracks->end()) {
                // No track drives it here: add one, as addTrack() would.
                if (!allowedIn(ref.kind, ck.type) || (needsTarget(ck.type) && ck.target.empty())) {
                    ++skip;
                    continue;
                }
                if (int(m.tracks->size()) >= maxTracks(ref.kind)) return false;
                CutsceneTrack tr;
                tr.type = ck.type;
                tr.target = needsTarget(ck.type) ? ck.target : std::string();
                tr.keepAxes = ck.keepAxes;
                tr.relative = ck.relative;
                m.tracks->push_back(std::move(tr));
                t = m.tracks->end() - 1;
            }
            Keyframe k = ck.key;
            k.frame += frame;
            if (!frameOk(k.frame)) return false;
            std::vector<Keyframe>& ks = t->keyframes;
            auto same = std::find_if(ks.begin(), ks.end(), [&](const Keyframe& e) { return e.frame == k.frame; });
            if (same != ks.end()) {
                *same = k;
            } else {
                if (int(ks.size()) >= kMaxTimelineKeys) return false;
                ks.insert(std::upper_bound(ks.begin(), ks.end(), k.frame,
                                           [](int f, const Keyframe& e) { return f < e.frame; }),
                          k);
            }
            placed.push_back({int(t - m.tracks->begin()), k.frame});
        }
        Selection sel;
        // Inserting shifts indices: address the pasted keys once all are in.
        for (auto [ti, f] : placed) {
            const auto& ks = (*m.tracks)[size_t(ti)].keyframes;
            for (int i = 0; i < int(ks.size()); ++i)
                if (ks[size_t(i)].frame == f &&
                    std::find(sel.keys.begin(), sel.keys.end(), KeyRef{ti, i}) == sel.keys.end())
                    sel.keys.push_back({ti, i});
        }
        if (!clip.audio.empty()) {
            if (!m.audio) {
                skip += int(clip.audio.size());
            } else {
                if (int(m.audio->size() + clip.audio.size()) > kMaxAudioEvents) return false;
                for (splash::CutsceneAudioEvent a : clip.audio) {
                    a.frame += frame;
                    if (!frameOk(a.frame)) return false;
                    sel.audio.push_back(int(m.audio->size()));
                    m.audio->push_back(std::move(a));
                }
            }
        }
        if (!clip.skin.empty()) {
            if (int(m.skin->size() + clip.skin.size()) > kMaxSkinEvents) return false;
            for (splash::SkinAnimEvent e : clip.skin) {
                e.frame += frame;
                if (!frameOk(e.frame)) return false;
                sel.skin.push_back(int(m.skin->size()));
                m.skin->push_back(std::move(e));
            }
        }
        if (sel.empty()) return false;
        out = std::move(sel);
        return true;
    });
    if (skipped) *skipped = skip;
    return out;
}

int addAudioEvent(Document& doc, SeqRef ref, int frame, const std::string& clip) {
    int added = -1;
    editSeq(doc, ref, [&](SeqMut& m) {
        if (!m.audio || clip.empty() || int(m.audio->size()) >= kMaxAudioEvents) return false;
        splash::CutsceneAudioEvent a;
        a.frame = std::clamp(frame, 0, kMaxTimelineFrame);
        a.clip = clip;
        m.audio->push_back(std::move(a));
        added = int(m.audio->size()) - 1;
        return true;
    });
    return added;
}

bool setAudioEvent(Document& doc, SeqRef ref, int index, splash::CutsceneAudioEvent ev, const std::string& mergeKey) {
    ev.frame = std::clamp(ev.frame, 0, kMaxTimelineFrame);
    ev.volume = std::clamp(ev.volume, 0, kMaxEventVolume);
    ev.pan = std::clamp(ev.pan, 0, kMaxEventPan);
    return editSeq(
        doc, ref,
        [&](SeqMut& m) {
            if (!m.audio || index < 0 || index >= int(m.audio->size()) || ev.clip.empty()) return false;
            splash::CutsceneAudioEvent& a = (*m.audio)[size_t(index)];
            if (a.frame == ev.frame && a.clip == ev.clip && a.volume == ev.volume && a.pan == ev.pan) return false;
            a.frame = ev.frame;
            a.clip = ev.clip;
            a.volume = ev.volume;
            a.pan = ev.pan;
            return true;
        },
        mergeKey);
}

int addSkinEvent(Document& doc, SeqRef ref, int frame, const std::string& object, const std::string& clip, bool loop) {
    int added = -1;
    editSeq(doc, ref, [&](SeqMut& m) {
        if (object.empty() || clip.empty() || int(m.skin->size()) >= kMaxSkinEvents) return false;
        splash::SkinAnimEvent e;
        e.frame = std::clamp(frame, 0, kMaxTimelineFrame);
        e.object = object;
        e.clip = clip;
        e.loop = loop;
        m.skin->push_back(std::move(e));
        added = int(m.skin->size()) - 1;
        return true;
    });
    return added;
}

bool setSkinEvent(Document& doc, SeqRef ref, int index, splash::SkinAnimEvent ev, const std::string& mergeKey) {
    ev.frame = std::clamp(ev.frame, 0, kMaxTimelineFrame);
    return editSeq(
        doc, ref,
        [&](SeqMut& m) {
            if (index < 0 || index >= int(m.skin->size()) || ev.object.empty() || ev.clip.empty()) return false;
            splash::SkinAnimEvent& e = (*m.skin)[size_t(index)];
            if (e.frame == ev.frame && e.object == ev.object && e.clip == ev.clip && e.loop == ev.loop) return false;
            e.frame = ev.frame;
            e.object = ev.object;
            e.clip = ev.clip;
            e.loop = ev.loop;
            return true;
        },
        mergeKey);
}

int deleteKeys(Document& doc, SeqRef ref, const std::vector<KeyRef>& keys) {
    int removed = 0;
    editSeq(doc, ref, [&](SeqMut& m) {
        std::set<KeyRef> gone;
        for (const KeyRef& k : keys)
            if (keyOk(m, k)) gone.insert(k);
        if (gone.empty()) return false;
        // Back to front, so earlier indices stay valid.
        for (auto it = gone.rbegin(); it != gone.rend(); ++it) {
            std::vector<Keyframe>& ks = (*m.tracks)[size_t(it->track)].keyframes;
            ks.erase(ks.begin() + it->key);
        }
        removed = int(gone.size());
        return true;
    });
    return removed;
}

bool setKeyValue(Document& doc, SeqRef ref, KeyRef k, KeyValue value, const std::string& mergeKey) {
    return editSeq(
        doc, ref,
        [&](SeqMut& m) {
            if (!keyOk(m, k)) return false;
            Keyframe& kf = (*m.tracks)[size_t(k.track)].keyframes[size_t(k.key)];
            if (kf.value == value) return false;
            kf.value = value;
            return true;
        },
        mergeKey);
}

int keysTrack(const std::vector<KeyRef>& keys) {
    if (keys.empty()) return -1;
    for (const KeyRef& k : keys)
        if (k.track != keys.front().track) return -1;
    return keys.front().track;
}

std::optional<KeysShown> keysShown(const Document& doc, SeqRef ref, const std::vector<KeyRef>& keys) {
    const int track = keysTrack(keys);
    const std::vector<CutsceneTrack>* tracks = seqTracks(doc, ref);
    if (track < 0 || !tracks || track >= int(tracks->size())) return std::nullopt;
    const std::vector<Keyframe>& ks = (*tracks)[size_t(track)].keyframes;
    KeysShown out;
    for (size_t j = 0; j < keys.size(); ++j) {
        if (keys[j].key < 0 || keys[j].key >= int(ks.size())) return std::nullopt;
        const Keyframe& kf = ks[size_t(keys[j].key)];
        if (j == 0) {
            out.frame = kf.frame;
            out.value = kf.value;
            out.interp = kf.interp;
            continue;
        }
        out.frameMixed = out.frameMixed || kf.frame != out.frame;
        for (int c = 0; c < 3; ++c)
            out.valueMixed[size_t(c)] = out.valueMixed[size_t(c)] || kf.value[size_t(c)] != out.value[size_t(c)];
        out.interpMixed = out.interpMixed || kf.interp != out.interp;
    }
    return out;
}

std::optional<std::vector<KeyRef>> setKeyFrames(Document& doc, SeqRef ref, const std::vector<KeyRef>& keys,
                                                const std::vector<int>& frames, const std::string& mergeKey) {
    std::optional<std::vector<KeyRef>> out;
    editSeq(
        doc, ref,
        [&](SeqMut& m) {
            if (keys.empty()) return false;
            bool same = frames.size() == keys.size();
            for (size_t j = 0; same && j < keys.size(); ++j)
                same = keyOk(m, keys[j]) &&
                       (*m.tracks)[size_t(keys[j].track)].keyframes[size_t(keys[j].key)].frame == frames[j];
            if (same) return false;
            std::vector<KeyRef> result;
            if (!placeKeysIn(m, keys, frames, result)) return false;
            out = std::move(result);
            return true;
        },
        mergeKey);
    return out;
}

bool setKeysComponent(Document& doc, SeqRef ref, const std::vector<KeyRef>& keys, int c,
                      const std::vector<float>& values, const std::string& mergeKey) {
    return editSeq(
        doc, ref,
        [&](SeqMut& m) {
            if (keys.empty() || values.size() != keys.size() || c < 0 || c > 2) return false;
            bool changed = false;
            for (size_t j = 0; j < keys.size(); ++j) {
                if (!keyOk(m, keys[j])) return false;
                float& v = (*m.tracks)[size_t(keys[j].track)].keyframes[size_t(keys[j].key)].value[size_t(c)];
                if (!std::isfinite(values[j])) return false;
                changed = changed || v != values[j];
                v = values[j];
            }
            return changed;
        },
        mergeKey);
}

bool setKeysInterp(Document& doc, SeqRef ref, const std::vector<KeyRef>& keys, Interp interp) {
    return editSeq(doc, ref, [&](SeqMut& m) {
        if (keys.empty()) return false;
        bool changed = false;
        for (const KeyRef& k : keys) {
            if (!keyOk(m, k)) return false;
            Keyframe& kf = (*m.tracks)[size_t(k.track)].keyframes[size_t(k.key)];
            changed = changed || kf.interp != interp;
            kf.interp = interp;
        }
        return changed;
    });
}

bool setKeyInterp(Document& doc, SeqRef ref, KeyRef k, Interp interp) {
    return editSeq(doc, ref, [&](SeqMut& m) {
        if (!keyOk(m, k)) return false;
        Keyframe& kf = (*m.tracks)[size_t(k.track)].keyframes[size_t(k.key)];
        if (kf.interp == interp) return false;
        kf.interp = interp;
        return true;
    });
}

bool setLength(Document& doc, SeqRef ref, int frames, const std::string& mergeKey) {
    frames = std::clamp(frames, 1, kMaxTimelineFrame);
    return editSeq(
        doc, ref,
        [&](SeqMut& m) {
            if (*m.length == frames) return false;
            *m.length = frames;
            return true;
        },
        mergeKey);
}

std::optional<int> addTimelineEvent(Document& doc, const std::string& name) {
    const std::vector<splash::TimelineEvent>& now = doc.scene().timelineEvents;
    if (!splash::isLuaName(name)) return std::nullopt;
    for (const splash::TimelineEvent& e : now)
        if (e.name == name) return std::nullopt;
    std::vector<splash::TimelineEvent> after = now;
    splash::TimelineEvent e;
    e.name = name;
    e.id = splash::nextTimelineEventId(now);
    if (e.id > 32767) return std::nullopt;
    after.push_back(e);
    doc.execute(std::make_unique<TimelineEventsCommand>(now, std::move(after)), false);
    return e.id;
}

}  // namespace editor
