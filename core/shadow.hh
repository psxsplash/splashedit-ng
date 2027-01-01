#pragma once

// Shadows: what the console draws under an object whose mesh has Shadow =
// Blob or Silhouette (at the end of this file), in editor terms (world metres, Y up). The exporter writes the
// splashpack shadow table from these constants, the scene view draws blobFor()
// and the tests check it; psxsplash's src/effects/shadowmath.hh and
// Renderer::renderShadows draw the same model on the console:
//
//   floor    = the nav region under the object (the one whose floor is
//              nearest the bottom of its bounds, no higher than their middle
//              and at most kFadeHeight below), else the bottom of its bounds.
//              On the console an object that has moved (Lua, an animation or
//              a cutscene) and has no nav floor under it, in a scene with
//              nav, gets no blob: it is in the air. The editor shows objects
//              where they start, so it always uses its bounds there.
//   h        = bounds bottom - floor
//   fade     = max(0, 1 - h / kFadeHeight)
//   radius   = size * fade
//   darkness = darkness * fade * edge
//
// edge fades a blob whose centre is within radius of where its floor ends (a
// nav region's walk-off edge: its other edges are a player radius in from a
// wall or a drop, so the floor goes on past them) linearly to 0 at that edge. The rim
// lies on the floor's plane, so the blob tilts with a ramp. On the bounds
// floor the rim is clamped into the X/Z footprint of the object the caster
// stands on (the first support box whose top is within a tolerance of the
// bounds bottom and whose footprint holds the centre), so it does not hang
// over that object's edge. The console fades the blob into fog; the scene
// view applies the same fade as its scene.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "splashpack.hh"

