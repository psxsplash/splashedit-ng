#include <stb_image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

#include "decal.hh"
#include "editor/document.hh"
#include "editor/palette_edit.hh"
#include "editor/pick.hh"
#include "gl.h"
#include "scene.hh"
#include "splashpack.hh"
#include "terrain.hh"
#include "unitymath.hh"
#include "viewport/ps1view.h"
#include "viewport/ps1view/internal.hh"

namespace viewport {

using namespace gl;
using namespace detail;

namespace detail {

const char* kVert = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec3 aCol;
layout(location = 3) in float aW;
uniform mat4 uViewProj;
uniform vec2 uRes;
uniform int uClean;
uniform int uPreClip;  // bake: aPos, aW are the clip position (Ps1View::bakeClip)
noperspective out vec2 vUvAffine;
out vec2 vUvPersp;
out vec3 vCol;
out float vDepth;
void main() {
    vec4 clip = uPreClip == 1 ? vec4(aPos, aW) : uViewProj * vec4(aPos, 1.0);
    if (uClean == 0) {
        // Snap to the integer pixel grid like the GTE's output does.
        vec2 ndc = clip.xy / clip.w;
        ndc = floor(ndc * uRes * 0.5 + 0.5) / (uRes * 0.5);
        clip.xy = ndc * clip.w;
    }
    gl_Position = clip;
    vUvAffine = aUv;
    vUvPersp = aUv;
    vCol = aCol;
    vDepth = clip.w;
}
)";

// How far a fragment at view depth `depth` is faded into the background:
// the scene's fog, else the view's haze, and the edge fade.
const char* kFade = R"(#version 330 core
uniform float uFogScale;  // grows with the orbit distance, so a big world is not all fog
uniform float uFogFar;    // > 0: the scene's fog wall, in view depth
uniform float uEdgeFar;   // > 0: the edge fade's edge, in view depth
float fogFade(float depth) {
    float fade;
    if (uFogFar > 0.0) {
        float fogNear = uFogFar * 0.125;
        fade = clamp((depth - fogNear) / (uFogFar - fogNear), 0.0, 1.0);
    } else {
        fade = clamp((depth - 10.0 * uFogScale) / (22.0 * uFogScale), 0.0, 1.0) * 0.85;
    }
    if (uEdgeFar > 0.0) {
        float edgeNear = uEdgeFar * 0.875;
        fade = max(fade, clamp((depth - edgeNear) / (uEdgeFar - edgeNear), 0.0, 1.0));
    }
    return fade;
}
)";

const char* kFrag = R"(#version 330 core
noperspective in vec2 vUvAffine;
in vec2 vUvPersp;
in vec3 vCol;
in float vDepth;
uniform sampler2D uTex;
uniform int uClean;
uniform vec3 uFog;
float fogFade(float depth);
uniform int uUntextured;  // bake only: a vertex colour is the pixel, as the GPU draws untextured triangles
uniform float uAlpha;     // shine half blend: 0.5 with SRC_ALPHA, ONE_MINUS_SRC_ALPHA; else 1
out vec4 oColor;
const float kDither[16] = float[16](-4, 0, -3, 1, 2, -2, 3, -1, -3, 1, -4, 0, 3, -1, 2, -2);
void main() {
    vec2 uv = uClean == 0 ? vUvAffine : vUvPersp;
    // Texels under half alpha export as word 0, which the console skips.
    vec4 t = texture(uTex, fract(uv));
    if (t.a < 0.5) discard;
    vec3 c = uUntextured == 1 ? vCol : t.rgb * vCol * 2.0;
    c = mix(c, uFog, fogFade(vDepth));
    if (uClean == 0) {
        ivec2 p = ivec2(gl_FragCoord.xy) & 3;
        vec3 v = floor(clamp(c * 255.0 + kDither[p.y * 4 + p.x], 0.0, 255.0));
        c = floor(v / 8.0) * 8.0 / 255.0;
    }
    oColor = vec4(c, uAlpha);
}
)";

