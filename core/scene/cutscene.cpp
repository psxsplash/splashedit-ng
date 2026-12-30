#include "scene/internal.hh"

namespace splash::sceneimpl {

namespace {

const std::initializer_list<std::pair<const char*, TrackType>> kTrackTypes = {
    {"cameraPosition", TrackType::CameraPosition},
    {"cameraRotation", TrackType::CameraRotation},
    {"objectPosition", TrackType::ObjectPosition},
    {"objectRotation", TrackType::ObjectRotation},
    {"objectActive", TrackType::ObjectActive},
    {"uiCanvasVisible", TrackType::UICanvasVisible},
    {"uiElementVisible", TrackType::UIElementVisible},
    {"uiProgress", TrackType::UIProgress},
    {"uiPosition", TrackType::UIPosition},
    {"uiColor", TrackType::UIColor},
    {"cameraH", TrackType::CameraH},
    {"rumbleSmall", TrackType::RumbleSmall},
    {"rumbleLarge", TrackType::RumbleLarge},
    {"objectUVOffset", TrackType::ObjectUVOffset},
    {"lightPosition", TrackType::LightPosition},
    {"lightColor", TrackType::LightColor},
    {"lightIntensity", TrackType::LightIntensity},
    {"lightRadius", TrackType::LightRadius},
    {"lightEnabled", TrackType::LightEnabled},
    {"particle", TrackType::ParticleEvent},
    {"roomVisible", TrackType::RoomVisible},
    {"luaEvent", TrackType::LuaEvent},
    {"followPath", TrackType::FollowPath},
    {"screenFade", TrackType::ScreenFade},
    {"screenFadeColor", TrackType::ScreenFadeColor},
    {"letterbox", TrackType::Letterbox},
    {"shake", TrackType::Shake},
    {"trail", TrackType::Trail}};

const std::initializer_list<std::pair<const char*, Interp>> kInterps = {{"linear", Interp::Linear},
                                                                        {"step", Interp::Step},
                                                                        {"easeIn", Interp::EaseIn},
                                                                        {"easeOut", Interp::EaseOut},
                                                                        {"easeInOut", Interp::EaseInOut}};

json writeTrack(const CutsceneTrack& t) {
    json keys = json::array();
    for (const Keyframe& k : t.keyframes) {
        json kj = {{"frame", k.frame},
                   {"value", json::array({k.value[0], k.value[1], k.value[2]})},
                   {"interp", enumTo(k.interp, kInterps)}};
        putExtras(kj, k.extra);
        keys.push_back(kj);
    }
    json j = {{"type", enumTo(t.type, kTrackTypes)}, {"target", t.target}, {"keyframes", keys}};
    if (t.type == TrackType::FollowPath) j["path"] = t.path;
    if (hasAxes(t.type) && t.keepAxes) {
        std::string axes;
        for (int i = 0; i < 3; i++)
            if (!(t.keepAxes & (1 << i))) axes += "xyz"[i];
        j["axes"] = axes;
    }
    if (hasAxes(t.type) && t.relative) j["relative"] = true;
    putExtras(j, t.extra);
    return j;
}

json writeSkinEvents(const std::vector<SkinAnimEvent>& evs) {
    json out = json::array();
    for (const SkinAnimEvent& e : evs) {
        json ej = {{"frame", e.frame}, {"object", e.object}, {"clip", e.clip}, {"loop", e.loop}};
        putExtras(ej, e.extra);
        out.push_back(ej);
    }
    return out;
}

}  // namespace

json writeCutscene(const Cutscene& c) {
    json tracks = json::array(), audio = json::array();
    for (const CutsceneTrack& t : c.tracks) tracks.push_back(writeTrack(t));
    for (const CutsceneAudioEvent& a : c.audioEvents) {
        json aj = {{"frame", a.frame}, {"clip", a.clip}, {"volume", a.volume}, {"pan", a.pan}};
        putExtras(aj, a.extra);
        audio.push_back(aj);
    }
    json j = {{"name", c.name}, {"durationFrames", c.durationFrames}, {"tracks", tracks}, {"audioEvents", audio}};
    if (!c.skinEvents.empty()) j["skinEvents"] = writeSkinEvents(c.skinEvents);
    putExtras(j, c.extra);
    return j;
}

json writeAnimation(const Animation& a) {
    json tracks = json::array();
    for (const CutsceneTrack& t : a.tracks) tracks.push_back(writeTrack(t));
    json j = {{"name", a.name}, {"durationFrames", a.durationFrames}, {"tracks", tracks}};
    if (!a.skinEvents.empty()) j["skinEvents"] = writeSkinEvents(a.skinEvents);
    putExtras(j, a.extra);
    return j;
}

namespace {

template <class Bad>
CutsceneTrack readTrack(const json& tj, const Bad& bad) {
    CutsceneTrack t;
    t.type = enumFrom(tj.at("type"), kTrackTypes);
    t.target = tj.value("target", "");
    if (t.type == TrackType::FollowPath) t.path = tj.value("path", "");
    if (hasAxes(t.type)) {
        if (tj.contains("axes")) {
            const std::string axes = tj["axes"].get<std::string>();
            t.keepAxes = 7;
            for (char ch : axes) {
                if (ch < 'x' || ch > 'z') bad("track axes must be some of x, y and z, not '" + axes + "'");
                t.keepAxes &= uint8_t(~(1 << (ch - 'x')));
            }
            if (t.keepAxes == 7) bad("a track needs at least one of the axes x, y and z");
        }
        t.relative = tj.value("relative", false);
    }
    for (const json& kj : tj.value("keyframes", json::array())) {
        Keyframe k;
        k.frame = kj.value("frame", 0);
        if (k.frame < 0 || k.frame > 8191) bad("keyframe frame must be 0..8191");
        if (kj.contains("value"))
            for (size_t i = 0; i < 3; i++) k.value[i] = f(kj["value"].at(i));
        if (kj.contains("interp")) k.interp = enumFrom(kj["interp"], kInterps);
        k.extra = extrasOf(kj, json{{"frame", 0}, {"value", 0}, {"interp", 0}});
        t.keyframes.push_back(k);
    }
    t.extra = extrasOf(tj, writeTrack(t));
    return t;
}

template <class Bad>
std::vector<SkinAnimEvent> readSkinEvents(const json& j, const Bad& bad) {
    std::vector<SkinAnimEvent> out;
    for (const json& ej : j.value("skinEvents", json::array())) {
        SkinAnimEvent e;
        e.frame = ej.value("frame", 0);
        e.object = ej.value("object", "");
        e.clip = ej.value("clip", "");
        e.loop = ej.value("loop", false);
        if (e.frame < 0 || e.frame > 65535) bad("skin event frame must be 0..65535");
        e.extra = extrasOf(ej, json{{"frame", 0}, {"object", 0}, {"clip", 0}, {"loop", 0}});
        out.push_back(std::move(e));
    }
    return out;
}

}  // namespace

Cutscene readCutscene(const json& j) {
    Cutscene c;
    c.name = j.value("name", "");
    auto bad = [&](const std::string& what) { fail("cutscene '" + c.name + "': " + what); };
    c.durationFrames = j.value("durationFrames", c.durationFrames);
    if (c.durationFrames < 1 || c.durationFrames > 65535) bad("durationFrames must be 1..65535");
    for (const json& tj : j.value("tracks", json::array())) c.tracks.push_back(readTrack(tj, bad));
    for (const json& aj : j.value("audioEvents", json::array())) {
        CutsceneAudioEvent a;
        a.frame = aj.value("frame", 0);
        a.clip = aj.value("clip", "");
        a.volume = aj.value("volume", a.volume);
        a.pan = aj.value("pan", a.pan);
        if (a.frame < 0 || a.frame > 65535) bad("audio event frame must be 0..65535");
        if (a.volume < 0 || a.volume > 128) bad("audio event volume must be 0..128");
        if (a.pan < 0 || a.pan > 127) bad("audio event pan must be 0..127");
        a.extra = extrasOf(aj, json{{"frame", 0}, {"clip", 0}, {"volume", 0}, {"pan", 0}});
        c.audioEvents.push_back(std::move(a));
    }
    c.skinEvents = readSkinEvents(j, bad);
    json known = writeCutscene(c);
    known["skinEvents"] = 0;
    c.extra = extrasOf(j, known);
    return c;
}

json writeTimelineEvent(const TimelineEvent& e) {
    json j = {{"name", e.name}, {"id", e.id}};
    putExtras(j, e.extra);
    return j;
}

TimelineEvent readTimelineEvent(const json& j) {
    TimelineEvent e;
    e.name = j.value("name", "");
    e.id = j.value("id", e.id);
    e.extra = extrasOf(j, writeTimelineEvent(e));
    return e;
}

Animation readAnimation(const json& j) {
    Animation a;
    a.name = j.value("name", "");
    auto bad = [&](const std::string& what) { fail("animation '" + a.name + "': " + what); };
    a.durationFrames = j.value("durationFrames", a.durationFrames);
    if (a.durationFrames < 1 || a.durationFrames > 65535) bad("durationFrames must be 1..65535");
    for (const json& tj : j.value("tracks", json::array())) a.tracks.push_back(readTrack(tj, bad));
    a.skinEvents = readSkinEvents(j, bad);
    json known = writeAnimation(a);
    known["skinEvents"] = 0;
    a.extra = extrasOf(j, known);
    return a;
}

}  // namespace splash::sceneimpl