namespace splash::shadow {

constexpr float kFadeHeight = 2.5f;                 // metres above the floor at which a blob is gone
constexpr float kMinSize = 0.05f, kMaxSize = 10.f;  // metres
constexpr int kRimVerts = 8;
constexpr int kMaxSceneShadows = 32;  // psxsplash MAX_SCENE_SHADOWS; the rest are dropped
// The splashpack record's mode. A closed mesh's silhouette leaves out the
// triangles facing away from the light.
constexpr uint8_t kModeBlob = 1, kModeSilhouette = 2, kModeSilhouetteClosed = 3;
constexpr size_t kRecordBytes = 8;
// Render buffer bytes per blob: two TPage fragments and eight Gouraud triangles.
constexpr uint32_t kBumpBytes = 2 * 8 + kRimVerts * 28;
// Per silhouette: a flat triangle per triangle of the mesh (psxsplash leaves
// room for a textured one each when the scene has fog mask CLUTs), and two TPage and
// two MaskControl fragments around those of each depth step (31 at most;
// eight allow for the usual shadow, and for the rectangles under a trail).
inline uint32_t silhouetteBumpBytes(size_t triangles, bool masks = false) {
    return uint32_t(triangles) * (masks ? 32 : 20) + 8 * 32;
}

// Darkness percent -> the 0..255 the console subtracts at the centre.
inline uint8_t darknessByte(float percent) { return uint8_t(std::lround(std::clamp(percent, 0.f, 100.f) * 2.55f)); }

// The Size a blob gets when Shadow is switched to Blob, from the object's
// world bounds' X and Z extents (full widths, metres): the larger one, so the
// radius is twice the object's half-width. The fan fades linearly to the rim,
// so at the object's edge it is then half its centre darkness and shows around
// the feet; at 1.3 half-widths it would be a quarter and hide behind the body.
// Clamped to 0.25..4 m and rounded to 0.05 m.
inline float sizeForFootprint(float extentX, float extentZ) {
    const float r = std::clamp(std::max(extentX, extentZ), 0.25f, 4.f);
    return std::round(r / 0.05f) * 0.05f;
}

struct Blob {
    bool visible = false;
    Vec3 centre;                      // on the floor
    std::array<Vec3, kRimVerts> rim;  // radius from the centre, on the floor plane
    float radius = 0;                 // metres
    float darkness = 0;               // 0..1 of full black at the centre
    float height = 0;                 // bounds bottom above the floor, metres
    int region = -1;                  // nav region under it, -1 = bounds bottom
};

namespace detail {
inline float planeY(const ExportStats::NavRegionInfo& r, float x, float z) {
    return r.planeA * x + r.planeB * z + r.planeD;
}

inline bool inside(const std::vector<Vec3>& poly, float x, float z) {
    if (poly.size() < 3) return false;
    int sign = 0;
    for (size_t i = 0; i < poly.size(); i++) {
        const Vec3& a = poly[i];
        const Vec3& b = poly[(i + 1) % poly.size()];
        float c = (b.x - a.x) * (z - a.z) - (b.z - a.z) * (x - a.x);
        if (c == 0) continue;
        int s = c > 0 ? 1 : -1;
        if (sign == 0)
            sign = s;
        else if (s != sign)
            return false;
    }
    return true;
}

inline float segmentDist(float px, float pz, float ax, float az, float bx, float bz) {
    float abx = bx - ax, abz = bz - az, len = abx * abx + abz * abz;
    float t = len > 0 ? std::clamp(((px - ax) * abx + (pz - az) * abz) / len, 0.f, 1.f) : 0.f;
    return std::hypot(px - (ax + t * abx), pz - (az + t * abz));
}
}  // namespace detail

// Distance from (x, z) to the nearest walk-off edge of the region (outline
// edge k to k + 1 with bit k of walkoffEdges). Infinity when it has none.
inline float walkoffEdgeDistance(const std::vector<Vec3>& outline, const ExportStats::NavRegionInfo& info, float x,
                                 float z) {
    float best = INFINITY;
    for (size_t k = 0; k < outline.size() && k < 8; k++) {
        if (!(info.walkoffEdges & (1u << k))) continue;
        const Vec3& a = outline[k];
        const Vec3& b = outline[(k + 1) % outline.size()];
        best = std::min(best, detail::segmentDist(x, z, a.x, a.z, b.x, b.z));
    }
    return best;
}

// The world bounds of an object a blob on the bounds floor can stand on.
struct SupportBox {
    float minX = 0, maxX = 0, minZ = 0, maxZ = 0;
    float topY = 0;
};

// How far a support box's top may be from the caster's bounds bottom: two
// fixed-point units of the splashpack's world bounds (metres / gteScaling).
inline float supportTolerance(float gteScaling) { return 2 * gteScaling / 4096.f; }

// The floor under an object at `position` whose world bounds span bottom..top
// in Y: the nav region (-1 = none), else the bottom of the bounds.
struct Floor {
    float y = 0;
    int region = -1;
    float height = 0;  // the bounds' bottom above it
    float fade = 1;    // what kFadeHeight leaves of the shadow
};

inline Floor floorUnder(Vec3 position, float bottom, float top, const std::vector<std::vector<Vec3>>& outlines,
                        const std::vector<ExportStats::NavRegionInfo>& info) {
    Floor f;
    f.y = bottom;
    const float middle = (bottom + top) / 2;
    const size_t n = std::min(outlines.size(), info.size());
    float bestDist = INFINITY;
    for (size_t i = 0; i < n; i++) {
        if (!detail::inside(outlines[i], position.x, position.z)) continue;
        float fy = detail::planeY(info[i], position.x, position.z);
        if (fy > middle || fy < bottom - kFadeHeight) continue;
        if (std::fabs(fy - bottom) < bestDist) {
            bestDist = std::fabs(fy - bottom);
            f.region = int(i);
            f.y = fy;
        }
    }
    f.height = std::max(0.f, bottom - f.y);
    f.fade = std::max(0.f, 1 - f.height / kFadeHeight);
    return f;
}

// The blob under an object at `position` whose world bounds span bottom..top
// in Y, over the exported nav (outlines and info as in ExportStats; empty =
// no nav). `supports`: the world bounds of the other objects the blob may
// stand on when there is no nav floor under it, in the splashpack's order.
inline Blob blobFor(Vec3 position, float bottom, float top, float size, float darknessPercent,
                    const std::vector<std::vector<Vec3>>& outlines, const std::vector<ExportStats::NavRegionInfo>& info,
                    const std::vector<SupportBox>& supports = {}, float tolerance = 0) {
    Blob b;
    const Floor f = floorUnder(position, bottom, top, outlines, info);
    const float floorY = f.y, fade = f.fade;
    b.region = f.region;
    b.height = f.height;
    b.radius = std::clamp(size, kMinSize, kMaxSize) * fade;
    float edge = 1;
    if (b.region >= 0 && b.radius > 0) {
        float d = walkoffEdgeDistance(outlines[size_t(b.region)], info[size_t(b.region)], position.x, position.z);
        if (d < b.radius) edge = std::max(0.f, d / b.radius);
    }
    b.darkness = darknessByte(darknessPercent) / 255.f * fade * edge;
    b.centre = {position.x, floorY, position.z};
    const SupportBox* on = nullptr;
    if (b.region < 0)
        for (const SupportBox& s : supports)
            if (std::fabs(s.topY - floorY) <= tolerance && position.x >= s.minX && position.x <= s.maxX &&
                position.z >= s.minZ && position.z <= s.maxZ) {
                on = &s;
                break;
            }
    for (int i = 0; i < kRimVerts; i++) {
        float a = float(i) * 0.78539816f;  // 45 degrees
        float x = position.x + b.radius * std::cos(a), z = position.z + b.radius * std::sin(a);
        if (on) x = std::clamp(x, on->minX, on->maxX), z = std::clamp(z, on->minZ, on->maxZ);
        float y = b.region >= 0 ? detail::planeY(info[size_t(b.region)], x, z) : floorY;
        b.rim[size_t(i)] = {x, y, z};
    }
    b.visible = b.radius > 0 && b.darkness > 0;
    return b;
}

// Silhouettes: the object's own triangles flattened onto the plane of the
// floor under it, each pixel they cover darkened once, whole up to the edge.
// They fall along a mix of the runtime point lights that reach the object
// and the sun (the strongest enabled directional light), which has what the
// lamps leave; psxsplash's shadowmath::LightMix, in the same terms.

// How far a light carries a shadow sideways per metre down.
struct Slopes {
    float x = 0, z = 0;
};
constexpr float kMaxLightSlope = 2;  // along X and along Z: a lower light casts as if it stood higher
constexpr float kMaxFloorSlope = 1;
constexpr float kMinFlattenK =
    0.5f;  // where the light grazes the floor it is turned upright until flatten()'s k is this
constexpr float kLowLight = 1.f / 16;  // a light pulls less from below this share of its range above the caster

// The slopes of light travelling along `forward`; straight down when it does
// not go down. Clamped along its own heading.
inline Slopes slopesAlong(Vec3 forward) {
    if (forward.y >= -1e-6f) return {};
    Slopes s{forward.x / -forward.y, forward.z / -forward.y};
    const float steep = std::max(std::fabs(s.x), std::fabs(s.z));
    if (steep > kMaxLightSlope) s.x *= kMaxLightSlope / steep, s.z *= kMaxLightSlope / steep;
    return s;
}

// The shadow table's second word: the sun's slopes in 1/64, X in the low byte.
inline uint16_t sunWord(Slopes s) {
    auto b = [](float v) { return uint8_t(int8_t(std::clamp(std::lround(v * 64), -127l, 127l))); };
    return uint16_t(b(s.x) | b(s.z) << 8);
}

// The sun: slopes of the strongest enabled directional light on an object
// active in the hierarchy, straight down without one.
inline Slopes sunSlopes(const std::vector<FlatObject>& flat) {
    Slopes s;
    float best = 0;
    for (const FlatObject& fo : flat) {
        if (!fo.object->light || !fo.activeInHierarchy) continue;
        const LightComponent& l = *fo.object->light;
        if (l.kind != LightKind::Directional || !l.enabled) continue;
        const Vec3 forward = rotate(fo.worldRotation, {0, 0, 1});
        const float power = l.intensity * std::max({l.color[0], l.color[1], l.color[2]});
        if (forward.y >= -1e-6f || power <= best) continue;
        best = power;
        s = slopesAlong(forward);
    }
    return s;
}

constexpr size_t kMaxLamps = 16;  // the console keeps the scene's first so many runtime lights, on or off
struct ShadowLamp {
    Vec3 position;
    float range = 0, intensity = 0;
};

// The slopes at `at` (the middle of the caster's bounds over its position).
inline Slopes mixSlopes(Vec3 at, const std::vector<ShadowLamp>& lamps, Slopes sun) {
    float weight = 0, x = 0, z = 0;
    for (const ShadowLamp& l : lamps) {
        const Vec3 d = at - l.position;
        const float r2 = l.range * l.range, d2 = dot(d, d);
        if (d.y >= 0 || l.range <= 0 || d2 >= r2) continue;
        float w = std::clamp(l.intensity, 0.f, 16.f) * (1 - d2 / r2);
        const float steep = std::max(std::fabs(d.x), std::fabs(d.z)) / -d.y;
        if (steep > kMaxLightSlope) w *= kMaxLightSlope / steep;
        w *= std::min(1.f, -d.y / (l.range * kLowLight));
        const Slopes s = slopesAlong(d);
        weight += w, x += w * s.x, z += w * s.z;
    }
    if (weight <= 0) return sun;
    const float k = std::min(weight, 1.f);
    return {x / weight * k + sun.x * (1 - k), z / weight * k + sun.z * (1 - k)};
}

struct Silhouette {
    bool visible = false;
    float darkness = 0;  // 0..1 of full black
    Floor floor;
    Vec3 on;             // the floor point under the object
    float a = 0, b = 0;  // the floor's slopes
    Slopes light;

