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

bool Ps1View::init() {
    unsigned vs = compile(GL_VERTEX_SHADER, kVert), fs = compile(GL_FRAGMENT_SHADER, kFrag);
    unsigned fade = compile(GL_FRAGMENT_SHADER, kFade);
    m_prog = glCreateProgram();
    glAttachShader(m_prog, vs);
    glAttachShader(m_prog, fs);
    glAttachShader(m_prog, fade);
    glLinkProgram(m_prog);
    int ok = 0;
    glGetProgramiv(m_prog, GL_LINK_STATUS, &ok);
    if (!ok) return false;

    // Blob shadows: the scene's vertex shader (the same vertex snapping).
    unsigned bfs = compile(GL_FRAGMENT_SHADER, kBlobFrag);
    m_blobProg = glCreateProgram();
    glAttachShader(m_blobProg, vs);
    glAttachShader(m_blobProg, bfs);
    glAttachShader(m_blobProg, fade);
    glLinkProgram(m_blobProg);
    glGetProgramiv(m_blobProg, GL_LINK_STATUS, &ok);
    if (!ok) return false;

    unsigned svs = compile(GL_VERTEX_SHADER, kSkyVert), sfs = compile(GL_FRAGMENT_SHADER, kSkyFrag);
    m_skyProg = glCreateProgram();
    glAttachShader(m_skyProg, svs);
    glAttachShader(m_skyProg, sfs);
    glLinkProgram(m_skyProg);
    glGetProgramiv(m_skyProg, GL_LINK_STATUS, &ok);
    if (!ok) return false;

    glGenVertexArrays(1, &m_vao);
    glBindVertexArray(m_vao);
    glGenBuffers(1, &m_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, px));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, u));
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, r));
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, pw));
    for (int i = 0; i < 4; ++i) glEnableVertexAttribArray(i);
    glGenVertexArrays(1, &m_blobVao);
    glBindVertexArray(m_blobVao);
    glGenBuffers(1, &m_blobVbo);
    glBindBuffer(GL_ARRAY_BUFFER, m_blobVbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, px));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, u));
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, r));
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, pw));
    for (int i = 0; i < 4; ++i) glEnableVertexAttribArray(i);
    glBindVertexArray(0);

    glGenVertexArrays(1, &m_shineVao);
    glBindVertexArray(m_shineVao);
    glGenBuffers(1, &m_shineVbo);
    glBindBuffer(GL_ARRAY_BUFFER, m_shineVbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, px));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, u));
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, r));
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, pw));
    for (int i = 0; i < 4; ++i) glEnableVertexAttribArray(i);
    glBindVertexArray(0);

    const uint8_t whitePx[4] = {255, 255, 255, 255};
    glGenTextures(1, &m_white);
    glBindTexture(GL_TEXTURE_2D, m_white);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, whitePx);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    std::vector<uint8_t> fb;
    makeFallback(fb);
    glGenTextures(1, &m_fallback);
    glBindTexture(GL_TEXTURE_2D, m_fallback);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, fb.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    glGenFramebuffers(1, &m_fbo);
    glGenTextures(1, &m_color);
    glGenRenderbuffers(1, &m_depth);
    return true;
}

// The level for the view's distance; back to a nearer one takes a sixteenth
// less, as on the console (psxsplash lodmath.hh).
size_t Ps1View::lodLevelAt(const LodShown& l) const {
    if (fullDetail || m_ortho) return 0;
    const auto gap = [](float v, float lo, float hi) { return v < lo ? lo - v : v > hi ? v - hi : 0.f; };
    const splash::Vec3 d{gap(m_eye.x, l.lo.x, l.hi.x), gap(m_eye.y, l.lo.y, l.hi.y), gap(-m_eye.z, l.lo.z, l.hi.z)};
    const float distance = std::sqrt(splash::sqrMagnitude(d));
    size_t level = 0;
    while (level < l.from.size() && distance >= (level < l.level ? l.from[level] * 15 / 16 : l.from[level])) level++;
    return level;
}

bool Ps1View::lodsChanged() const {
    return std::any_of(m_lods.begin(), m_lods.end(), [&](const LodShown& l) { return lodLevelAt(l) != l.level; });
}

void Ps1View::sync() {
    if (!m_built || m_previewDirty || lodsChanged() || (m_doc && m_doc->revision() != m_builtRevision)) {
        if (m_doc) m_builtRevision = m_doc->revision();
        m_previewDirty = false;
        rebuild();
        glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
        glBufferData(GL_ARRAY_BUFFER, m_verts.size() * sizeof(Vertex), m_verts.data(), GL_STATIC_DRAW);
        m_vboCap = m_verts.size();
    }
}

