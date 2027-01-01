#include "splashpack/internal.hh"

namespace splash {

PackSpeed packSpeed(float metresPerSecond, float gte) {
    const float raw = metresPerSecond / 30.f / gte * 4096.f;
    PackSpeed s;
    s.whole = uint16_t(clampv(roundToInt(raw), 0, 65535));
    s.sixteenths = clampv(roundToInt(clampv(raw, 0.f, 65535.f) * 16.f) - s.whole * 16, -8, 7);
    return s;
}

AgentRecord agentRecord(const AgentComponent& a, uint16_t gameObjectIndex, int skinClips, float gte) {
    AgentRecord r;
    uint8_t* b = r.bytes.data();
    auto u16 = [&](size_t at, int v) {
        b[at] = uint8_t(v & 0xff);
        b[at + 1] = uint8_t((v >> 8) & 0xff);
    };
    auto fpU16 = [&](float units) { return clampv(roundToInt(units / gte * 4096.f), 0, 65535); };
    const size_t n = std::min<size_t>(a.waypoints.size(), size_t(kAgentMaxWaypoints));
    u16(0, gameObjectIndex);
    b[2] = uint8_t((a.startEnabled ? 0x01 : 0) | (a.vision && a.visionRange > 0 ? 0x02 : 0) |
                   (a.hearingRange > 0 ? 0x04 : 0) | (n > 0 ? 0x08 : 0));
    b[3] = uint8_t(n);
    const PackSpeed speed = packSpeed(a.moveSpeed, gte);
    u16(4, speed.whole);
    u16(6, fpU16(a.stopDistance));
    u16(8, fpU16(a.visionRange));
    // Half the cone, as a cosine: the engine compares cos(angle to target) with it.
    const float half = clampv(a.fov, 0.f, 360.f) * 0.5f * 3.14159265358979f / 180.f;
    u16(10, clampv(roundToInt(std::cos(half) * 4096.f), -4096, 4096));
    u16(12, fpU16(a.hearingRange));
    u16(14, clampv(a.alertTimeout, 0, 65535));
    for (int s = 0; s < kAgentStates; s++) {
        const int c = a.stateClips[size_t(s)];
        b[16 + s] = c >= 0 && c < skinClips ? uint8_t(c) : 0xFF;
    }
    b[24] = uint8_t(clampv(a.visionRegionDepth, 0, 8));
    b[25] = uint8_t(speed.sixteenths & 15);
    for (size_t i = 0; i < n; i++) {
        const Vec3& p = a.waypoints[i];
        r.waypoints.push_back({toWorldFixed12(p.x / gte), toWorldFixed12(-p.y / gte), toWorldFixed12(p.z / gte)});
    }
    return r;
}

std::vector<std::string> agentWarnings(const Object& o, const std::vector<AgentClipLoop>& loaded) {
    std::vector<std::string> out;
    if (!o.agent) return out;
    const AgentComponent& a = *o.agent;
    const std::string where = o.name + ": agent ";
    if (a.waypoints.size() > size_t(kAgentMaxWaypoints))
        out.push_back(where + "has " + std::to_string(a.waypoints.size()) +
                      " waypoints and the PS1 keeps 8; the rest are left out");
    if (!(a.fov > 0 && a.fov <= 360))
        out.push_back(where + "field of view must be more than 0 and at most 360 degrees; it is written as " +
                      std::to_string(int(std::lround(clampv(a.fov, 0.f, 360.f)))));
    const int clips = o.skin ? int(o.skin->clips.size()) : 0;
    for (int s = 0; s < kAgentStates; s++) {
        const int c = a.stateClips[size_t(s)];
        if (c < 0) continue;
        if (!o.skin)
            out.push_back(where + "plays a clip in state " + kAgentStateNames[s] +
                          " but the object has no skin; it plays nothing");
        else if (c >= clips)
            out.push_back(where + "state " + kAgentStateNames[s] + " plays clip " + std::to_string(c + 1) +
                          " of a skin with " + std::to_string(clips) + "; it plays nothing");
        else if (agentStateHolds(s) && c < int(loaded.size()) && !loaded[size_t(c)].loop)
            out.push_back(where + "state " + kAgentStateNames[s] + " plays clip " + loaded[size_t(c)].name +
                          ", which plays once; it stops on its last frame");
    }
    return out;
}

}  // namespace splash
