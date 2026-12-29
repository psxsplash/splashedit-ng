// A Fixed camera's Full quality bake (splash::BakeQuality::Full): the view
// bake() just drew, drawn again kBgSupersample times larger into a G-buffer
// (the colour the light multiplies, the world position and the lighting
// normal), lit per pixel by every light the exporter bakes, each through
// its own shadow map with percentage-closer filtering, then filtered down to
// 320x240. The lighting is the exporter's (splashpack lighting.cpp: N.L,
// 1 / d^2 for point and spot lights, the spot cone to the fourth, the sum
// starting at the scene's ambient colour and clamped to 0.8 a channel); fog is the PS1 path's.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "background.hh"
#include "editor/document.hh"
#include "gl.h"
#include "scene.hh"
#include "unitymath.hh"
#include "viewport/ps1view.h"
#include "viewport/ps1view/internal.hh"

namespace viewport {

using namespace gl;
using namespace detail;

namespace {

const char* kFullVert = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec3 aCol;
layout(location = 3) in float aW;
layout(location = 4) in vec3 aWorld;
layout(location = 5) in vec3 aNormal;
layout(location = 6) in vec3 aAlbedo;
layout(location = 7) in float aLit;
out vec2 vUv;
out vec3 vCol;
out float vDepth;
out vec3 vWorld;
out vec3 vNormal;
out vec3 vAlbedo;
flat out float vLit;
void main() {
    gl_Position = vec4(aPos, aW);  // bakeClip's clip position
    vUv = aUv;
    vCol = aCol;
    vDepth = aW;
    vWorld = aWorld;
    vNormal = aNormal;
    vAlbedo = aAlbedo;
    vLit = aLit;
}
)";

// Lit: the texel (x2, as the GPU modulates) times the material colour,
// for the light sum to multiply later. Not lit: the PS1 path's colour.
const char* kFullFrag = R"(#version 330 core
in vec2 vUv;
in vec3 vCol;
in float vDepth;
in vec3 vWorld;
in vec3 vNormal;
in vec3 vAlbedo;
flat in float vLit;
uniform sampler2D uTex;
uniform int uUntextured;
float fogFade(float depth);
layout(location = 0) out vec4 oBase;
layout(location = 1) out vec4 oPos;
layout(location = 2) out vec4 oNrm;
layout(location = 3) out vec4 oGeoNrm;
void main() {
    vec4 t = texture(uTex, fract(vUv));
    if (t.a < 0.5) discard;
    vec3 c;
    if (vLit > 0.5) c = (uUntextured == 1 ? vec3(1.0) : t.rgb * 2.0) * vAlbedo;
    else c = uUntextured == 1 ? vCol : t.rgb * vCol * 2.0;
    oBase = vec4(c, fogFade(vDepth));
    oPos = vec4(vWorld, 1.0);
    float l = length(vNormal);
    oNrm = vec4(l > 0.0 ? vNormal / l : vec3(0.0), vLit);
    // The triangle's own normal, on the side of the lighting one: shadows
    // are looked up off the real surface, which a smoothed normal is not.
    vec3 g = cross(dFdx(vWorld), dFdy(vWorld));
    float gl = length(g);
    g = gl > 0.0 ? g / gl : oNrm.xyz;
    oGeoNrm = vec4(dot(g, oNrm.xyz) < 0.0 ? -g : g, 0.0);
}
)";

const char* kShadowVert = R"(#version 330 core
layout(location = 1) in vec2 aUv;
layout(location = 4) in vec3 aWorld;
uniform mat4 uLightVP;
out vec2 vUv;
void main() {
    gl_Position = uLightVP * vec4(aWorld, 1.0);
    vUv = aUv;
}
)";

// Cutout texels cast no shadow, as they draw nothing.
const char* kShadowFrag = R"(#version 330 core
in vec2 vUv;
uniform sampler2D uTex;
void main() {
    if (texture(uTex, fract(vUv)).a < 0.5) discard;
}
)";

