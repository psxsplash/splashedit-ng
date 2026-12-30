#include "splashpack/internal.hh"
#include "timelineevents.hh"

namespace splash {

namespace splashpack_detail {

void writeSequences(BinWriter& w, size_t tableOffsetPos, const std::vector<Sequence>& cutscenes, bool animation,
                    const std::vector<std::string>& objectNames, const std::set<std::string>& offObjectNames,
                    const std::vector<std::string>& clipNames, const std::vector<SkinTarget>& skinTargets,
                    const std::vector<UICanvas>& canvases, const std::vector<std::string>& lightNames,
                    const std::vector<std::string>& particleNames, int roomCount,
                    const std::vector<TimelineEvent>& events, const VramSettings& vs, float gte, ExportResult& res) {
    const std::string kind = animation ? "animation" : "cutscene";
    if (cutscenes.size() > size_t(kMaxCutscenes))
        res.errors.push_back(std::to_string(cutscenes.size()) + " " + kind + "s, psxsplash loads at most " +
                             std::to_string(kMaxCutscenes));
    // Skin event target -> (skin table index, clip index), or an error.
    auto resolveSkin = [&](const SkinAnimEvent& e, std::string& err) -> std::pair<int, int> {
        int found = -1;
        for (size_t i = 0; i < skinTargets.size(); i++)
            if (skinTargets[i].object == e.object) {
                if (found >= 0) {
                    err = "two skinned objects are named '" + e.object + "'";
                    return {-1, -1};
                }
                found = int(i);
            }
        if (found < 0) {
            err = "no skinned object named '" + e.object + "'";
            return {-1, -1};
        }
        const auto& clips = skinTargets[size_t(found)].clips;
        auto it = std::find(clips.begin(), clips.end(), e.clip);
        if (it == clips.end()) {
            err = "'" + e.object + "' has no clip named '" + e.clip + "'";
            return {-1, -1};
        }
        return {found, int(it - clips.begin())};
    };
    auto findElement = [&](const std::string& path) -> const UIElement* {
        size_t slash = path.find('/');
        if (slash == std::string::npos) return nullptr;
        for (const UICanvas& cv : canvases)
            if (cv.name == path.substr(0, slash))
                for (const UIElement& e : cv.elements)
                    if (e.name == path.substr(slash + 1)) return &e;
        return nullptr;
    };
    auto hasCanvas = [&](const std::string& n) {
        return std::any_of(canvases.begin(), canvases.end(), [&](const UICanvas& c) { return c.name == n; });
    };
    // Light track target -> index in the runtime light table, or -1.
    auto lightIndex = [&](const std::string& name) {
        auto it = std::find(lightNames.begin(), lightNames.end(), name);
        return it == lightNames.end() ? -1 : int(it - lightNames.begin());
    };
    auto isLight = isLightTrack;
    // Particle track target -> index in the particle table (the emitters in
    // the order the exporter writes them), or -1.
    auto particleIndex = [&](const std::string& name) {
        auto it = std::find(particleNames.begin(), particleNames.end(), name);
        return it == particleNames.end() ? -1 : int(it - particleNames.begin());
    };
    auto isParticle = [](TrackType t) { return t == TrackType::ParticleEvent; };
    auto int16Ok = [](int v) { return v >= -32768 && v <= 32767; };
    std::vector<std::string> seen;
    for (const Sequence& c : cutscenes) {
        std::string where = kind + " '" + c.name + "'";
        if (c.name.empty() || truncateUtf16(c.name, 24) != c.name)
            res.errors.push_back(where + ": the name must be 1..24 characters (Lua plays it by name)");
        if (std::find(seen.begin(), seen.end(), c.name) != seen.end())
            res.errors.push_back("two " + kind + "s are named '" + c.name + "'");
        seen.push_back(c.name);
        const int maxTracks = animation ? kMaxAnimTracks : kMaxCutsceneTracks;  // MAX_ANIM_TRACKS, MAX_TRACKS
        if (c.tracks.size() > size_t(maxTracks))
            res.errors.push_back(where + ": " + std::to_string(c.tracks.size()) + " tracks, at most " +
                                 std::to_string(maxTracks));
        if (c.audioEvents && c.audioEvents->size() > size_t(kMaxAudioEvents))
            res.errors.push_back(where + ": more than " + std::to_string(kMaxAudioEvents) + " audio events");
        if (c.skinEvents.size() > size_t(kMaxSkinEvents))
            res.errors.push_back(where + ": more than " + std::to_string(kMaxSkinEvents) + " skin events");
        for (const SkinAnimEvent& e : c.skinEvents) {
            std::string err;
            resolveSkin(e, err);
            if (!err.empty()) res.errors.push_back(where + ": " + err);
        }
        for (const CutsceneTrack& t : c.tracks) {
            // Editor-only types (Follow Path) are baked before this; their numbers are not psxsplash's.
            if (int(t.type) > int(TrackType::LuaEvent))
                res.errors.push_back(where + ": a track of an editor-only type reached the pack");
            if (t.keyframes.size() > size_t(kMaxKeyframes))
                res.errors.push_back(where + ": a track has more than " + std::to_string(kMaxKeyframes) + " keyframes");
            int ty = int(t.type);
            bool camera = t.type == TrackType::CameraPosition || t.type == TrackType::CameraRotation ||
                          t.type == TrackType::CameraH;
            if (animation && camera) res.errors.push_back(where + ": camera tracks only play in cutscenes");
            if (animation && isScreenTrack(t.type))
                res.errors.push_back(where + ": screen effect tracks only play in cutscenes");
            bool object = (ty >= 2 && ty <= 4) || t.type == TrackType::ObjectUVOffset;
            if (object &&
                std::find(objectNames.begin(), objectNames.end(), truncateUtf16(t.target, 24)) == objectNames.end()) {
                if (offObjectNames.count(truncateUtf16(t.target, 24)))
                    res.errors.push_back(where + ": '" + t.target +
                                         "' is switched off (or under an off parent), so it is not exported");
                else
                    res.errors.push_back(where + ": no exported object named '" + t.target + "' (objects need a mesh)");
            }
            if (t.type == TrackType::UICanvasVisible && !hasCanvas(t.target))
                res.errors.push_back(where + ": no canvas named '" + t.target + "'");
            if (ty >= 6 && ty <= 9 && !findElement(t.target))
                res.errors.push_back(where + ": no UI element '" + t.target + "' (write it as canvas/element)");
            if (isLight(t.type)) {
                if (lightIndex(t.target) < 0)
                    res.errors.push_back(where + ": no runtime point light named '" + t.target +
                                         "' (an active point light with runtime on, one of the first " +
                                         std::to_string(kMaxSceneLights) + ")");
                else if (std::count(lightNames.begin(), lightNames.end(), t.target) > 1)
                    res.errors.push_back(where + ": two runtime lights are named '" + t.target + "'");
            }
            if (isParticle(t.type)) {
                if (particleIndex(t.target) < 0) {
                    if (offObjectNames.count(truncateUtf16(t.target, 24)))
                        res.errors.push_back(
                            where + ": '" + t.target +
                            "' is switched off (or under an off parent), so its particle emitter is not exported");
                    else
                        res.errors.push_back(where + ": no particle emitter named '" + t.target +
                                             "' (an active object with a Particle Emitter)");
                } else if (std::count(particleNames.begin(), particleNames.end(), t.target) > 1) {
                    res.errors.push_back(where + ": two particle emitters are named '" + t.target + "'");
                }
                for (const Keyframe& k : t.keyframes) {
                    const int a = roundToInt(k.value[0]);
                    if (a < 0 || a > int(ParticleAction::Clear))
                        res.errors.push_back(where + ": a particle key at frame " + std::to_string(k.frame) +
                                             " has action " + std::to_string(a) +
                                             " (0 stop, 1 play, 2 burst, 3 clear)");
                }
            }
            if (t.type == TrackType::RoomVisible)
                for (const Keyframe& k : t.keyframes) {
                    // psxsplash ignores a room past its rooms (Room.SetVisible does too): the key would do nothing.
                    const int r = roundToInt(k.value[0]);
                    if (r < 0 || r >= roomCount)
                        res.errors.push_back(where + ": a room key at frame " + std::to_string(k.frame) +
                                             " names room " + std::to_string(r) +
                                             (roomCount == 0
                                                  ? std::string(", but the scene has no rooms")
                                                  : ", the scene's rooms are 0.." + std::to_string(roomCount - 1)));
                }
            if (t.type == TrackType::LuaEvent)
                for (const Keyframe& k : t.keyframes) {
                    const std::string at = where + ": a Lua event key at frame " + std::to_string(k.frame);
                    const int id = roundToInt(k.value[0]), arg = roundToInt(k.value[1]);
                    if (!int16Ok(id))
                        res.errors.push_back(at + " has id " + std::to_string(id) + ", outside -32768..32767");
                    else if (!findTimelineEvent(events, id))
                        res.errors.push_back(
                            at + " fires event id " + std::to_string(id) +
                            ", which is not one of the scene's timeline events (name it, or pick one)");
                    if (!int16Ok(arg))
                        res.errors.push_back(at + " has arg " + std::to_string(arg) + ", outside -32768..32767");
                }
        }
        if (c.audioEvents)
            for (const CutsceneAudioEvent& a : *c.audioEvents)
                if (std::find(clipNames.begin(), clipNames.end(), a.clip) == clipNames.end())
                    res.errors.push_back(where + ": no audio clip named '" + a.clip + "'");
    }
    if (!res.ok()) return;

    w.align4();
    w.patchU32(tableOffsetPos, uint32_t(w.pos()));
    std::vector<size_t> dataPos, namePos;
    std::vector<std::string> names;
    for (const Sequence& c : cutscenes) {
        names.push_back(c.name);
        dataPos.push_back(w.pos());
        w.u32(0);
        w.u8(uint8_t(names.back().size()));
        w.u8(0);
        w.u16(0);
        namePos.push_back(w.pos());
        w.u32(0);
    }
    for (size_t ci = 0; ci < cutscenes.size(); ci++) {
        const Sequence& c = cutscenes[ci];
        std::string where = kind + " '" + c.name + "'";
        w.align4();
        w.patchU32(dataPos[ci], uint32_t(w.pos()));
        w.u16(uint16_t(c.durationFrames));
        w.u8(uint8_t(c.tracks.size()));
        w.u8(uint8_t(c.audioEvents ? c.audioEvents->size() : 0));
        size_t tracksPos = w.pos();
        w.u32(0);
        size_t audioPos = 0;
        if (!animation) {
            audioPos = w.pos();
            w.u32(0);
        }
        w.u8(uint8_t(c.skinEvents.size()));
        w.u8(0);
        w.u16(0);
        size_t skinPos = w.pos();
        w.u32(0);

        w.align4();
        w.patchU32(tracksPos, uint32_t(w.pos()));
        std::vector<size_t> trackNamePos, keyPos;
        std::vector<std::string> trackNames;
        for (const CutsceneTrack& t : c.tracks) {
            int ty = int(t.type);
            bool named = (ty >= 2 && ty <= 9) || t.type == TrackType::ObjectUVOffset;
            std::string n =
                named ? (ty >= 5 && ty <= 9 ? truncateBytes(t.target, 255) : truncateUtf16(t.target, 24)) : "";
            w.u8(uint8_t(t.type));
            w.u8(uint8_t(t.keyframes.size()));
            w.u8(uint8_t(n.size()));
            w.u8(isLight(t.type)      ? uint8_t(lightIndex(t.target))
                 : isParticle(t.type) ? uint8_t(particleIndex(t.target))
                 : hasAxes(t.type)    ? uint8_t((t.keepAxes & 7) | (t.relative ? 8 : 0))
                                      : 0);
            trackNamePos.push_back(w.pos());
            w.u32(0);
            keyPos.push_back(w.pos());
            w.u32(0);
            trackNames.push_back(n);
        }
        bool clamped = false, brightClamped = false;
        auto coord = [&](float v) {
            int f = roundToInt((v / gte) * 4096.f);
            if (f < -32768 || f > 32767) clamped = true;
            return int16_t(clampv(f, -32768, 32767));
        };
        auto angle = [&](float deg) {
            int f = roundToInt(deg * 1024.f / 180.f);
            return int16_t(clampv(f, -32768, 32767));
        };
        auto byteOf = [](float v, int lo, int hi) { return int16_t(clampv(roundToInt(v), lo, hi)); };
        for (size_t ti = 0; ti < c.tracks.size(); ti++) {
            const CutsceneTrack& t = c.tracks[ti];
            std::vector<Keyframe> keys = t.keyframes;
            std::stable_sort(keys.begin(), keys.end(),
                             [](const Keyframe& a, const Keyframe& b) { return a.frame < b.frame; });
            // UI positions are offsets from the element's anchor: the same
            // anchor rounding correction as the element itself.
            int dx = 0, dy = 0;
            if (t.type == TrackType::UIPosition)
                if (const UIElement* e = findElement(t.target)) {
                    dx = bakeAxis(e->anchorMin[0], e->anchorMax[0], 0, 0, vs.resolutionX).pos;
                    dy = bakeAxis(e->anchorMin[1], e->anchorMax[1], 0, 0, vs.resolutionY).pos;
                }
            w.align4();
            w.patchU32(keyPos[ti], keys.empty() ? 0 : uint32_t(w.pos()));
            for (const Keyframe& k : keys) {
                // Command keys (particle, room, Lua event) fire once: no curve, written as Step.
                const Interp interp = isCommandTrack(t.type) ? Interp::Step : k.interp;
                w.u16(uint16_t((int(interp) << 13) | (k.frame & 0x1FFF)));
                const auto& v = k.value;
                int16_t o[3] = {0, 0, 0};
                switch (t.type) {
                    case TrackType::CameraPosition:
                    case TrackType::ObjectPosition:
                        o[0] = coord(v[0]), o[1] = coord(-v[1]), o[2] = coord(v[2]);
                        break;
                    case TrackType::CameraRotation:
                    case TrackType::ObjectRotation:
                        o[0] = angle(-v[0]), o[1] = angle(v[1]), o[2] = angle(-v[2]);
                        break;
                    case TrackType::ObjectActive:
                    case TrackType::UICanvasVisible:
                    case TrackType::UIElementVisible:
                    case TrackType::RumbleSmall:
                        o[0] = v[0] > 0.5f ? 1 : 0;
                        break;
                    case TrackType::UIProgress:
                        o[0] = byteOf(v[0], 0, 100);
                        break;
                    case TrackType::UIPosition:
                        o[0] = int16_t(clampv(roundToInt(v[0]) + dx, -32768, 32767));
                        o[1] = int16_t(clampv(roundToInt(v[1]) + dy, -32768, 32767));
                        break;
                    case TrackType::UIColor:
                        for (int i = 0; i < 3; i++) o[i] = byteOf(v[size_t(i)] * 255.f, 0, 255);
                        break;
                    case TrackType::CameraH:
                        o[0] = byteOf(v[0], 1, 1024);
                        break;
                    case TrackType::RumbleLarge:
                        o[0] = byteOf(v[0], 0, 255);
                        break;
                    case TrackType::ObjectUVOffset:
                        o[0] = byteOf(v[0], 0, 255), o[1] = byteOf(v[1], 0, 255);
                        break;
                    case TrackType::LightPosition:
                        o[0] = coord(v[0]), o[1] = coord(-v[1]), o[2] = coord(v[2]);
                        break;
                    case TrackType::LightColor:
                        for (int i = 0; i < 3; i++) o[i] = byteOf(v[size_t(i)] * 255.f, 0, 255);
                        break;
                    case TrackType::LightIntensity:
                        if (roundToInt(v[0] * 4096.f) > 32767) brightClamped = true;
                        o[0] = byteOf(v[0] * 4096.f, 0, 32767);
                        break;
                    case TrackType::LightRadius:
                        o[0] = std::max<int16_t>(0, coord(v[0]));
                        break;
                    case TrackType::LightEnabled:
                        o[0] = v[0] > 0.5f ? 1 : 0;
                        break;
                    case TrackType::ScreenFade:
                        o[0] = byteOf(v[0] * 255.f, 0, 255);
                        break;
                    case TrackType::ScreenFadeColor:
                        for (int i = 0; i < 3; i++) o[i] = byteOf(v[size_t(i)] * 255.f, 0, 255);
                        break;
                    case TrackType::Letterbox:
                        o[0] = byteOf(v[0], 0, vs.resolutionY / 2);
                        break;
                    case TrackType::Shake:
                        o[0] = byteOf(v[0], 0, 64);
                        break;
                    case TrackType::Trail:
                        o[0] = v[0] > 0.5f ? 1 : 0;
                        break;
                    case TrackType::ParticleEvent: {
                        const int a = roundToInt(v[0]);
                        o[0] = int16_t(a);
                        o[1] = a == int(ParticleAction::Burst) ? byteOf(v[1], 0, 32767) : 0;
                        break;
                    }
                    case TrackType::RoomVisible:
                        o[0] = int16_t(roundToInt(v[0]));
                        o[1] = v[1] > 0.5f ? 1 : 0;
                        o[2] = v[2] > 0.5f ? 1 : 0;
                        break;
                    case TrackType::LuaEvent:
                        o[0] = int16_t(roundToInt(v[0]));
                        o[1] = int16_t(roundToInt(v[1]));
                        break;
                }
                for (int16_t x : o) w.i16(x);
            }
        }
        if (clamped)
            res.warnings.push_back(where + ": a position or radius key is farther than 8 PSX units (" +
                                   std::to_string(int(8 * gte)) + " scene units) from the origin and was clamped");
        if (brightClamped)
            res.warnings.push_back(where + ": a light intensity key above 8 was clamped to 8 (tracks hold 4.12)");
        for (size_t ti = 0; ti < c.tracks.size(); ti++) {
            if (trackNames[ti].empty()) continue;
            w.patchU32(trackNamePos[ti], uint32_t(w.pos()));
            w.bytes(trackNames[ti]);
            w.u8(0);
        }
        if (c.audioEvents && !c.audioEvents->empty()) {
            std::vector<CutsceneAudioEvent> ev = *c.audioEvents;
            std::stable_sort(ev.begin(), ev.end(), [](const auto& a, const auto& b) { return a.frame < b.frame; });
            w.align4();
            w.patchU32(audioPos, uint32_t(w.pos()));
            for (const CutsceneAudioEvent& a : ev) {
                w.u16(uint16_t(a.frame));
                w.u8(uint8_t(std::find(clipNames.begin(), clipNames.end(), a.clip) - clipNames.begin()));
                w.u8(uint8_t(a.volume));
                w.u8(uint8_t(a.pan));
                w.u8(0);
                w.u16(0);
            }
        }
        if (!c.skinEvents.empty()) {
            std::vector<SkinAnimEvent> ev = c.skinEvents;
            std::stable_sort(ev.begin(), ev.end(), [](const auto& a, const auto& b) { return a.frame < b.frame; });
            w.align4();
            w.patchU32(skinPos, uint32_t(w.pos()));
            for (const SkinAnimEvent& e : ev) {
                std::string err;
                auto [skin, clip] = resolveSkin(e, err);
                w.u16(uint16_t(e.frame));
                w.u8(uint8_t(skin));
                w.u8(uint8_t(clip));
                w.u8(e.loop ? 1 : 0);
                w.u8(0);
                w.u16(0);
            }
        }
        w.patchU32(namePos[ci], uint32_t(w.pos()));
        w.bytes(names[ci]);
        w.u8(0);
    }
}

}  // namespace splashpack_detail

std::array<int, 2> uiPositionTrackStart(const UIElement& e, const VramSettings& vs) {
    // writeUi's stored layout (a line keeps its endpoint and no anchors), then
    // UISystem::resolveLayout: anchor byte * resolution >> 8 plus the offset,
    // clamped at 0 but for a triangle, which keeps its place off the screen.
    const bool line = e.type == UIElementType::Line;
    const int res[2] = {vs.resolutionX, vs.resolutionY};
    std::array<int, 2> out{};
    for (int i = 0; i < 2; i++) {
        BakedAxis b = line ? BakedAxis{0, 0, int16_t(e.from[size_t(i)]), 0}
                           : bakeAxis(e.anchorMin[size_t(i)], e.anchorMax[size_t(i)], e.rect[size_t(i)],
                                      e.rect[size_t(i) + 2], res[i]);
        int resolved = int16_t(((b.amin * res[i]) >> 8) + b.pos);
        if (e.type != UIElementType::Triangle) resolved = std::max(resolved, 0);
        // writeSequences adds this to every key of the track.
        int keyOffset = bakeAxis(e.anchorMin[size_t(i)], e.anchorMax[size_t(i)], 0, 0, res[i]).pos;
        out[size_t(i)] = resolved - keyOffset;
    }
    return out;
}

}  // namespace splash
