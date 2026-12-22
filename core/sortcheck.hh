// What psxsplash's ordering table gets wrong. The PS1 has no depth buffer:
// each triangle is drawn whole, farthest corner first, so where two surfaces
// overlap on screen the one whose farthest corner is nearer covers the other,
// also where it is behind it. This draws a scene's triangles from a set of
// camera poses both ways, by that rule and by true depth, and adds up the
// pixels where they disagree, per pair of objects. Headless.
#pragma once

#include <cstdint>
#include <vector>

#include "unitymath.hh"

namespace splash::sortcheck {

// A triangle as the console holds it, in world space but in GTE units
// (metres * 4096 / gteScaling), Y up, wound so cross(b - a, c - a) points out.
struct Tri {
    Vec3 v[3];
    uint32_t object = 0;    // the caller's index
    bool decal = false;     // drawn kDecalDepthBias buckets nearer (psxsplash otdepth.hh)
};

// A camera: position in GTE units, yaw 0 looks along +Z and turns towards +X,
// pitch above 0 looks down. Radians.
struct View {
    Vec3 eye;
    float yaw = 0, pitch = 0;
};

struct Options {
    uint32_t otSize = 65536;      // the ordering table: a triangle wholly past it is not drawn
    float farZ = 0;               // fog wall in GTE units, 0 = none
    float h = 120;                // projection distance at 320x240
    // A pixel counts as wrong when the surface drawn there is farther than the
    // one that should be by more than this share of the nearer one's depth, so
    // touching and near-coplanar surfaces (a crate's foot on the floor) do not.
    float tolerance = 0.03f;
};

// The screen it draws, a quarter of the console's 320x240 pixels.
constexpr int kWidth = 160, kHeight = 120;
constexpr float kPixelShare = 1.f / (kWidth * kHeight);

struct Pixels {
    static constexpr uint32_t kNone = 0xffffffff;
    std::vector<uint32_t> console, truth;       // the triangle on top, by index into the input
    std::vector<float> consoleZ, truthZ;        // its depth there, GTE units
};

// `behind` is drawn over `front`, which is nearer to the camera there.
struct Pair {
    uint32_t behind = 0, front = 0;  // object indices
    int worst = 0;                   // wrong pixels in the worst pose
    int view = -1;                   // that pose
    int views = 0;                   // poses with any
    // The two triangles of the wrong pixel nearest to the camera in the worst pose.
    uint32_t behindTri = 0, frontTri = 0;
};

// Both images from one pose. `tris` are the triangles that can be visible from
// it, by index into `all` (null = every one).
void draw(const std::vector<Tri>& all, const std::vector<uint32_t>* tris, const View& view, const Options& o, Pixels& out);

// Whether a pixel of `p` is wrong under `o`.
bool wrong(const Pixels& p, size_t pixel, const Options& o);

// Adds one pose's wrong pixels to `pairs` (sorted by behind, front).
void accumulate(const std::vector<Tri>& all, const Pixels& p, int view, const Options& o, std::vector<Pair>& pairs);

// Whether two triangles cross (touching at a point or an edge does not count
// past `slack`, a length).
bool trianglesCross(const Tri& a, const Tri& b, float slack);
// Whether any triangle of the first run crosses one of the second.
bool meshesCross(const Tri* a, size_t na, const Tri* b, size_t nb, float slack);
// The longest edge.
float longestEdge(const Tri& t);

}  // namespace splash::sortcheck
