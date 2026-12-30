#include "main_screen/main_screen_internal.h"

namespace mainscreen {

void agentWaypointDrag(State& st, editor::Document& doc, viewport::Ps1View& view, ImRect r, ImVec2 mn, ImVec2 sz,
                       const splash::Object* sel, bool previewing) {
    if (sel && sel->agent && st.gizmos && !previewing && doc.selection()) {
        ImGuiContext& g = *GImGui;
        ImGuiIO& io = ImGui::GetIO();
        const ImGuiID wid = ImGui::GetID("##agentwp");
        State::AgentWpDrag& d = st.agentWp;
        const std::vector<splash::Vec3>& wps = sel->agent->waypoints;
        const bool active = g.ActiveId == wid && d.index >= 0;
        if (active) ImGui::KeepAliveID(wid);
        int hover = -1;
        st.agentWpHot = -1;
        if (gizmoMayHover(active, r)) {
            float best = 10.f;
            for (size_t i = 0; i < wps.size(); i++) {
                ImVec2 p;
                if (!view.project(toGl(wps[i]), mn, sz, &p)) continue;
                const float dd = length(io.MousePos - p);
                if (dd < best) best = dd, hover = int(i);
            }
        }
        if (hover >= 0) {
            st.agentWpHot = hover;
            ImGui::SetHoveredID(wid);
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsMouseClicked(0) && mouseOnPlaneY(view, r, wps[size_t(hover)].y, &d.startHit)) {
                d.index = hover;
                d.start = wps[size_t(hover)];
                ImGui::SetActiveID(wid, g.CurrentWindow);
                doc.endMerge();
            }
        }
        if (g.ActiveId == wid && d.index >= 0) {
            st.agentWpHot = d.index;
            if (ImGui::IsMouseDown(0) && size_t(d.index) < wps.size()) {
                splash::Vec3 hit;
                if (mouseOnPlaneY(view, r, d.start.y, &hit)) {
                    splash::Vec3 nw{d.start.x + hit.x - d.startHit.x, d.start.y, d.start.z + hit.z - d.startHit.z};
                    if (const float step = st.play.tools.snapSteps.move; st.snap || io.KeyCtrl)
                        nw.x = editor::snapTo(nw.x, step), nw.z = editor::snapTo(nw.z, step);
                    const int i = d.index;
                    if (!(nw == wps[size_t(i)]))
                        doc.edit(
                            *doc.selection(),
                            [i, nw](splash::Object& ob) {
                                if (ob.agent && size_t(i) < ob.agent->waypoints.size())
                                    ob.agent->waypoints[size_t(i)] = nw;
                            },
                            "agent.waypoint");
                }
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            } else {
                doc.endMerge();
                ImGui::ClearActiveID();
                d.index = -1;
            }
        }
    }
}