const char* kScreenVert = R"(#version 330 core
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)) * 2.0 - 1.0;
    gl_Position = vec4(p, 0.0, 1.0);
}
)";

// One light's share at each G-buffer pixel, added up by blending.
const char* kLightFrag = R"(#version 330 core
uniform sampler2D uPos;
uniform sampler2D uNrm;
uniform sampler2D uGeoNrm;
uniform sampler2DArrayShadow uShadow;
uniform int uKind;  // splash::LightKind: 0 directional, 1 point, 2 spot
uniform vec3 uLPos, uLFwd, uLCol;
uniform float uCosOuter, uCosInner;
uniform mat4 uFace[6];   // directional: [0] only
uniform float uTexel;    // a shadow texel in metres: directional as is, else at 1 metre
uniform float uSoft;     // the penumbra's radius in metres
out vec4 oLight;
const vec2 kDisk[16] = vec2[16](
    vec2(-0.942, -0.399), vec2(0.946, -0.769), vec2(-0.094, -0.929), vec2(0.345, 0.294),
    vec2(-0.916, 0.458), vec2(-0.815, -0.879), vec2(-0.383, 0.277), vec2(0.975, 0.756),
    vec2(0.443, -0.975), vec2(0.537, -0.474), vec2(-0.265, -0.419), vec2(0.792, 0.191),
    vec2(-0.242, 0.997), vec2(-0.814, 0.914), vec2(0.200, 0.786), vec2(0.144, -0.141));
// One tap: the shadow map's answer for world point Q (its face picked by
// where Q lies from a point or spot light).
float tap(vec3 Q) {
    int face = 0;
    if (uKind != 0) {
        vec3 d = Q - uLPos, a = abs(d);
        if (a.x >= a.y && a.x >= a.z) face = d.x > 0.0 ? 0 : 1;
        else if (a.y >= a.z) face = d.y > 0.0 ? 2 : 3;
        else face = d.z > 0.0 ? 4 : 5;
    }
    vec4 c = uFace[face] * vec4(Q, 1.0);
    vec3 n = c.xyz / c.w;
    return texture(uShadow, vec4(n.xy * 0.5 + 0.5, float(face), n.z * 0.5 + 0.5));
}
// How much of the light reaches P: taps spread over a disc in the plane of
// its triangle, N (so a surface the light grazes does not shadow itself, as
// taps spread across the map would), lifted off it by a texel and a half.
float lit(vec3 P, vec3 N, float dist) {
    float texel = uKind == 0 ? uTexel : uTexel * dist;
    vec3 Q = P + N * texel * 1.5;
    vec3 T = normalize(abs(N.y) < 0.9 ? cross(N, vec3(0.0, 1.0, 0.0)) : cross(N, vec3(1.0, 0.0, 0.0)));
    vec3 B = cross(N, T);
    float r = max(uSoft, texel);
    float a = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453) * 6.2831853;
    mat2 rot = mat2(cos(a), sin(a), -sin(a), cos(a));
    float s = 0.0;
    for (int i = 0; i < 16; i++) {
        vec2 k = rot * kDisk[i] * r;
        s += tap(Q + T * k.x + B * k.y);
    }
    return s / 16.0;
}
void main() {
    ivec2 px = ivec2(gl_FragCoord.xy);
    vec4 P = texelFetch(uPos, px, 0);
    vec4 Nl = texelFetch(uNrm, px, 0);
    oLight = vec4(0.0);
    if (P.w < 0.5 || Nl.w < 0.5) return;
    vec3 N = Nl.xyz;
    float k, dist = 1.0;
    if (uKind == 0) {
        k = max(0.0, dot(N, -uLFwd));
    } else {
        vec3 D = uLPos - P.xyz;
        dist = length(D);
        vec3 L = D / max(dist, 1e-6);
        k = max(0.0, dot(N, L)) / max(dist * dist, 0.0001);
        if (uKind == 2) {
            float ca = dot(L, -uLFwd);
            if (ca < uCosOuter) k = 0.0;
            else k *= pow(clamp((ca - uCosOuter) / (uCosInner - uCosOuter), 0.0, 1.0), 4.0);
        }
    }
    if (k <= 0.0) return;
    oLight = vec4(uLCol * (k * lit(P.xyz, texelFetch(uGeoNrm, px, 0).xyz, dist)), 0.0);
}
)";

