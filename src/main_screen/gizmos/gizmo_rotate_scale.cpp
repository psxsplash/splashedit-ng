#include "main_screen/main_screen_internal.h"

namespace mainscreen {

// The rotate gizmo: three world-axis rings (the axes move uses) at the move
// gizmo's screen size. Dragging a ring turns the object about that axis by
// the mouse's angle around the gizmo's centre on screen; snapping rounds the
// turn to the set step. One drag is one undo step.
// With `group`, every item turns about the world axis through the centre
// `fo` sits at: its rotation turns and its origin swings round the centre.
void rotateGizmo(State& st, ImDrawList* dl, viewport::Ps1View& view, ImRect r, editor::Document& doc,
                 const splash::FlatObject& fo, const splash::Mat34* parentToWorld, const GizmoItems* group) {
    ImGuiContext& g = *GImGui;
    ImGuiIO& io = ImGui::GetIO();
    const ImGuiID gid = ImGui::GetID("##gizmo");
    ImVec2 mn = r.Min, sz = r.GetSize();
    State::GizmoDrag& drag = st.gizmo;
    const bool active = g.ActiveId == gid && drag.handle >= 0;
    if (active) ImGui::KeepAliveID(gid);

    const GizmoFrame gf = gizmoFrame(view, r, fo);
    const float radius = gf.len * 0.92f;
    const ImU32 axisCols[3] = {color::axisX, color::axisY, color::axisZ};
    const splash::Vec3 toEye = eyeUnity(view) - gf.wpos;
    constexpr int kSeg = 72;
    ImVec2 ring[3][kSeg];
    bool facing[3][kSeg];  // segment k (point k to k + 1) is on the camera's half
    bool ringOk[3] = {};
    if (gf.visible) {
        for (int i = 0; i < 3; ++i) {
            ringOk[i] = true;
            for (int k = 0; k < kSeg && ringOk[i]; ++k) {
                float a = 2 * editor::kPi * k / kSeg, m = a + editor::kPi / kSeg;
                splash::Vec3 d = kRingU[i] * std::cos(a) + kRingV[i] * std::sin(a);
                ringOk[i] = view.project(toGl(gf.wpos + d * radius), mn, sz, &ring[i][k]);
                facing[i][k] = splash::dot(kRingU[i] * std::cos(m) + kRingV[i] * std::sin(m), toEye) >= 0;
            }
        }
    }

    // Scripted tests: a grab point on each ring, the middle of the segment
    // facing the camera that lies farthest from the other rings on screen.
    if (gf.visible && namedRectsOn()) {
        static const char* names[3] = {"vp.rotate.x", "vp.rotate.y", "vp.rotate.z"};
        for (int i = 0; i < 3; ++i) {
            if (!ringOk[i]) continue;
            int best = -1;
            float bestD = -1;
            for (int k = 0; k < kSeg; ++k) {
                if (!facing[i][k]) continue;
                const ImVec2 m = (ring[i][k] + ring[i][(k + 1) % kSeg]) * 0.5f;
                float d = 1e9f;
                for (int j = 0; j < 3; ++j)
                    if (j != i && ringOk[j])
                        for (int q = 0; q < kSeg; ++q) d = std::min(d, length(ring[j][q] - m));
                if (d > bestD) bestD = d, best = k;
            }
            if (best < 0) continue;
            const ImVec2 m = (ring[i][best] + ring[i][(best + 1) % kSeg]) * 0.5f;
            nameRect(names[i], ImRect(m - ImVec2(2, 2), m + ImVec2(2, 2)));
        }
    }

    // Hover: the nearest ring, front halves preferred where rings cross.
    int hover = -1, hoverSeg = 0;
    if (gf.visible && gizmoMayHover(active, r)) {
        float best = 7.0f;
        for (int i = 0; i < 3; ++i) {
            if (!ringOk[i]) continue;
            for (int k = 0; k < kSeg; ++k) {
                float dist =
                    distToSegment(io.MousePos, ring[i][k], ring[i][(k + 1) % kSeg]) + (facing[i][k] ? 0.0f : 3.0f);
                if (dist < best) best = dist, hover = i, hoverSeg = k;
            }
        }
    }
    if (hover >= 0) {
        ImGui::SetHoveredID(gid);
        if (ImGui::IsMouseClicked(0)) {
            drag.handle = hover;
            drag.tool = 2;
            drag.startMouse = io.MousePos;
            drag.startRot = fo.object->transform.rotation;
            // A world axis seen from the parent's space, so the turn is about the world axis.
            splash::Vec3 pa = worldToParentDelta(parentToWorld, kAxis[hover]);
            drag.parentAxis = splash::sqrMagnitude(pa) > 1e-12f ? splash::normalized(pa) : kAxis[hover];
            drag.startWorld = gf.wpos;
            drag.group = group ? *group : GizmoItems();
            for (State::GizmoDrag::Item& it : drag.group) {
                splash::Vec3 ia = itemDelta(it, kAxis[hover]);
                it.parentAxis = splash::sqrMagnitude(ia) > 1e-12f ? splash::normalized(ia) : kAxis[hover];
            }
            float a = 2 * editor::kPi * (hoverSeg + 0.5f) / kSeg;
            drag.ringStart = kRingU[hover] * std::cos(a) + kRingV[hover] * std::sin(a);
            drag.lastAngle = editor::screenAngle(gf.c.x, gf.c.y, io.MousePos.x, io.MousePos.y);
            drag.accum = 0;
            drag.shown = 0;
            // Which way a growing screen angle turns the object: V is U turned
            // +90 degrees, so compare their winding on screen (y down).
            ImVec2 su, sv;
            float cr = 0;
            if (view.project(toGl(gf.wpos + kRingU[hover] * radius), mn, sz, &su) &&
                view.project(toGl(gf.wpos + kRingV[hover] * radius), mn, sz, &sv)) {
                su = su - gf.c, sv = sv - gf.c;
                cr = su.x * sv.y - su.y * sv.x;
            }
            drag.sign = cr < 0 ? -1.0f : 1.0f;
            ImGui::SetActiveID(gid, g.CurrentWindow);
            doc.endMerge();  // a new drag never merges into an earlier edit
        }
    }

    // Drag.
    if (g.ActiveId == gid && drag.handle >= 0) {
        if (ImGui::IsMouseDown(0)) {
            // Too close to the centre the angle is noise: hold it until the mouse leaves.
            ImVec2 m = io.MousePos - gf.c;
            if (m.x * m.x + m.y * m.y > 16) {
                float a = editor::screenAngle(gf.c.x, gf.c.y, io.MousePos.x, io.MousePos.y);
                drag.accum += editor::angleStep(drag.lastAngle, a);
                drag.lastAngle = a;
            }
            float deg = editor::rotateDragDegrees(drag.accum * drag.sign,
                                                  st.snap || io.KeyCtrl ? st.play.tools.snapSteps.turn : 0);
            drag.shown = deg;
            if (!drag.group.empty()) {
                const float rad = deg * (editor::kPi / 180.0f);
                const splash::Quat turn = editor::quatAxisAngle(kAxis[drag.handle], rad);
                editItems(doc, drag.group, "gizmo.rotate", [&](const State::GizmoDrag::Item& it, splash::Transform& t) {
                    t.rotation = it.local.rotation;
                    t.position = it.local.position;
                    if (deg == 0) return;
                    t.rotation = editor::quatNormalize(
                        editor::quatMul(editor::quatAxisAngle(it.parentAxis, rad), it.local.rotation));
                    const splash::Vec3 w = drag.startWorld + splash::rotate(turn, it.world - drag.startWorld);
                    t.position = it.local.position + itemDelta(it, w - it.world);
                });
            }
            splash::Quat q = drag.startRot;
            if (deg != 0)
                q = editor::quatNormalize(editor::quatMul(
                    editor::quatAxisAngle(drag.parentAxis, deg * (editor::kPi / 180.0f)), drag.startRot));
            const splash::Quat& cur = fo.object->transform.rotation;
            bool same = q.x == cur.x && q.y == cur.y && q.z == cur.z && q.w == cur.w;
            if (drag.group.empty() && doc.selection() && !same)
                doc.edit(*doc.selection(), [&](splash::Object& ob) { ob.transform.rotation = q; }, "gizmo.rotate");
        } else {
            doc.endMerge();
            ImGui::ClearActiveID();
            drag.handle = -1;
        }
    }

    if (!gf.visible) return;
    // Draw: back halves thin and faint, then front halves, the lit ring last.
    const bool dragging = g.ActiveId == gid && drag.handle >= 0;
    const int lit = dragging ? drag.handle : hover;
    float t[3];
    for (int i = 0; i < 3; ++i) t[i] = anim(gid + 1 + (ImGuiID)i, lit == i);
    auto stroke = [&](int i, bool front, ImU32 col, float w) {
        int k0 = -1;
        for (int k = 0; k < kSeg; ++k)
            if (facing[i][k] != facing[i][(k + kSeg - 1) % kSeg]) {
                k0 = k;
                break;
            }
        if (k0 < 0) {  // all on one side
            if (facing[i][0] == front) dl->AddPolyline(ring[i], kSeg, col, ImDrawFlags_Closed, w);
            return;
        }
        ImVec2 run[kSeg + 1];
        int n = 0;
        for (int j = 0; j < kSeg; ++j) {
            int k = (k0 + j) % kSeg;
            if (facing[i][k] == front) {
                if (n == 0) run[n++] = ring[i][k];
                run[n++] = ring[i][(k + 1) % kSeg];
            } else if (n) {
                dl->AddPolyline(run, n, col, 0, w);
                n = 0;
            }
        }
        if (n) dl->AddPolyline(run, n, col, 0, w);
    };
    int order[3] = {0, 1, 2};
    if (lit >= 0) std::swap(order[lit], order[2]);
    for (int i : order) {
        if (!ringOk[i] || (dragging && i != drag.handle)) continue;
        stroke(i, false, lerpColor(axisCols[i] & 0x00ffffff, axisCols[i], 0.32f + 0.3f * t[i]), 1.5f);
    }
    // While dragging, the wedge swept so far, from the grab point.
    if (dragging) {
        const int h = drag.handle;
        float rad = drag.shown * (editor::kPi / 180.0f);
        float sweep = std::clamp(rad, -2 * editor::kPi, 2 * editor::kPi);
        int n = std::clamp((int)(std::fabs(sweep) / (2 * editor::kPi) * kSeg) + 1, 1, kSeg);
        ImVec2 arc[kSeg + 1];
        bool ok = true;
        for (int j = 0; j <= n && ok; ++j) {
            splash::Vec3 d = splash::rotate(editor::quatAxisAngle(kAxis[h], sweep * j / n), drag.ringStart);
            ok = view.project(toGl(gf.wpos + d * radius), mn, sz, &arc[j]);
        }
        if (ok) {
            // Unsmoothed fan, so the triangles meet without seams.
            ImDrawListFlags fl = dl->Flags;
            dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
            if (sweep != 0)
                for (int j = 0; j < n; ++j)
                    dl->AddTriangleFilled(gf.c, arc[j], arc[j + 1], (axisCols[h] & 0x00ffffff) | 0x38000000);
            dl->Flags = fl;
            dl->AddLine(gf.c, arc[0], rgb(0xffffff, 110), 1.2f);
            dl->AddLine(gf.c, arc[n], rgb(0xffffff, 220), 1.5f);
        }
    }
    for (int i : order) {
        if (!ringOk[i]) continue;
        if (dragging && i != drag.handle) {
            stroke(i, true, (axisCols[i] & 0x00ffffff) | 0x40000000, 1.5f);
            continue;
        }
        float w = 2.5f + 1.5f * t[i];
        stroke(i, true, rgb(0x000000, 90), w + 2);
        stroke(i, true, lerpColor(axisCols[i], rgb(0xffffff), 0.35f * t[i]), w);
    }
    dl->AddCircleFilled(gf.c, 3.5f, rgb(0xf4f5f8), 16);
    dl->AddCircle(gf.c, 3.5f, rgb(0x000000, 90), 16, 1.2f);
    if (dragging) {
        static const char* tags[3] = {"X", "Y", "Z"};
        char v[32];
        std::snprintf(v, sizeof v, std::fmod(drag.shown, 1.0f) == 0 ? "%+.0f\xc2\xb0" : "%+.1f\xc2\xb0",
                      (double)drag.shown);
        if (drag.shown == 0) std::snprintf(v, sizeof v, "0\xc2\xb0");
        gizmoLabel(dl, r, gf.c, io.MousePos, tags[drag.handle], axisCols[drag.handle], v);
    }
}

// A solid cube centred on `centre` with edges along `ax` (unit, world),
// half-size `half`, faces lit from above. Back faces are culled, so the
// faces never need sorting.
static void gizmoCube(ImDrawList* dl, const viewport::Ps1View& view, ImRect r, splash::Vec3 centre,
                      const splash::Vec3 ax[3], float half, ImU32 col, splash::Vec3 eye) {
    ImVec2 p[8];
    for (int c = 0; c < 8; ++c) {
        splash::Vec3 w =
            centre + ax[0] * (c & 1 ? half : -half) + ax[1] * (c & 2 ? half : -half) + ax[2] * (c & 4 ? half : -half);
        if (!view.project(toGl(w), r.Min, r.GetSize(), &p[c])) return;
    }
    for (int k = 0; k < 3; ++k)
        for (int s = 0; s < 2; ++s) {
            splash::Vec3 n = ax[k] * (s ? 1.0f : -1.0f);
            if (splash::dot(n, eye - (centre + n * half)) <= 0) continue;
            int a = 1 << ((k + 1) % 3), b = 1 << ((k + 2) % 3), base = s ? 1 << k : 0;
            ImVec2 q[4] = {p[base], p[base | a], p[base | a | b], p[base | b]};
            float light = 0.55f + 0.45f * std::clamp(n.y * 0.7f + 0.5f, 0.0f, 1.0f);
            ImU32 face = lerpColor(rgb(0x000000, (int)(col >> 24)), col, light);
            dl->AddConvexPolyFilled(q, 4, face);
            dl->AddPolyline(q, 4, rgb(0x000000, 70), ImDrawFlags_Closed, 1.0f);
        }
}

// The scale gizmo: three handles along the object's own axes (scale is
// local) ending in cubes, a centre cube for uniform scale, and a square
// between each pair of handles that scales that pair together. Dragging a
// handle by its own screen length doubles that axis; the centre scales by
// the drag up and to the right, a square by the drag out through it. Snapping rounds to the set step, and no component
// ever reaches zero or changes sign. One drag is one undo step.
// With `group`, the handles lie along the primary object's axes at the
// centre `fo` sits at. Each item's own scale changes as the primary's would
// from its own start (so each keeps its own proportions under the plane and
// centre handles), and its origin moves away from or toward the centre
// along the handle's axes by the primary's factor.
void scaleGizmo(State& st, ImDrawList* dl, viewport::Ps1View& view, ImRect r, editor::Document& doc,
                const splash::FlatObject& fo, const GizmoItems* group) {
    ImGuiContext& g = *GImGui;
    ImGuiIO& io = ImGui::GetIO();
    const ImGuiID gid = ImGui::GetID("##gizmo");
    ImVec2 mn = r.Min, sz = r.GetSize();
    State::GizmoDrag& drag = st.gizmo;
    const bool active = g.ActiveId == gid && drag.handle >= 0;
    if (active) ImGui::KeepAliveID(gid);

    const GizmoFrame gf = gizmoFrame(view, r, fo);
    const ImU32 axisCols[3] = {color::axisX, color::axisY, color::axisZ};
    const splash::Vec3 eye = eyeUnity(view);
    splash::Vec3 dirs[3];
    for (int i = 0; i < 3; ++i) dirs[i] = splash::normalized(splash::rotate(fo.worldRotation, kAxis[i]));
    const splash::Vec3 cur = fo.object->transform.scale;
    // While dragging, the handles stretch with the scale so the change reads.
    float stretch[4] = {1, 1, 1, 1};
    if (active)
        for (int i = 0; i < 3; ++i) {
            float s0 = drag.startScale[i];
            if (std::fabs(s0) > 1e-6f) stretch[i] = std::clamp(cur[i] / s0, 0.2f, 3.0f);
        }
    ImVec2 tips[3], dirS[3];
    float tipPx[3] = {};
    bool tipOk[3] = {};
    if (gf.visible)
        for (int i = 0; i < 3; ++i) {
            ImVec2 p;
            if (!view.project(toGl(gf.wpos + dirs[i] * gf.len), mn, sz, &p)) continue;
            float l = length(p - gf.c);
            if (l < 10) continue;  // pointing at the camera: too short to grab
            tipOk[i] = true;
            dirS[i] = (p - gf.c) * (1.0f / l);
            tipPx[i] = l;
            tips[i] = gf.c + dirS[i] * (l * stretch[i]);
        }
    // Plane handles (#264): handle 4 + k is a square in the plane of the two
    // axes other than k, from kPlaneIn to kPlaneOut of the handle length
    // along both (stretching with them while dragging); in perspective it
    // projects to a trapezoid. It scales those two axes together and leaves
    // axis k alone, and takes axis k's colour, as in Unity. A plane seen
    // nearly edge-on is too thin to grab and is not drawn.
    constexpr float kPlaneIn = 0.25f, kPlaneOut = 0.5f;
    ImVec2 quad[3][4];
    bool quadOk[3] = {};
    if (gf.visible)
        for (int k = 0; k < 3; ++k) {
            const int a = (k + 1) % 3, b = (k + 2) % 3;
            if (!tipOk[a] || !tipOk[b]) continue;
            const float ca[4] = {kPlaneIn, kPlaneOut, kPlaneOut, kPlaneIn},
                        cb[4] = {kPlaneIn, kPlaneIn, kPlaneOut, kPlaneOut};
            bool ok = true;
            for (int j = 0; j < 4 && ok; ++j)
                ok = view.project(
                    toGl(gf.wpos + dirs[a] * (gf.len * ca[j] * stretch[a]) + dirs[b] * (gf.len * cb[j] * stretch[b])),
                    mn, sz, &quad[k][j]);
            if (!ok) continue;
            float area = 0;
            for (int j = 0; j < 4; ++j) {
                const ImVec2 p = quad[k][j], q = quad[k][(j + 1) % 4];
                area += p.x * q.y - q.x * p.y;
            }
            quadOk[k] = std::fabs(area) * 0.5f >= 40;
        }
    auto inQuad = [&](int k, ImVec2 m) {
        float sign = 0;
        for (int j = 0; j < 4; ++j) {
            const ImVec2 p = quad[k][j], q = quad[k][(j + 1) % 4];
            const float c = (q.x - p.x) * (m.y - p.y) - (q.y - p.y) * (m.x - p.x);
            if (c == 0) continue;
            if (sign == 0)
                sign = c;
            else if ((c < 0) != (sign < 0))
                return false;
        }
        return true;
    };
    auto quadCentre = [&](int k) { return (quad[k][0] + quad[k][1] + quad[k][2] + quad[k][3]) * 0.25f; };
    if (gf.visible && namedRectsOn()) {
        static const char* axisNames[3] = {"vp.scale.x", "vp.scale.y", "vp.scale.z"};
        static const char* planeNames[3] = {"vp.scale.yz", "vp.scale.xz", "vp.scale.xy"};
        nameRect("vp.scale.xyz", ImRect(gf.c - ImVec2(6, 6), gf.c + ImVec2(6, 6)));
        for (int i = 0; i < 3; ++i)
            if (tipOk[i]) nameRect(axisNames[i], ImRect(tips[i] - ImVec2(5, 5), tips[i] + ImVec2(5, 5)));
        for (int k = 0; k < 3; ++k) {
            if (!quadOk[k]) continue;
            const ImVec2 qc = quadCentre(k);
            nameRect(planeNames[k], ImRect(qc - ImVec2(3, 3), qc + ImVec2(3, 3)));
            ImRect box(quad[k][0], quad[k][0]);
            for (int j = 1; j < 4; ++j) box.Add(quad[k][j]);
            nameRect(std::string(planeNames[k]) + ".area", box);
        }
    }

    // Hover: the centre cube first, then the nearest handle, then a plane.
    int hover = -1;
    if (gf.visible && gizmoMayHover(active, r)) {
        if (length(io.MousePos - gf.c) < 10) {
            hover = 3;
        } else {
            float best = 7.0f;
            for (int i = 0; i < 3; ++i) {
                if (!tipOk[i]) continue;
                float dist = distToSegment(io.MousePos, gf.c + dirS[i] * 10, tips[i] + dirS[i] * 7);
                if (dist < best) best = dist, hover = i;
            }
            for (int k = 0; k < 3 && hover < 0; ++k)
                if (quadOk[k] && inQuad(k, io.MousePos)) hover = 4 + k;
        }
    }
    if (hover >= 0) {
        ImGui::SetHoveredID(gid);
        if (ImGui::IsMouseClicked(0)) {
            drag.handle = hover;
            drag.tool = 3;
            drag.startMouse = io.MousePos;
            drag.startScale = cur;
            drag.startWorld = gf.wpos;
            drag.group = group ? *group : GizmoItems();
            drag.axisDir = hover < 3 ? dirS[hover] : ImVec2(0.70710678f, -0.70710678f);
            drag.handlePx = hover < 3 ? tipPx[hover] : 76.0f;
            if (hover >= 4) {
                // A plane: outwards through the square's middle; dragging by
                // the distance to its outer corner doubles the two axes.
                const ImVec2 d = quadCentre(hover - 4) - gf.c;
                const float l = length(d);
                if (l > 1e-3f) drag.axisDir = d * (1.0f / l);
                drag.handlePx = std::max(length(quad[hover - 4][2] - gf.c), 30.0f);
            }
            drag.shown = hover < 3 ? cur[hover] : 1.0f;
            ImGui::SetActiveID(gid, g.CurrentWindow);
            doc.endMerge();  // a new drag never merges into an earlier edit
        }
    }

    // Drag.
    if (g.ActiveId == gid && drag.handle >= 0) {
        if (ImGui::IsMouseDown(0)) {
            ImVec2 m = io.MousePos - drag.startMouse;
            float factor = 1 + (m.x * drag.axisDir.x + m.y * drag.axisDir.y) / drag.handlePx;
            const float snap = st.snap || io.KeyCtrl ? st.play.tools.snapSteps.scale : 0;
            splash::Vec3 ns = drag.startScale;
            if (drag.handle < 3) {
                component(ns, drag.handle) = editor::scaleAxis(drag.startScale[drag.handle], factor, snap);
                drag.shown = ns[drag.handle];
            } else if (drag.handle >= 4) {
                const int k = drag.handle - 4, a = (k + 1) % 3, b = (k + 2) % 3;
                ns = editor::scalePlane(drag.startScale, a, b, factor, snap);
                drag.shown = 1;
                if (std::fabs(drag.startScale[a]) > 1e-6f)
                    drag.shown = ns[a] / drag.startScale[a];
                else if (std::fabs(drag.startScale[b]) > 1e-6f)
                    drag.shown = ns[b] / drag.startScale[b];
            } else {
                ns = editor::scaleUniform(drag.startScale, factor, snap);
                drag.shown = 1;
                for (int i = 0; i < 3; ++i)
                    if (std::fabs(drag.startScale[i]) > 1e-6f) {
                        drag.shown = ns[i] / drag.startScale[i];
                        break;
                    }
            }
            if (!drag.group.empty()) {
                // The primary's factor per gizmo axis, for the origins.
                float pf[3];
                for (int i = 0; i < 3; ++i)
                    pf[i] = std::fabs(drag.startScale[i]) > 1e-6f ? ns[i] / drag.startScale[i] : 1.0f;
                const int h = drag.handle;
                editItems(doc, drag.group, "gizmo.scale", [&](const State::GizmoDrag::Item& it, splash::Transform& t) {
                    const splash::Vec3 s0 = it.local.scale;
                    if (h < 3) {
                        t.scale = s0;
                        component(t.scale, h) = editor::scaleAxis(s0[h], factor, snap);
                    } else if (h >= 4) {
                        t.scale = editor::scalePlane(s0, (h - 4 + 1) % 3, (h - 4 + 2) % 3, factor, snap);
                    } else {
                        t.scale = editor::scaleUniform(s0, factor, snap);
                    }
                    const splash::Vec3 off = it.world - drag.startWorld;
                    splash::Vec3 w = drag.startWorld + off;
                    for (int i = 0; i < 3; ++i) {
                        const bool on = h == 3 || h == i || (h >= 4 && i != h - 4);
                        if (on) w = w + dirs[i] * ((pf[i] - 1) * splash::dot(off, dirs[i]));
                    }
                    t.position = it.local.position + itemDelta(it, w - it.world);
                });
            } else if (doc.selection() && !(ns == cur)) {
                doc.edit(*doc.selection(), [&](splash::Object& ob) { ob.transform.scale = ns; }, "gizmo.scale");
            }
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        } else {
            doc.endMerge();
            ImGui::ClearActiveID();
            drag.handle = -1;
        }
    }

    if (!gf.visible) return;
    // Draw far handles first so near ones overlap them; the centre cube last.
    const bool dragging = g.ActiveId == gid && drag.handle >= 0;
    const int lit = dragging ? drag.handle : hover;
    float t[7];
    for (int i = 0; i < 7; ++i) t[i] = anim(gid + 1 + (ImGuiID)i, lit == i);
    // Plane squares first, under the handles: translucent in their axis's
    // colour, lit like the handles when hovered or dragged.
    for (int k = 0; k < 3; ++k) {
        if (!quadOk[k]) continue;
        const float tk = t[4 + k];
        int fillA = 56 + (int)(96 * tk), lineA = 150 + (int)(105 * tk);
        if (dragging && drag.handle != 4 + k) fillA = 20, lineA = 60;
        const ImU32 base = lerpColor(axisCols[k], rgb(0xffffff), 0.35f * tk) & 0x00ffffff;
        dl->AddConvexPolyFilled(quad[k], 4, base | ((ImU32)fillA << IM_COL32_A_SHIFT));
        dl->AddPolyline(quad[k], 4, base | ((ImU32)lineA << IM_COL32_A_SHIFT), ImDrawFlags_Closed, 1.2f + 0.8f * tk);
    }
    int order[3] = {0, 1, 2};
    float dist[3];
    for (int i = 0; i < 3; ++i) dist[i] = splash::sqrMagnitude(gf.wpos + dirs[i] * gf.len - eye);
    std::sort(order, order + 3, [&](int a, int b) { return dist[a] > dist[b]; });
    const float cube = gf.len * 0.075f;
    for (int i : order) {
        if (!tipOk[i]) continue;
        // A lit plane lights its two axes too; dragging it leaves the third faint.
        const float ti = lit >= 4 && i != lit - 4 ? std::max(t[i], t[lit]) : t[i];
        ImU32 col = lerpColor(axisCols[i], rgb(0xffffff), 0.35f * ti);
        if (dragging && drag.handle < 3 && i != drag.handle) col = (col & 0x00ffffff) | 0x60000000;
        if (dragging && drag.handle >= 4 && i == drag.handle - 4) col = (col & 0x00ffffff) | 0x60000000;
        float wdt = 2.5f + 1.5f * ti;
        ImVec2 a = gf.c + dirS[i] * 10, b = tips[i] - dirS[i] * 5;
        if (length(b - gf.c) > 10) {
            dl->AddLine(a, b, rgb(0x000000, 90), wdt + 2);
            dl->AddLine(a, b, col, wdt);
        }
        splash::Vec3 at = gf.wpos + dirs[i] * (gf.len * stretch[i]);
        gizmoCube(dl, view, r, at, dirs, cube * (1 + 0.25f * ti), col, eye);
    }
    gizmoCube(dl, view, r, gf.wpos, dirs, cube * (1.15f + 0.25f * t[3]), lerpColor(rgb(0xd8dbe2), rgb(0xffffff), t[3]),
              eye);
    if (dragging) {
        static const char* tags[3] = {"X", "Y", "Z"};
        char v[32];
        if (drag.handle < 3) {
            std::snprintf(v, sizeof v, "%.2f", (double)drag.shown);
            gizmoLabel(dl, r, gf.c, io.MousePos, tags[drag.handle], axisCols[drag.handle], v);
        } else if (drag.handle >= 4) {
            static const char* planes[3] = {"YZ", "XZ", "XY"};
            std::snprintf(v, sizeof v, "\xc3\x97%.2f", (double)drag.shown);
            gizmoLabel(dl, r, gf.c, io.MousePos, planes[drag.handle - 4], axisCols[drag.handle - 4], v);
        } else {
            std::snprintf(v, sizeof v, "\xc3\x97%.2f", (double)drag.shown);
            gizmoLabel(dl, r, gf.c, io.MousePos, "XYZ", color::text, v);
        }
    }
}

}  // namespace mainscreen
