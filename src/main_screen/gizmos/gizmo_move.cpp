#include "main_screen/main_screen_internal.h"

namespace mainscreen {

GizmoFrame gizmoFrame(const viewport::Ps1View& view, ImRect r, const splash::FlatObject& fo) {
    GizmoFrame gf;
    gf.wpos = fo.localToWorld.position();
    const viewport::Vec3 o = toGl(gf.wpos);
    viewport::Vec3 right, up, fwd, eye = view.eye();
    view.basis(&right, &up, &fwd);
    float depth = (o.x - eye.x) * fwd.x + (o.y - eye.y) * fwd.y + (o.z - eye.z) * fwd.z;
    gf.visible = depth > 0.05f && view.project(o, r.Min, r.GetSize(), &gf.c);
    gf.len = 76.0f * view.worldPerPixel(depth, r.GetHeight());
    return gf;
}

// A gizmo may take hover only when nothing else holds or hovers the mouse.
bool gizmoMayHover(bool active, ImRect r) {
    ImGuiContext& g = *GImGui;
    // Alt+LMB orbits the camera, so gizmos let go of the mouse while Alt is down.
    return !active && g.ActiveId == 0 && g.HoveredId == 0 && !ImGui::GetIO().KeyAlt && ImGui::IsWindowHovered() &&
           r.Contains(ImGui::GetIO().MousePos);
}

float length(ImVec2 v) { return std::sqrt(v.x * v.x + v.y * v.y); }

// The readout next to the cursor while a gizmo drags: an axis tag in its
// colour, then the value. It sits on the cursor's side away from the gizmo's
// centre `c`, so it does not cover the handles, and inside the viewport.
void gizmoLabel(ImDrawList* dl, ImRect r, ImVec2 c, ImVec2 at, const char* tag, ImU32 tagCol, const char* value) {
    Fonts& f = fonts();
    ImVec2 ts = measure(f.semibold, type::label, tag), vs = measure(f.medium, type::label, value);
    const float padX = 8, gap = 6, h = 22;
    float w = padX + ts.x + gap + vs.x + padX;
    const bool left = at.x < c.x, above = at.y < c.y;
    ImVec2 p(left ? at.x - 18 - w : at.x + 18, above ? at.y - 14 - h : at.y + 14);
    if (p.x + w > r.Max.x - 4) p.x = at.x - 18 - w;
    if (p.x < r.Min.x + 4) p.x = at.x + 18;
    if (p.y + h > r.Max.y - 4) p.y = at.y - 14 - h;
    if (p.y < r.Min.y + 4) p.y = at.y + 14;
    ImRect b(p, p + ImVec2(w, h));
    dl->AddRectFilled(b.Min + ImVec2(0, 1), b.Max + ImVec2(0, 1), rgb(0x000000, 70), radius::button);
    dl->AddRectFilled(b.Min, b.Max, rgb(0x0e1014, 225), radius::button);
    dl->AddRect(b.Min, b.Max, rgb(0xffffff, 18), radius::button);
    text(dl, ImVec2(b.Min.x + padX, b.Min.y + (h - ts.y) * 0.5f), f.semibold, type::label, tagCol, tag);
    text(dl, ImVec2(b.Min.x + padX + ts.x + gap, b.Min.y + (h - vs.y) * 0.5f), f.medium, type::label, color::text,
         value);
}

static const State::GizmoDrag::Item* gizmoItem(const GizmoItems& items, const editor::ObjectPath& p) {
    for (const State::GizmoDrag::Item& it : items)
        if (it.path == p) return &it;
    return nullptr;
}

splash::Vec3 itemDelta(const State::GizmoDrag::Item& it, splash::Vec3 worldDelta) {
    return worldToParentDelta(it.parentToWorld ? &*it.parentToWorld : nullptr, worldDelta);
}

static std::vector<editor::ObjectPath> itemPaths(const GizmoItems& items) {
    std::vector<editor::ObjectPath> v;
    for (const State::GizmoDrag::Item& it : items) v.push_back(it.path);
    return v;
}

// Writes each item's new transform from `fn` (given the item and the
// object's transform to set) as one merging edit `key`, when any changed.
void editItems(editor::Document& doc, const GizmoItems& items, const std::string& key,
               const std::function<void(const State::GizmoDrag::Item&, splash::Transform&)>& fn) {
    bool changed = false;
    for (const State::GizmoDrag::Item& it : items) {
        const splash::Object* o = doc.object(it.path);
        if (!o) continue;
        splash::Transform t = o->transform;
        fn(it, t);
        const splash::Transform& c = o->transform;
        if (!(t.position == c.position) || !(t.scale == c.scale) || t.rotation.x != c.rotation.x ||
            t.rotation.y != c.rotation.y || t.rotation.z != c.rotation.z || t.rotation.w != c.rotation.w)
            changed = true;
    }
    if (!changed) return;
    doc.editEach(
        itemPaths(items),
        [&](const editor::ObjectPath& p, splash::Object& ob) {
            if (const State::GizmoDrag::Item* it = gizmoItem(items, p)) fn(*it, ob.transform);
        },
        key);
}

// The move gizmo: three world-axis arrows and an XZ plane handle, a fixed
// size on screen. Dragging an arrow moves along it by the mouse motion
// projected onto the arrow; dragging the plane follows the mouse across the
// horizontal plane through the object. One drag is one undo step.
// With `group` (several objects selected), `fo` sits at their centre and
// every item moves by the same world delta. With `place`, a drag edits no
// object: it is given each new world position (the pivot's handles, #526),
// snapped only while Ctrl is held.
void moveGizmo(State& st, ImDrawList* dl, viewport::Ps1View& view, ImRect r, editor::Document& doc,
               const splash::FlatObject& fo, const splash::Mat34* parentToWorld, const GizmoItems* group,
               const std::function<void(splash::Vec3)>* place) {
    ImGuiContext& g = *GImGui;
    ImGuiIO& io = ImGui::GetIO();
    const ImGuiID gid = ImGui::GetID("##gizmo");
    ImVec2 mn = r.Min, sz = r.GetSize();
    State::GizmoDrag& drag = st.gizmo;
    const bool active = g.ActiveId == gid && drag.handle >= 0;
    if (active) ImGui::KeepAliveID(gid);

    // Handle geometry, sized from the object's depth so it stays ~76 px long.
    const GizmoFrame gf = gizmoFrame(view, r, fo);
    const splash::Vec3 wpos = gf.wpos;
    const ImVec2 c = gf.c;
    const bool visible = gf.visible;
    const float len = gf.len;
    const splash::Vec3 axisDirs[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    const ImU32 axisCols[3] = {color::axisX, color::axisY, color::axisZ};
    ImVec2 tips[3];
    bool tipOk[3] = {};
    ImVec2 quad[4];
    bool quadOk = false;
    if (visible) {
        for (int i = 0; i < 3; ++i) {
            viewport::Vec3 t = toGl(wpos + axisDirs[i] * len);
            tipOk[i] = view.project(t, mn, sz, &tips[i]);
            if (tipOk[i]) {
                ImVec2 d = tips[i] - c;
                tipOk[i] = d.x * d.x + d.y * d.y >= 1;
            }
        }
        const float pl = len * 0.32f;
        quadOk = view.project(toGl(wpos + splash::Vec3{pl, 0, 0}), mn, sz, &quad[1]) &&
                 view.project(toGl(wpos + splash::Vec3{pl, 0, pl}), mn, sz, &quad[2]) &&
                 view.project(toGl(wpos + splash::Vec3{0, 0, pl}), mn, sz, &quad[3]);
        quad[0] = c;
    }
    if (visible && namedRectsOn()) {
        static const char* names[3] = {"vp.move.x", "vp.move.y", "vp.move.z"};
        nameRect("vp.move.c", ImRect(c - ImVec2(4, 4), c + ImVec2(4, 4)));
        for (int i = 0; i < 3; ++i)
            if (tipOk[i]) nameRect(names[i], ImRect(tips[i] - ImVec2(4, 4), tips[i] + ImVec2(4, 4)));
    }

    // Hover: arrows over the plane, nearest arrow wins.
    int hover = -1;
    if (visible && gizmoMayHover(active, r)) {
        float best = 7.0f;
        for (int i = 0; i < 3; ++i) {
            if (!tipOk[i]) continue;
            ImVec2 d = tips[i] - c;
            d = d * (1.0f / std::sqrt(d.x * d.x + d.y * d.y));
            float dist = distToSegment(io.MousePos, c + d * 8, tips[i] + d * 6);
            if (dist < best) best = dist, hover = i;
        }
        if (hover < 0 && quadOk && inQuad(io.MousePos, quad)) hover = 3;
        if (hover < 0 && distToSegment(io.MousePos, c, c) < 7) hover = 3;  // the centre dot also moves in XZ
    }
    if (hover >= 0) {
        ImGui::SetHoveredID(gid);
        if (ImGui::IsMouseClicked(0)) {
            drag.handle = hover;
            drag.tool = 1;
            drag.startMouse = io.MousePos;
            drag.startWorld = wpos;
            drag.startLocal = fo.object->transform.position;
            drag.group = group ? *group : GizmoItems();
            bool ok = true;
            if (hover < 3) {
                ImVec2 d = tips[hover] - c;
                float l = std::sqrt(d.x * d.x + d.y * d.y);
                drag.axisDir = d * (1.0f / l);
                drag.pxPerUnit = l / len;
            } else {
                ok = mouseOnPlaneY(view, r, wpos.y, &drag.startHit);
            }
            if (ok) {
                ImGui::SetActiveID(gid, g.CurrentWindow);
                doc.endMerge();  // a new drag never merges into an earlier edit
            } else {
                drag.handle = -1;
            }
        }
    }

    // Drag.
    if (g.ActiveId == gid && drag.handle >= 0) {
        if (ImGui::IsMouseDown(0)) {
            splash::Vec3 nw = drag.startWorld;
            bool moved = true;
            if (drag.handle < 3) {
                ImVec2 m = io.MousePos - drag.startMouse;
                component(nw, drag.handle) += (m.x * drag.axisDir.x + m.y * drag.axisDir.y) / drag.pxPerUnit;
            } else {
                splash::Vec3 hit;
                moved = mouseOnPlaneY(view, r, drag.startWorld.y, &hit);
                nw.x += hit.x - drag.startHit.x;
                nw.z += hit.z - drag.startHit.z;
            }
            // Snap the moved world coordinates to the grid.
            if (moved && ((st.snap && !place) || io.KeyCtrl)) {
                const float step = st.play.tools.snapSteps.move;
                for (int i = 0; i < 3; ++i)
                    if (drag.handle == i || (drag.handle == 3 && i != 1))
                        component(nw, i) = editor::snapTo(component(nw, i), step);
            }
            if (place) {
                if (moved) (*place)(nw);
            } else if (!drag.group.empty()) {
                const splash::Vec3 d = nw - drag.startWorld;
                if (moved)
                    editItems(doc, drag.group, "gizmo.move",
                              [&](const State::GizmoDrag::Item& it, splash::Transform& t) {
                                  t.position = it.local.position + itemDelta(it, d);
                              });
            } else {
                splash::Vec3 local = drag.startLocal + worldToParentDelta(parentToWorld, nw - drag.startWorld);
                if (moved && doc.selection() && !(local == fo.object->transform.position))
                    doc.edit(
                        *doc.selection(), [&](splash::Object& ob) { ob.transform.position = local; }, "gizmo.move");
            }
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        } else {
            doc.endMerge();
            ImGui::ClearActiveID();
            drag.handle = -1;
        }
    }

    if (!visible) return;
    // Draw: plane first so the arrows sit on top. Hover and drag brighten and thicken.
    const int lit = drag.handle >= 0 && g.ActiveId == gid ? drag.handle : hover;
    float t[4];
    for (int i = 0; i < 4; ++i) t[i] = anim(gid + 1 + (ImGuiID)i, lit == i);
    if (quadOk) {
        ImU32 fill = lerpColor(rgb(0x7fcb55, 60), rgb(0x9be070, 110), t[3]);
        dl->AddConvexPolyFilled(quad, 4, fill);
        dl->AddPolyline(quad, 4, lerpColor(rgb(0x7fcb55, 180), rgb(0xd4f5bf, 255), t[3]), ImDrawFlags_Closed,
                        1.2f + 1.0f * t[3]);
    }
    for (int i = 0; i < 3; ++i) {
        if (!tipOk[i]) continue;
        ImVec2 dir = tips[i] - c;
        dir = dir * (1.0f / std::sqrt(dir.x * dir.x + dir.y * dir.y));
        ImVec2 n(-dir.y, dir.x);
        ImU32 col = lerpColor(axisCols[i], rgb(0xffffff), 0.35f * t[i]);
        float wdt = 2.5f + 1.5f * t[i], head = 6 + 2 * t[i];
        dl->AddLine(c + dir * 10, tips[i] - dir * 10, rgb(0x000000, 90), wdt + 2);
        dl->AddLine(c + dir * 10, tips[i] - dir * 10, col, wdt);
        dl->AddTriangleFilled(tips[i] + dir * head, tips[i] - dir * 10 + n * head, tips[i] - dir * 10 - n * head, col);
    }
    dl->AddCircleFilled(c, 6, rgb(0xf4f5f8), 20);
    dl->AddCircle(c, 6, rgb(0x000000, 90), 20, 1.5f);
}

// The world axes, and for ring i two unit vectors spanning its plane with
// U x V = axis i, so a positive turn about the axis carries U toward V.
const splash::Vec3 kAxis[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};

const splash::Vec3 kRingU[3] = {{0, 1, 0}, {0, 0, 1}, {1, 0, 0}};

const splash::Vec3 kRingV[3] = {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}};

// The camera position in Unity space.
splash::Vec3 eyeUnity(const viewport::Ps1View& view) {
    viewport::Vec3 e = view.eye();
    return {e.x, e.y, -e.z};
}

}  // namespace mainscreen