void pathPointDrag(State& st, editor::Document& doc, viewport::Ps1View& view, ImRect r, ImVec2 mn, ImVec2 sz,
                   const splash::Object* sel, bool previewing) {
    if (sel && sel->path && st.gizmos && !previewing && doc.selection()) {
        ImGuiContext& g = *GImGui;
        ImGuiIO& io = ImGui::GetIO();
        const ImGuiID wid = ImGui::GetID("##pathpt");
        State::AgentWpDrag& d = st.pathPt;
        const splash::FlatObject* pfo = nullptr;
        const std::vector<splash::FlatObject> pflats = splash::flatten(doc.scene());
        for (const splash::FlatObject& fo : pflats)
            if (fo.object == sel) pfo = &fo;
        const std::vector<splash::Vec3> wps = pfo ? splash::worldPoints(*pfo) : std::vector<splash::Vec3>{};
        const bool active = g.ActiveId == wid && d.index >= 0;
        if (active) ImGui::KeepAliveID(wid);
        int hover = -1;
        st.pathPtHot = -1;
        if (gizmoMayHover(active, r)) {
            float best = 10.f;
            for (size_t i = 0; i < wps.size(); i++) {
                ImVec2 p;
                if (!view.project(toGl(wps[i]), mn, sz, &p)) continue;
                const float dd = length(io.MousePos - p);
                if (dd < best) best = dd, hover = int(i);
            }
        }
        if (hover >= 0) {
            st.pathPtHot = hover;
            ImGui::SetHoveredID(wid);
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsMouseClicked(0) && mouseOnPlaneY(view, r, wps[size_t(hover)].y, &d.startHit)) {
                d.index = hover;
                d.start = wps[size_t(hover)];
                ImGui::SetActiveID(wid, g.CurrentWindow);
                doc.endMerge();
            }
        }
        if (g.ActiveId == wid && d.index >= 0) {
            st.pathPtHot = d.index;
            if (ImGui::IsMouseDown(0) && pfo && size_t(d.index) < wps.size()) {
                splash::Vec3 hit;
                if (mouseOnPlaneY(view, r, d.start.y, &hit)) {
                    splash::Vec3 nw{d.start.x + hit.x - d.startHit.x, d.start.y, d.start.z + hit.z - d.startHit.z};
                    if (const float step = st.play.tools.snapSteps.move; st.snap || io.KeyCtrl)
                        nw.x = editor::snapTo(nw.x, step), nw.z = editor::snapTo(nw.z, step);
                    // World to the object's own space (as the waypoints of a prefab move).
                    const splash::Quat q = pfo->worldRotation;
                    const splash::Vec3 rl = splash::rotate({-q.x, -q.y, -q.z, q.w}, nw - pfo->worldPosition);
                    const splash::Vec3 sc = pfo->lossyScale;
                    auto dv = [](float a, float b) { return b != 0.f ? a / b : 0.f; };
                    const splash::Vec3 local{dv(rl.x, sc.x), dv(rl.y, sc.y), dv(rl.z, sc.z)};
                    const int i = d.index;
                    if (!(nw == wps[size_t(i)]))
                        doc.edit(
                            *doc.selection(),
                            [i, local](splash::Object& ob) {
                                if (ob.path && size_t(i) < ob.path->points.size()) ob.path->points[size_t(i)] = local;
                            },
                            "path.point");
                }
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            } else {
                doc.endMerge();
                ImGui::ClearActiveID();
                d.index = -1;
            }
        }
    }
}

