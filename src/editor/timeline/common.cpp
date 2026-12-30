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
#include "rooms.hh"
#include "splashpack.hh"

namespace editor {

using namespace timeline_detail;
using splash::CutsceneTrack;
using splash::Interp;
using splash::Keyframe;
using splash::TrackType;

const char* trackTypeName(TrackType t) {
    switch (t) {
        case TrackType::CameraPosition:
            return "Camera Position";
        case TrackType::CameraRotation:
            return "Camera Rotation";
        case TrackType::ObjectPosition:
            return "Object Position";
        case TrackType::ObjectRotation:
            return "Object Rotation";
        case TrackType::ObjectActive:
            return "Object Active";
        case TrackType::UICanvasVisible:
            return "Canvas Visible";
        case TrackType::UIElementVisible:
            return "Element Visible";
        case TrackType::UIProgress:
            return "UI Progress";
        case TrackType::UIPosition:
            return "UI Position";
        case TrackType::UIColor:
            return "UI Color";
        case TrackType::CameraH:
            return "Camera H";
        case TrackType::RumbleSmall:
            return "Rumble Small";
        case TrackType::RumbleLarge:
            return "Rumble Large";
        case TrackType::ObjectUVOffset:
            return "UV Offset";
        case TrackType::LightPosition:
            return "Light Position";
        case TrackType::LightColor:
            return "Light Color";
        case TrackType::LightIntensity:
            return "Light Intensity";
        case TrackType::LightRadius:
            return "Light Radius";
        case TrackType::LightEnabled:
            return "Light Enabled";
        case TrackType::FollowPath:
            return "Follow Path";
        case TrackType::ScreenFade:
            return "Screen Fade";
        case TrackType::ScreenFadeColor:
            return "Fade Color";
        case TrackType::Letterbox:
            return "Letterbox";
        case TrackType::Shake:
            return "Screen Shake";
        case TrackType::Trail:
            return "Motion Trail";
        case TrackType::ParticleEvent:
            return "Particles";
        case TrackType::RoomVisible:
            return "Room Visibility";
        case TrackType::LuaEvent:
            return "Lua Event";
    }
    return "Track";
}

// The property alone, for a label that already names the target.
static const char* propertyName(TrackType t) {
    switch (t) {
        case TrackType::CameraPosition:
        case TrackType::ObjectPosition:
        case TrackType::UIPosition:
        case TrackType::LightPosition:
            return "Position";
        case TrackType::CameraRotation:
        case TrackType::ObjectRotation:
            return "Rotation";
        case TrackType::ObjectActive:
            return "Active";
        case TrackType::UICanvasVisible:
        case TrackType::UIElementVisible:
            return "Visible";
        case TrackType::UIProgress:
            return "Progress";
        case TrackType::UIColor:
        case TrackType::LightColor:
            return "Color";
        case TrackType::CameraH:
            return "H (FOV)";
        case TrackType::RumbleSmall:
            return "Small motor";
        case TrackType::RumbleLarge:
            return "Large motor";
        case TrackType::ObjectUVOffset:
            return "UV Offset";
        case TrackType::LightIntensity:
            return "Intensity";
        case TrackType::LightRadius:
            return "Radius";
        case TrackType::LightEnabled:
            return "Enabled";
        case TrackType::FollowPath:
            return "Follow path";
        case TrackType::ScreenFade:
            return "Fade";
        case TrackType::ScreenFadeColor:
            return "Fade color";
        case TrackType::Letterbox:
            return "Letterbox";
        case TrackType::Shake:
            return "Shake";
        case TrackType::Trail:
            return "Trail";
        case TrackType::ParticleEvent:
            return "Particles";
        case TrackType::RoomVisible:
            return "Visibility";
        case TrackType::LuaEvent:
            return "Event";
    }
    return "Track";
}

int valueCount(TrackType t) {
    switch (t) {
        case TrackType::CameraPosition:
        case TrackType::CameraRotation:
        case TrackType::ObjectPosition:
        case TrackType::ObjectRotation:
        case TrackType::UIColor:
        case TrackType::LightPosition:
        case TrackType::LightColor:
        case TrackType::ScreenFadeColor:
        case TrackType::RoomVisible:
            return 3;
        case TrackType::UIPosition:
        case TrackType::ObjectUVOffset:
        case TrackType::ParticleEvent:
        case TrackType::LuaEvent:
            return 2;
        default:
            return 1;
    }
}

bool isDiscrete(TrackType t) {
    return t == TrackType::ObjectActive || t == TrackType::UICanvasVisible || t == TrackType::UIElementVisible ||
           t == TrackType::RumbleSmall || t == TrackType::LightEnabled || t == TrackType::Trail;
}

bool isStepped(TrackType t) { return isDiscrete(t) || t == TrackType::ScreenFadeColor || isEventTrack(t); }

bool isEventTrack(TrackType t) { return splash::isCommandTrack(t); }

const char* particleActionName(int action) {
    static const char* names[] = {"Stop", "Play", "Burst", "Clear"};
    return action >= 0 && action <= 3 ? names[action] : "?";
}

std::vector<std::string> particleEmitters(const Document& doc) {
    // As the export collects them (baked/features.cpp collectParticles): active
    // objects in flatten order with a Particle Emitter. Its index is the
    // particle table index a particle track writes.
    std::vector<std::string> out;
    for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
        if (fo.activeInHierarchy && fo.object->active && fo.object->particles) out.push_back(fo.object->name);
    return out;
}

std::vector<std::string> roomNames(const Document& doc) {
    // As the export collects them (baked/world.cpp buildRoomsAndReverb).
    std::vector<std::string> errors, out;
    const std::vector<splash::FlatObject> flat = splash::flatten(doc.scene());
    for (const splash::FlatObject* fo : splash::collectRoomObjects(flat, errors).rooms) out.push_back(fo->object->name);
    return out;
}

std::array<float, 3> defaultCommandKey(const Document& doc, TrackType t) {
    switch (t) {
        case TrackType::RoomVisible:
            return {0, 0, 0};
        case TrackType::LuaEvent: {
            const auto& ev = doc.scene().timelineEvents;
            return {ev.empty() ? 0.0f : float(ev.front().id), 0, 0};
        }
        default:
            return {float(splash::ParticleAction::Play), 0, 0};
    }
}

bool needsTarget(TrackType t) {
    // Follow Path names its object or none (the camera): addFollowPathTrack sets it.
    // Room and Lua event keys carry their own room or event.
    return !(t == TrackType::CameraPosition || t == TrackType::CameraRotation || t == TrackType::CameraH ||
             t == TrackType::RumbleSmall || t == TrackType::RumbleLarge || t == TrackType::FollowPath ||
             t == TrackType::RoomVisible || t == TrackType::LuaEvent || splash::isScreenTrack(t));
}

bool allowedIn(SeqKind kind, TrackType t) {
    if (kind == SeqKind::Cutscene) return true;
    return !(t == TrackType::CameraPosition || t == TrackType::CameraRotation || t == TrackType::CameraH ||
             splash::isScreenTrack(t));
}

std::string trackLabel(const CutsceneTrack& t) {
    std::string who = t.target;
    if (who.empty())
        who = (t.type == TrackType::RumbleSmall || t.type == TrackType::RumbleLarge) ? "Rumble"
              : splash::isScreenTrack(t.type)                                        ? "Screen"
              : t.type == TrackType::RoomVisible                                     ? "Rooms"
              : t.type == TrackType::LuaEvent                                        ? "Lua"
                                                                                     : "Camera";
    if (t.type == TrackType::FollowPath)
        return who + ": Follow " + (t.path.empty() ? std::string("(no path)") : t.path);
    std::string label = who + ": " + propertyName(t.type);
    if (splash::hasAxes(t.type) && (t.keepAxes || t.relative)) {
        std::string axes;
        if (t.keepAxes)
            for (int i = 0; i < 3; ++i)
                if (!(t.keepAxes & (1 << i))) axes += "XYZ"[i];
        label += " (" + axes + (t.relative ? axes.empty() ? "offset" : ", offset" : "") + ")";
    }
    return label;
}

std::string cameraStartHint(const CutsceneTrack& t) {
    if (t.keyframes.empty() ||
        !(t.type == TrackType::CameraPosition || t.type == TrackType::CameraRotation || t.type == TrackType::CameraH))
        return {};
    int first = t.keyframes.front().frame & 0x1FFF;  // as the export packs it
    for (const Keyframe& k : t.keyframes) first = std::min(first, k.frame & 0x1FFF);
    if (t.relative) return "The keys are added to where the camera is when the cutscene starts.";
    if (first == 0) return "Cuts to the first key at frame 0. Key it later to blend in from where the camera is.";
    return "Blends in from where the camera is when the cutscene starts to the first key at frame " +
           std::to_string(first) + ".";
}

// Reading.

bool valid(const Document& doc, SeqRef ref) {
    if (ref.index < 0) return false;
    const splash::Scene& s = doc.scene();
    return ref.kind == SeqKind::Cutscene ? ref.index < int(s.cutscenes.size()) : ref.index < int(s.animations.size());
}

const std::string* seqName(const Document& doc, SeqRef ref) {
    if (!valid(doc, ref)) return nullptr;
    return ref.kind == SeqKind::Cutscene ? &doc.scene().cutscenes[size_t(ref.index)].name
                                         : &doc.scene().animations[size_t(ref.index)].name;
}

int seqLength(const Document& doc, SeqRef ref) {
    if (!valid(doc, ref)) return 0;
    return ref.kind == SeqKind::Cutscene ? doc.scene().cutscenes[size_t(ref.index)].durationFrames
                                         : doc.scene().animations[size_t(ref.index)].durationFrames;
}

const std::vector<CutsceneTrack>* seqTracks(const Document& doc, SeqRef ref) {
    if (!valid(doc, ref)) return nullptr;
    return ref.kind == SeqKind::Cutscene ? &doc.scene().cutscenes[size_t(ref.index)].tracks
                                         : &doc.scene().animations[size_t(ref.index)].tracks;
}

const Keyframe* key(const Document& doc, SeqRef ref, KeyRef k) {
    const std::vector<CutsceneTrack>* tracks = seqTracks(doc, ref);
    if (!tracks || k.track < 0 || k.track >= int(tracks->size())) return nullptr;
    const std::vector<Keyframe>& keys = (*tracks)[size_t(k.track)].keyframes;
    if (k.key < 0 || k.key >= int(keys.size())) return nullptr;
    return &keys[size_t(k.key)];
}

std::vector<SeqRef> allSequences(const Document& doc) {
    std::vector<SeqRef> out;
    for (int i = 0; i < int(doc.scene().cutscenes.size()); ++i) out.push_back({SeqKind::Cutscene, i});
    for (int i = 0; i < int(doc.scene().animations.size()); ++i) out.push_back({SeqKind::Animation, i});
    return out;
}

const std::vector<splash::CutsceneAudioEvent>* seqAudio(const Document& doc, SeqRef ref) {
    if (!valid(doc, ref) || ref.kind != SeqKind::Cutscene) return nullptr;
    return &doc.scene().cutscenes[size_t(ref.index)].audioEvents;
}

const std::vector<splash::SkinAnimEvent>* seqSkin(const Document& doc, SeqRef ref) {
    if (!valid(doc, ref)) return nullptr;
    return ref.kind == SeqKind::Cutscene ? &doc.scene().cutscenes[size_t(ref.index)].skinEvents
                                         : &doc.scene().animations[size_t(ref.index)].skinEvents;
}

std::vector<std::string> audioClips(const Document& doc) {
    // splashpack.cpp: audio sources are the active (in hierarchy) objects with an audio component.
    std::vector<std::string> out;
    for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
        if (fo.activeInHierarchy && fo.object->active && fo.object->audio && !fo.object->audio->clipName.empty() &&
            std::find(out.begin(), out.end(), fo.object->audio->clipName) == out.end())
            out.push_back(fo.object->audio->clipName);
    return out;
}

std::vector<SkinTarget> skinTargets(const Document& doc) {
    std::vector<SkinTarget> out;
    for (const splash::FlatObject& fo : splash::flatten(doc.scene())) {
        const splash::Object& o = *fo.object;
        if (!fo.activeInHierarchy || !o.active || !o.mesh || !o.skin) continue;
        SkinTarget t{o.name, {}};
        for (const std::string& path : o.skin->clips) {
            try {
                const std::string n = splash::loadAnim(doc.resolve(path)).name;
                if (!n.empty()) t.clips.push_back(n);
            } catch (const std::exception&) {
            }
        }
        out.push_back(std::move(t));
    }
    return out;
}

std::string skinEventProblem(const std::vector<SkinTarget>& targets, const splash::SkinAnimEvent& e) {
    // As writeSequences resolves it (splashpack.cpp resolveSkin).
    const SkinTarget* found = nullptr;
    for (const SkinTarget& t : targets)
        if (t.object == e.object) {
            if (found) return "Two skinned objects are named '" + e.object + "': the export refuses it";
            found = &t;
        }
    if (!found) return "No active skinned object is named '" + e.object + "': the export refuses it";
    if (std::find(found->clips.begin(), found->clips.end(), e.clip) == found->clips.end())
        return "'" + e.object + "' has no clip named '" + e.clip + "': the export refuses it";
    return {};
}

}  // namespace editor