namespace splash {

using namespace sceneimpl;

namespace {
const std::initializer_list<std::pair<const char*, AnimProperty>> kAnimProps = {
    {"position", AnimProperty::Position}, {"rotation", AnimProperty::Rotation}, {"scale", AnimProperty::Scale}};
const std::initializer_list<std::pair<const char*, AnimInterp>> kAnimInterps = {{"linear", AnimInterp::Linear},
                                                                                {"step", AnimInterp::Step}};
}  // namespace

AnimClip loadAnim(const fs::path& file) {
    json j = readJson(file);
    if (j.value("format", "") != "splashedit-ng/anim") fail(file.string() + ": not a splashedit-ng anim");
    checkVersion(j, file);
    AnimClip c;
    c.name = j.at("name").get<std::string>();
    c.length = j.at("length").get<float>();
    if (!(c.length >= 0)) fail(file.string() + ": length must be >= 0");
    c.loop = j.value("loop", false);
    for (const json& cj : j.value("channels", json::array())) {
        AnimChannel ch;
        ch.joint = cj.at("joint").get<std::string>();
        ch.property = enumFrom(cj.at("property"), kAnimProps);
        if (cj.contains("interpolation")) ch.interp = enumFrom(cj["interpolation"], kAnimInterps);
        for (const json& x : cj.at("times")) ch.times.push_back(x.get<float>());
        for (const json& x : cj.at("values")) ch.values.push_back(x.get<float>());
        size_t stride = ch.property == AnimProperty::Rotation ? 4 : 3;
        if (ch.times.empty()) fail(file.string() + ": channel '" + ch.joint + "' has no keys");
        if (ch.values.size() != ch.times.size() * stride)
            fail(file.string() + ": channel '" + ch.joint + "' needs " + std::to_string(stride) + " values per key");
        for (size_t i = 1; i < ch.times.size(); i++)
            if (ch.times[i] < ch.times[i - 1]) fail(file.string() + ": channel '" + ch.joint + "' times not ascending");
        c.channels.push_back(std::move(ch));
    }
    return c;
}

void saveAnim(const AnimClip& c, const fs::path& file) {
    json j;
    j["format"] = "splashedit-ng/anim";
    j["version"] = kFormatVersion;
    j["name"] = c.name;
    j["length"] = c.length;
    j["loop"] = c.loop;
    json chs = json::array();
    for (const AnimChannel& ch : c.channels)
        chs.push_back({{"joint", ch.joint},
                       {"property", enumTo(ch.property, kAnimProps)},
                       {"interpolation", enumTo(ch.interp, kAnimInterps)},
                       {"times", ch.times},
                       {"values", ch.values}});
    j["channels"] = chs;
    writeJson(j, file);
}

bool defaultClipLoop(const std::string& name) {
    static const char* const kLooping[] = {"idle",   "walk", "run", "jog",    "loop", "cycle",
                                           "patrol", "swim", "fly", "breath", "hover"};
    auto check = [](const std::string& word) {
        for (const char* k : kLooping)
            if (word.rfind(k, 0) == 0) return true;
        return false;
    };
    std::string word;
    for (size_t i = 0; i <= name.size(); i++) {
        const unsigned char ch = i < name.size() ? static_cast<unsigned char>(name[i]) : 0;
        const bool letter = std::isalpha(ch) != 0;
        const bool camel = letter && std::isupper(ch) && i > 0 && std::islower(static_cast<unsigned char>(name[i - 1]));
        if (!letter || camel) {
            if (check(word)) return true;
            word.clear();
        }
        if (letter) word += char(std::tolower(ch));
    }
    return false;
}

CutsceneTrack bakeRotationAxes(CutsceneTrack t, const std::array<float, 3>& start) {
    if (t.type != TrackType::ObjectRotation || (!t.keepAxes && !t.relative) || t.keyframes.empty()) return t;
    int first = t.keyframes.front().frame;
    for (Keyframe& k : t.keyframes) {
        first = std::min(first, k.frame);
        for (int i = 0; i < 3; i++) {
            if (t.keepAxes & (1 << i))
                k.value[size_t(i)] = start[size_t(i)];
            else if (t.relative)
                k.value[size_t(i)] += start[size_t(i)];
        }
    }
    // The engine blends into a late first key from 0, 0, 0.
    if (first > 0) {
        Keyframe k;
        k.value = start;
        t.keyframes.insert(t.keyframes.begin(), k);
    }
    t.keepAxes = 0;
    t.relative = false;
    return t;
}

}  // namespace splash
