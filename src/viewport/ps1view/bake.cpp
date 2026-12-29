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

void Ps1View::setBlend(unsigned program, splash::Blend b) {
    using splash::Blend;
    glUniform1f(glGetUniformLocation(program, "uAlpha"), b == Blend::Half         ? 0.5f
                                                         : b == Blend::AddQuarter ? 0.25f
                                                                                  : 1.0f);
    const GLenum equation = b == Blend::Subtract ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD;
    glBlendEquationSeparate_(equation, equation);
    // The picture's own alpha stays 1: the panel draws it over its background.
    const GLenum src = b == Blend::Half || b == Blend::AddQuarter ? GL_SRC_ALPHA : GL_ONE;
    glBlendFuncSeparate_(src, b == Blend::Half ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE, GL_ZERO, GL_ONE);
    if (b == Blend::Opaque)
        glDisable(GL_BLEND);
    else
        glEnable(GL_BLEND);
}

void Ps1View::drawBlended(const std::function<float(const Vertex&)>& depth, const float fog[3]) {
    struct Item {
        float depth;
        int batch, start;
    };
    std::vector<Item> order;
    for (size_t bi = 0; bi < m_batches.size(); bi++) {
        const Batch& b = m_batches[bi];
        if (b.blend == splash::Blend::Opaque) continue;
        for (int i = b.start; i + 2 < b.start + b.count; i += 3) {
            float farthest = -1e30f;
            for (int k = 0; k < 3; k++) farthest = std::max(farthest, depth(m_verts[size_t(i + k)]));
            order.push_back({farthest, int(bi), i});
        }
    }
    std::stable_sort(order.begin(), order.end(), [](const Item& a, const Item& b) { return a.depth > b.depth; });
    glBindVertexArray(m_vao);
    glDepthMask(GL_FALSE);
    for (size_t i = 0; i < order.size();) {
        size_t end = i + 1;
        while (end < order.size() && order[end].batch == order[i].batch && order[end].start == order[end - 1].start + 3)
            end++;
        const Batch& b = m_batches[size_t(order[i].batch)];
        const bool half = b.blend == splash::Blend::Half;
        glUniform3f(glGetUniformLocation(m_prog, "uFog"), half ? fog[0] : 0, half ? fog[1] : 0, half ? fog[2] : 0);
        setBlend(m_prog, b.blend);
        if (m_bakeCam) glUniform1i(glGetUniformLocation(m_prog, "uUntextured"), b.tex == m_white ? 1 : 0);
        glBindTexture(GL_TEXTURE_2D, b.tex);
        glDrawArrays(GL_TRIANGLES, order[i].start, GLsizei((end - i) * 3));
        i = end;
    }
    setBlend(m_prog, splash::Blend::Opaque);
    glDepthMask(GL_TRUE);
    glBindVertexArray(0);
}

void Ps1View::drawShine(Vec3 right, Vec3 up, bool blended) {
    m_shineVerts.resize(m_shineSrc.size());
    for (size_t i = 0; i < m_shineSrc.size(); i++) {
        const ShineVert& s = m_shineSrc[i];
        const Vec3 n{s.nx, s.ny, s.nz};
        Vertex& v = m_shineVerts[i];
        v.px = s.px, v.py = s.py, v.pz = s.pz, v.pw = 1;
        v.u = std::clamp(0.5f + 0.5f * dot(n, right), 0.0f, 0.999f);
        v.v = std::clamp(0.5f + 0.5f * dot(n, up), 0.0f, 0.999f);
        v.r = v.g = v.b = s.grey;
    }
    glBindVertexArray(m_shineVao);
    glBindBuffer(GL_ARRAY_BUFFER, m_shineVbo);
    glBufferData(GL_ARRAY_BUFFER, m_shineVerts.size() * sizeof(Vertex), m_shineVerts.data(), GL_STREAM_DRAW);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    for (const ShineBatch& b : m_shineBatches) {
        if (b.blended != blended) continue;
        setBlend(m_prog, b.half ? splash::Blend::Half : splash::Blend::Add);
        glBindTexture(GL_TEXTURE_2D, b.tex);
        glDrawArrays(GL_TRIANGLES, b.start, b.count);
    }
    setBlend(m_prog, splash::Blend::Opaque);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glBindVertexArray(0);
}

