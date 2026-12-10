#include "mockup/main_screen_internal.h"

namespace mockup {

void viewportPanel(State& st, ImDrawList* dl, ImRect r, editor::Document& doc, viewport::Ps1View& view) {
    // Into prefab mode: the scene's camera kept and the prefab framed; back
    // out, the camera put back where it was.
    while (static_cast<int>(st.prefabViews.size()) < doc.prefabDepth()) {
        st.prefabViews.push_back({view.pose(), st.viewMode});
        st.framePrefab = true;
    }
    while (static_cast<int>(st.prefabViews.size()) > doc.prefabDepth()) {
        view.setPose(st.prefabViews.back().pose);
        st.prefabViews.pop_back();
    }
    Fonts& f = fonts();
    // Fixed camera buttons from the inspector's last frame: both need the GL view.
    if (st.bakeRequest) {
        const editor::ObjectPath p = *st.bakeRequest;
        st.bakeRequest.reset();
        runBake(st, doc, view, p);
    }
    if (st.lookThrough) {
        const editor::ObjectPath p = *st.lookThrough;
        st.lookThrough.reset();
        lookThroughCamera(doc, view, p);
    }
    view.clean = st.viewMode == 1;
    view.cullBack = st.cullBack;
    view.wireframe = st.wireframe;
    scriptLine("view.faces", std::string("scene view: cull back faces ") + (st.cullBack ? "on" : "off") + ", wireframe " +
                                 (st.wireframe ? "on" : "off"));
    // In pixels, so the clean view stays sharp at any UI scale or pixel density.
    const ImVec2 fb = ImGui::GetIO().DisplayFramebufferScale;
    // While the timeline previews a pose, outlines and markers follow the
    // scene as drawn (same flatten order); gizmos, picking and every edit
    // keep reading the document's own transforms.
    view.sync();
    std::vector<splash::FlatObject> flats = splash::flatten(doc.scene());
    const splash::Scene* drawn = view.drawnScene();
    const bool previewing = drawn && drawn != &doc.scene();
    const std::vector<splash::FlatObject> shown = previewing ? splash::flatten(*drawn) : flats;
    // Blob shadows on the floor, drawn by the view in this frame's render,
    // depth tested so the objects in front of them stay as they are.
    std::vector<SceneBlob> blobs;
    if (st.gizmos) blobs = sceneBlobs(doc, shown, st.live.result());
    {
        static_assert(splash::shadow::kRimVerts == 8, "Ps1View::Blob has eight rim points");
        std::vector<viewport::Ps1View::Blob> drawnBlobs;
        for (const SceneBlob& sb : blobs) {
            if (!sb.blob.visible) continue;
            viewport::Ps1View::Blob vb;
            vb.centre = toGl(sb.blob.centre);
            for (int k = 0; k < splash::shadow::kRimVerts; k++) vb.rim[k] = toGl(sb.blob.rim[size_t(k)]);
            vb.darkness = sb.blob.darkness;
            drawnBlobs.push_back(vb);
        }
        view.setBlobs(std::move(drawnBlobs));
    }
    // The Player view (#356): each frame the camera is put at the player's
    // start eye with the engine's field of view, so what drags and the wheel
    // did to it last frame do not stick. The axis widget's orthographic views
    // leave it. Its H is the project's (loaded once per project).
    if (!st.projHLoaded || st.projHProject != doc.projectRoot()) {
        st.projHProject = doc.projectRoot();
        st.projHLoaded = true;
        st.projH = st.play.prefDir.empty() ? editor::kDefaultProjectionH
                                           : editor::loadProjectionH(st.play.prefDir / "player-view.cfg", st.projHProject);
    }
    if (st.playerView && view.ortho()) {
        st.playerView = false;
        st.playerViewBack.reset();
        view.setFovY(viewport::Ps1View::kFovY);
    }
    const splash::FlatObject* viewPlayer = st.playerView ? editor::scenePlayer(flats) : nullptr;
    // A cutscene open in the timeline with camera tracks (#375): the Player
    // view looks through its camera at the scrub head, as the game would.
    const editor::PlayerEye startEye = viewPlayer ? editor::playerEye(*viewPlayer) : editor::PlayerEye{{0, 0, 0}, {0, 0, 1}, 0};
    const std::optional<editor::PreviewEye> cutEye =
        st.playerView ? editor::previewEye(view.preview(), startEye.eye, startEye.forward, st.projH) : std::nullopt;
    const editor::PlayerFrame playerFrame =
        editor::playerFrame(cutEye ? cutEye->h : st.projH, r.GetWidth() / std::max(r.GetHeight(), 1.0f));
    if (cutEye)
        view.setPose({toGl(cutEye->eye), toGl(cutEye->eye + cutEye->forward * 5.0f), false, playerFrame.fovY});
    else if (viewPlayer)
        view.setPose({toGl(startEye.eye), toGl(startEye.eye + startEye.forward * 5.0f), false, playerFrame.fovY});
    // The PS1 look renders at the scene's line count: 480 for a 640x480 scene.
    const int lines = splash::vramForScene({}, doc.scene().settings.videoMode).resolutionY;
    unsigned tex = view.render((int)(r.GetWidth() * fb.x), (int)(r.GetHeight() * fb.y), lines);
    if (namedRectsOn()) {
        // Which textures the view cycles (their steps change too often to print).
        std::string cyc;
        for (const std::string& l : view.cyclingTextures()) cyc += (cyc.empty() ? "" : ", ") + l.substr(0, l.find(" step "));
        scriptLine("vpcycling", "viewport: cycling " + (cyc.empty() ? std::string("none") : cyc));
    }
    ui::addTextureImageRounded(dl, (ImTextureID)(intptr_t)tex, r.Min, r.Max, ImVec2(0, 1), ImVec2(1, 0), IM_COL32_WHITE, radius::window);
    if ((viewPlayer || cutEye) && (playerFrame.fracW < 0.999f || playerFrame.fracH < 0.999f)) {
        // Outside the engine's 4:3 frame the game shows nothing: shade it.
        const ImVec2 c = r.GetCenter(), half(r.GetWidth() * playerFrame.fracW * 0.5f, r.GetHeight() * playerFrame.fracH * 0.5f);
        const ImRect game(c - half, c + half);
        const ImU32 shade = rgb(0x0e1014, 200);
        if (game.Min.x > r.Min.x) dl->AddRectFilled(r.Min, ImVec2(game.Min.x, r.Max.y), shade);
        if (game.Max.x < r.Max.x) dl->AddRectFilled(ImVec2(game.Max.x, r.Min.y), r.Max, shade);
        if (game.Min.y > r.Min.y) dl->AddRectFilled(ImVec2(game.Min.x, r.Min.y), ImVec2(game.Max.x, game.Min.y), shade);
        if (game.Max.y < r.Max.y) dl->AddRectFilled(ImVec2(game.Min.x, game.Max.y), ImVec2(game.Max.x, r.Max.y), shade);
        dl->AddRect(game.Min, game.Max, rgb(0xffffff, 40));
        nameRect("vp.playerframe", game);
    }

    ImVec2 mn = r.Min, sz = r.GetSize();
    nameRect("vp.view", r);
    // Overlays follow the camera, so keep them inside the panel.
    ImGui::PushClipRect(r.Min, r.Max, true);
    const splash::Object* sel = doc.selected();

    // The mouse goes to the first item that claims it, so items are submitted
    // toolbars first, then the gizmo, then scene markers, then the viewport
    // itself; channels keep the drawing in the opposite order.
    enum { kScene, kGizmo, kChrome };
    dl->ChannelsSplit(3);

    // Floating toolbars.
    dl->ChannelsSetCurrent(kChrome);
    ImVec2 p = r.Min + ImVec2(space::md, space::md);
    float w = 0;
    ImRect tools(p, p + ImVec2(5 * 30 + 4, 32));
    dl->AddRectFilled(tools.Min, tools.Max, rgb(0x0e1014, 210), radius::button + 2);
    dl->AddRect(tools.Min, tools.Max, rgb(0xffffff, 14), radius::button + 2);
    const char* tIcons[5] = {icon::hand, icon::move, icon::rotate, icon::scale, icon::brush};
    const char* tTips[5] = {"Hand (Q)", "Move (W)", "Rotate (E)", "Scale (R)",
                            "Paint vertex colours on the selected meshes (B). Ctrl+click picks the colour under the cursor."};
    static const char* const kToolRects[5] = {"tool.hand", "tool.move", "tool.rotate", "tool.scale", "tool.paint"};
    for (int i = 0; i < 5; ++i) {
        ImGui::PushID(i);
        const ImRect tr(ImVec2(p.x + 2 + i * 30, p.y + 2), ImVec2(p.x + 2 + i * 30 + 30, p.y + 30));
        nameRect(kToolRects[i], tr);
        if (iconButton("tool", tr, tIcons[i], st.tool == i, tTips[i])) st.tool = i;
        ImGui::PopID();
    }
    ImRect snap(ImVec2(tools.Max.x + space::sm, p.y), ImVec2(tools.Max.x + space::sm + 34, p.y + 32));
    dl->AddRectFilled(snap.Min, snap.Max, rgb(0x0e1014, 210), radius::button + 2);
    dl->AddRect(snap.Min, snap.Max, rgb(0xffffff, 14), radius::button + 2);
    if (iconButton("snap", ImRect(snap.Min + ImVec2(2, 2), snap.Max - ImVec2(2, 2)), icon::magnet, st.snap,
                   st.snap ? "Snap to grid: 0.25 m" : "Snap to grid: off (hold Ctrl to snap to 0.25 m)"))
        st.snap = !st.snap;
    ImRect giz(ImVec2(snap.Max.x + space::sm, p.y), ImVec2(snap.Max.x + space::sm + 34, p.y + 32));
    dl->AddRectFilled(giz.Min, giz.Max, rgb(0x0e1014, 210), radius::button + 2);
    dl->AddRect(giz.Min, giz.Max, rgb(0xffffff, 14), radius::button + 2);
    nameRect("vp.gizmos", giz);
    if (iconButton("gizmos", ImRect(giz.Min + ImVec2(2, 2), giz.Max - ImVec2(2, 2)), icon::box, st.gizmos,
                   st.gizmos ? "Trigger boxes, interaction radii and nav regions: shown" : "Trigger boxes, interaction radii and nav regions: hidden"))
        st.gizmos = !st.gizmos;
    // How meshes are drawn (#386): only the side the console draws, and as edges.
    ImRect faces(ImVec2(giz.Max.x + space::sm, p.y), ImVec2(giz.Max.x + space::sm + 2 * 30 + 4, p.y + 32));
    dl->AddRectFilled(faces.Min, faces.Max, rgb(0x0e1014, 210), radius::button + 2);
    dl->AddRect(faces.Min, faces.Max, rgb(0xffffff, 14), radius::button + 2);
    const ImRect cullR(faces.Min + ImVec2(2, 2), ImVec2(faces.Min.x + 32, faces.Max.y - 2));
    const ImRect wireR(ImVec2(cullR.Max.x, cullR.Min.y), faces.Max - ImVec2(2, 2));
    nameRect("vp.cull", cullR);
    nameRect("vp.wire", wireR);
    if (iconButton("cull", cullR, icon::square, st.cullBack,
                   st.cullBack ? "Cull back faces: on. Meshes show only the side the console draws."
                               : "Cull back faces: off. Both sides of every triangle show, though the console draws one."))
        st.cullBack = !st.cullBack;
    if (iconButton("wire", wireR, icon::squareDashed, st.wireframe, st.wireframe ? "Wireframe: on" : "Wireframe: off"))
        st.wireframe = !st.wireframe;

    // Right side: view mode and camera.
    float segW = 0;
    {
        // Measure by drawing at a known position after computing width.
        float wa = measure(f.medium, type::label, "PS1").x + space::md * 2;
        float wb = measure(f.medium, type::label, "Clean").x + space::md * 2;
        segW = wa + wb + 4;
    }
    float camW = 128;
    ImVec2 rp(r.Max.x - space::md - segW - space::sm - camW, p.y + 2);
    const int camNow = st.playerView ? 2 : view.ortho() ? 1 : 0;
    const char* const camNames[3] = {"Perspective", "Orthographic", "Player"};
    nameRect("vp.camera", ImRect(rp, rp + ImVec2(camW, 28)));
    int cam = dropdownMenu("camera", ImRect(rp, rp + ImVec2(camW, 28)), icon::camera, camNames[camNow],
                           {"Perspective", "Orthographic", "Player"}, camNow);
    if (cam >= 0 && cam != camNow) {
        // Out of the Player view, the camera it replaced comes back.
        if (st.playerView) {
            st.playerView = false;
            if (st.playerViewBack) view.setPose(*st.playerViewBack);
            st.playerViewBack.reset();
            view.setFovY(viewport::Ps1View::kFovY);
        }
        if (cam == 2) {
            st.playerViewBack = view.pose();
            st.playerView = true;
            view.setOrtho(false);
        } else {
            view.setOrtho(cam == 1);
        }
    }
    if (st.playerView) {
        // The projection H the view uses (Camera.SetH), with the horizontal
        // field of view it gives on the 320-wide screen.
        const std::string hl = editor::projectionHLabel(st.projH);
        const float lw = measure(f.medium, type::label, "H 1024  \xc2\xb7  000.0\xc2\xb0").x;
        const float pw = 150 + space::md + lw + space::md * 2;
        // Bottom right, clear of the axis widget and the bottom-left chip.
        const ImRect pill(ImVec2(r.Max.x - space::md - pw, r.Max.y - space::md - 30), ImVec2(r.Max.x - space::md, r.Max.y - space::md));
        dl->AddRectFilled(pill.Min, pill.Max, rgb(0x0e1014, 210), radius::button + 2);
        dl->AddRect(pill.Min, pill.Max, rgb(0xffffff, 14), radius::button + 2);
        const ImRect track(ImVec2(pill.Min.x + space::md, pill.Min.y + 4), ImVec2(pill.Min.x + space::md + 150, pill.Max.y - 4));
        nameRect("vp.projh", track);
        Hit hh = interact("vp.projh", track);
        const float ty = track.GetCenter().y;
        const float t = editor::projectionHToSlider(st.projH);
        const float hx = track.Min.x + t * track.GetWidth();
        dl->AddRectFilled(ImVec2(track.Min.x, ty - 2), ImVec2(track.Max.x, ty + 2), color::field, 2);
        dl->AddRectFilled(ImVec2(track.Min.x, ty - 2), ImVec2(hx, ty + 2), color::accent, 2);
        dl->AddCircleFilled(ImVec2(hx, ty), hh.hover > 0 || hh.held ? 7.f : 6.f, color::text);
        if (hh.held) {
            const float u = (ImGui::GetIO().MousePos.x - track.Min.x) / std::max(track.GetWidth(), 1.0f);
            st.projH = editor::sliderToProjectionH(u);
        }
        if (hh.hovered && !hh.held)
            ImGui::SetTooltip("Projection H (Camera.SetH): the distance to the screen in pixels. "
                              "The engine starts at %d. Kept for this project in the editor, not in the scene.",
                              editor::kDefaultProjectionH);
        if (ImGui::IsItemDeactivated() && !st.play.prefDir.empty() && !doc.projectRoot().empty())
            editor::saveProjectionH(st.play.prefDir / "player-view.cfg", doc.projectRoot(), st.projH);
        text(dl, ImVec2(track.Max.x + space::md, centerY(f.medium, type::label, pill.Min.y, pill.Max.y)), f.medium, type::label,
             color::text, hl.c_str());
        nameRect("vp.projh.label", ImRect(ImVec2(track.Max.x + space::md, pill.Min.y), pill.Max));
        if (namedRectsOn()) {
            static std::string reported;
            const std::string now2 = "playerview: H " + std::to_string(st.projH) + " label \"" + hl + "\"" +
                                     (viewPlayer ? " player " + viewPlayer->object->name : std::string(" no player"));
            if (now2 != reported) {
                reported = now2;
                std::printf("%s\n", now2.c_str());
                std::fflush(stdout);
            }
        }
    }
    st.viewMode = segmented("viewmode", ImVec2(rp.x + camW + space::sm, p.y + 2), {"PS1", "Clean"}, st.viewMode, &w);
    axisWidget(dl, ImVec2(r.Max.x - 52, r.Min.y + 96), view);

    // Bottom-left chip describing what the edit view is showing.
    // The PS1 look's own line count (`lines` above): 640 x 480i for a 640x480 scene.
    const std::string ps1Info = std::string(lines > 256 ? "640 x 480i" : "320 x 240") + "  ·  15-bit dither  ·  affine";
    const char* info = st.viewMode == 0 ? ps1Info.c_str() : "Clean view";
    std::string playerInfo;
    if (st.playerView) {
        playerInfo = cutEye       ? "Player view  ·  the cutscene's camera  ·  " + editor::projectionHLabel(cutEye->h)
                     : viewPlayer ? "Player view  ·  " + viewPlayer->object->name + "  ·  " + editor::projectionHLabel(st.projH)
                                  : std::string("Player view  ·  no active PSXPlayer in the scene");
        info = playerInfo.c_str();
    }
    ImVec2 is = measure(f.regular, type::caption, info);
    ImRect chip(ImVec2(r.Min.x + space::md, r.Max.y - space::md - 24), ImVec2(r.Min.x + space::md + is.x + 20, r.Max.y - space::md));
    dl->AddRectFilled(chip.Min, chip.Max, rgb(0x0e1014, 190), radius::pill);
    textCentered(dl, chip, f.regular, type::caption, color::textDim, info);

    // A tool switch (W/E/R) mid-drag ends the drag; what it did so far stays as one undo step.
    if (st.gizmo.handle >= 0 && st.gizmo.tool != st.tool) {
        doc.endMerge();
        if (GImGui->ActiveId == ImGui::GetID("##gizmo")) ImGui::ClearActiveID();
        st.gizmo.handle = -1;
    }

    // The selected agent's waypoints drag on the horizontal plane at their
    // own height. Submitted before the tool gizmo, so a dot over the gizmo's
    // centre takes the mouse (its arrows and plane still move the object).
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
                    if (st.snap || io.KeyCtrl) nw.x = std::round(nw.x / 0.25f) * 0.25f, nw.z = std::round(nw.z / 0.25f) * 0.25f;
                    const int i = d.index;
                    if (!(nw == wps[size_t(i)]))
                        doc.edit(*doc.selection(), [i, nw](splash::Object& ob) {
                            if (ob.agent && size_t(i) < ob.agent->waypoints.size()) ob.agent->waypoints[size_t(i)] = nw;
                        }, "agent.waypoint");
                }
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            } else {
                doc.endMerge();
                ImGui::ClearActiveID();
                d.index = -1;
            }
        }
    }

    // The selected path's points drag the same way, on the horizontal plane
    // at their own world height; the scene keeps them in object space.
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
                    if (st.snap || io.KeyCtrl) nw.x = std::round(nw.x / 0.25f) * 0.25f, nw.z = std::round(nw.z / 0.25f) * 0.25f;
                    // World to the object's own space (as the waypoints of a prefab move).
                    const splash::Quat q = pfo->worldRotation;
                    const splash::Vec3 rl = splash::rotate({-q.x, -q.y, -q.z, q.w}, nw - pfo->worldPosition);
                    const splash::Vec3 sc = pfo->lossyScale;
                    auto dv = [](float a, float b) { return b != 0.f ? a / b : 0.f; };
                    const splash::Vec3 local{dv(rl.x, sc.x), dv(rl.y, sc.y), dv(rl.z, sc.z)};
                    const int i = d.index;
                    if (!(nw == wps[size_t(i)]))
                        doc.edit(*doc.selection(), [i, local](splash::Object& ob) {
                            if (ob.path && size_t(i) < ob.path->points.size()) ob.path->points[size_t(i)] = local;
                        }, "path.point");
                }
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            } else {
                doc.endMerge();
                ImGui::ClearActiveID();
                d.index = -1;
            }
        }
    }
    // Scripted tests: how many triangles the scene view draws a shine over.
    if (namedRectsOn()) {
        static size_t shineReported = 0;
        const size_t n = view.shineTriangles();
        if (n != shineReported && ImGui::GetFrameCount() > 1) {
            shineReported = n;
            std::printf("shine preview: %zu triangles\n", n);
            std::fflush(stdout);
        }
    }

    // Terrain brushes: a tool row under the transform tools while a terrain
    // is selected; with a tool on, the brush circle follows the mouse over
    // the terrain and a held button sculpts or paints (one undo step per stroke).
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
            if (iconButton("ttool", br, bIcons[i], st.terrainTool == i, bTips[i])) st.terrainTool = st.terrainTool == i ? -1 : i;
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
                        const splash::Vec3 wp = sfo->localToWorld.point({lx, splash::terrainHeightAt(*so->terrain, lx, lz) + 0.02f, lz});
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
                ring(brush.radius * (1 - std::clamp(brush.falloff, 0.f, 1.f)), (bc & 0x00ffffffu) | (110u << IM_COL32_A_SHIFT), 1.2f);
            }
        }
    } else if (st.terrainStroke.active) {
        editor::endTerrainStroke(st.terrainStroke, doc);
    }

    // Vertex paint (#199): with the Paint tool on, a settings bar under the
    // tools; the brush circle follows the mouse over the selected meshes, a
    // held left button paints every selected mesh it reaches (one undo step
    // per stroke) and Ctrl+click takes the colour under the cursor.
    if (st.tool == 4 && !previewing) {
        paintTool(st, dl, view, r, p + ImVec2(0, sel && sel->terrain ? 80 : 40), doc, kChrome, kScene);
    } else if (st.paintStroke.active) {
        editor::endPaintStroke(st.paintStroke, doc);
    }
    // Particle emitters, playing.
    dl->ChannelsSetCurrent(kScene);
    particleOverlay(dl, view, mn, sz, doc, shown);

    // The blob shadows the view drew, for scripted tests.
    if (st.gizmos) shadowReport(view, mn, sz, blobs);

    // Selection outline and the tool's gizmo follow the selected object.
    // The rest of a multi-selection is outlined too, a little fainter (#263).
    const std::vector<editor::ObjectPath> selPaths = doc.selectedPaths();
    const bool multi = selPaths.size() > 1;
    if (multi) {
        dl->ChannelsSetCurrent(kScene);
        for (const editor::ObjectPath& p : doc.moreSelected()) {
            const splash::Object* ob = doc.object(p);
            for (size_t si = 0; ob && si < flats.size(); ++si)
                if (flats[si].object == ob) {
                    viewport::Vec3 lo, hi;
                    selectedBoxGl(doc, si < shown.size() ? shown[si] : flats[si], &lo, &hi);
                    selectionOutline(dl, view, mn, sz, lo, hi, rgb(0xb3a8ff, 170), 1.2f);
                    break;
                }
        }
    }
    if (sel) {
        for (size_t si = 0; si < flats.size(); ++si)
            if (const splash::FlatObject& fo = flats[si]; fo.object == sel) {
                const splash::FlatObject& drawnFo = si < shown.size() ? shown[si] : fo;
                dl->ChannelsSetCurrent(kScene);
                viewport::Vec3 lo, hi;
                selectedBoxGl(doc, drawnFo, &lo, &hi);
                selectionOutline(dl, view, mn, sz, lo, hi);
                dl->ChannelsSetCurrent(kGizmo);
                // An object the preview moves (itself or through a parent)
                // shows no gizmo: a drag from the drawn pose would write the
                // previewed value into the document.
                const bool posed = previewing && !samePose(fo, drawnFo, doc.scene().settings.gteScaling);
                if (posed) {
                    const char* note = "Posed by the timeline: its keys move it";
                    ImVec2 ns = measure(f.regular, type::caption, note);
                    ImRect nc(ImVec2(r.Min.x + space::md, r.Max.y - space::md - 24 - space::sm - 24),
                              ImVec2(r.Min.x + space::md + ns.x + 20, r.Max.y - space::md - 24 - space::sm));
                    dl->AddRectFilled(nc.Min, nc.Max, rgb(0x0e1014, 190), radius::pill);
                    textCentered(dl, nc, f.regular, type::caption, color::textDim, note);
                }
                if (posed && st.gizmo.handle >= 0) {
                    doc.endMerge();
                    if (GImGui->ActiveId == ImGui::GetID("##gizmo")) ImGui::ClearActiveID();
                    st.gizmo.handle = -1;
                }
                // Content of a prefab instance does not move here: no handles.
                const bool sculpting = fo.object->terrain && st.terrainTool >= 0;
                if (multi) {
                    // Several objects (#263): one gizmo at the centre of their
                    // origins moves them all. An object under another selected
                    // one moves with it, and prefab content does not move; an
                    // object the preview poses takes the gizmo away.
                    GizmoItems items;
                    bool anyPosed = posed;
                    splash::Vec3 centre{};
                    for (const editor::ObjectPath& p : selPaths) {
                        bool under = false;
                        for (const editor::ObjectPath& q : selPaths)
                            if (q.size() < p.size() && std::equal(q.begin(), q.end(), p.begin())) under = true;
                        if (under || doc.inInstance(p)) continue;
                        const splash::Object* ob = doc.object(p);
                        const splash::Object* par = doc.parent(p);
                        State::GizmoDrag::Item it;
                        it.path = p;
                        bool found = false;
                        for (size_t k = 0; k < flats.size(); ++k) {
                            if (flats[k].object == ob) {
                                it.world = flats[k].localToWorld.position();
                                found = true;
                                if (previewing && k < shown.size() && !samePose(flats[k], shown[k], doc.scene().settings.gteScaling))
                                    anyPosed = true;
                            }
                            if (par && flats[k].object == par) it.parentToWorld = flats[k].localToWorld;
                        }
                        if (!found) continue;
                        it.local = ob->transform;
                        centre = centre + it.world;
                        items.push_back(std::move(it));
                    }
                    if (anyPosed && st.gizmo.handle >= 0) {
                        doc.endMerge();
                        if (GImGui->ActiveId == ImGui::GetID("##gizmo")) ImGui::ClearActiveID();
                        st.gizmo.handle = -1;
                    }
                    if (!items.empty() && !anyPosed && st.tool >= 1 && st.tool <= 3) {
                        centre = centre * (1.0f / static_cast<float>(items.size()));
                        // The primary's frame (its axes for the scale handles), moved to the centre.
                        splash::FlatObject at = fo;
                        at.worldPosition = centre;
                        at.localToWorld.m[0][3] = centre.x, at.localToWorld.m[1][3] = centre.y, at.localToWorld.m[2][3] = centre.z;
                        if (namedRectsOn()) {
                            ImVec2 cp;
                            if (view.project(toGl(centre), mn, sz, &cp)) nameRect("vp.selcentre", ImRect(cp - ImVec2(3, 3), cp + ImVec2(3, 3)));
                        }
                        if (st.tool == 1) moveGizmo(st, dl, view, r, doc, at, nullptr, &items);
                        if (st.tool == 2) rotateGizmo(st, dl, view, r, doc, at, nullptr, &items);
                        if (st.tool == 3) scaleGizmo(st, dl, view, r, doc, at, &items);
                    }
                } else if (!posed && !sculpting && st.tool >= 1 && st.tool <= 3 && !doc.inInstance(*doc.selection())) {
                    const splash::Object* par = doc.parent(*doc.selection());
                    const splash::Mat34* parentToWorld = nullptr;
                    for (const splash::FlatObject& pf : flats)
                        if (par && pf.object == par) parentToWorld = &pf.localToWorld;
                    if (st.tool == 1) moveGizmo(st, dl, view, r, doc, fo, parentToWorld);
                    if (st.tool == 2) rotateGizmo(st, dl, view, r, doc, fo, parentToWorld);
                    if (st.tool == 3) scaleGizmo(st, dl, view, r, doc, fo);
                }
                if (fo.object->agent && st.gizmos) agentMarkers(dl, view, mn, sz, *drawnFo.object->agent, st.agentWpHot);
                if (fo.object->path && st.gizmos) pathMarkers(dl, view, mn, sz, drawnFo, st.pathPtHot);
                break;
            }
    }

    // World streaming regions, outlined on the ground while the scene's own
    // settings are in the inspector (nothing selected).
    if (!sel && doc.scene().settings.streamWorld) {
        const std::optional<splash::ExportResult>& res = st.live.result();
        if (res && res->ok()) {
            const splash::ExportStats& s = res->stats;
            const float gte = doc.scene().settings.gteScaling > 0 ? doc.scene().settings.gteScaling : 100.f;
            dl->ChannelsSetCurrent(kScene);
            for (size_t i = 0; i < s.streamRegionBounds.size(); i++) {
                const auto& b = s.streamRegionBounds[i];
                const float y = i < s.streamRegionFloor.size() ? s.streamRegionFloor[i] : 0.f;
                const float x0 = b[0] * gte / 4096.f, z0 = b[1] * gte / 4096.f, x1 = b[2] * gte / 4096.f, z1 = b[3] * gte / 4096.f;
                const splash::Vec3 c[4] = {{x0, y, z0}, {x1, y, z0}, {x1, y, z1}, {x0, y, z1}};
                ImVec2 p[4];
                bool ok = true;
                for (int k = 0; k < 4 && ok; k++) ok = view.project(toGl(c[k]), mn, sz, &p[k]);
                if (!ok) continue;
                dl->AddQuadFilled(p[0], p[1], p[2], p[3], (color::accentHover & 0x00ffffffu) | (18u << IM_COL32_A_SHIFT));
                dl->AddQuad(p[0], p[1], p[2], p[3], (color::accentHover & 0x00ffffffu) | (150u << IM_COL32_A_SHIFT), 1.2f);
            }
        }
    }

    if (st.gizmos) {
        dl->ChannelsSetCurrent(kScene);
        sceneOverlays(dl, view, mn, sz, flats, shown, sel, st.live.result(), st);
    }
    // Scripted tests: the nav bake's counts and the selected region.
    {
        const std::optional<splash::ExportResult>& lr = st.live.result();
        const splash::ExportStats* ns = lr && lr->ok() ? &lr->stats : nullptr;
        if (ns && st.navRegion >= ns->navRegions) st.navRegion = -1;
        if (namedRectsOn() && ImGui::GetFrameCount() > 1 && ns) {
            static std::string reportedCounts, reportedRegion;
            auto report = [](std::string& last, const std::string& now2) {
                if (last == now2) return;
                last = now2;
                std::printf("%s\n", now2.c_str());
                std::fflush(stdout);
            };
            report(reportedCounts, "nav: regions " + std::to_string(ns->navRegions) + " portals " + std::to_string(ns->navPortals));
            std::string line = "nav: region none";
            if (st.navRegion >= 0 && size_t(st.navRegion) < ns->navInfo.size()) {
                const splash::ExportStats::NavRegionInfo& info = ns->navInfo[size_t(st.navRegion)];
                std::string js;
                for (const auto& pt : info.portals) js += (js.empty() ? "" : ",") + std::to_string(pt.neighbor);
                line = "nav: region " + std::to_string(st.navRegion) + " floor " + fmtFixed(info.floorY) + " room " +
                       navRoomName(*ns, info, true) + " portals " + (js.empty() ? "-" : js);
            }
            report(reportedRegion, line);
        }
    }

    // The BVH, on its own toggle (Scene inspector, BVH section).
    {
        const std::optional<splash::ExportResult>& lr = st.live.result();
        const splash::ExportStats* bs = lr && lr->ok() ? &lr->stats : nullptr;
        int drawn = -1, depth = 0;
        if (st.bvhShow && bs) {
            dl->ChannelsSetCurrent(kScene);
            depth = bvhShownDepth(st, *bs);
            drawn = bvhOverlay(dl, view, mn, sz, *bs, depth);
        }
        if (namedRectsOn() && ImGui::GetFrameCount() > 1) {
            // Scripted tests: the tree once it exports, and what the viewport draws.
            static std::string reportedTree, reportedShow;
            auto report = [](std::string& last, const std::string& now2) {
                if (last == now2) return;
                last = now2;
                if (now2.empty()) return;
                std::printf("%s\n", now2.c_str());
                std::fflush(stdout);
            };
            if (bs) {
                int leaves = 0;
                for (const auto& b : bs->bvhBoxes) leaves += b.leaf ? 1 : 0;
                report(reportedTree, "bvh: nodes " + std::to_string(bs->bvhBoxes.size()) + " leaves " + std::to_string(leaves) +
                                         " depth " + std::to_string(bs->bvhDepth));
                report(reportedShow, drawn >= 0 ? "bvh: showing depth " + std::to_string(depth) + " boxes " + std::to_string(drawn)
                                                : std::string("bvh: hidden"));
            }
        }
    }

    // Markers: a lightbulb for lights, a generic marker for objects with
    // neither mesh nor light (cameras, spawns, audio). Grouping nodes and
    // script-only objects get none. Clicking one selects its object.
    dl->ChannelsSetCurrent(kScene);
    std::vector<editor::ObjectPath> paths = doc.flatPaths();
    // Direction arrows (#355): directional and spot lights along their
    // forward, the player along its yaw. Bright on a selected object, dimmed
    // on the rest. Drawn under the markers; the player's own is left out of
    // the Player view, which looks along it.
    std::string arrowReport;
    // The player as a stick figure as tall as its player height, standing on
    // its marker and facing its yaw (#355); bright when selected as its arrow is.
    for (size_t i = 0; i < shown.size() && i < flats.size(); ++i) {
        if (!flats[i].object->player || (viewPlayer && flats[i].object == viewPlayer->object)) continue;
        const bool chosen = flats[i].object == sel || (multi && i < paths.size() && doc.isSelected(paths[i]));
        const ImU32 col = (kind::player & 0x00ffffffu) | (editor::markerArrowAlpha(chosen) << IM_COL32_A_SHIFT);
        const ImU32 edge = rgb(0x0e1014, int(editor::markerArrowAlpha(chosen) * 0.55f));
        const editor::StickFigure fig = editor::playerStickFigure(shown[i]);
        const float thick = chosen ? 2.5f : 1.75f;
        for (const auto& [a, b] : fig.lines) {
            ImVec2 sa, sb;
            if (!view.project(toGl(a), mn, sz, &sa) || !view.project(toGl(b), mn, sz, &sb)) continue;
            dl->AddLine(sa, sb, edge, thick + 2.0f);
            dl->AddLine(sa, sb, col, thick);
        }
        ImVec2 hc, ht;
        if (view.project(toGl(fig.head), mn, sz, &hc) && view.project(toGl(fig.head + splash::Vec3{0, fig.headRadius, 0}), mn, sz, &ht)) {
            const float hr = std::max(2.0f, std::fabs(hc.y - ht.y));
            dl->AddCircle(hc, hr, edge, 20, thick + 2.0f);
            dl->AddCircle(hc, hr, col, 20, thick);
            if (namedRectsOn()) nameRect("vp.figure." + flats[i].object->name, ImRect(hc - ImVec2(hr, hr), hc + ImVec2(hr, hr)));
        }
    }
    for (size_t i = 0; i < shown.size() && i < flats.size(); ++i) {
        const std::optional<splash::Vec3> dir = editor::markerArrow(shown[i]);
        if (!dir || (viewPlayer && flats[i].object == viewPlayer->object)) continue;
        const bool chosen = flats[i].object == sel || (multi && i < paths.size() && doc.isSelected(paths[i]));
        const unsigned a = editor::markerArrowAlpha(chosen);
        std::array<uint8_t, 3> tint{};
        if (flats[i].object->light) tint = editor::lightMarkerTint(flats[i].object->light->color);
        const ImU32 base = flats[i].object->light ? IM_COL32(tint[0], tint[1], tint[2], 255) : kind::player;
        const ImU32 col = (base & 0x00ffffffu) | (a << IM_COL32_A_SHIFT);
        const splash::Vec3 from = shown[i].localToWorld.position();
        const float len = flats[i].object->player ? std::max(1.5f, flats[i].object->player->playerRadius * 3.0f) : 2.0f;
        ImVec2 s0, s1;
        if (!view.project(toGl(from), mn, sz, &s0) || !view.project(toGl(from + *dir * len), mn, sz, &s1)) continue;
        ImVec2 d = s1 - s0;
        const float dl2 = std::sqrt(d.x * d.x + d.y * d.y);
        const float thick = chosen ? 3.0f : 2.0f;
        if (dl2 > 2.0f) {
            d = d / dl2;
            const ImVec2 n(-d.y, d.x);
            const float head = std::min(12.0f, dl2 * 0.5f);
            // A dark edge under it keeps a dimmed arrow readable on a bright floor.
            const ImU32 edge = rgb(0x0e1014, int(a * 0.55f));
            dl->AddLine(s0, s1 - d * head * 0.8f, edge, thick + 2.0f);
            dl->AddLine(s0, s1 - d * head * 0.8f, col, thick);
            dl->AddTriangleFilled(s1 + d * 1.5f, s1 - d * (head + 1.5f) + n * (head * 0.5f + 1.5f), s1 - d * (head + 1.5f) - n * (head * 0.5f + 1.5f), edge);
            dl->AddTriangleFilled(s1, s1 - d * head + n * head * 0.5f, s1 - d * head - n * head * 0.5f, col);
        } else {
            dl->AddCircleFilled(s1, thick * 2, col, 12);  // seen end-on
        }
        if (namedRectsOn()) arrowReport += " " + flats[i].object->name + (chosen ? "=bright" : "=dim");
    }
    if (namedRectsOn()) {
        static std::string reported;
        if (arrowReport != reported) {
            reported = arrowReport;
            if (!arrowReport.empty()) std::printf("arrows:%s\n", arrowReport.c_str());
            std::fflush(stdout);
        }
    }
    for (size_t i = 0; i < shown.size() && i < flats.size(); ++i) {
        const splash::FlatObject& fo = flats[i];
        viewport::Vec3 pos = toGl(shown[i].localToWorld.position());
        const char* ic = nullptr;
        ImU32 col = 0;
        if (fo.object->light) {
            // Tinted with the light's own colour (#355).
            const std::array<uint8_t, 3> t = editor::lightMarkerTint(fo.object->light->color);
            ic = icon::lightbulb, col = IM_COL32(t[0], t[1], t[2], 255);
        }
        else if (!fo.object->mesh && fo.object->children.empty() && !fo.object->script) ic = icon::square, col = kind::folder;
        if (!ic) continue;
        ImGui::PushID((int)i);
        const bool picked = multi && i < paths.size() && doc.isSelected(paths[i]);
        if (sceneIcon(dl, view, mn, sz, pos, ic, col, fo.object->name, picked) && i < paths.size()) {
            const ImGuiIO& io = ImGui::GetIO();
            if (io.KeyCtrl || io.KeyShift) doc.toggleSelected(pickTarget(doc, paths[i]));
            else doc.select(pickTarget(doc, paths[i]));
        }
        ImGui::PopID();
    }
    if (previewing) previewCamera(dl, view, mn, sz, view.preview());
    if (previewing) previewScreen(dl, mn, sz, view.preview());
    dl->ChannelsMerge();

    viewportInput(st, r, doc, view, flats);
    ImGui::PopClipRect();
}

}  // namespace mockup