void terrainBrushes(State& st, ImDrawList* dl, editor::Document& doc, viewport::Ps1View& view, ImRect r, ImVec2 mn,
                    ImVec2 sz, ImVec2 p, const splash::Object* sel, bool previewing,
                    const std::vector<splash::FlatObject>& flats, int kScene, int kChrome) {
    if (sel && sel->terrain && !previewing && doc.selection()) {
        const editor::ObjectPath tpath = *doc.selection();
        dl->ChannelsSetCurrent(kChrome);
        const char* bIcons[5] = {icon::arrowUp, icon::arrowDown, icon::wand, icon::minus, icon::pencil};
        const char* bTips[5] = {"Raise: lifts the ground under the brush while the button is held",
                                "Lower: digs the ground under the brush while the button is held",
                                "Smooth: evens out bumps under the brush",
                                "Flatten: pulls the ground under the brush to the height where the stroke started",
                                "Paint: paints the layer picked in the inspector's Terrain section"};
        const ImVec2 tp = p + ImVec2(0, 40);
        ImRect trow(tp, tp + ImVec2(5 * 30 + 4, 32));
        dl->AddRectFilled(trow.Min, trow.Max, rgb(0x0e1014, 210), radius::button + 2);
        dl->AddRect(trow.Min, trow.Max, rgb(0xffffff, 14), radius::button + 2);
        nameRect("vp.terraintools", trow);
        static const char* const kToolNames[5] = {"raise", "lower", "smooth", "flatten", "paint"};
        for (int i = 0; i < 5; ++i) {
            ImGui::PushID(100 + i);
            const ImRect br(ImVec2(tp.x + 2 + i * 30, tp.y + 2), ImVec2(tp.x + 2 + i * 30 + 30, tp.y + 30));
            nameRect(std::string("vp.terrain.") + kToolNames[i], br);
            if (iconButton("ttool", br, bIcons[i], st.terrainTool == i, bTips[i]))
                st.terrainTool = st.terrainTool == i ? -1 : i;
            ImGui::PopID();
        }
        static int lastTool = -2;
        if (namedRectsOn() && lastTool != st.terrainTool) {
            lastTool = st.terrainTool;
            std::printf("terrain: tool %s\n", st.terrainTool < 0 ? "off" : kToolNames[st.terrainTool]);
            std::fflush(stdout);
        }
        // Until the radius is set by hand it follows the terrain: 8% of its
        // larger side, so the circle reads on any size of terrain.
        if (!st.terrainRadiusSet)
            st.terrainBrush.radius = std::clamp(0.08f * std::max(sel->terrain->sizeX, sel->terrain->sizeZ), 1.f, 50.f);
        if (st.terrainTool >= 0) {
            ImGuiContext& g = *GImGui;
            ImGuiIO& io = ImGui::GetIO();
            const ImGuiID wid = ImGui::GetID("##terrainbrush");
            editor::TerrainStroke& ts = st.terrainStroke;
            const bool active = g.ActiveId == wid && ts.active;
            if (active) ImGui::KeepAliveID(wid);
            viewport::Vec3 ro, rd;
            view.ray(io.MousePos, r.Min, r.GetSize(), &ro, &rd);
            const splash::Vec3 wo{ro.x, ro.y, -ro.z}, wd{rd.x, rd.y, -rd.z};
            std::optional<splash::Vec3> hit;
            if (r.Contains(io.MousePos)) hit = editor::terrainHit(doc, tpath, wo, wd);
            splash::TerrainBrush brush = st.terrainBrush;
            brush.tool = splash::TerrainTool(st.terrainTool);
            bool started = false;
            if (hit && (active || gizmoMayHover(false, r))) {
                ImGui::SetHoveredID(wid);
                if (!active && ImGui::IsMouseClicked(0)) {
                    editor::beginTerrainStroke(ts, doc, tpath, brush, *hit);
                    ImGui::SetActiveID(wid, g.CurrentWindow);
                    editor::stepTerrainStroke(ts, doc, *hit, 1.f / 60.f);
                    started = true;
                }
            }
            if (started) {
            } else if (g.ActiveId == wid && ts.active) {
                if (ImGui::IsMouseDown(0)) {
                    if (hit) editor::stepTerrainStroke(ts, doc, *hit, io.DeltaTime);
                } else {
                    if (namedRectsOn()) {
                        std::printf("terrain: stroke %s steps %d\n", kToolNames[int(ts.brush.tool)], ts.steps);
                        std::fflush(stdout);
                    }
                    editor::endTerrainStroke(ts, doc);
                    ImGui::ClearActiveID();
                }
            } else if (ts.active) {
                editor::endTerrainStroke(ts, doc);
            }
            // The brush circle on the ground, its inner (full strength) ring dimmer.
            const splash::Object* so = doc.selected();
            const splash::FlatObject* sfo = nullptr;
            for (const splash::FlatObject& fo : flats)
                if (fo.object == so) sfo = &fo;
            if (hit && sfo && so && so->terrain) {
                dl->ChannelsSetCurrent(kScene);
                const splash::Vec3 lc = splash::inverseTransformPoint(sfo->localToWorld, *hit);
                auto ring = [&](float rad, ImU32 col, float thick) {
                    if (rad <= 0) return;
                    ImVec2 pts[64];
                    int n = 0;
                    for (int k = 0; k < 64; k++) {
                        const float a = float(k) / 64.f * 6.2831853f;
                        const float lx = lc.x + std::cos(a) * rad, lz = lc.z + std::sin(a) * rad;
                        const splash::Vec3 wp =
                            sfo->localToWorld.point({lx, splash::terrainHeightAt(*so->terrain, lx, lz) + 0.02f, lz});
                        ImVec2 sp;
                        if (!view.project(toGl(wp), mn, sz, &sp)) return;
                        pts[n++] = sp;
                    }
                    dl->AddPolyline(pts, n, col, ImDrawFlags_Closed, thick);
                };
                const ImU32 bc = st.terrainTool == int(splash::TerrainTool::Lower) ? color::bad : kind::terrain;
                ring(brush.radius, bc, 2.5f);
                ImVec2 cp;
                if (view.project(toGl(*hit), mn, sz, &cp)) dl->AddCircleFilled(cp, 3.f, bc);
                ring(brush.radius * (1 - std::clamp(brush.falloff, 0.f, 1.f)),
                     (bc & 0x00ffffffu) | (110u << IM_COL32_A_SHIFT), 1.2f);
            }
        }
    } else if (st.terrainStroke.active) {
        editor::endTerrainStroke(st.terrainStroke, doc);
    }
}

}  // namespace mainscreen