// Each corner of a bake where psxsplash would put it: through the engine's
// fixed-point path (whole screen coordinates), at NDC
// x = (SX + 0.5 - 1/16 - 160) / 160 and y = (120 - SY - 0.5 + 1/16) / 120. A
// whole SX sits on a pixel centre as the PS1 rasteriser samples, and the
// sixteenth keeps edges off GL's sample points, so a pixel is drawn when
// left <= x < right and top <= y < bottom, the PS1 rule. A corner the GTE
// cannot project (under H / 2 or behind the camera) goes through
// bgClipMatrix and GL's clipping instead. The choice is per corner, never per
// triangle: two triangles sharing an edge then share its ends exactly, where
// a per-triangle choice moved the shared edge on one side only and opened
// cracks onto the floor's dark underside.
void Ps1View::bakeClip(const splash::FlatObject& fo, const splash::Mesh& mesh, const std::vector<int>& tri,
                       Vertex* out) const {
    const float gte = m_bakeCam->gte;
    const splash::BgFixedObject fixed = splash::bgFixedObject(fo, gte);
    const std::array<float, 16> m = splash::bgClipMatrix(*m_bakeCam, kBakeNear, kBakeFar);
    const float a = (kBakeFar + kBakeNear) / (kBakeFar - kBakeNear),
                b = -2 * kBakeFar * kBakeNear / (kBakeFar - kBakeNear);
    for (size_t k = 0; k < tri.size(); ++k) {
        Vertex& v = out[k];
        splash::BgFixedPoint p;
        if (splash::bgEngineProject(m_bakeEngine, fixed,
                                    splash::bgFixedVertex(mesh.positions[size_t(tri[k])], fo.lossyScale, gte), &p)) {
            const float w = float(p.sz) * gte / 4096.f;
            const float nx = (float(p.sx) + 0.5f - 0.0625f - splash::kBgCenterX) / splash::kBgCenterX;
            const float ny = (splash::kBgCenterY - float(p.sy) - 0.5f + 0.0625f) / splash::kBgCenterY;
            v.px = nx * w, v.py = ny * w, v.pz = a * w + b, v.pw = w;
        } else {
            const float g[4] = {v.px, v.py, v.pz, 1};
            float c[4] = {};
            for (int r = 0; r < 4; r++)
                for (int i = 0; i < 4; i++) c[r] += m[size_t(i * 4 + r)] * g[i];
            v.px = c[0], v.py = c[1], v.pz = c[2], v.pw = c[3];
        }
    }
}

