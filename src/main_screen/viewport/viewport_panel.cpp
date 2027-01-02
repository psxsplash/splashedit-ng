#include "main_screen/main_screen_internal.h"

namespace mainscreen {

namespace {

// The steps the gizmos snap to, under the arrow beside the magnet: saved with
// Play's tools, like the Game view's toggles. Fields named snap.move, snap.turn
// and snap.scale for scripted checks.
void snapStepsPopup(State& st, ImRect anchor) {
    const char* id = "##snapsteps";
    placePopupBelow(id, anchor);
    pushPopupStyle();
    if (ImGui::BeginPopup(id)) {
        struct Row {
            const char *id, *label, *tip, *unit;
            float editor::SnapSteps::*step;
            int decimals;
        };
        static const Row rows[3] = {
            {"snap.move", "Move", "Grid moved objects, waypoints and path points snap to, in metres.", "m",
             &editor::SnapSteps::move, 3},
            {"snap.turn", "Rotate", "Steps the Rotate tool turns by.", "deg", &editor::SnapSteps::turn, 2},
            {"snap.scale", "Scale", "Steps the Scale tool scales by.", "", &editor::SnapSteps::scale, 3},
        };
        editor::SnapSteps& steps = st.play.tools.snapSteps;
        const float labelW = 56, fieldW = 96, rowH = size::field + space::xs;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        bool done = false;
        for (int i = 0; i < 3; ++i) {
            const Row& row = rows[i];
            const ImVec2 min = at + ImVec2(0, float(i) * rowH);
            const ImRect field =
                property(row.id, ImRect(min, min + ImVec2(labelW + fieldW, size::field)), labelW, row.label, row.tip);
            nameRect(row.id, field);
            float v = steps.*row.step;
            const FieldEdit fe = numberField((std::string(row.id) + ".field").c_str(), field,
                                             fmtShort(v, row.decimals).c_str(), row.unit, 0, nullptr, &v);
            if (fe.changed) {
                steps.*row.step = v;
                steps = editor::clampSnapSteps(steps);
            }
            done |= fe.done;
        }
        ImGui::SetCursorScreenPos(at);
        ImGui::Dummy(ImVec2(labelW + fieldW, 3 * rowH - space::xs));
        if (done && !st.play.settingsFile.empty()) editor::savePlayTools(st.play.settingsFile, st.play.tools);
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
}

}  // namespace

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
    view.fullDetail = st.tool == 4;  // Paint works on the object's own mesh
    scriptLine("view.faces", std::string("scene view: cull back faces ") + (st.cullBack ? "on" : "off") +
                                 ", wireframe " + (st.wireframe ? "on" : "off"));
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
    // Shadows on the floor, drawn by the view in this frame's render,
    // depth tested so the objects in front of them stay as they are.
    SceneShadows shadows;
    if (st.gizmos) shadows = sceneShadows(doc, shown, st.live.result());
    {
        static_assert(splash::shadow::kRimVerts == 8, "Ps1View::Blob has eight rim points");
        std::vector<viewport::Ps1View::Blob> drawnBlobs;
        for (const SceneBlob& sb : shadows.blobs) {
            if (!sb.blob.visible) continue;
            viewport::Ps1View::Blob vb;
            vb.centre = toGl(sb.blob.centre);
            for (int k = 0; k < splash::shadow::kRimVerts; k++) vb.rim[k] = toGl(sb.blob.rim[size_t(k)]);
            vb.darkness = sb.blob.darkness;
            drawnBlobs.push_back(vb);
        }
        view.setBlobs(std::move(drawnBlobs));
        std::vector<viewport::Ps1View::Silhouette> drawnSilhouettes;
        const editor::PickMesh& tris = view.drawnTriangles();
        for (const SceneSilhouette& ss : shadows.silhouettes) {
            if (!ss.shadow.visible) continue;
            viewport::Ps1View::Silhouette vs;
            vs.darkness = ss.shadow.darkness;
            for (size_t i = 0; i < tris.ranges.size(); i++) {
                const editor::TriangleRange& r = tris.ranges[i];
                if (r.object != int(ss.index)) continue;
                for (size_t k = r.first * 3; k < (r.first + r.count) * 3; k++)
                    vs.corners.push_back({toGl(ss.shadow.flatten(tris.positions[k])), view.drawnUvs()[k]});
                vs.parts.push_back({view.drawnShadowTextures()[i], r.count * 3});
            }
            drawnSilhouettes.push_back(std::move(vs));
        }
        view.setSilhouettes(std::move(drawnSilhouettes));
    }
    // The Player view (#356): each frame the camera is put at the player's
    // start eye with the engine's field of view, so what drags and the wheel
    // did to it last frame do not stick. The axis widget's orthographic views
    // leave it. Its H is the project's (loaded once per project).
    if (!st.projHLoaded || st.projHProject != doc.projectRoot()) {
        st.projHProject = doc.projectRoot();
        st.projHLoaded = true;
        st.pictureZoom = {};
        st.projH =
            st.play.prefDir.empty() ? 0 : editor::loadProjectionH(st.play.prefDir / "player-view.cfg", st.projHProject);
    }
    const auto keepH = [&] {
        if (!st.play.prefDir.empty() && !doc.projectRoot().empty())
            editor::saveProjectionH(st.play.prefDir / "player-view.cfg", doc.projectRoot(), st.projH);
    };
    const int sceneH = std::clamp(doc.scene().settings.projectionH, 1, splash::kSceneMaxH);
    if (st.projHSceneLoad == doc.loadId() && st.projHScene != sceneH && st.projH) {
        st.projH = 0;
        keepH();
    }
    st.projHSceneLoad = doc.loadId();
    st.projHScene = sceneH;
    int playerH = st.projH ? st.projH : sceneH;
    if (st.playerView && view.ortho()) {
        st.playerView = false;
        st.playerViewBack.reset();
        view.setFovY(viewport::Ps1View::kFovY);
    }
    if (st.lookFrom) {
        // "Show where" of a draw order problem: that camera, with the game's lens.
        st.playerView = false;
        st.playerViewBack.reset();
        const splash::Vec3 eye = st.lookFrom->eye;
        const float yaw = st.lookFrom->yaw, pitch = st.lookFrom->pitch;
        const splash::Vec3 ahead{std::sin(yaw) * std::cos(pitch), -std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
        view.setPose({toGl(eye), toGl(eye + ahead * 5.0f), false,
                      editor::playerFrame(sceneH, r.GetWidth() / std::max(r.GetHeight(), 1.0f)).fovY});
        st.lookFrom.reset();
        char line[96];
        std::snprintf(line, sizeof line, "viewport: look from %.2f %.2f %.2f", double(eye.x), double(eye.y),
                      double(eye.z));
        scriptLine(nullptr, line);
    }
    const splash::FlatObject* viewPlayer = st.playerView ? editor::scenePlayer(flats) : nullptr;
    // A cutscene open in the timeline with camera tracks (#375): the Player
    // view looks through its camera at the scrub head, as the game would.
    const editor::PlayerEye startEye =
        viewPlayer ? editor::playerEye(*viewPlayer) : editor::PlayerEye{{0, 0, 0}, {0, 0, 1}, 0};
    const std::optional<editor::PreviewEye> cutEye =
        st.playerView ? editor::previewEye(view.preview(), startEye.eye, startEye.forward, playerH) : std::nullopt;
    const editor::PlayerFrame playerFrame =
        editor::playerFrame(cutEye ? cutEye->h : playerH, r.GetWidth() / std::max(r.GetHeight(), 1.0f));
    if (cutEye)
        view.setPose({toGl(cutEye->eye), toGl(cutEye->eye + cutEye->forward * 5.0f), false, playerFrame.fovY});
    else if (viewPlayer)
        view.setPose({toGl(startEye.eye), toGl(startEye.eye + startEye.forward * 5.0f), false, playerFrame.fovY});
    // With the camera posed for the Player view, or the UI alone, the wheel
    // enlarges the finished picture: a dolly would be lost or not seen.
    st.pictureZoomable = viewPlayer || cutEye || st.play.tools.uiOverlay == 2;
    if (!st.pictureZoomable) st.pictureZoom = {};
    view.setPictureZoom(st.pictureZoom);
    ImVec2 picMin, picSize;
    view.picture(r.Min, r.GetSize(), &picMin, &picSize);
    const ImRect pic(picMin, picMin + picSize);
    // The PS1 look renders at the scene's line count: 480 for a 640x480 scene.
    const int lines = splash::vramForScene({}, doc.scene().settings.videoMode).resolutionY;
    unsigned tex = view.render((int)(r.GetWidth() * fb.x), (int)(r.GetHeight() * fb.y), lines);
    if (namedRectsOn()) {
        // Which textures the view cycles (their steps change too often to print).
        std::string cyc;
        for (const std::string& l : view.cyclingTextures())
            cyc += (cyc.empty() ? "" : ", ") + l.substr(0, l.find(" step "));
        scriptLine("vpcycling", "viewport: cycling " + (cyc.empty() ? std::string("none") : cyc));
    }
    // The part of the picture the panel shows; the texture's v runs upwards.
    const ImVec2 uv0 = (r.Min - pic.Min) / pic.GetSize(), uv1 = (r.Max - pic.Min) / pic.GetSize();
    ui::addTextureImageRounded(dl, (ImTextureID)(intptr_t)tex, r.Min, r.Max, ImVec2(uv0.x, 1 - uv0.y),
                               ImVec2(uv1.x, 1 - uv1.y), IM_COL32_WHITE, radius::window);
    // The frame, the canvases and the overlays follow the camera and the zoom,
    // so keep them inside the panel.
    ImGui::PushClipRect(r.Min, r.Max, true);
    if ((viewPlayer || cutEye) && (playerFrame.fracW < 0.999f || playerFrame.fracH < 0.999f)) {
        // Outside the engine's 4:3 frame the game shows nothing: shade it.
        const ImVec2 c = pic.GetCenter(),
                     half(pic.GetWidth() * playerFrame.fracW * 0.5f, pic.GetHeight() * playerFrame.fracH * 0.5f);
        const ImRect game(c - half, c + half);
        const ImU32 shade = rgb(0x0e1014, 200);
        if (game.Min.x > r.Min.x) dl->AddRectFilled(r.Min, ImVec2(game.Min.x, r.Max.y), shade);
        if (game.Max.x < r.Max.x) dl->AddRectFilled(ImVec2(game.Max.x, r.Min.y), r.Max, shade);
        if (game.Min.y > r.Min.y) dl->AddRectFilled(ImVec2(game.Min.x, r.Min.y), ImVec2(game.Max.x, game.Min.y), shade);
        if (game.Max.y < r.Max.y) dl->AddRectFilled(ImVec2(game.Min.x, game.Max.y), ImVec2(game.Max.x, r.Max.y), shade);
        dl->AddRect(game.Min, game.Max, rgb(0xffffff, 40));
        nameRect("vp.playerframe", game);
    }
    // The canvases, in the game's 4:3 frame whatever the camera (#555).
    const int uiShow = st.play.tools.uiOverlay;
    if (uiShow) {
        const editor::PlayerFrame fit =
            editor::playerFrame(editor::kDefaultProjectionH, r.GetWidth() / std::max(r.GetHeight(), 1.0f));
        const ImVec2 c = pic.GetCenter(), half(pic.GetWidth() * fit.fracW * 0.5f, pic.GetHeight() * fit.fracH * 0.5f);
        const ImRect frame(c - half, c + half);
        const bool alone = uiShow == 2;
        if (alone) dl->AddRectFilled(r.Min, r.Max, color::base, radius::window);
        if (alone) st.uiOverlay.backdrop(dl, doc, frame);
        st.uiOverlay.draw(dl, doc, frame);
        nameRect("vp.uiframe", frame);
    }

    ImVec2 mn = r.Min, sz = r.GetSize();
    nameRect("vp.view", r);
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
    const char* tTips[5] = {
        "Hand (Q)", "Move (W)", "Rotate (E)", "Scale (R)",
        "Paint vertex colours on the selected meshes (B). Ctrl+click picks the colour under the cursor."};
    static const char* const kToolRects[5] = {"tool.hand", "tool.move", "tool.rotate", "tool.scale", "tool.paint"};
    for (int i = 0; i < 5; ++i) {
        ImGui::PushID(i);
        const ImRect tr(ImVec2(p.x + 2 + i * 30, p.y + 2), ImVec2(p.x + 2 + i * 30 + 30, p.y + 30));
        nameRect(kToolRects[i], tr);
        if (iconButton("tool", tr, tIcons[i], st.tool == i, tTips[i])) st.tool = i;
        ImGui::PopID();
    }
    // The magnet switches snapping; the arrow beside it opens the steps.
    ImRect snap(ImVec2(tools.Max.x + space::sm, p.y), ImVec2(tools.Max.x + space::sm + 34 + 16, p.y + 32));
    dl->AddRectFilled(snap.Min, snap.Max, rgb(0x0e1014, 210), radius::button + 2);
    dl->AddRect(snap.Min, snap.Max, rgb(0xffffff, 14), radius::button + 2);
    const ImRect magnetR(snap.Min + ImVec2(2, 2), ImVec2(snap.Min.x + 32, snap.Max.y - 2));
    const ImRect stepsR(ImVec2(magnetR.Max.x, magnetR.Min.y), snap.Max - ImVec2(2, 2));
    const editor::SnapSteps& steps = st.play.tools.snapSteps;
    const std::string stepsNow =
        fmtShort(steps.move) + " m, " + fmtShort(steps.turn, 1) + " degrees, scale " + fmtShort(steps.scale);
    nameRect("vp.snap", magnetR);
    nameRect("vp.snapsteps", stepsR);
    if (iconButton("snap", magnetR, icon::magnet, st.snap,
                   ((st.snap ? "Snap: on. " : "Snap: off, hold Ctrl to snap. ") + stepsNow).c_str()))
        st.snap = !st.snap;
    if (iconButton("snapsteps", stepsR, icon::chevronDown, false, "How far moving, rotating and scaling snap"))
        ImGui::OpenPopup("##snapsteps");
    snapStepsPopup(st, snap);
    ImRect giz(ImVec2(snap.Max.x + space::sm, p.y), ImVec2(snap.Max.x + space::sm + 2 * 30 + 4, p.y + 32));
    dl->AddRectFilled(giz.Min, giz.Max, rgb(0x0e1014, 210), radius::button + 2);
    dl->AddRect(giz.Min, giz.Max, rgb(0xffffff, 14), radius::button + 2);
    const ImRect boxesR(giz.Min + ImVec2(2, 2), ImVec2(giz.Min.x + 32, giz.Max.y - 2));
    const ImRect particlesR(ImVec2(boxesR.Max.x, boxesR.Min.y), giz.Max - ImVec2(2, 2));
    nameRect("vp.gizmos", boxesR);
    nameRect("vp.particles", particlesR);
    if (iconButton("gizmos", boxesR, icon::box, st.gizmos,
                   st.gizmos ? "Trigger boxes, interaction radii and nav regions: shown"
                             : "Trigger boxes, interaction radii and nav regions: hidden"))
        st.gizmos = !st.gizmos;
    if (iconButton("particles", particlesR, icon::zap, st.particles,
                   st.particles ? "Particle emitters: playing"
                                : "Particle emitters: hidden, but for one played from its Preview in the inspector"))
        st.particles = !st.particles;
    // How meshes are drawn (#386): only the side the console draws, and as edges.
    ImRect faces(ImVec2(giz.Max.x + space::sm, p.y), ImVec2(giz.Max.x + space::sm + 2 * 30 + 4, p.y + 32));
    dl->AddRectFilled(faces.Min, faces.Max, rgb(0x0e1014, 210), radius::button + 2);
    dl->AddRect(faces.Min, faces.Max, rgb(0xffffff, 14), radius::button + 2);
    const ImRect cullR(faces.Min + ImVec2(2, 2), ImVec2(faces.Min.x + 32, faces.Max.y - 2));
    const ImRect wireR(ImVec2(cullR.Max.x, cullR.Min.y), faces.Max - ImVec2(2, 2));
    nameRect("vp.cull", cullR);
    nameRect("vp.wire", wireR);
    if (iconButton("cull", cullR, icon::square, st.cullBack,
                   st.cullBack
                       ? "Cull back faces: on. Meshes show only the side the console draws."
                       : "Cull back faces: off. Both sides of every triangle show, though the console draws one."))
        st.cullBack = !st.cullBack;
    if (iconButton("wire", wireR, icon::squareDashed, st.wireframe, st.wireframe ? "Wireframe: on" : "Wireframe: off"))
        st.wireframe = !st.wireframe;
    // The canvases over the view (#555): each click the next of the three.
    ImRect uiBox(ImVec2(faces.Max.x + space::sm, p.y), ImVec2(faces.Max.x + space::sm + 34, p.y + 32));
    dl->AddRectFilled(uiBox.Min, uiBox.Max, rgb(0x0e1014, 210), radius::button + 2);
    dl->AddRect(uiBox.Min, uiBox.Max, rgb(0xffffff, 14), radius::button + 2);
    const ImRect uiR(uiBox.Min + ImVec2(2, 2), uiBox.Max - ImVec2(2, 2));
    nameRect("vp.ui", uiR);
    const char* const uiIcons[3] = {icon::eyeOff, icon::layers, icon::layoutTemplate};
    const char* const uiTips[3] = {"UI: hidden. Click to show it over the scene.",
                                   "UI: over the scene. Click to show the UI only.",
                                   "UI only. Click to hide the UI and show the scene."};
    if (iconButton("viewui", uiR, uiIcons[uiShow], uiShow != 0, uiTips[uiShow])) {
        st.play.tools.uiOverlay = (uiShow + 1) % 3;
        if (!st.play.settingsFile.empty()) editor::savePlayTools(st.play.settingsFile, st.play.tools);
    }
    // With the UI alone the scene is not seen: nothing of its own is drawn or picked.
    const bool uiAlone = uiShow == 2;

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
    if (st.playerView && !uiAlone) {
        // The projection H the view uses (Camera.SetH), with the horizontal
        // field of view it gives on the 320-wide screen.
        const std::string hl = editor::projectionHLabel(playerH);
        const float lw = measure(f.medium, type::label, "H 1024  \xc2\xb7  000.0\xc2\xb0").x;
        constexpr float resetW = 24;
        const float pw = 150 + space::md + lw + space::md * 2 + resetW;
        // Bottom right, clear of the axis widget and the bottom-left chip.
        const ImRect pill(ImVec2(r.Max.x - space::md - pw, r.Max.y - space::md - 30),
                          ImVec2(r.Max.x - space::md, r.Max.y - space::md));
        dl->AddRectFilled(pill.Min, pill.Max, rgb(0x0e1014, 210), radius::button + 2);
        dl->AddRect(pill.Min, pill.Max, rgb(0xffffff, 14), radius::button + 2);
        const ImRect track(ImVec2(pill.Min.x + space::md, pill.Min.y + 4),
                           ImVec2(pill.Min.x + space::md + 150, pill.Max.y - 4));
        nameRect("vp.projh", track);
        Hit hh = interact("vp.projh", track);
        const float ty = track.GetCenter().y;
        const float t = editor::projectionHToSlider(playerH);
        const float hx = track.Min.x + t * track.GetWidth();
        dl->AddRectFilled(ImVec2(track.Min.x, ty - 2), ImVec2(track.Max.x, ty + 2), color::field, 2);
        dl->AddRectFilled(ImVec2(track.Min.x, ty - 2), ImVec2(hx, ty + 2), color::accent, 2);
        dl->AddCircleFilled(ImVec2(hx, ty), hh.hover > 0 || hh.held ? 7.f : 6.f, color::text);
        if (hh.held) {
            const float u = (ImGui::GetIO().MousePos.x - track.Min.x) / std::max(track.GetWidth(), 1.0f);
            playerH = editor::sliderToProjectionH(u);
            st.projH = playerH == sceneH ? 0 : playerH;
        }
        if (hh.hovered && !hh.held)
            ImGui::SetTooltip(
                "Projection H (Camera.SetH): the distance to the screen in pixels. "
                "The scene starts at %d (Field of view, in its settings). What is tried here is kept for "
                "this project in the editor, not in the scene.",
                sceneH);
        if (ImGui::IsItemDeactivated()) keepH();
        const ImRect reset(ImVec2(pill.Max.x - space::sm - resetW, pill.Min.y + 3),
                           ImVec2(pill.Max.x - space::sm, pill.Max.y - 3));
        nameRect("vp.projh.reset", reset);
        char resetTip[64];
        std::snprintf(resetTip, sizeof resetTip, "Back to the scene's H, %d", sceneH);
        if (iconButton("projhreset", reset, icon::restart, false, resetTip)) {
            st.projH = 0;
            playerH = sceneH;
            keepH();
        }
        text(dl, ImVec2(track.Max.x + space::md, centerY(f.medium, type::label, pill.Min.y, pill.Max.y)), f.medium,
             type::label, color::text, hl.c_str());
        nameRect("vp.projh.label", ImRect(ImVec2(track.Max.x + space::md, pill.Min.y), pill.Max));
        if (namedRectsOn()) {
            static std::string reported;
            const std::string now2 = "playerview: H " + std::to_string(playerH) + " label \"" + hl + "\"" +
                                     (viewPlayer ? " player " + viewPlayer->object->name : std::string(" no player"));
            if (now2 != reported) {
                reported = now2;
                std::printf("%s\n", now2.c_str());
                std::fflush(stdout);
            }
        }
    }
    st.viewMode = segmented("viewmode", ImVec2(rp.x + camW + space::sm, p.y + 2), {"PS1", "Clean"}, st.viewMode, &w);
    if (!uiAlone) axisWidget(dl, ImVec2(r.Max.x - 52, r.Min.y + 96), view);

    // Bottom-left chip describing what the edit view is showing.
    // The PS1 look's own line count (`lines` above): 640 x 480i for a 640x480 scene.
    const std::string ps1Info = std::string(lines > 256 ? "640 x 480i" : "320 x 240") + "  ·  15-bit dither  ·  affine";
    const char* info = st.viewMode == 0 ? ps1Info.c_str() : "Clean view";
    std::string playerInfo;
    if (st.playerView) {
        playerInfo = cutEye ? "Player view  ·  the cutscene's camera  ·  " + editor::projectionHLabel(cutEye->h)
                     : viewPlayer
                         ? "Player view  ·  " + viewPlayer->object->name + "  ·  " + editor::projectionHLabel(playerH)
                         : std::string("Player view  ·  no active PSXPlayer in the scene");
        info = playerInfo.c_str();
    }
    if (uiAlone) info = "UI only";
    ImVec2 is = measure(f.regular, type::caption, info);
    ImRect chip(ImVec2(r.Min.x + space::md, r.Max.y - space::md - 24),
                ImVec2(r.Min.x + space::md + is.x + 20, r.Max.y - space::md));
    dl->AddRectFilled(chip.Min, chip.Max, rgb(0x0e1014, 190), radius::pill);
    textCentered(dl, chip, f.regular, type::caption, color::textDim, info);

    // The way back from the wheel's zoom, above the H slider's place.
    if (st.pictureZoom.zoomed()) {
        char pct[16];
        std::snprintf(pct, sizeof pct, "%d%%", int(std::lround(st.pictureZoom.zoom * 100)));
        const float zw = measure(f.medium, type::label, pct).x + space::md * 2 + 24;
        const float bottom = r.Max.y - space::md - (st.playerView && !uiAlone ? 30 + space::sm : 0);
        const ImRect back(ImVec2(r.Max.x - space::md - zw, bottom - 30), ImVec2(r.Max.x - space::md, bottom));
        dl->AddRectFilled(back.Min, back.Max, rgb(0x0e1014, 210), radius::button + 2);
        dl->AddRect(back.Min, back.Max, rgb(0xffffff, 14), radius::button + 2);
        nameRect("vp.zoom", back);
        const Hit hz = interact("vp.zoom", back);
        if (hz.clicked) st.pictureZoom = {};
        if (hz.hovered)
            ImGui::SetTooltip("The picture is enlarged: the wheel zooms, a pan drag moves it. Click for 100%%.");
        text(dl, ImVec2(back.Min.x + space::md, centerY(f.medium, type::label, back.Min.y, back.Max.y)), f.medium,
             type::label, hz.hovered ? color::text : color::textDim, pct);
        textCentered(
            dl, ImRect(ImVec2(back.Max.x - space::sm - 24, back.Min.y), ImVec2(back.Max.x - space::sm, back.Max.y)),
            f.medium, type::label, hz.hovered ? color::text : color::textDim, icon::restart);
    }
    if (namedRectsOn()) {
        char z[64];
        std::snprintf(z, sizeof z, "picture: zoom %d%% at %.3f %.3f", int(std::lround(st.pictureZoom.zoom * 100)),
                      double(st.pictureZoom.x), double(st.pictureZoom.y));
        scriptLine("view.zoom", z);
    }

    if (uiAlone) {
        pictureInput(st, r);
        // What a drag or a stroke did so far stays, as one undo step.
        if (st.gizmo.handle >= 0) {
            doc.endMerge();
            st.gizmo.handle = -1;
        }
        if (st.paintStroke.active) editor::endPaintStroke(st.paintStroke, doc);
        dl->ChannelsMerge();
        ImGui::PopClipRect();
        return;
    }

    // A tool switch (W/E/R) mid-drag ends the drag; what it did so far stays as one undo step.
    if (st.gizmo.handle >= 0 && st.gizmo.tool != st.tool) {
        doc.endMerge();
        if (GImGui->ActiveId == ImGui::GetID("##gizmo")) ImGui::ClearActiveID();
        st.gizmo.handle = -1;
    }

    // The selected agent's waypoints drag on the horizontal plane at their
    // own height. Submitted before the tool gizmo, so a dot over the gizmo's
    // centre takes the mouse (its arrows and plane still move the object).
    agentWaypointDrag(st, doc, view, r, mn, sz, sel, previewing);

    // The selected path's points drag the same way, on the horizontal plane
    // at their own world height; the scene keeps them in object space.
    pathPointDrag(st, doc, view, r, mn, sz, sel, previewing);
    if (namedRectsOn()) {
        std::string levels;
        for (const auto& [object, level] : view.lodLevels())
            if (object < shown.size()) levels += " " + shown[object].object->name + " " + std::to_string(level);
        scriptLine("view.lods", levels.empty() ? std::string() : "scene view: levels of detail" + levels);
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
    terrainBrushes(st, dl, doc, view, r, mn, sz, p, sel, previewing, flats, kScene, kChrome);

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
    particleOverlay(st, dl, view, mn, sz, doc, shown);

    // The blob shadows the view drew, for scripted tests.
    if (st.gizmos) shadowReport(view, mn, sz, shadows);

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
                    selectedBoxGl(doc,
                                  splash::facedObject(si < shown.size() ? shown[si] : flats[si], view.cameraRotation()),
                                  &lo, &hi);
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
                selectedBoxGl(doc, splash::facedObject(drawnFo, view.cameraRotation()), &lo, &hi);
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
                State::ImportPanel& ip = st.importPanel;
                if (!multi && !posed && !sculpting && ip.pivotHandles && ip.pivotFor == doc.selection() &&
                    ip.pivotShown >= ImGui::GetFrameCount() - 1) {
                    // Custom pivot's In scene button (#526): the handles stand at the
                    // point the mesh's origin would go to, in place of the tool's.
                    splash::FlatObject at = fo;
                    const splash::Vec3 was{ip.pivotAt[0], ip.pivotAt[1], ip.pivotAt[2]}, w = fo.localToWorld.point(was);
                    at.worldPosition = w;
                    at.localToWorld.m[0][3] = w.x, at.localToWorld.m[1][3] = w.y, at.localToWorld.m[2][3] = w.z;
                    const std::function<void(splash::Vec3)> place = [&](splash::Vec3 to) {
                        const splash::Vec3 p = was + worldToParentDelta(&fo.localToWorld, to - w);
                        ip.pivotAt[0] = p.x, ip.pivotAt[1] = p.y, ip.pivotAt[2] = p.z;
                    };
                    moveGizmo(st, dl, view, r, doc, at, nullptr, nullptr, &place);
                } else if (multi) {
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
                                if (previewing && k < shown.size() &&
                                    !samePose(flats[k], shown[k], doc.scene().settings.gteScaling))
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
                        at.localToWorld.m[0][3] = centre.x, at.localToWorld.m[1][3] = centre.y,
                        at.localToWorld.m[2][3] = centre.z;
                        if (namedRectsOn()) {
                            ImVec2 cp;
                            if (view.project(toGl(centre), mn, sz, &cp))
                                nameRect("vp.selcentre", ImRect(cp - ImVec2(3, 3), cp + ImVec2(3, 3)));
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
                if (fo.object->agent && st.gizmos)
                    agentMarkers(dl, view, mn, sz, *drawnFo.object->agent, st.agentWpHot);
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
                const float x0 = b[0] * gte / 4096.f, z0 = b[1] * gte / 4096.f, x1 = b[2] * gte / 4096.f,
                            z1 = b[3] * gte / 4096.f;
                const splash::Vec3 c[4] = {{x0, y, z0}, {x1, y, z0}, {x1, y, z1}, {x0, y, z1}};
                ImVec2 p[4];
                bool ok = true;
                for (int k = 0; k < 4 && ok; k++) ok = view.project(toGl(c[k]), mn, sz, &p[k]);
                if (!ok) continue;
                dl->AddQuadFilled(p[0], p[1], p[2], p[3],
                                  (color::accentHover & 0x00ffffffu) | (18u << IM_COL32_A_SHIFT));
                dl->AddQuad(p[0], p[1], p[2], p[3], (color::accentHover & 0x00ffffffu) | (150u << IM_COL32_A_SHIFT),
                            1.2f);
            }
        }
    }

    if (st.gizmos) {
        dl->ChannelsSetCurrent(kScene);
        sceneOverlays(doc, dl, view, mn, sz, flats, shown, sel, st.live.result(), st);
    }
    // Build > Performance Map's readings, with their legend.
    dl->ChannelsSetCurrent(kScene);
    perfMapOverlay(dl, view, mn, sz, st, doc);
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
            report(reportedCounts,
                   "nav: regions " + std::to_string(ns->navRegions) + " portals " + std::to_string(ns->navPortals));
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
                report(reportedTree, "bvh: nodes " + std::to_string(bs->bvhBoxes.size()) + " leaves " +
                                         std::to_string(leaves) + " depth " + std::to_string(bs->bvhDepth));
                report(reportedShow,
                       drawn >= 0 ? "bvh: showing depth " + std::to_string(depth) + " boxes " + std::to_string(drawn)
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
        if (view.project(toGl(fig.head), mn, sz, &hc) &&
            view.project(toGl(fig.head + splash::Vec3{0, fig.headRadius, 0}), mn, sz, &ht)) {
            const float hr = std::max(2.0f, std::fabs(hc.y - ht.y));
            dl->AddCircle(hc, hr, edge, 20, thick + 2.0f);
            dl->AddCircle(hc, hr, col, 20, thick);
            if (namedRectsOn())
                nameRect("vp.figure." + flats[i].object->name, ImRect(hc - ImVec2(hr, hr), hc + ImVec2(hr, hr)));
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
            dl->AddTriangleFilled(s1 + d * 1.5f, s1 - d * (head + 1.5f) + n * (head * 0.5f + 1.5f),
                                  s1 - d * (head + 1.5f) - n * (head * 0.5f + 1.5f), edge);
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
        } else if (!fo.object->mesh && fo.object->children.empty() && !fo.object->script)
            ic = icon::square, col = kind::folder;
        if (!ic) continue;
        ImGui::PushID((int)i);
        const bool picked = multi && i < paths.size() && doc.isSelected(paths[i]);
        if (sceneIcon(dl, view, mn, sz, pos, ic, col, fo.object->name, picked) && i < paths.size()) {
            const ImGuiIO& io = ImGui::GetIO();
            if (io.KeyCtrl || io.KeyShift)
                doc.toggleSelected(pickTarget(doc, paths[i]));
            else
                doc.select(pickTarget(doc, paths[i]));
        }
        ImGui::PopID();
    }
    if (previewing) previewCamera(dl, view, mn, sz, view.preview());
    if (previewing) previewScreen(dl, pic.Min, pic.GetSize(), view.preview());
    dl->ChannelsMerge();

    viewportInput(st, r, doc, view, flats);
    ImGui::PopClipRect();
}

}  // namespace mainscreen
