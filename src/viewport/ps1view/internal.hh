#pragma once

// Helpers shared by the Ps1View files. Not part of the public API.

#include "gl.h"
#include "viewport/ps1view.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace viewport::detail {

using namespace gl;

inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline Vec3 normalize(Vec3 a) {
    float l = std::sqrt(dot(a, a));
    return l > 0 ? a * (1.0f / l) : a;
}

extern const char* kVert;
extern const char* kFade;
extern const char* kFrag;
extern const char* kBlobFrag;
extern const char* kSkyVert;
extern const char* kSkyFrag;
extern const float kSkyLo[3];
extern const float kSkyMid[3];
extern const float kSkyHi[3];

// glPolygonOffset for the blob fan: towards the eye, past the floor it lies on.
inline constexpr float kBlobOffsetFactor = -1.0f, kBlobOffsetUnits = -4.0f;

unsigned compile(unsigned type, const char* src);
void makeFallback(std::vector<uint8_t>& px);

}  // namespace viewport::detail
