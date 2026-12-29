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

namespace editor {

using namespace timeline_detail;
using splash::CutsceneTrack;
using splash::Interp;
using splash::Keyframe;
using splash::TrackType;

int frameUnder(float x, float x0, float view0, float ppf) {
    const float f = view0 + (x - x0) / std::max(ppf, 1e-6f);
    if (!std::isfinite(f)) return 0;
    return int(std::lround(std::clamp(f, 0.0f, float(kMaxTimelineFrame))));
}

namespace {
TimelineView clampView(TimelineView v, float pad) {
    // ppf as it is: a fit to a short sequence may be past the zoom range.
    if (!std::isfinite(v.ppf) || v.ppf < kMinTimelinePpf) v.ppf = kMinTimelinePpf;
    if (!std::isfinite(v.view0)) v.view0 = 0;
    v.view0 = std::clamp(v.view0, -pad / v.ppf, float(kMaxTimelineFrame));
    return v;
}
}  // namespace

TimelineView zoomView(TimelineView v, float factor, float x, float x0, float pad) {
    const float at = v.view0 + (x - x0) / std::max(v.ppf, 1e-6f);
    TimelineView out = v;
    out.ppf = std::clamp(v.ppf * factor, kMinTimelinePpf, kMaxTimelinePpf);
    if (!std::isfinite(out.ppf)) out.ppf = v.ppf;
    out.view0 = at - (x - x0) / out.ppf;
    return clampView(out, pad);
}

TimelineView panView(TimelineView v, float px, float pad) {
    v.view0 += px / std::max(v.ppf, 1e-6f);
    return clampView(v, pad);
}

std::optional<PreviewEye> previewEye(const Preview& p, splash::Vec3 eye, splash::Vec3 forward, int h) {
    if (!p.cameraPosition && !p.cameraRotation && !p.cameraH) return std::nullopt;
    PreviewEye e{p.cameraPosition.value_or(eye), forward, h};
    if (p.cameraRotation) e.forward = splash::normalized(splash::rotate(quatEuler(*p.cameraRotation), {0, 0, 1}));
    if (p.cameraH) e.h = std::isfinite(*p.cameraH) ? int(std::lround(std::clamp(*p.cameraH, 1.0f, 1024.0f))) : h;
    return e;
}

// Sampling: psxsplash's interpolation.cpp in floating point.

float applyCurve(float t, Interp mode) {
    switch (mode) {
        case Interp::Linear:
            return t;
        case Interp::Step:
            return 0;
        case Interp::EaseIn:
            return t * t;
        case Interp::EaseOut:
            return t * (2 - t);
        case Interp::EaseInOut:
            return t * t * (3 - 2 * t);
    }
    return t;
}

static KeyValue mix(const KeyValue& a, const KeyValue& b, float t) {
    return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
}

// A camera rotation in degrees the short way round, as sampleFixedRaw wraps it.
static KeyValue mixAngles(const KeyValue& a, const KeyValue& b, float t) {
    KeyValue o;
    for (size_t i = 0; i < 3; ++i) {
        const float d = std::fmod(std::fmod(b[i] - a[i] + 180.0f, 360.0f) + 360.0f, 360.0f) - 180.0f;
        o[i] = a[i] + d * t;
    }
    return o;
}

KeyValue sample(const CutsceneTrack& track, float frame, const KeyValue& initial) {
    // The pack sorts keys by frame (stably); so does this.
    std::vector<const Keyframe*> ks;
    for (const Keyframe& k : track.keyframes) ks.push_back(&k);
    std::stable_sort(ks.begin(), ks.end(), [](const Keyframe* a, const Keyframe* b) { return a->frame < b->frame; });
    if (ks.empty()) return initial;  // the runtime leaves the target alone

    if (isStepped(track.type)) {
        // Whole frames only: the runtime compares the integer frame.
        const int f = int(std::floor(frame));
        KeyValue v = f < ks[0]->frame ? initial : ks[0]->value;
        for (const Keyframe* k : ks) {
            if (k->frame > f) break;
            v = k->value;
        }
        return v;
    }

    const auto blend = track.type == TrackType::CameraRotation && !track.relative ? mixAngles : mix;
    const Keyframe& first = *ks.front();
    if (frame < float(first.frame)) {
        // Before the first key: from where the target was into it.
        if (first.frame <= 0) return first.value;
        float t = std::clamp(frame / float(first.frame), 0.0f, 1.0f);
        return blend(initial, first.value, applyCurve(t, first.interp));
    }
    if (ks.size() == 1 || frame >= float(ks.back()->frame)) return ks.size() == 1 ? first.value : ks.back()->value;
    size_t b = 1;
    while (b < ks.size() && float(ks[b]->frame) <= frame) ++b;
    const Keyframe& ka = *ks[b - 1];
    const Keyframe& kb = *ks[b];
    const int span = kb.frame - ka.frame;
    if (span <= 0) return ka.value;
    const float t = std::clamp((frame - float(ka.frame)) / float(span), 0.0f, 1.0f);
    // The curve of a segment is the later key's.
    return blend(ka.value, kb.value, applyCurve(t, kb.interp));
}

// The runtime's numbers: keys packed as the exporter packs them, then
// interpolation.cpp's integer arithmetic.

namespace {

int roundInt(float f) { return int(std::nearbyint(double(f))); }  // splash::roundToInt
int16_t sat16(int v) { return int16_t(std::clamp(v, -32768, 32767)); }

int32_t applyCurveFixed(int32_t t, Interp mode) {
    switch (mode) {
        case Interp::Linear:
            return t;
        case Interp::Step:
            return 0;
        case Interp::EaseIn:
            return int32_t(int64_t(t) * t >> 12);
        case Interp::EaseOut:
            return int32_t((int64_t(t) * (8192 - t)) >> 12);
        case Interp::EaseInOut: {
            const int64_t t2 = int64_t(t) * t;
            const int64_t t3 = t2 * t;
            return int32_t((3 * t2 - 2 * (t3 >> 12)) >> 12);
        }
    }
    return t;
}

}  // namespace

FixedValue encodeValue(TrackType t, const KeyValue& v, float gte) {
    auto coord = [&](float x) { return sat16(roundInt((x / gte) * 4096.f)); };
    auto angle = [](float deg) { return sat16(roundInt(deg * 1024.f / 180.f)); };
    auto byteOf = [](float x, int lo, int hi) { return int16_t(std::clamp(roundInt(x), lo, hi)); };
    FixedValue o{0, 0, 0};
    switch (t) {
        case TrackType::CameraPosition:
        case TrackType::ObjectPosition:
        case TrackType::LightPosition:
            o = {coord(v[0]), coord(-v[1]), coord(v[2])};
            break;
        case TrackType::CameraRotation:
        case TrackType::ObjectRotation:
            o = {angle(-v[0]), angle(v[1]), angle(-v[2])};
            break;
        case TrackType::ObjectActive:
        case TrackType::UICanvasVisible:
        case TrackType::UIElementVisible:
        case TrackType::RumbleSmall:
        case TrackType::LightEnabled:
            o[0] = v[0] > 0.5f ? 1 : 0;
            break;
        case TrackType::UIProgress:
            o[0] = byteOf(v[0], 0, 100);
            break;
        // The exporter adds the anchor's rounding correction to every key;
        // initialValue() is already less it, and a blend carries a shared
        // offset through unchanged, so it is left out here.
        case TrackType::UIPosition:
            o = {sat16(roundInt(v[0])), sat16(roundInt(v[1])), 0};
            break;
        case TrackType::UIColor:
        case TrackType::LightColor:
            for (int i = 0; i < 3; ++i) o[size_t(i)] = byteOf(v[size_t(i)] * 255.f, 0, 255);
            break;
        case TrackType::CameraH:
            o[0] = byteOf(v[0], 1, 1024);
            break;
        case TrackType::RumbleLarge:
            o[0] = byteOf(v[0], 0, 255);
            break;
        case TrackType::ObjectUVOffset:
            o = {byteOf(v[0], 0, 255), byteOf(v[1], 0, 255), 0};
            break;
        case TrackType::LightIntensity:
            o[0] = byteOf(v[0] * 4096.f, 0, 32767);
            break;
        case TrackType::LightRadius:
            o[0] = std::max<int16_t>(0, coord(v[0]));
            break;
        case TrackType::ScreenFade:
            o[0] = byteOf(v[0] * 255.f, 0, 255);
            break;
        case TrackType::ScreenFadeColor:
            for (int i = 0; i < 3; ++i) o[size_t(i)] = byteOf(v[size_t(i)] * 255.f, 0, 255);
            break;
        case TrackType::Letterbox:
            o[0] = byteOf(v[0], 0, 120);
            break;  // half the 240-line screen
        case TrackType::Shake:
            o[0] = byteOf(v[0], 0, 64);
            break;
        case TrackType::Trail:
            o[0] = v[0] > 0.5f ? 1 : 0;
            break;
        // The action and a burst's count, as the export writes them.
        case TrackType::ParticleEvent:
            o[0] = sat16(roundInt(v[0]));
            o[1] = roundInt(v[0]) == int(splash::ParticleAction::Burst) ? byteOf(v[1], 0, 32767) : 0;
            break;
        // The room, visible, force; the event id and arg.
        case TrackType::RoomVisible:
            o = {sat16(roundInt(v[0])), int16_t(v[1] > 0.5f ? 1 : 0), int16_t(v[2] > 0.5f ? 1 : 0)};
            break;
        case TrackType::LuaEvent:
            o = {sat16(roundInt(v[0])), sat16(roundInt(v[1])), 0};
            break;
    }
    return o;
}

KeyValue decodeValue(TrackType t, const FixedValue& o, float gte) {
    const float c = gte / 4096.f, a = 180.f / 1024.f;
    switch (t) {
        case TrackType::CameraPosition:
        case TrackType::ObjectPosition:
        case TrackType::LightPosition:
            return {o[0] * c, -o[1] * c, o[2] * c};
        case TrackType::CameraRotation:
        case TrackType::ObjectRotation:
            return {-o[0] * a, o[1] * a, -o[2] * a};
        case TrackType::UIColor:
        case TrackType::LightColor:
        case TrackType::ScreenFadeColor:
            return {o[0] / 255.f, o[1] / 255.f, o[2] / 255.f};
        case TrackType::ScreenFade:
            return {o[0] / 255.f, 0, 0};
        case TrackType::LightIntensity:
            return {o[0] / 4096.f, 0, 0};
        case TrackType::LightRadius:
            return {o[0] * c, 0, 0};
        default:
            return {float(o[0]), float(o[1]), float(o[2])};
    }
}

FixedValue sampleFixedRaw(const CutsceneTrack& track, float frame, const KeyValue& initial, float gte) {
    const TrackType ty = track.type;
    if (isStepped(ty)) return encodeValue(ty, sample(track, frame, initial), gte);
    struct K {
        int frame;
        FixedValue v;
        Interp interp;
    };
    // Sorted stably by frame, as the export writes them.
    std::vector<K> kf;
    for (const Keyframe& k : track.keyframes) kf.push_back({k.frame & 0x1FFF, encodeValue(ty, k.value, gte), k.interp});
    std::stable_sort(kf.begin(), kf.end(), [](const K& a, const K& b) { return a.frame < b.frame; });
    const FixedValue init = encodeValue(ty, initial, gte);
    if (kf.empty()) return init;  // the runtime leaves the target alone
    // CutscenePlayer's m_frame and m_subFrame (0.12).
    frame = std::max(frame, 0.0f);
    const uint32_t fr = uint32_t(std::floor(frame));
    const uint32_t sub = std::min(uint32_t((frame - float(fr)) * 4096.f), 4095u);
    const size_t count = kf.size();
    FixedValue out{0, 0, 0};
    // lerpCameraRotationSub (lerpAnglesSub) takes a camera rotation the short
    // way round: the step folded into -1024..1023 of a 2048 circle, so yaw
    // 325 -> 30 turns through 0. Every other track is the plain lerp.
    // Offsets are added after the blend, which turns as far as they say.
    const bool wrap = ty == TrackType::CameraRotation && !track.relative;
    auto step = [wrap](int32_t delta) { return wrap ? ((delta + 1024) % 2048 + 2048) % 2048 - 1024 : delta; };
    // lerpKeyframesSub: findKfPairSub, then the blend from the initial value
    // before the first key.
    if (fr < uint32_t(kf[0].frame) || (fr == uint32_t(kf[0].frame) && sub == 0)) {
        out = kf[0].v;
        if (kf[0].frame > 0 && fr < uint32_t(kf[0].frame)) {
            const uint32_t num = fr * 4096u + sub;
            const int32_t rawT = std::min<int32_t>(int32_t(num / uint32_t(kf[0].frame)), 4096);
            const int32_t ct = applyCurveFixed(rawT, kf[0].interp);
            for (size_t i = 0; i < 3; ++i) {
                const int32_t delta = step(int32_t(kf[0].v[i]) - int32_t(init[i]));
                out[i] = int16_t(int32_t(init[i]) + ((delta * ct) >> 12));
            }
        }
    } else if (fr > uint32_t(kf[count - 1].frame) || (fr == uint32_t(kf[count - 1].frame) && (sub > 0 || count == 1))) {
        out = kf[count - 1].v;
    } else if (fr == uint32_t(kf[count - 1].frame)) {
        // On the last key with no sub-frame the runtime's search runs one past
        // the end, but its distance into that segment is 0: the last key.
        out = kf[count - 1].v;
    } else {
        size_t b = 1;
        while (b < count && uint32_t(kf[b].frame) <= fr) ++b;
        const size_t a = b - 1;
        const uint32_t span = uint32_t(kf[b].frame - kf[a].frame);
        if (span == 0) {
            out = kf[a].v;
        } else {
            const uint32_t num = (fr - uint32_t(kf[a].frame)) * 4096u + sub;
            const int32_t t = applyCurveFixed(std::min<int32_t>(int32_t(num / span), 4096), kf[b].interp);
            for (size_t i = 0; i < 3; ++i) {
                const int32_t delta = step(int32_t(kf[b].v[i]) - int32_t(kf[a].v[i]));
                out[i] = int16_t(int32_t(kf[a].v[i]) + ((delta * t) >> 12));
            }
        }
    }
    // What the apply step clamps (cutscene.cpp).
    switch (ty) {
        case TrackType::CameraH:
            out[0] = int16_t(std::clamp<int>(out[0], 1, 1024));
            break;
        case TrackType::LightColor:
            for (int16_t& c : out) c = int16_t(std::clamp<int>(c, 0, 255));
            break;
        case TrackType::LightIntensity:
        case TrackType::LightRadius:
            out[0] = std::max<int16_t>(out[0], 0);
            break;
        default:
            break;
    }
    return out;
}

KeyValue sampleFixed(const CutsceneTrack& track, float frame, const KeyValue& initial, float gte) {
    if (isStepped(track.type)) return sample(track, frame, initial);
    return decodeValue(track.type, sampleFixedRaw(track, frame, initial, gte), gte);
}

KeyValue initialValue(const Document& doc, const CutsceneTrack& track) {
    if (splash::isLightTrack(track.type) && track.type != TrackType::LightEnabled) {
        // captureLightTrack: the light as the scene ships it.
        for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
            if (fo.object->name == track.target && fo.object->light) {
                const splash::LightComponent& l = *fo.object->light;
                switch (track.type) {
                    case TrackType::LightPosition:
                        return {fo.worldPosition.x, fo.worldPosition.y, fo.worldPosition.z};
                    case TrackType::LightColor:
                        return {l.color[0], l.color[1], l.color[2]};
                    case TrackType::LightIntensity:
                        return {l.intensity, 0, 0};
                    case TrackType::LightRadius:
                        return {l.range, 0, 0};
                    default:
                        break;
                }
            }
        return {0, 0, 0};
    }
    switch (track.type) {
        case TrackType::CameraH:
            return {120, 0, 0};  // psxsplash Camera's m_projH
        // With a PSXPlayer the camera follows it until the cutscene starts:
        // its eye, and its start rotation as the export writes it (Unity's
        // 0..360 Euler, unflipped, where a camera key flips x and z).
        case TrackType::CameraPosition:
        case TrackType::CameraRotation: {
            const std::vector<splash::FlatObject> flats = splash::flatten(doc.scene());
            const splash::FlatObject* player = scenePlayer(flats);
            if (!player) break;
            if (track.type == TrackType::CameraPosition) {
                const splash::Vec3 eye = playerEye(*player).eye;
                return {eye.x, eye.y, eye.z};
            }
            const splash::Vec3 e = splash::eulerAngles(player->worldRotation);
            return {-e.x, e.y, -e.z};
        }
        case TrackType::LightEnabled:
            for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
                if (fo.object->name == track.target && fo.object->light)
                    return {fo.object->light->enabled ? 1.0f : 0.0f, 0, 0};
            break;
        case TrackType::ObjectPosition:
            for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
                if (fo.object->name == track.target)
                    return {fo.worldPosition.x, fo.worldPosition.y, fo.worldPosition.z};
            break;
        case TrackType::ObjectActive:
            for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
                if (fo.object->name == track.target) return {fo.object->loadsActive() ? 1.0f : 0.0f, 0, 0};
            break;
        case TrackType::UICanvasVisible:
            for (const splash::UICanvas& c : doc.scene().canvases)
                if (c.name == track.target) return {c.visible ? 1.0f : 0.0f, 0, 0};
            break;
        case TrackType::UIElementVisible:
        case TrackType::UIProgress:
        case TrackType::UIPosition:
        case TrackType::UIColor: {
            // The element as the scene ships it ("canvas/element", as the exporter finds it).
            const size_t slash = track.target.find('/');
            if (slash == std::string::npos) break;
            for (const splash::UICanvas& c : doc.scene().canvases)
                if (c.name == track.target.substr(0, slash))
                    for (const splash::UIElement& e : c.elements)
                        if (e.name == track.target.substr(slash + 1)) {
                            switch (track.type) {
                                case TrackType::UIElementVisible:
                                    return {e.visible ? 1.0f : 0.0f, 0, 0};
                                // UISystem::getProgress: a progress bar's value, 0 for any other element.
                                case TrackType::UIProgress:
                                    return {e.type == splash::UIElementType::Progress ? float(e.value) : 0.0f, 0, 0};
                                case TrackType::UIColor:
                                    return {e.color[0], e.color[1], e.color[2]};
                                default: {
                                    // Where it sits on screen (its anchor's pixel plus its
                                    // offset), in the units the exporter packs keys from.
                                    const std::array<int, 2> p = splash::uiPositionTrackStart(
                                        e, splash::vramForScene({}, doc.scene().settings.videoMode));
                                    return {float(p[0]), float(p[1]), 0};
                                }
                            }
                        }
            break;
        }
        default:
            break;
    }
    return {0, 0, 0};
}

// Where the axes a track leaves alone, and its offsets, start from: like
// initialValue(), but an object's rotation is the one it has in the scene.
static KeyValue axesStart(const Document& doc, const CutsceneTrack& t) {
    if (t.type != TrackType::ObjectRotation) return initialValue(doc, t);
    for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
        if (fo.object->name == t.target) {
            const splash::Vec3 e = splash::eulerAngles(fo.worldRotation);
            return {e.x, e.y, e.z};
        }
    return {0, 0, 0};
}

KeyValue authoredAt(const Document& doc, const CutsceneTrack& t, float frame) {
    return sample(t, frame, t.relative ? KeyValue{0, 0, 0} : initialValue(doc, t));
}

KeyValue sampleAt(const Document& doc, SeqRef ref, int track, float frame) {
    const std::vector<CutsceneTrack>* tracks = seqTracks(doc, ref);
    if (!tracks || track < 0 || track >= int(tracks->size())) return {0, 0, 0};
    const CutsceneTrack& t = (*tracks)[size_t(track)];
    if (t.type == TrackType::FollowPath) return sample(t, frame);  // progress along the path, 0..1
    const float gte = doc.scene().settings.gteScaling;
    if (!splash::hasAxes(t.type) || (!t.keepAxes && !t.relative))
        return sampleFixed(t, frame, initialValue(doc, t), gte);
    const KeyValue start = axesStart(doc, t);
    if (t.keyframes.empty()) return start;
    if (t.type == TrackType::ObjectRotation)
        return sampleFixed(splash::bakeRotationAxes(t, start), frame, {0, 0, 0}, gte);
    // psxsplash's transformTrackSub.
    KeyValue v = sampleFixed(t, frame, t.relative ? KeyValue{0, 0, 0} : start, gte);
    for (size_t i = 0; i < 3; ++i) {
        if (t.keepAxes & (1 << i))
            v[i] = start[i];
        else if (t.relative)
            v[i] += start[i];
    }
    return v;
}

bool setTrackAxes(Document& doc, SeqRef ref, int track, uint8_t keepAxes, bool relative) {
    const std::vector<CutsceneTrack>* now = seqTracks(doc, ref);
    if (!now || track < 0 || track >= int(now->size())) return false;
    const CutsceneTrack& cur = (*now)[size_t(track)];
    keepAxes &= 7;
    if (!splash::hasAxes(cur.type) || keepAxes == 7 || (cur.keepAxes == keepAxes && cur.relative == relative))
        return false;
    // The motion stays as it is: the keys take on or lose the start.
    KeyValue shift{0, 0, 0};
    if (relative != cur.relative) {
        const KeyValue start = axesStart(doc, cur);
        for (size_t i = 0; i < 3; ++i) shift[i] = relative ? -start[i] : start[i];
    }
    return replaceTrackAxes(doc, ref, track, keepAxes, relative, shift);
}

Preview samplePreview(const Document& doc, SeqRef ref, float frame) {
    Preview p;
    const std::vector<CutsceneTrack>* tracks = seqTracks(doc, ref);
    if (!tracks) return p;
    for (int i = 0; i < int(tracks->size()); ++i) {
        const CutsceneTrack& t = (*tracks)[size_t(i)];
        if (t.keyframes.empty()) continue;  // nothing to pose: the target shows as it is
        if (t.type == TrackType::FollowPath) {
            // What the console plays: the export's bake of it (core/path.cpp), sampled as the runtime does.
            const CutsceneTrack baked = splash::bakeFollowTrack(doc.scene(), t);
            if (baked.keyframes.empty()) continue;
            const KeyValue v = sampleFixed(baked, frame, initialValue(doc, baked), doc.scene().settings.gteScaling);
            const splash::Vec3 v3{v[0], v[1], v[2]};
            if (t.target.empty())
                p.cameraPosition = v3;
            else
                p.objects[t.target].position = v3;
            continue;
        }
        KeyValue v = sampleAt(doc, ref, i, frame);
        if (splash::hasAxes(t.type) && t.keepAxes) {
            // An axis left alone keeps what an earlier track gave it.
            const std::optional<splash::Vec3> had = t.type == TrackType::CameraPosition   ? p.cameraPosition
                                                    : t.type == TrackType::CameraRotation ? p.cameraRotation
                                                    : t.type == TrackType::ObjectPosition ? p.objects[t.target].position
                                                                                          : std::nullopt;
            if (had) {
                const float h[3] = {had->x, had->y, had->z};
                for (size_t k = 0; k < 3; ++k)
                    if (t.keepAxes & (1 << k)) v[k] = h[k];
            }
        }
        const splash::Vec3 v3{v[0], v[1], v[2]};
        switch (t.type) {
            case TrackType::ObjectPosition:
                p.objects[t.target].position = v3;
                break;
            case TrackType::ObjectRotation:
                p.objects[t.target].rotation = v3;
                break;
            case TrackType::ObjectActive:
                p.objects[t.target].active = v[0] > 0.5f;
                break;
            case TrackType::ObjectUVOffset:
                p.objects[t.target].uvOffset = std::array<float, 2>{v[0], v[1]};
                break;
            case TrackType::CameraPosition:
                p.cameraPosition = v3;
                break;
            case TrackType::CameraRotation:
                p.cameraRotation = v3;
                break;
            case TrackType::CameraH:
                p.cameraH = v[0];
                break;
            case TrackType::LightPosition:
                p.lights[t.target].position = v3;
                break;
            case TrackType::LightColor:
                p.lights[t.target].color = v;
                break;
            case TrackType::LightIntensity:
                p.lights[t.target].intensity = v[0];
                break;
            case TrackType::LightRadius:
                p.lights[t.target].radius = v[0];
                break;
            case TrackType::LightEnabled:
                p.lights[t.target].enabled = v[0] > 0.5f;
                break;
            case TrackType::ScreenFade:
                p.screen.fade = v[0];
                break;
            case TrackType::ScreenFadeColor:
                p.screen.fadeColor = v;
                break;
            case TrackType::Letterbox:
                p.screen.letterbox = v[0];
                break;
            case TrackType::Shake:
                p.screen.shake = v[0];
                break;
            case TrackType::Trail:
                p.screen.trail = v[0] > 0.5f;
                break;
            case TrackType::ParticleEvent: {
                std::vector<splash::particles::Command>& commands = p.particles[t.target];
                for (const Keyframe& k : t.keyframes)
                    commands.push_back({k.frame, int(std::lround(k.value[0])), int(std::lround(k.value[1]))});
                std::stable_sort(commands.begin(), commands.end(),
                                 [](const auto& a, const auto& b) { return a.frame < b.frame; });
                p.frame = int(frame);
                break;
            }
            // UI and rumble: nothing in the Scene view to pose.
            default:
                break;
        }
    }
    return p;
}

splash::Quat quatEuler(splash::Vec3 deg) {
    const double h = 3.14159265358979323846 / 360.0;  // half angle, in radians per degree
    const double cx = std::cos(deg.x * h), sx = std::sin(deg.x * h);
    const double cy = std::cos(deg.y * h), sy = std::sin(deg.y * h);
    const double cz = std::cos(deg.z * h), sz = std::sin(deg.z * h);
    // qY * qX * qZ
    return {float(cy * sx * cz + sy * cx * sz), float(sy * cx * cz - cy * sx * sz), float(cy * cx * sz - sy * sx * cz),
            float(cy * cx * cz + sy * sx * sz)};
}

splash::SkinPlay skinPlay(const ObjectPose::Skin& pose, const std::vector<splash::BakedClip>& clips) {
    splash::SkinPlay p;
    if (clips.empty()) return p;
    // A clip that plays once stops at its end; the engine stops advancing it.
    auto run = [&](int c, int n, uint16_t* f, uint16_t* sf, bool* playing) {
        const splash::BakedClip& clip = clips[size_t(c)];
        for (int i = 0; i < n && *playing; i++)
            if (splash::skinAdvance(clip, false, f, sf, 4096)) *playing = false;
    };
    auto index = [&](int c) { return c >= 0 && size_t(c) < clips.size() ? c : 0; };
    p.clip = index(pose.clip);
    bool playing = true;
    run(p.clip, pose.frames, &p.frame, &p.subFrame, &playing);
    if (pose.fromClip >= 0 && pose.frames < pose.fadeFrames) {
        p.prevClip = index(pose.fromClip);
        bool prevPlaying = true;
        run(p.prevClip, pose.fromFrames, &p.prevFrame, &p.prevSubFrame, &prevPlaying);
        run(p.prevClip, pose.frames, &p.prevFrame, &p.prevSubFrame, &prevPlaying);
        p.fadeLength = pose.fadeFrames;
        p.fadePos = uint32_t(pose.frames) << 12;
    }
    return p;
}

void applyPreview(splash::Scene& scene, const Preview& preview) {
    // Objects, then lights: a light's pose is an object pose (its position)
    // plus the light component's own fields.
    std::vector<std::pair<std::string, ObjectPose>> poses(preview.objects.begin(), preview.objects.end());
    for (const auto& [name, lp] : preview.lights) {
        ObjectPose op;
        op.position = lp.position;
        poses.push_back({name, op});
    }
    for (size_t pi = 0; pi < poses.size(); ++pi) {
        const std::string& name = poses[pi].first;
        const ObjectPose& pose = poses[pi].second;
        const bool isLight = pi >= preview.objects.size();
        // Flattened again per target: an earlier target may be this one's parent.
        const std::vector<splash::FlatObject> flats = splash::flatten(scene);
        const splash::FlatObject* fo = nullptr;
        const splash::FlatObject* parent = nullptr;
        for (const splash::FlatObject& f : flats)
            if (f.object->name == name && (!isLight || f.object->light)) {
                fo = &f;
                break;
            }
        if (!fo) continue;
        for (const splash::FlatObject& f : flats)
            for (const splash::Object& c : f.object->children)
                if (&c == fo->object) parent = &f;
        // The scene is the caller's own copy; flatten only hands out const pointers into it.
        splash::Object& ob = const_cast<splash::Object&>(*fo->object);
        const splash::Quat pr = parent ? parent->worldRotation : splash::Quat{};
        const splash::Quat prInv{-pr.x, -pr.y, -pr.z, pr.w};
        if (pose.position) {
            splash::Vec3 local = *pose.position;
            if (parent) {
                local = splash::rotate(prInv, local - parent->worldPosition);
                const splash::Vec3 s = parent->lossyScale;
                local = {s.x != 0 ? local.x / s.x : 0, s.y != 0 ? local.y / s.y : 0, s.z != 0 ? local.z / s.z : 0};
            }
            ob.transform.position = local;
        }
        if (pose.rotation) ob.transform.rotation = quatNormalize(quatMul(prInv, quatEuler(*pose.rotation)));
        if (pose.active && !*pose.active) ob.mesh.reset();
        if (isLight) {
            const LightPose& lp = preview.lights.at(name);
            splash::LightComponent& l = *ob.light;
            if (lp.color) l.color = *lp.color;
            if (lp.intensity) l.intensity = *lp.intensity;
            if (lp.radius) l.range = *lp.radius;
            if (lp.enabled) l.enabled = *lp.enabled;
        }
    }
}

}  // namespace editor