const char* kComposeFrag = R"(#version 330 core
uniform sampler2D uBase;
uniform sampler2D uNrm;
uniform sampler2D uLight;
uniform vec3 uFog;
out vec4 oColor;
void main() {
    ivec2 px = ivec2(gl_FragCoord.xy);
    vec4 b = texelFetch(uBase, px, 0);
    vec3 c = texelFetch(uNrm, px, 0).w > 0.5 ? b.rgb * clamp(texelFetch(uLight, px, 0).rgb, 0.0, 0.8) : b.rgb;
    oColor = vec4(mix(c, uFog, b.a), 1.0);
}
)";

unsigned linkProgram(std::initializer_list<unsigned> shaders) {
    unsigned p = glCreateProgram();
    for (unsigned s : shaders) glAttachShader(p, s);
    glLinkProgram(p);
    int ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    return ok ? p : 0;
}

unsigned target(GLenum internal, GLenum format, GLenum type, int w, int h) {
    unsigned t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GLint(internal), w, h, 0, format, type, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    return t;
}

using Rows = std::array<float, 16>;  // row-major, uploaded transposed

// Directional: an orthographic box around the bounding sphere (c, r), looking along `fwd`.
Rows orthoAlong(splash::Vec3 fwd, splash::Vec3 c, float r) {
    const splash::Vec3 f = splash::normalized(fwd);
    const splash::Vec3 helper = std::fabs(f.y) < 0.9f ? splash::Vec3{0, 1, 0} : splash::Vec3{1, 0, 0};
    const splash::Vec3 x = splash::normalized(splash::cross(helper, f)), y = splash::cross(f, x);
    auto row = [&](splash::Vec3 a) -> std::array<float, 4> {
        return {a.x / r, a.y / r, a.z / r, -splash::dot(a, c) / r};
    };
    const auto rx = row(x), ry = row(y), rz = row(f);
    return {rx[0], rx[1], rx[2], rx[3], ry[0], ry[1], ry[2], ry[3], rz[0], rz[1], rz[2], rz[3], 0, 0, 0, 1};
}

// Point and spot: face i of six looks along +X, -X, +Y, -Y, +Z, -Z from `at`,
// a little wider than 90 degrees so a filter near the edge stays on the face.
constexpr float kFaceTan = 1.1f;
Rows faceView(int face, splash::Vec3 at, float zn, float zf) {
    static const splash::Vec3 axes[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const splash::Vec3 f = axes[face];
    const splash::Vec3 helper = std::fabs(f.y) < 0.9f ? splash::Vec3{0, 1, 0} : splash::Vec3{1, 0, 0};
    const splash::Vec3 x = splash::normalized(splash::cross(helper, f)), y = splash::cross(f, x);
    const float a = (zf + zn) / (zf - zn), b = -2 * zf * zn / (zf - zn);
    const float k = 1.f / kFaceTan;
    return {x.x * k, x.y * k, x.z * k, -splash::dot(x, at) * k,     y.x * k, y.y * k, y.z * k, -splash::dot(y, at) * k,
            f.x * a, f.y * a, f.z * a, -splash::dot(f, at) * a + b, f.x,     f.y,     f.z,     -splash::dot(f, at)};
}

constexpr int kShadowSize = 2048;
constexpr float kPenumbra = 0.08f;  // metres

}  // namespace