    // Where a world point of the object lands.
    Vec3 flatten(Vec3 p) const {
        const float k = 1 + a * light.x + b * light.z;
        const float d = (p.y - (on.y + a * (p.x - on.x) + b * (p.z - on.z))) / k;
        return {p.x + d * light.x, p.y - d, p.z + d * light.z};
    }
};

// `edgeFade`: from this near one of the region's walk-off edges the shadow
// fades out (silhouetteEdgeFade).
inline Silhouette silhouetteFor(Vec3 position, float bottom, float top, float edgeFade, float darknessPercent,
                                const std::vector<std::vector<Vec3>>& outlines,
                                const std::vector<ExportStats::NavRegionInfo>& info,
                                const std::vector<ShadowLamp>& lamps, Slopes sun) {
    Silhouette s;
    s.floor = floorUnder(position, bottom, top, outlines, info);
    s.on = {position.x, s.floor.y, position.z};
    float edge = 1;
    if (s.floor.region >= 0) {
        const size_t r = size_t(s.floor.region);
        s.a = std::clamp(info[r].planeA, -kMaxFloorSlope, kMaxFloorSlope);
        s.b = std::clamp(info[r].planeB, -kMaxFloorSlope, kMaxFloorSlope);
        const float d = walkoffEdgeDistance(outlines[r], info[r], position.x, position.z);
        if (d < edgeFade) edge = std::max(0.f, d / edgeFade);
    }
    s.light = mixSlopes({position.x, (bottom + top) / 2, position.z}, lamps, sun);
    const float grazing = -(s.a * s.light.x + s.b * s.light.z);
    if (grazing > 1 - kMinFlattenK)
        s.light.x *= (1 - kMinFlattenK) / grazing, s.light.z *= (1 - kMinFlattenK) / grazing;
    s.darkness = darknessByte(darknessPercent) / 255.f * s.floor.fade * edge;
    s.visible = s.darkness > 0;
    return s;
}

// The record's `size` for a silhouette: half the object's footprint, so the
// shadow is gone as the object's middle reaches the edge of the floor.
inline float silhouetteEdgeFade(float extentX, float extentZ) {
    return std::clamp(std::max(extentX, extentZ) / 2, kMinSize, kMaxSize);
}

}  // namespace splash::shadow
