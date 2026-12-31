#include "main_screen/inspector/scene_sections/scene_sections.h"

namespace mainscreen {

void sceneScriptSection(SceneInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& y = cx.y;
    auto& doc = cx.doc;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& set = cx.set;
    auto& lw = cx.lw;
    auto& row = cx.row;
    {
        const float stop = y;
        const bool open = section("s_scenescript", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::script,
                                  kind::script, "Script", true, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        const std::string& lua = set.script;
        const bool found = !lua.empty() && doc.fileExists(lua);
        if (slotField(st, doc, static_cast<int>(AssetSlot::SceneLua), {}, "scenelua", "scene.lua",
                      row("lscenelua", "File",
                          "The script, blocks or Lua, that runs for the whole scene. Click to pick one."),
                      icon::fileCode, lua.empty() || found ? kind::script : color::warn,
                      lua.empty() ? "None" : fileName(lua).c_str(), nullptr))
            pickAsset(AssetSlot::SceneLua, {});
        const ImVec2 at(x0 + space::sm + lw, y + space::xxs);
        if (lua.empty()) {
            if (auto lang = newScriptButtons(
                    "newsceneblocks", "newscenelua", at, x1 - space::sm,
                    "Writes scripts/<scene name>.blocks with a when-the-scene-starts stack, and opens it.",
                    "Writes scripts/<scene name>.lua with onSceneCreationStart and onSceneCreationEnd, and opens it."))
                newScript(st, doc, nullptr, *lang);
        } else {
            float ew = 0;
            if (button("editscenelua", at, icon::fileCode, found ? "Edit script" : "Create script",
                       ButtonKind::Secondary, &ew, "Opens the file in the script editor, beside the Scene."))
                openScript(st, doc, lua);
            if (button("removescenelua", ImVec2(at.x + ew + space::sm, at.y), icon::trash, "Remove", ButtonKind::Ghost,
                       nullptr, "The scene runs no script; the file stays on disk (Ctrl+Z brings it back)"))
                doc.editSettings([](splash::SceneSettings& s) { s.script.clear(); });
        }
        y += size::field + space::sm;
        endSectionCard(dl, open, x0, x1, stop, y);
    }
}

void sceneTimelinesSection(SceneInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& y = cx.y;
    auto& doc = cx.doc;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    {
        const float stop = y;
        const bool open = section("s_sequences", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::camera, rgb(0x5ccfe0),
                                  "Cutscenes and animations", true, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y = st.timeline.sequenceList(dl, x0 + space::sm, x1 - space::sm, y + 34 + space::xs, doc);
        endSectionCard(dl, open, x0, x1, stop, y);
    }
}

void sceneFogSection(SceneInspector& cx) {
    auto& dl = cx.dl;
    auto& y = cx.y;
    auto& doc = cx.doc;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& set = cx.set;
    auto& row = cx.row;
    auto& caption = cx.caption;
    {
        const float stop = y;
        const bool open = section("s_rendering", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::eye, color::textDim,
                                  "Rendering", true, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        const float gteNow = set.gteScaling > 0 ? set.gteScaling : 100.f;
        // psxsplash clears the screen to this colour every frame (renderer.cpp
        // SetFog), fog or not; the pack keeps it in the fog block.
        const ImRect colRow =
            row("lfogcol", "Background",
                "The screen clears to this colour every frame, fog on or off. With fog or the edge fade "
                "on, distant triangles also fade to it. Click to pick one.");
        nameRect("scene.fogcol", colRow);
        const ColorFieldHit fogHit = colorField("fogcol", colRow, set.fog.color, "scene.fogcol");
        if (fogHit.clicked) ImGui::OpenPopup("##fogcolpick");
        // Paste from the field's right-click menu: one undo step.
        if (fogHit.pasted) doc.editSettings([&](splash::SceneSettings& s) { s.fog.color = *fogHit.pasted; });
        placePopupBelow("##fogcolpick", colRow, ImVec2(1, 0));
        pushPopupStyle();
        if (ImGui::BeginPopup("##fogcolpick")) {
            float c[3] = {set.fog.color[0], set.fog.color[1], set.fog.color[2]};
            ImGui::SetNextItemWidth(220);
            if (ImGui::ColorPicker3(
                    "##fogcolwheel", c,
                    ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_NoAlpha))
                doc.editSettings([&](splash::SceneSettings& s) { s.fog.color = {c[0], c[1], c[2]}; }, "fogcol");
            if (ImGui::IsItemDeactivated()) doc.endMerge();
            nameRect("scene.fogcolpick", ImGui::GetCurrentWindow()->Rect());
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor(2);
        // splashpack lighting.cpp bake(): every Baked vertex starts from this
        // colour before the lights are added. psxsplash adds runtime lights
        // on top of the baked colour, so dynamic-lit meshes get it too.
        const ImRect ambRow = row("lambcol", "Ambient",
                                  "Light every vertex gets before the scene's lights are added, so a scene with no "
                                  "lights is not black. Baked into vertex colours at export; the total of ambient and "
                                  "lights is capped at 80%. Painted, Flat and Mesh vertex colours ignore it. Click to "
                                  "pick one.");
        nameRect("scene.ambientcol", ambRow);
        const ColorFieldHit ambHit = colorField("ambcol", ambRow, set.ambient, "scene.ambientcol");
        if (ambHit.clicked) ImGui::OpenPopup("##ambcolpick");
        if (ambHit.pasted) doc.editSettings([&](splash::SceneSettings& s) { s.ambient = *ambHit.pasted; });
        placePopupBelow("##ambcolpick", ambRow, ImVec2(1, 0));
        pushPopupStyle();
        if (ImGui::BeginPopup("##ambcolpick")) {
            float c[3] = {set.ambient[0], set.ambient[1], set.ambient[2]};
            ImGui::SetNextItemWidth(220);
            if (ImGui::ColorPicker3(
                    "##ambcolwheel", c,
                    ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_NoAlpha))
                doc.editSettings([&](splash::SceneSettings& s) { s.ambient = {c[0], c[1], c[2]}; }, "ambcol");
            if (ImGui::IsItemDeactivated()) doc.endMerge();
            nameRect("scene.ambientcolpick", ImGui::GetCurrentWindow()->Rect());
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor(2);
        ImRect v =
            row("lfog", "Fog",
                "Fades distant triangles to the background colour, and culls anything wholly past the fog wall.");
        const ImRect fogSw(ImVec2(v.Min.x, v.GetCenter().y - 8), ImVec2(v.Min.x + 30, v.GetCenter().y + 8));
        nameRect("scene.fog", fogSw);
        if (toggle("fogon", fogSw, set.fog.enabled))
            doc.editSettings([](splash::SceneSettings& s) { s.fog.enabled = !s.fog.enabled; });
        const int density = std::clamp(set.fog.density, 1, 10), wall = 20000 / density;
        char tip[256];
        std::snprintf(
            tip, sizeof tip,
            "1 to 10: higher is thicker. The fog wall sits at 20000 / density depth units, %d now (%.1f m at this "
            "GTE scaling); nothing wholly past it is drawn.",
            wall, double(wall) * gteNow / 4096.0);
        const ImRect denRow = row("lfogden", "Density", tip);
        nameRect("scene.fogdensity", denRow);
        float dv = float(density);
        FieldEdit fe = numberField("fogden", denRow, std::to_string(density).c_str(), nullptr, 0, nullptr, &dv);
        if (fe.changed) {
            const int n = std::clamp(int(std::lround(dv)), 1, 10);
            doc.editSettings([n](splash::SceneSettings& s) { s.fog.density = n; }, "fogdensity");
        }
        if (fe.done) doc.endMerge();
        if (!set.fog.enabled) caption("Off: density is kept for when fog is on.", color::textFaint);
        // psxsplash renderer.cpp (fade.hh): the last eighth of the way to the
        // nearer of the ordering table end and the fog wall fades to the
        // background, so nothing appears all at once at the edge.
        v = row("ledgefade", "Edge fade",
                "Distant objects fade in from the background colour as they come within drawing distance, instead "
                "of appearing all at once. Works with fog on or off.");
        const ImRect edgeSw(ImVec2(v.Min.x, v.GetCenter().y - 8), ImVec2(v.Min.x + 30, v.GetCenter().y + 8));
        nameRect("scene.edgefade", edgeSw);
        if (toggle("edgefadeon", edgeSw, set.edgeFade))
            doc.editSettings([](splash::SceneSettings& s) { s.edgeFade = !s.edgeFade; });
        // The H psxsplash loads the scene with (scenemanager.cpp InitializeScene).
        const float fovNow = splash::fovForH(set.projectionH);
        v = row(
            "lfov", "Field of view",
            "How tall the view is when the scene starts, in degrees (stored as the projection distance H; 90 is "
            "H 120). Camera.SetH, a Fixed camera and a cutscene's Camera H change it while playing. A scene left "
            "at 90 starts at what an earlier scene's Camera.SetH set, unless a scene in between had its own value.");
        nameRect("scene.fov", v);
        const std::string hUnit = "deg  \xc2\xb7  H " + std::to_string(set.projectionH);
        float fv = fovNow;
        fe = numberField("fov", v, fmtShort(fovNow, 1).c_str(), hUnit.c_str(), 0, nullptr, &fv);
        if (fe.changed) {
            const int h = splash::hForFov(std::clamp(fv, 10.f, 170.f));
            doc.editSettings([h](splash::SceneSettings& s) { s.projectionH = h; }, "fov");
        }
        if (fe.done) doc.endMerge();
        // psxsplash reverb.hh: the preset wherever no Room or reverb zone sets one.
        static const std::string sceneReverbTip = reverbTip(
            "SPU reverb wherever no Room or trigger zone sets its own. The largest preset the scene uses keeps "
            "its work area free at the top of sound RAM (the SPU RAM meter counts it).");
        const ImRect revRow = row("lreverb", "Reverb", sceneReverbTip.c_str());
        const int rp = reverbCombo("scene.reverb", revRow, set.reverb, "Off");
        if (rp >= 0) doc.editSettings([rp](splash::SceneSettings& s) { s.reverb = rp; });
        v = row("lcdreverb", "CD music reverb",
                "CD audio (Audio.PlayCDDA) goes through the reverb too, when a preset is on.");
        const ImRect cdSw(ImVec2(v.Min.x, v.GetCenter().y - 8), ImVec2(v.Min.x + 30, v.GetCenter().y + 8));
        nameRect("scene.cdreverb", cdSw);
        if (toggle("cdreverbon", cdSw, set.cdReverb))
            doc.editSettings([](splash::SceneSettings& s) { s.cdReverb = !s.cdReverb; });
        scriptLine("scene.reverb",
                   std::string("reverb: scene ") + reverbKey(set.reverb) + " cd " + (set.cdReverb ? "on" : "off"));
        const ImRect gteRow =
            row("lgte", "GTE scaling",
                "Editor units per PS1 unit. Positions export as value / scaling in 16-bit 4.12 fixed point, so "
                "everything must sit within 8 x scaling of the origin. Smaller is finer, larger reaches farther.");
        nameRect("scene.gte", gteRow);
        float gv = gteNow;
        fe = numberField("gte", gteRow, fmtShort(gteNow).c_str(), nullptr, 0, nullptr, &gv);
        if (fe.changed) {
            const float g = std::clamp(gv, 0.1f, 10000.f);
            doc.editSettings([g](splash::SceneSettings& s) { s.gteScaling = g; }, "gte");
        }
        if (fe.done) doc.endMerge();
        const ImRect typeRow =
            row("lscenetype", "Scene type",
                "Written to the pack, but psxsplash does not read it: culling follows the Room objects. With "
                "any Room the scene draws room by room through portals; with none it frustum-culls the "
                "BVH. Both types draw the same way.");
        nameRect("scene.scenetype", typeRow);
        const bool interior = set.sceneType == splash::SceneType::Interior;
        int pick = dropdownMenu("scenetype", typeRow, nullptr, interior ? "Interior" : "Exterior",
                                {"Exterior", "Interior"}, interior);
        if (pick >= 0) {
            const splash::SceneType t = pick ? splash::SceneType::Interior : splash::SceneType::Exterior;
            if (t != set.sceneType) doc.editSettings([t](splash::SceneSettings& s) { s.sceneType = t; });
        }
        // The screen psxsplash runs this scene at (SceneSettings::videoMode).
        const ImRect modeRow =
            row("lvideomode", "Video mode",
                "640x480 is for title screens, menus and dialogue cards: text and 2D art twice as sharp. "
                "It costs VRAM (the one 640x480 frame buffer leaves only x 640 to 959 for textures) and "
                "fill rate, and a frame must finish within one field (1/60 s), or the picture shows "
                "half-drawn lines. 320x240 is for gameplay.");
        nameRect("scene.videomode", modeRow);
        const bool hires = set.videoMode == splash::VideoMode::W640x480i;
        int modePick = dropdownMenu("videomode", modeRow, nullptr, hires ? "640x480 interlaced" : "320x240",
                                    {"320x240", "640x480 interlaced"}, hires);
        if (modePick >= 0) {
            const splash::VideoMode m = modePick ? splash::VideoMode::W640x480i : splash::VideoMode::W320x240;
            if (m != set.videoMode) doc.editSettings([m](splash::SceneSettings& s) { s.videoMode = m; });
        }
        if (hires) caption("Frame buffer 600 KB of VRAM's 1 MB; textures fit in x 640 to 959.", color::textFaint);
        if (namedRectsOn()) {
            // After any pick above: `hires` is the value the row was drawn with.
            static int reportedMode = -1;
            const splash::VideoMode now = doc.scene().settings.videoMode;
            if (reportedMode != int(now)) {
                reportedMode = int(now);
                std::printf("scene video: %s\n", now == splash::VideoMode::W640x480i ? "640x480i" : "320x240");
                std::fflush(stdout);
            }
        }
        // The culling psxsplash will use, from the Room objects the exporter
        // writes (rooms.cpp collectRoomObjects: on in the hierarchy).
        size_t roomCount = 0;
        {
            const std::vector<splash::FlatObject> flat = splash::flatten(doc.scene());
            std::vector<std::string> roomErrors;
            roomCount = splash::collectRoomObjects(flat, roomErrors).rooms.size();
        }
        const float cullTop = y;
        caption(roomCount ? "Culling: rooms and portals, " + std::to_string(roomCount) +
                                (roomCount == 1 ? " room." : " rooms.")
                          : std::string("Culling: frustum (BVH). Add a Room to cull by rooms and portals."),
                color::textFaint);
        nameRect("scene.culling", ImRect(ImVec2(x0, cullTop - 2), ImVec2(x1, y)));
        if (namedRectsOn()) {
            // Scripted tests: the section's values when they change.
            char now[200];
            std::snprintf(now, sizeof now,
                          "scene: fog %d density %d colour %s gte %g type %s culling %s ambient %s edgefade %d",
                          set.fog.enabled ? 1 : 0, set.fog.density, colourHex(set.fog.color).c_str(),
                          double(set.gteScaling), interior ? "interior" : "exterior",
                          roomCount ? ("rooms " + std::to_string(roomCount)).c_str() : "frustum",
                          colourHex(set.ambient).c_str(), set.edgeFade ? 1 : 0);
            static std::string reported;
            if (reported != now) {
                reported = now;
                std::printf("%s\n", now);
                std::fflush(stdout);
            }
        }
        endSectionCard(dl, open, x0, x1, stop, y);
    }
}

void loadingScreenSection(SceneInspector& cx) {
    auto& dl = cx.dl;
    auto& y = cx.y;
    auto& doc = cx.doc;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& set = cx.set;
    auto& lw = cx.lw;
    auto& row = cx.row;
    auto& caption = cx.caption;
    {
        const float stop = y;
        const bool open = section("s_loading", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::layoutTemplate,
                                  color::textDim, "Loading screen", true, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        const std::string& pickName = set.loadingCanvas;
        const splash::UICanvas* picked = nullptr;
        std::vector<const char*> items{"None"};
        int current = pickName.empty() ? 0 : -1;
        for (const splash::UICanvas& cv : doc.scene().canvases) {
            if (!pickName.empty() && !picked && cv.name == pickName) {
                picked = &cv;
                current = int(items.size());
            }
            items.push_back(cv.name.c_str());
        }
        const ImRect canvasRow =
            row("lloading", "Canvas",
                "A UI canvas of this scene that psxsplash draws while the scene loads. Its progress bar "
                "named \"loading\" fills as the scene comes in.");
        nameRect("scene.loading", canvasRow);
        const int pick = dropdownMenu("scene.loading", canvasRow, icon::layoutTemplate,
                                      pickName.empty() ? "None" : pickName.c_str(), items, current);
        std::string chosen = pick > 0 ? std::string(items[size_t(pick)]) : std::string();
        const bool isPick = pick >= 0;
        caption(pickName.empty() ? "Shown while the scene loads. Pick a UI canvas."
                                 : "Drawn while the scene loads; the canvas is left out of the scene.",
                color::textFaint);
        // What the engine will do with the pick: worked out from the scene, not an export.
        bool noBar = false, lines = false;
        const bool missing = !pickName.empty() && !picked;
        if (picked) {
            noBar = std::none_of(picked->elements.begin(), picked->elements.end(), [](const splash::UIElement& e) {
                return e.type == splash::UIElementType::Progress && e.name == "loading";
            });
            lines = std::any_of(picked->elements.begin(), picked->elements.end(),
                                [](const splash::UIElement& e) { return e.type == splash::UIElementType::Line; });
        }
        if (missing) {
            const float top = y;
            caption(
                "Canvas \"" + pickName + "\" no longer exists: export stops until another canvas or None is picked.",
                color::warn);
            nameRect("scene.loadingmissing", ImRect(ImVec2(x0 + space::sm + lw, top), ImVec2(x1 - space::sm, y)));
        }
        if (noBar) caption("No progress bar named \"loading\": the screen shows without one.", color::warn);
        if (lines) caption("Lines are not drawn on the loading screen.", color::warn);
        if (namedRectsOn()) {
            // Scripted tests: the pick and its warnings when they change (not the scene's first frame).
            std::string warns;
            if (missing) warns += "missing";
            if (noBar) warns += std::string(warns.empty() ? "" : ",") + "bar";
            if (lines) warns += std::string(warns.empty() ? "" : ",") + "line";
            const std::string now = "scene: loading " + (pickName.empty() ? std::string("none") : pickName);
            const std::string nowWarn = "scene: loading warnings " + (warns.empty() ? std::string("none") : warns);
            static unsigned seenLoad = ~0u;
            static std::string reported, reportedWarn;
            if (seenLoad != doc.loadId()) {
                seenLoad = doc.loadId();
                reported = now;
                reportedWarn = nowWarn;
            }
            if (reported != now) {
                reported = now;
                std::printf("%s\n", now.c_str());
            }
            if (reportedWarn != nowWarn) {
                reportedWarn = nowWarn;
                std::printf("%s\n", nowWarn.c_str());
            }
            std::fflush(stdout);
        }
        if (isPick && chosen != pickName)
            doc.editSettings([chosen](splash::SceneSettings& s) { s.loadingCanvas = chosen; });
        endSectionCard(dl, open, x0, x1, stop, y);
    }
}

}  // namespace mainscreen
