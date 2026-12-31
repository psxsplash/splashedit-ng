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
#include "facing.hh"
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

void Ps1View::basis(Vec3* right, Vec3* up, Vec3* forward) const {
    Vec3 f = normalize(m_target - m_eye);
    // Straight down (top view) or up has no yaw; screen-up is then Unity +Z
    // (GL -Z) looking down, like Unity's Top view.
    Vec3 worldUp = std::fabs(f.y) > 0.9999f ? Vec3{0, 0, f.y < 0 ? -1.0f : 1.0f} : Vec3{0, 1, 0};
    Vec3 s = normalize(cross(f, worldUp));
    if (right) *right = s;
    if (up) *up = cross(s, f);
    if (forward) *forward = f;
}

splash::Quat Ps1View::cameraRotation() const {
    Vec3 r, u, f;
    basis(&r, &u, &f);
    return splash::axesRotation({r.x, r.y, -r.z}, {u.x, u.y, -u.z}, {f.x, f.y, -f.z});
}

Vec3 Ps1View::eye() const {
    if (!m_ortho) return m_eye;
    return m_target - normalize(m_target - m_eye) * kOrthoBack;
}

float Ps1View::worldPerPixel(float depth, float panelH) const {
    return 2 * (m_ortho ? distance() : depth) * std::tan(m_fovY * 0.5f) / (std::max(panelH, 1.0f) * m_zoom.zoom);
}

void Ps1View::picture(ImVec2 panelMin, ImVec2 panelSize, ImVec2* min, ImVec2* size) const {
    *min = ImVec2(panelMin.x + m_zoom.x * panelSize.x, panelMin.y + m_zoom.y * panelSize.y);
    *size = ImVec2(panelSize.x * m_zoom.zoom, panelSize.y * m_zoom.zoom);
}

float Ps1View::distance() const {
    Vec3 d = m_eye - m_target;
    return std::sqrt(dot(d, d));
}

void Ps1View::ray(ImVec2 screen, ImVec2 panelMin, ImVec2 panelSize, Vec3* origin, Vec3* dir) const {
    ImVec2 mn, sz;
    picture(panelMin, panelSize, &mn, &sz);
    Vec3 s, u, f;
    basis(&s, &u, &f);
    float nx = (screen.x - mn.x) / sz.x * 2 - 1;
    float ny = 1 - (screen.y - mn.y) / sz.y * 2;
    float th = std::tan(m_fovY * 0.5f);
    if (m_ortho) {
        float hh = distance() * th;
        *origin = eye() + s * (nx * hh * sz.x / sz.y) + u * (ny * hh);
        *dir = f;
        return;
    }
    *origin = m_eye;
    *dir = normalize(f + s * (nx * th * sz.x / sz.y) + u * (ny * th));
}

void Ps1View::orbit(float dx, float dy) {
    m_fovY = kFovY;  // a Look through lens lasts until the view turns or zooms
    Vec3 off = m_eye - m_target;
    float r = std::sqrt(dot(off, off));
    if (r <= 0) return;
    float yaw = std::atan2(off.x, off.z);
    float pitch = std::asin(std::clamp(off.y / r, -1.0f, 1.0f));
    const float k = 0.008f;  // radians per pixel
    yaw -= dx * k;
    pitch = std::clamp(pitch + dy * k, -1.55f, 1.55f);
    m_eye = m_target + Vec3{std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)} * r;
}

void Ps1View::pan(float dx, float dy, float panelH) {
    Vec3 s, u;
    basis(&s, &u, nullptr);
    float perPx = worldPerPixel(distance(), panelH);
    Vec3 move = s * (-dx * perPx) + u * (dy * perPx);
    m_eye = m_eye + move;
    m_target = m_target + move;
}

void Ps1View::dolly(float steps) {
    m_fovY = kFovY;  // a Look through lens lasts until the view turns or zooms
    Vec3 off = m_eye - m_target;
    float r = std::sqrt(dot(off, off));
    if (r <= 0) return;
    float nr = std::clamp(r * std::pow(0.85f, steps), 0.25f, 400.0f);
    m_eye = m_target + off * (nr / r);
}

