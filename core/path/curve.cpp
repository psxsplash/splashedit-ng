#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

#include "path.hh"
#include "path/internal.hh"

namespace splash {

namespace path_detail {

constexpr float kPi = 3.14159265358979f;

Vec3 lerp3(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }

// Barry and Goldman's pyramid for one centripetal Catmull-Rom segment p1..p2.
Vec3 crPoint(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, float u01) {
    auto knot = [](Vec3 a, Vec3 b) { return std::max(std::sqrt(magnitude(b - a)), 1e-4f); };
    const float t0 = 0, t1 = t0 + knot(p0, p1), t2 = t1 + knot(p1, p2), t3 = t2 + knot(p2, p3);
    const float u = t1 + (t2 - t1) * u01;
    auto mix = [](Vec3 a, Vec3 b, float ta, float tb, float t) {
        return a * ((tb - t) / (tb - ta)) + b * ((t - ta) / (tb - ta));
    };
    const Vec3 a1 = mix(p0, p1, t0, t1, u), a2 = mix(p1, p2, t1, t2, u), a3 = mix(p2, p3, t2, t3, u);
    const Vec3 b1 = mix(a1, a2, t0, t2, u), b2 = mix(a2, a3, t1, t3, u);
    return mix(b1, b2, t1, t2, u);
}

// Index of the dense segment holding arc length s.
size_t segmentAt(const PathCurve& c, float s) {
    auto it = std::upper_bound(c.acc.begin(), c.acc.end(), s);
    size_t k = it == c.acc.begin() ? 0 : size_t(it - c.acc.begin()) - 1;
    return std::min(k, c.dense.size() - 2);
}

std::string cm(float m) {
    char b[32];
    std::snprintf(b, sizeof b, "%.0f cm", double(m * 100.f));
    return b;
}

const FlatObject* findPath(const std::vector<FlatObject>& flat, const std::string& name) {
    for (const FlatObject& fo : flat)
        if (fo.object->path && fo.object->name == name) return &fo;
    return nullptr;
}

}  // namespace path_detail

using namespace path_detail;

PathCurve buildCurve(const std::vector<Vec3>& pts, bool closed, int perSegment) {
    PathCurve c;
    c.closed = closed && pts.size() > 2;
    const size_t n = pts.size();
    if (n == 0) return c;
    if (n == 1) {
        c.dense = {pts[0], pts[0]};
        c.acc = {0, 0};
        return c;
    }
    auto at = [&](long i) -> Vec3 {
        if (c.closed) return pts[size_t(((i % long(n)) + long(n)) % long(n))];
        if (i < 0) return pts[0] * 2.f - pts[1];
        if (i >= long(n)) return pts[n - 1] * 2.f - pts[n - 2];
        return pts[size_t(i)];
    };
    const long segs = c.closed ? long(n) : long(n) - 1;
    for (long i = 0; i < segs; i++)
        for (int j = 0; j < perSegment; j++)
            c.dense.push_back(crPoint(at(i - 1), at(i), at(i + 1), at(i + 2), float(j) / float(perSegment)));
    c.dense.push_back(c.closed ? pts[0] : pts[n - 1]);
    c.acc.push_back(0);
    for (size_t i = 1; i < c.dense.size(); i++) c.acc.push_back(c.acc.back() + magnitude(c.dense[i] - c.dense[i - 1]));
    c.length = c.acc.back();
    return c;
}

Vec3 curvePoint(const PathCurve& c, float t) {
    if (c.dense.empty()) return {};
    if (c.length <= 0) return c.dense[0];
    const float s = std::clamp(t, 0.f, 1.f) * c.length;
    const size_t k = segmentAt(c, s);
    const float len = c.acc[k + 1] - c.acc[k];
    return len > 0 ? lerp3(c.dense[k], c.dense[k + 1], (s - c.acc[k]) / len) : c.dense[k];
}

Vec3 curveDirection(const PathCurve& c, float t) {
    if (c.dense.size() < 2 || c.length <= 0) return {};
    size_t k = segmentAt(c, std::clamp(t, 0.f, 1.f) * c.length);
    // Skip zero-length pieces (repeated points).
    for (size_t i = k; i + 1 < c.dense.size(); i++)
        if (sqrMagnitude(c.dense[i + 1] - c.dense[i]) > 1e-12f) return normalized(c.dense[i + 1] - c.dense[i]);
    for (size_t i = k + 1; i-- > 0;)
        if (sqrMagnitude(c.dense[i + 1] - c.dense[i]) > 1e-12f) return normalized(c.dense[i + 1] - c.dense[i]);
    return {};
}

std::vector<Vec3> worldPoints(const FlatObject& fo) {
    std::vector<Vec3> out;
    if (fo.object->path)
        for (const Vec3& p : fo.object->path->points) out.push_back(fo.localToWorld.point(p));
    return out;
}

PathCurve worldCurve(const FlatObject& fo) {
    return buildCurve(worldPoints(fo), fo.object->path && fo.object->path->closed);
}

float modeProgress(PathMode m, float laps) {
    if (!(laps > 0)) return 0;
    switch (m) {
        case PathMode::Once:
            return std::min(laps, 1.f);
        case PathMode::Loop:
            return laps - std::floor(laps);
        case PathMode::PingPong: {
            const float x = std::fmod(laps, 2.f);
            return x <= 1.f ? x : 2.f - x;
        }
    }
    return 0;
}

float yawDegrees(Vec3 d) { return std::atan2(d.x, d.z) * 180.f / kPi; }
float pitchDegrees(Vec3 d) { return -std::atan2(d.y, std::sqrt(d.x * d.x + d.z * d.z)) * 180.f / kPi; }

std::vector<int> fitKeys(const std::vector<std::vector<float>>& v, int maxKeys, float* maxError) {
    std::vector<int> keys;
    const int n = int(v.size());
    if (maxError) *maxError = 0;
    if (n == 0) return keys;
    if (n == 1 || maxKeys < 2) return {0};
    keys = {0, n - 1};
    auto err = [&](int a, int b, int i) {
        const float t = float(i - a) / float(b - a);
        float d2 = 0;
        for (size_t k = 0; k < v[size_t(i)].size(); k++) {
            const float e = v[size_t(a)][k] + (v[size_t(b)][k] - v[size_t(a)][k]) * t - v[size_t(i)][k];
            d2 += e * e;
        }
        return std::sqrt(d2);
    };
    for (;;) {
        float worst = 0;
        int at = -1;
        for (size_t s = 0; s + 1 < keys.size(); s++)
            for (int i = keys[s] + 1; i < keys[s + 1]; i++) {
                const float e = err(keys[s], keys[s + 1], i);
                if (e > worst) worst = e, at = i;
            }
        if (at < 0 || worst < 1e-4f || int(keys.size()) >= maxKeys) {
            if (maxError) *maxError = at < 0 ? 0 : worst;
            break;
        }
        keys.insert(std::upper_bound(keys.begin(), keys.end(), at), at);
    }
    return keys;
}

static float curveAt(const std::vector<Keyframe>& ks, float frame) {
    // timeline.cpp sample(): between keys the later key's curve, after the last it holds.
    auto curve = [](float t, Interp m) {
        switch (m) {
            case Interp::Linear:
                return t;
            case Interp::Step:
                return 0.f;
            case Interp::EaseIn:
                return t * t;
            case Interp::EaseOut:
                return t * (2 - t);
            case Interp::EaseInOut:
                return t * t * (3 - 2 * t);
        }
        return t;
    };
    if (frame <= float(ks.front().frame) || ks.size() == 1) return ks.front().value[0];
    if (frame >= float(ks.back().frame)) return ks.back().value[0];
    size_t b = 1;
    while (b < ks.size() && float(ks[b].frame) <= frame) ++b;
    const Keyframe &ka = ks[b - 1], &kb = ks[b];
    const int span = kb.frame - ka.frame;
    if (span <= 0) return ka.value[0];
    const float t = std::clamp((frame - float(ka.frame)) / float(span), 0.f, 1.f);
    return ka.value[0] + (kb.value[0] - ka.value[0]) * curve(t, kb.interp);
}

CutsceneTrack bakeFollowTrack(const Scene& scene, const CutsceneTrack& track, std::string* problem) {
    CutsceneTrack out;
    out.type = track.target.empty() ? TrackType::CameraPosition : TrackType::ObjectPosition;
    out.target = track.target;
    const std::vector<FlatObject> flat = flatten(scene);
    const FlatObject* po = findPath(flat, track.path);
    if (!po) {
        if (problem) *problem = track.path.empty() ? "no path chosen" : "no path named '" + track.path + "'";
        return out;
    }
    if (track.keyframes.empty()) {
        if (problem) *problem = "no keys";
        return out;
    }
    std::vector<Keyframe> ks = track.keyframes;
    std::stable_sort(ks.begin(), ks.end(), [](const Keyframe& a, const Keyframe& b) { return a.frame < b.frame; });
    const PathCurve c = worldCurve(*po);
    const int f0 = ks.front().frame, f1 = ks.back().frame;
    std::vector<std::vector<float>> per;
    for (int f = f0; f <= f1; f++) {
        const Vec3 p = curvePoint(c, std::clamp(curveAt(ks, float(f)), 0.f, 1.f));
        per.push_back({p.x, p.y, p.z});
    }
    float maxErr = 0;
    for (int i : fitKeys(per, kPathMaxKeys, &maxErr)) {
        Keyframe k;
        k.frame = f0 + i;
        k.value = {per[size_t(i)][0], per[size_t(i)][1], per[size_t(i)][2]};
        out.keyframes.push_back(k);
    }
    if (problem && maxErr > 0.05f)
        *problem = "the " + std::to_string(kPathMaxKeys) + "-keyframe cap cuts corners by up to " + cm(maxErr);
    return out;
}

bool sceneUsesPaths(const Scene& scene) {
    std::function<bool(const Object&)> any = [&](const Object& o) {
        if (o.path || o.followPath) return true;
        for (const Object& c : o.children)
            if (any(c)) return true;
        return false;
    };
    for (const Object& o : scene.objects)
        if (any(o)) return true;
    auto hasTrack = [](const std::vector<CutsceneTrack>& ts) {
        return std::any_of(ts.begin(), ts.end(),
                           [](const CutsceneTrack& t) { return t.type == TrackType::FollowPath; });
    };
    for (const Cutscene& c : scene.cutscenes)
        if (hasTrack(c.tracks)) return true;
    for (const Animation& a : scene.animations)
        if (hasTrack(a.tracks)) return true;
    return false;
}

}  // namespace splash