// A blob shadow, drawn with reverse-subtract blending: the amount taken off
// the scene under it, its Gouraud darkness fading into the fog as the scene
// does (psxsplash fades the blob's colour with the same depth). A silhouette
// has the holes of the texture its triangle is drawn with.
const char* kBlobFrag = R"(#version 330 core
noperspective in vec2 vUvAffine;
in vec2 vUvPersp;
in vec3 vCol;
in float vDepth;
uniform sampler2D uTex;
uniform int uClean;
uniform int uHoles;
float fogFade(float depth);
out vec4 oColor;
void main() {
    if (uHoles == 1 && texture(uTex, fract(uClean == 0 ? vUvAffine : vUvPersp)).a < 0.5) discard;
    oColor = vec4(vCol * (1.0 - fogFade(vDepth)), 0.0);
}
)";
// Screen-space sky: a fullscreen triangle whose colour is a vertical gradient
// driven by the camera's view ray, so it fills the whole background and tilts
// with the camera (looking up shows the top colour, down the horizon colour).
const char* kSkyVert = R"(#version 330 core
out vec2 vNdc;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)) * 2.0 - 1.0;
    vNdc = p;
    gl_Position = vec4(p, 1.0, 1.0);
}
)";

const char* kSkyFrag = R"(#version 330 core
in vec2 vNdc;
uniform vec3 uRight, uUp, uForward;  // camera basis (GL space)
uniform float uTanHalf, uAspect;     // tan(fovY/2) and width/height
uniform vec3 uSkyLo, uSkyMid, uSkyHi;  // horizon-down, horizon, top
uniform int uClean;
out vec4 oColor;
const float kDither[16] = float[16](-4, 0, -3, 1, 2, -2, 3, -1, -3, 1, -4, 0, 3, -1, 2, -2);
void main() {
    vec3 dir = normalize(uForward + uRight * (vNdc.x * uTanHalf * uAspect) + uUp * (vNdc.y * uTanHalf));
    float t = clamp(dir.y * 0.5 + 0.5, 0.0, 1.0);  // 0 = straight down, 0.5 = horizon, 1 = straight up
    vec3 c = t < 0.5 ? mix(uSkyLo, uSkyMid, t * 2.0) : mix(uSkyMid, uSkyHi, (t - 0.5) * 2.0);
    if (uClean == 0) {
        ivec2 p = ivec2(gl_FragCoord.xy) & 3;
        vec3 v = floor(clamp(c * 255.0 + kDither[p.y * 4 + p.x], 0.0, 255.0));
        c = floor(v / 8.0) * 8.0 / 255.0;
    }
    oColor = vec4(c, 1.0);
}
)";

// Sky gradient colours (constants, as the world-space backdrop used before):
// bottom/horizon-down, horizon band, and top of the sky.
const float kSkyLo[3] = {0.13f, 0.12f, 0.20f};
const float kSkyMid[3] = {0.20f, 0.15f, 0.24f};
const float kSkyHi[3] = {0.05f, 0.06f, 0.10f};

unsigned compile(unsigned type, const char* src) {
    unsigned s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    int ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        std::fprintf(stderr, "shader: %s\n", log);
    }
    return s;
}

// Small deterministic hash for the fallback texture.
static float hash(int x, int y, int seed) {
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u + (unsigned)seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return ((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}

// A 64x64 flagstone pattern, the fallback for a texture that fails to load.
void makeFallback(std::vector<uint8_t>& px) {
    const int T = 64;
    px.assign((size_t)T * T * 4, 255);
    for (int y = 0; y < T; ++y)
        for (int x = 0; x < T; ++x) {
            bool grout = (x % 32) < 2 || (y % 32) < 2;
            float n = hash(x / 2, y / 2, 1) * 0.12f + hash(x / 32, y / 32, 7) * 0.1f;
            float base = grout ? 0.2f : 0.36f + n;
            size_t i = (size_t)(y * T + x) * 4;
            px[i] = (uint8_t)std::clamp(base * 255.0f, 0.0f, 255.0f);
            px[i + 1] = (uint8_t)std::clamp(base * 0.95f * 255.0f, 0.0f, 255.0f);
            px[i + 2] = (uint8_t)std::clamp(base * 0.9f * 255.0f, 0.0f, 255.0f);
        }
}

}  // namespace detail

}  // namespace viewport