bool Ps1View::bake(const splash::BgCamera& cam, const std::vector<bool>& include, BakeShot* out,
                   splash::BakeQuality quality) {
    if (!m_doc || !out) return false;
    const editor::Preview saved = m_preview;
    m_preview = {};
    m_include = &include;
    m_bakeCam = &cam;
    m_bakeEngine = splash::bgEngineCamera(cam, {});
    m_bakeWantAttrs = quality == splash::BakeQuality::Full;
    rebuild();
    m_bakeWantAttrs = false;
    m_include = nullptr;
    m_bakeCam = nullptr;
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferData(GL_ARRAY_BUFFER, m_verts.size() * sizeof(Vertex), m_verts.data(), GL_STATIC_DRAW);
    m_vboCap = m_verts.size();

    const int w = splash::kBgWidth, h = splash::kBgHeight;
    unsigned fbo = 0, tex = 0, rb = 0;
    glGenFramebuffers(1, &fbo);
    glGenTextures(1, &tex);
    glGenRenderbuffers(1, &rb);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rb);

    // The game's background: the fog colour, fog on or off (as render()).
    const splash::SceneSettings& set = m_doc->scene().settings;
    float fog[3];
    for (int i = 0; i < 3; i++) fog[i] = std::clamp(set.fog.color[i], 0.0f, 1.0f);
    const float gte = set.gteScaling > 0 ? set.gteScaling : 100.f;
    const float fogFar = set.fog.enabled ? 20000.0f / float(std::clamp(set.fog.density, 1, 10)) * gte / 4096.0f : 0.f;
    const float zn = kBakeNear, zf = kBakeFar;
    Mat4 vp = Mat4::identity();
    glViewport(0, 0, w, h);
    glClearColor(fog[0], fog[1], fog[2], 1);
    glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDisable(GL_BLEND);
    // Only the side psxsplash draws, whatever the Scene view shows: rebuild()
    // put the corners in the exporter's order and the console keeps those
    // clockwise on screen. bakeClip turns the screen's y-down into GL's y-up
    // (and the rows are flipped back after), so clockwise here is too.
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CW);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_DEPTH_TEST);
    glUseProgram(m_prog);
    glUniformMatrix4fv(glGetUniformLocation(m_prog, "uViewProj"), 1, GL_FALSE, vp.m);
    glUniform2f(glGetUniformLocation(m_prog, "uRes"), (float)w, (float)h);
    glUniform1i(glGetUniformLocation(m_prog, "uClean"), 1);
    // Corners come in projected by rebuild() (bakeClip).
    glUniform1i(glGetUniformLocation(m_prog, "uPreClip"), 1);
    glUniform3f(glGetUniformLocation(m_prog, "uFog"), fog[0], fog[1], fog[2]);
    // No editor haze: the game only fogs with the scene's fog.
    glUniform1f(glGetUniformLocation(m_prog, "uFogScale"), 1e9f);
    glUniform1f(glGetUniformLocation(m_prog, "uFogFar"), fogFar);
    // Nor the viewport's edge fade: the bake is fog only.
    glUniform1f(glGetUniformLocation(m_prog, "uEdgeFar"), 0.f);
    glUniform1i(glGetUniformLocation(m_prog, "uTex"), 0);
    glUniform1f(glGetUniformLocation(m_prog, "uAlpha"), 1.0f);
    glActiveTexture_(GL_TEXTURE0);
    glBindVertexArray(m_vao);
    // Textured: texel x colour / 128, as the GPU modulates; untextured: the
    // colour itself (the viewport draws those twice as bright).
    const GLint untexturedAt = glGetUniformLocation(m_prog, "uUntextured");
    for (const Batch& bt : m_batches) {
        if (bt.blend != splash::Blend::Opaque) continue;
        glUniform1i(untexturedAt, bt.tex == m_white ? 1 : 0);
        glBindTexture(GL_TEXTURE_2D, bt.tex);
        glDrawArrays(GL_TRIANGLES, bt.start, bt.count);
    }
    // The corners are clip positions here: their w is the view distance.
    drawBlended([](const Vertex& v) { return v.pw; }, fog);
    glUniform1i(untexturedAt, 0);
    glUniform1i(glGetUniformLocation(m_prog, "uPreClip"), 0);
    glBindVertexArray(0);
    glDisable(GL_CULL_FACE);
    glFrontFace(GL_CCW);
    glDisable(GL_DEPTH_TEST);

    std::vector<uint8_t> rgba(size_t(w) * h * 4);
    std::vector<float> depth(size_t(w) * h);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glReadPixels(0, 0, w, h, GL_DEPTH_COMPONENT, GL_FLOAT, depth.data());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &tex);
    glDeleteRenderbuffers(1, &rb);

    // GL rows are bottom-up; depth back to view distance, then GTE units.
    out->rgba.assign(rgba.size(), 0);
    out->sz.assign(depth.size(), -1.f);
    const float a = (zf + zn) / (zf - zn), b = -2 * zf * zn / (zf - zn);
    for (int y = 0; y < h; ++y) {
        const int src = h - 1 - y;
        std::memcpy(&out->rgba[size_t(y) * w * 4], &rgba[size_t(src) * w * 4], size_t(w) * 4);
        for (int x = 0; x < w; ++x) {
            const float d = depth[size_t(src) * w + x];
            if (d >= 1.0f) continue;
            const float view = b / ((2 * d - 1) - a);
            out->sz[size_t(y) * w + x] = view * 4096.f / gte;
        }
    }
    // Full: the image again, lit per pixel; the depth above stands.
    const bool ok = quality != splash::BakeQuality::Full || bakeFull(cam, out);
    m_bakeAttrs.clear();
    m_preview = saved;
    m_built = false;
    return ok;
}

}  // namespace viewport