unsigned Ps1View::render(int panelW, int panelH, int lines) {
    sync();
    turnFacing();
    tickCycles();

    int h = clean ? panelH : lines;
    int w = clean ? panelW : std::max(1, (int)std::round((float)lines * panelW / panelH));
    if (w != m_fboW || h != m_fboH) {
        m_fboW = w, m_fboH = h;
        glBindTexture(GL_TEXTURE_2D, m_color);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindRenderbuffer(GL_RENDERBUFFER, m_depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
        glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_color, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, m_depth);
    }

    Vec3 bRight, bUp, bFwd;
    basis(&bRight, &bUp, &bFwd);
    const float aspect = (float)panelW / panelH;
    if (m_ortho) {
        float hh = distance() * std::tan(m_fovY * 0.5f);
        m_viewProj = Mat4::ortho(hh * aspect, hh, 0.1f, 2 * kOrthoBack) * Mat4::lookAt(eye(), m_target, bUp);
    } else {
        m_viewProj = Mat4::perspective(m_fovY, aspect, 0.1f * viewScale(), 200.0f * viewScale()) *
                     Mat4::lookAt(m_eye, m_target, bUp);
    }

    // The scene's background as psxsplash draws it: the screen clears to the
    // fog colour every frame, fog on or off. With fog on each vertex fades
    // linearly from an eighth of the fog wall (20000 / density GTE depth units)
    // to the wall; off, the view's own haze fades toward the background. An
    // orthographic view keeps the editor sky.
    const splash::SceneSettings* set = m_doc ? &m_doc->scene().settings : nullptr;
    const bool sceneBackground = set && !m_ortho;
    const bool sceneFog = sceneBackground && set->fog.enabled;
    float fog[3] = {0.10f, 0.11f, 0.17f}, fogFar = 0, edgeFar = 0;
    if (sceneBackground)
        for (int i = 0; i < 3; i++) fog[i] = std::clamp(set->fog.color[i], 0.0f, 1.0f);
    const float gte = set && set->gteScaling > 0 ? set->gteScaling : 100.f;
    if (sceneFog) fogFar = 20000.0f / float(std::clamp(set->fog.density, 1, 10)) * gte / 4096.0f;
    // The edge fade (psxsplash fade.hh edgeDepth): the last eighth of the way
    // to the nearer of the draw distance (the largest screen Z is 65535) and
    // the fog wall. Unknown draw distance and no fog: no edge to show.
    if (sceneBackground && set->edgeFade) {
        if (m_drawDistance) edgeFar = float(std::min<uint32_t>(m_drawDistance, 65535)) * gte / 4096.0f;
        if (fogFar > 0 && (edgeFar == 0 || fogFar < edgeFar)) edgeFar = fogFar;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    glViewport(0, 0, w, h);
    glClearColor(fog[0], fog[1], fog[2], 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);

    // Screen-space sky first, filling the whole background. Depth test off so it
    // covers every pixel and writes no depth, letting the scene draw over it.
    Vec3 sRight, sUp, sForward;
    basis(&sRight, &sUp, &sForward);
    glDisable(GL_DEPTH_TEST);
    glUseProgram(m_skyProg);
    glUniform3f(glGetUniformLocation(m_skyProg, "uRight"), sRight.x, sRight.y, sRight.z);
    glUniform3f(glGetUniformLocation(m_skyProg, "uUp"), sUp.x, sUp.y, sUp.z);
    glUniform3f(glGetUniformLocation(m_skyProg, "uForward"), sForward.x, sForward.y, sForward.z);
    glUniform1f(glGetUniformLocation(m_skyProg, "uTanHalf"), std::tan(m_fovY * 0.5f));
    glUniform1f(glGetUniformLocation(m_skyProg, "uAspect"), (float)panelW / panelH);
    glUniform3f(glGetUniformLocation(m_skyProg, "uSkyLo"), kSkyLo[0], kSkyLo[1], kSkyLo[2]);
    glUniform3f(glGetUniformLocation(m_skyProg, "uSkyMid"), kSkyMid[0], kSkyMid[1], kSkyMid[2]);
    glUniform3f(glGetUniformLocation(m_skyProg, "uSkyHi"), kSkyHi[0], kSkyHi[1], kSkyHi[2]);
    glUniform1i(glGetUniformLocation(m_skyProg, "uClean"), clean ? 1 : 0);
    glBindVertexArray(m_vao);
    if (!sceneBackground) glDrawArrays(GL_TRIANGLES, 0, 3);

    glEnable(GL_DEPTH_TEST);
    glUseProgram(m_prog);
    glUniformMatrix4fv(glGetUniformLocation(m_prog, "uViewProj"), 1, GL_FALSE, m_viewProj.m);
    glUniform2f(glGetUniformLocation(m_prog, "uRes"), (float)w, (float)h);
    glUniform1i(glGetUniformLocation(m_prog, "uClean"), clean ? 1 : 0);
    glUniform1i(glGetUniformLocation(m_prog, "uPreClip"), 0);
    glUniform3f(glGetUniformLocation(m_prog, "uFog"), fog[0], fog[1], fog[2]);
    glUniform1f(glGetUniformLocation(m_prog, "uFogScale"), viewScale());
    glUniform1f(glGetUniformLocation(m_prog, "uFogFar"), fogFar);
    glUniform1f(glGetUniformLocation(m_prog, "uEdgeFar"), edgeFar);
    glUniform1i(glGetUniformLocation(m_prog, "uTex"), 0);
    glUniform1i(glGetUniformLocation(m_prog, "uUntextured"), 0);
    glUniform1f(glGetUniformLocation(m_prog, "uAlpha"), 1.0f);
    glActiveTexture_(GL_TEXTURE0);
    glBindVertexArray(m_vao);
    // The meshes as psxsplash keeps them: rebuild() put each triangle's
    // corners in the exporter's order, and the console draws the ones that
    // come out clockwise on screen. The view is not mirrored (render space's
    // negated Z is undone by the right-handed camera), so clockwise in the
    // window is the front here too. Wireframe draws the same triangles'
    // edges; neither touches the blob shadows or anything after the meshes.
    auto meshPass = [&](bool on) {
        if (cullBack && on) {
            glEnable(GL_CULL_FACE);
            glCullFace(GL_BACK);
            glFrontFace(GL_CW);
        } else {
            glDisable(GL_CULL_FACE);
            glFrontFace(GL_CCW);
        }
        glPolygonMode(GL_FRONT_AND_BACK, wireframe && on ? GL_LINE : GL_FILL);
    };
    meshPass(true);
    for (const Batch& b : m_batches) {
        if (b.blend != splash::Blend::Opaque) continue;
        // Decal batches come last: coplanar with what they lie on, so pulled
        // towards the eye in depth (the console sorts them in front instead).
        if (b.decal) {
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(-1.0f, -4.0f);
        }
        glBindTexture(GL_TEXTURE_2D, b.tex);
        glDrawArrays(GL_TRIANGLES, b.start, b.count);
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
    meshPass(false);

    // Blob shadows over the finished scene: each a fan of eight triangles,
    // depth tested (not written) so whatever stands in front of the floor,
    // the caster included, stays as it is, and subtracted from the colour
    // as the console's blend does. A small negative offset keeps the fan in
    // front of the floor it lies on. Silhouettes go the same way, each pixel
    // darkened once (the console's mask bit, a stencil bit here).
    if (!m_blobs.empty() || !m_silhouettes.empty()) {
        std::vector<Vertex> bv;
        bv.reserve(m_blobs.size() * 24);
        for (const Blob& b : m_blobs) {
            const float d = std::clamp(b.darkness, 0.0f, 1.0f);
            for (int k = 0; k < 8; ++k) {
                const Vec3& r0 = b.rim[k];
                const Vec3& r1 = b.rim[(k + 1) % 8];
                bv.push_back({b.centre.x, b.centre.y, b.centre.z, 0, 0, d, d, d});
                bv.push_back({r0.x, r0.y, r0.z, 0, 0, 0, 0, 0});
                bv.push_back({r1.x, r1.y, r1.z, 0, 0, 0, 0, 0});
            }
        }
        const GLsizei blobVerts = (GLsizei)bv.size();
        for (const Silhouette& s : m_silhouettes) {
            const float d = std::clamp(s.darkness, 0.0f, 1.0f);
            for (const Silhouette::Corner& c : s.corners)
                bv.push_back({c.pos.x, c.pos.y, c.pos.z, c.uv.x, c.uv.y, d, d, d});
        }
        GLint program = 0, depthFunc = GL_LESS, eqRgb = GL_FUNC_ADD, eqAlpha = GL_FUNC_ADD;
        GLint srcRgb = GL_ONE, dstRgb = GL_ZERO, srcAlpha = GL_ONE, dstAlpha = GL_ZERO;
        GLboolean depthMask = GL_TRUE;
        GLfloat offFactor = 0, offUnits = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &program);
        glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
        glGetIntegerv(GL_BLEND_EQUATION_RGB, &eqRgb);
        glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &eqAlpha);
        glGetIntegerv(GL_BLEND_SRC_RGB, &srcRgb);
        glGetIntegerv(GL_BLEND_DST_RGB, &dstRgb);
        glGetIntegerv(GL_BLEND_SRC_ALPHA, &srcAlpha);
        glGetIntegerv(GL_BLEND_DST_ALPHA, &dstAlpha);
        glGetFloatv(GL_POLYGON_OFFSET_FACTOR, &offFactor);
        glGetFloatv(GL_POLYGON_OFFSET_UNITS, &offUnits);
        const GLboolean blend = glIsEnabled(GL_BLEND), offset = glIsEnabled(GL_POLYGON_OFFSET_FILL);

        glBindVertexArray(m_blobVao);
        glBindBuffer(GL_ARRAY_BUFFER, m_blobVbo);
        glBufferData(GL_ARRAY_BUFFER, bv.size() * sizeof(Vertex), bv.data(), GL_DYNAMIC_DRAW);
        glUseProgram(m_blobProg);
        glUniformMatrix4fv(glGetUniformLocation(m_blobProg, "uViewProj"), 1, GL_FALSE, m_viewProj.m);
        glUniform2f(glGetUniformLocation(m_blobProg, "uRes"), (float)w, (float)h);
        glUniform1i(glGetUniformLocation(m_blobProg, "uClean"), clean ? 1 : 0);
        glUniform1f(glGetUniformLocation(m_blobProg, "uFogScale"), viewScale());
        glUniform1f(glGetUniformLocation(m_blobProg, "uFogFar"), fogFar);
        glUniform1f(glGetUniformLocation(m_blobProg, "uEdgeFar"), edgeFar);
        glUniform1i(glGetUniformLocation(m_blobProg, "uTex"), 0);
        glUniform1i(glGetUniformLocation(m_blobProg, "uHoles"), 0);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_LEQUAL);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(kBlobOffsetFactor, kBlobOffsetUnits);
        glEnable(GL_BLEND);
        glBlendEquationSeparate_(GL_FUNC_REVERSE_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT);
        glBlendFuncSeparate_(GL_ONE, GL_ONE, GL_ONE, GL_ONE);
        glDrawArrays(GL_TRIANGLES, 0, blobVerts);
        if (!m_silhouettes.empty()) {
            const GLboolean cull = glIsEnabled(GL_CULL_FACE), stencil = glIsEnabled(GL_STENCIL_TEST);
            glDisable(GL_CULL_FACE);
            glEnable(GL_STENCIL_TEST);
            glStencilMask(0xff);
            glStencilOp(GL_KEEP, GL_KEEP, GL_INVERT);
            glClearStencil(0);
            glClear(GL_STENCIL_BUFFER_BIT);
            glStencilFunc(GL_EQUAL, 0, 0xff);
            GLint at = blobVerts;
            glUniform1i(glGetUniformLocation(m_blobProg, "uHoles"), 1);
            for (const Silhouette& s : m_silhouettes)
                for (const Silhouette::Part& p : s.parts) {
                    glBindTexture(GL_TEXTURE_2D, p.texture);
                    glDrawArrays(GL_TRIANGLES, at, (GLsizei)p.count);
                    at += (GLint)p.count;
                }
            if (!stencil) glDisable(GL_STENCIL_TEST);
            if (cull) glEnable(GL_CULL_FACE);
        }

        glBlendEquationSeparate_((GLenum)eqRgb, (GLenum)eqAlpha);
        glBlendFuncSeparate_((GLenum)srcRgb, (GLenum)dstRgb, (GLenum)srcAlpha, (GLenum)dstAlpha);
        if (!blend) glDisable(GL_BLEND);
        glPolygonOffset(offFactor, offUnits);
        if (!offset) glDisable(GL_POLYGON_OFFSET_FILL);
        glDepthFunc((GLenum)depthFunc);
        glDepthMask(depthMask);
        glUseProgram((GLuint)program);
    }
    glBindVertexArray(0);
    // The overlay fades into the fog as the console's does (toward black:
    // what it adds goes, the fog the triangle under it got stays). It lies
    // on the meshes' triangles, so it is culled and drawn as they are.
    if (!m_shineBatches.empty()) {
        glUniform3f(glGetUniformLocation(m_prog, "uFog"), 0, 0, 0);
        meshPass(true);
        drawShine(bRight, bUp, false);
        meshPass(false);
    }
    // Semi-transparent materials over all of that, and their shine over them.
    if (std::any_of(m_batches.begin(), m_batches.end(),
                    [](const Batch& b) { return b.blend != splash::Blend::Opaque; })) {
        meshPass(true);
        drawBlended([&](const Vertex& v) { return dot(bFwd, Vec3{v.px, v.py, v.pz}); }, fog);
        glUniform3f(glGetUniformLocation(m_prog, "uFog"), 0, 0, 0);
        drawShine(bRight, bUp, true);
        meshPass(false);
    }
    glDisable(GL_DEPTH_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return m_color;
}

// The reflection UVs psxsplash computes on the GTE, for this eye: the
// normal's view-space x and y (y up here; the image's top row is at v = 1,
// as textureFor loads it) map the image's centre to the normal facing the
// eye and its edges to the normals across the view.

}  // namespace viewport