bool Ps1View::bakeFull(const splash::BgCamera& cam, BakeShot* out) {
    (void)cam;
    if (!m_doc || m_bakeAttrs.size() != m_verts.size()) return false;
    if (!m_fullProg) {
        const unsigned fade = compile(GL_FRAGMENT_SHADER, kFade);
        const unsigned sv = compile(GL_VERTEX_SHADER, kScreenVert);
        m_fullProg = linkProgram({compile(GL_VERTEX_SHADER, kFullVert), compile(GL_FRAGMENT_SHADER, kFullFrag), fade});
        m_shadowProg = linkProgram({compile(GL_VERTEX_SHADER, kShadowVert), compile(GL_FRAGMENT_SHADER, kShadowFrag)});
        m_lightProg = linkProgram({sv, compile(GL_FRAGMENT_SHADER, kLightFrag)});
        m_composeProg = linkProgram({sv, compile(GL_FRAGMENT_SHADER, kComposeFrag)});
        if (!m_fullProg || !m_shadowProg || !m_lightProg || !m_composeProg) {
            m_fullProg = 0;
            return false;
        }
    }
    const int S = splash::kBgSupersample, w = splash::kBgWidth * S, h = splash::kBgHeight * S;

    // The bake's vertices (m_vbo, as bake() left it) and their extras.
    unsigned vao = 0, abo = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, px));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, u));
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, r));
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, pw));
    glGenBuffers(1, &abo);
    glBindBuffer(GL_ARRAY_BUFFER, abo);
    glBufferData(GL_ARRAY_BUFFER, m_bakeAttrs.size() * sizeof(BakeAttr), m_bakeAttrs.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(4, 3, GL_FLOAT, GL_FALSE, sizeof(BakeAttr), (void*)offsetof(BakeAttr, wx));
    glVertexAttribPointer(5, 3, GL_FLOAT, GL_FALSE, sizeof(BakeAttr), (void*)offsetof(BakeAttr, nx));
    glVertexAttribPointer(6, 3, GL_FLOAT, GL_FALSE, sizeof(BakeAttr), (void*)offsetof(BakeAttr, ar));
    glVertexAttribPointer(7, 1, GL_FLOAT, GL_FALSE, sizeof(BakeAttr), (void*)offsetof(BakeAttr, lit));
    for (unsigned i = 0; i < 8; ++i) glEnableVertexAttribArray(i);

    // G-buffer: base colour and fog, world position, normal and lit.
    const unsigned base = target(GL_RGBA32F, GL_RGBA, GL_FLOAT, w, h);
    const unsigned pos = target(GL_RGBA32F, GL_RGBA, GL_FLOAT, w, h);
    const unsigned nrm = target(GL_RGBA32F, GL_RGBA, GL_FLOAT, w, h);
    const unsigned geo = target(GL_RGBA32F, GL_RGBA, GL_FLOAT, w, h);
    const unsigned light = target(GL_RGBA32F, GL_RGBA, GL_FLOAT, w, h);
    const unsigned fin = target(GL_RGBA32F, GL_RGBA, GL_FLOAT, w, h);
    unsigned rb = 0, gfbo = 0, lfbo = 0, cfbo = 0, sfbo = 0, shadow = 0;
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
    glGenFramebuffers(1, &gfbo);
    glBindFramebuffer(GL_FRAMEBUFFER, gfbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, base, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, pos, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, nrm, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT3, GL_TEXTURE_2D, geo, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rb);
    const GLenum four[4] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2, GL_COLOR_ATTACHMENT3};
    glDrawBuffers(4, four);

    const splash::SceneSettings& set = m_doc->scene().settings;
    float fog[3];
    for (int i = 0; i < 3; i++) fog[i] = std::clamp(set.fog.color[i], 0.0f, 1.0f);
    const float gte = set.gteScaling > 0 ? set.gteScaling : 100.f;
    const float fogFar = set.fog.enabled ? 20000.0f / float(std::clamp(set.fog.density, 1, 10)) * gte / 4096.0f : 0.f;
    glViewport(0, 0, w, h);
    // Sky: the fog colour, unlit, no position.
    glClearColor(fog[0], fog[1], fog[2], 0);
    glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CW);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glUseProgram(m_fullProg);
    glUniform1f(glGetUniformLocation(m_fullProg, "uFogScale"), 1e9f);
    glUniform1f(glGetUniformLocation(m_fullProg, "uFogFar"), fogFar);
    glUniform1f(glGetUniformLocation(m_fullProg, "uEdgeFar"), 0.f);
    glUniform1i(glGetUniformLocation(m_fullProg, "uTex"), 0);
    const GLint untexturedAt = glGetUniformLocation(m_fullProg, "uUntextured");
    glActiveTexture_(GL_TEXTURE0);
    for (const Batch& bt : m_batches) {
        glUniform1i(untexturedAt, bt.tex == m_white ? 1 : 0);
        glBindTexture(GL_TEXTURE_2D, bt.tex);
        glDrawArrays(GL_TRIANGLES, bt.start, bt.count);
    }
    glDisable(GL_CULL_FACE);
    glFrontFace(GL_CCW);

    // Every caster's bounding sphere, for the directional lights' boxes and
    // the point lights' far planes.
    splash::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const BakeAttr& a : m_bakeAttrs) {
        lo = {std::min(lo.x, a.wx), std::min(lo.y, a.wy), std::min(lo.z, a.wz)};
        hi = {std::max(hi.x, a.wx), std::max(hi.y, a.wy), std::max(hi.z, a.wz)};
    }
    const splash::Vec3 centre = m_bakeAttrs.empty() ? splash::Vec3{} : (lo + hi) * 0.5f;
    const float radius = m_bakeAttrs.empty() ? 1.f : std::max(0.5f * splash::magnitude(hi - lo), 0.01f) * 1.02f;

    glGenTextures(1, &shadow);
    glBindTexture(GL_TEXTURE_2D_ARRAY, shadow);
    glTexImage3D_(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT24, kShadowSize, kShadowSize, 6, 0, GL_DEPTH_COMPONENT,
                  GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glGenFramebuffers(1, &sfbo);
    glGenFramebuffers(1, &lfbo);
    glBindFramebuffer(GL_FRAMEBUFFER, lfbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, light, 0);
    // The sum starts at the scene's ambient colour, as the exporter's does.
    const std::array<float, 3>& ambient = m_doc->scene().settings.ambient;
    glClearColor(ambient[0], ambient[1], ambient[2], 0);
    glClear(GL_COLOR_BUFFER_BIT);

    for (const splash::BgLight& l : splash::bgBakeLights(splash::flatten(m_doc->scene()))) {
        const bool dir = l.kind == splash::LightKind::Directional;
        std::vector<Rows> faces;
        float zf = 1;
        if (dir) {
            faces.push_back(orthoAlong(l.forward, centre, radius));
        } else {
            zf = splash::magnitude(l.position - centre) + radius + 0.1f;
            for (int f = 0; f < 6; f++) faces.push_back(faceView(f, l.position, 0.05f, zf));
        }
        // Its shadow map, a layer a face.
        glBindFramebuffer(GL_FRAMEBUFFER, sfbo);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        glViewport(0, 0, kShadowSize, kShadowSize);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(1.5f, 4.f);
        glUseProgram(m_shadowProg);
        glUniform1i(glGetUniformLocation(m_shadowProg, "uTex"), 0);
        glActiveTexture_(GL_TEXTURE0);
        for (size_t f = 0; f < faces.size(); f++) {
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, shadow, 0, GLint(f));
            glClear(GL_DEPTH_BUFFER_BIT);
            glUniformMatrix4fv(glGetUniformLocation(m_shadowProg, "uLightVP"), 1, GL_TRUE, faces[f].data());
            for (const Batch& bt : m_batches) {
                if (bt.decal) continue;
                glBindTexture(GL_TEXTURE_2D, bt.tex);
                glDrawArrays(GL_TRIANGLES, bt.start, bt.count);
            }
        }
        glDisable(GL_POLYGON_OFFSET_FILL);
        glDisable(GL_DEPTH_TEST);

        // Its light, added to the sum.
        glBindFramebuffer(GL_FRAMEBUFFER, lfbo);
        glViewport(0, 0, w, h);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glUseProgram(m_lightProg);
        auto at = [&](const char* n) { return glGetUniformLocation(m_lightProg, n); };
        glUniform1i(at("uPos"), 0);
        glUniform1i(at("uNrm"), 1);
        glUniform1i(at("uShadow"), 2);
        glUniform1i(at("uGeoNrm"), 3);
        glUniform1i(at("uKind"), int(l.kind));
        glUniform3f(at("uLPos"), l.position.x, l.position.y, l.position.z);
        glUniform3f(at("uLFwd"), l.forward.x, l.forward.y, l.forward.z);
        glUniform3f(at("uLCol"), l.color.x, l.color.y, l.color.z);
        glUniform1f(at("uCosOuter"), l.cosOuter);
        glUniform1f(at("uCosInner"), l.cosInner);
        for (size_t f = 0; f < faces.size(); f++) {
            const std::string n = "uFace[" + std::to_string(f) + "]";
            glUniformMatrix4fv(at(n.c_str()), 1, GL_TRUE, faces[f].data());
        }
        glUniform1f(at("uTexel"), dir ? 2 * radius / kShadowSize : 2 * kFaceTan / kShadowSize);
        glUniform1f(at("uSoft"), kPenumbra);
        glActiveTexture_(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, pos);
        glActiveTexture_(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, nrm);
        glActiveTexture_(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, geo);
        glActiveTexture_(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D_ARRAY, shadow);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        glActiveTexture_(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture_(GL_TEXTURE0);
        glDisable(GL_BLEND);
    }

    // Base times the clamped sum where lit, then the fog.
    glGenFramebuffers(1, &cfbo);
    glBindFramebuffer(GL_FRAMEBUFFER, cfbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, fin, 0);
    glViewport(0, 0, w, h);
    glUseProgram(m_composeProg);
    glUniform1i(glGetUniformLocation(m_composeProg, "uBase"), 0);
    glUniform1i(glGetUniformLocation(m_composeProg, "uNrm"), 1);
    glUniform1i(glGetUniformLocation(m_composeProg, "uLight"), 2);
    glUniform3f(glGetUniformLocation(m_composeProg, "uFog"), fog[0], fog[1], fog[2]);
    glActiveTexture_(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, base);
    glActiveTexture_(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, nrm);
    glActiveTexture_(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, light);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture_(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture_(GL_TEXTURE0);

    std::vector<float> px(size_t(w) * h * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_FLOAT, px.data());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindVertexArray(0);
    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, &abo);
    const unsigned fbos[4] = {gfbo, lfbo, cfbo, sfbo};
    glDeleteFramebuffers(4, fbos);
    glDeleteRenderbuffers(1, &rb);
    const unsigned texs[7] = {base, pos, nrm, geo, light, fin, shadow};
    glDeleteTextures(7, texs);

    // Down to 320x240, then GL's bottom-up rows to top first.
    const std::vector<uint8_t> small = splash::bgDownsample(px, w, h, S);
    const int sw = splash::kBgWidth, sh = splash::kBgHeight;
    if (small.size() != size_t(sw) * sh * 4) return false;
    out->rgba.assign(small.size(), 0);
    for (int y = 0; y < sh; ++y)
        std::memcpy(&out->rgba[size_t(y) * sw * 4], &small[size_t(sh - 1 - y) * sw * 4], size_t(sw) * 4);
    return true;
}

}  // namespace viewport