void Ps1View::frame(Vec3 center, float radius) {
    m_fovY = kFovY;  // a Look through lens lasts until the view turns or zooms
    Vec3 dir = normalize(m_eye - m_target);
    if (dot(dir, dir) == 0) dir = {0, 0, 1};
    float r = std::max(radius, 0.1f) / std::sin(m_fovY * 0.5f) * 1.3f;
    m_target = center;
    m_eye = center + dir * std::max(r, 0.5f);
}

void Ps1View::lookAround(float dx, float dy) {
    m_fovY = kFovY;  // a Look through lens lasts until the view turns or zooms
    Vec3 f = normalize(m_target - m_eye);
    float r = distance();
    if (r <= 0) return;
    float yaw = std::atan2(f.x, -f.z);
    float pitch = std::asin(std::clamp(f.y, -1.0f, 1.0f));
    const float k = 0.004f;  // radians per pixel
    yaw += dx * k;
    pitch = std::clamp(pitch - dy * k, -1.55f, 1.55f);
    Vec3 nf{std::cos(pitch) * std::sin(yaw), std::sin(pitch), -std::cos(pitch) * std::cos(yaw)};
    m_target = m_eye + nf * r;
}

void Ps1View::fly(Vec3 move) {
    Vec3 s, u, f;
    basis(&s, &u, &f);
    translate(s * move.x + u * move.y + f * move.z);
}

void Ps1View::translate(Vec3 d) {
    m_eye = m_eye + d;
    m_target = m_target + d;
}

void Ps1View::lookAlong(Vec3 forward) {
    float r = distance();
    m_eye = m_target - normalize(forward) * (r > 0 ? r : 1.0f);
}

std::optional<int> Ps1View::pick(ImVec2 screen, ImVec2 mn, ImVec2 sz) const {
    Vec3 o, d;
    ray(screen, mn, sz, &o, &d);
    // GL to Unity: negate Z.
    std::optional<editor::PickHit> hit = editor::pickNearest({{o.x, o.y, -o.z}, {d.x, d.y, -d.z}}, m_pick, cullBack);
    if (!hit) return std::nullopt;
    return hit->object;
}

std::optional<Ps1View::SurfaceHit> Ps1View::pickSurface(ImVec2 screen, ImVec2 mn, ImVec2 sz) const {
    Vec3 o, d;
    ray(screen, mn, sz, &o, &d);
    const editor::Ray r{{o.x, o.y, -o.z}, {d.x, d.y, -d.z}};
    std::optional<editor::PickHit> hit = editor::pickNearest(r, m_pick, cullBack);
    if (!hit) return std::nullopt;
    const splash::Vec3 n = editor::hitNormal(r, m_pick, *hit);
    if (splash::sqrMagnitude(n) <= 0) return std::nullopt;
    return SurfaceHit{r.origin + r.dir * hit->t, n, hit->object};
}

std::optional<Vec3> Ps1View::pickPoint(ImVec2 screen, ImVec2 mn, ImVec2 sz) const {
    Vec3 o, d;
    ray(screen, mn, sz, &o, &d);
    std::optional<editor::PickHit> hit = editor::pickNearest({{o.x, o.y, -o.z}, {d.x, d.y, -d.z}}, m_pick, cullBack);
    if (!hit) return std::nullopt;
    return Vec3{o.x + d.x * hit->t, o.y + d.y * hit->t, o.z + d.z * hit->t};
}

bool Ps1View::sceneBounds(Vec3* lo, Vec3* hi) const {
    if (!m_haveSceneBounds) return false;
    splash::Vec3 a = m_sceneBounds.min(), b = m_sceneBounds.max();
    *lo = {a.x, a.y, a.z};
    *hi = {b.x, b.y, b.z};
    return true;
}

bool Ps1View::project(Vec3 p, ImVec2 panelMin, ImVec2 panelSize, ImVec2* out) const {
    ImVec2 mn, sz;
    picture(panelMin, panelSize, &mn, &sz);
    const float* m = m_viewProj.m;
    float x = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
    float y = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
    float w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
    if (w <= 0.01f) return false;
    out->x = mn.x + (x / w * 0.5f + 0.5f) * sz.x;
    out->y = mn.y + (1.0f - (y / w * 0.5f + 0.5f)) * sz.y;
    return true;
}

}  // namespace viewport
