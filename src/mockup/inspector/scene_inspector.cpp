#include "mockup/main_screen_internal.h"
#include "mockup/project_settings/sections.hh"

namespace mockup {

void sceneInspector(State& st, ImDrawList* dl, ImRect r, float y, editor::Document& doc) {
    Fonts& f = fonts();
    ImGui::PushClipRect(ImVec2(r.Min.x, y), ImVec2(r.Max.x, r.Max.y - 1), true);
    // The scene inspector's visible body: --scroll-to wheels it until a control is inside.
    nameRect("scene.panel", ImRect(ImVec2(r.Min.x, y), ImVec2(r.Max.x, r.Max.y - 1)));
    const float x0 = r.Min.x + space::md, x1 = r.Max.x - space::md;
    const splash::SceneSettings& set = doc.scene().settings;
    // Taller than the panel, it scrolls with the wheel.
    static float scroll = 0;
    const float top0 = y;
    y -= scroll;

    ImRect ic(ImVec2(x0, y), ImVec2(x0 + 40, y + 40));
    dl->AddRectFilled(ic.Min, ic.Max, (color::accentHover & 0x00ffffffu) | (34u << IM_COL32_A_SHIFT), radius::card);
    textCentered(dl, ic, f.medium, type::icon + 3, color::accentHover, icon::layers);
    text(dl, ImVec2(ic.Max.x + space::md, y + 2), f.semibold, type::title, color::text, doc.sceneStem().c_str());
    text(dl, ImVec2(ic.Max.x + space::md, y + 22), f.regular, type::caption, color::textFaint, "Scene settings");
    y += 40 + space::lg;

    const std::optional<splash::ExportResult>& res = st.live.result();
    const splash::ExportStats* stats = res && res->ok() ? &res->stats : nullptr;
    const float lw = 112, rowH = 32;
    auto row = [&](const char* id, const char* label, const char* tip) {
        ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + rowH));
        y += rowH;
        return property(id, rr, lw, label, tip);
    };
    auto caption = [&](const std::string& s, ImU32 col) {
        float tx = x0 + space::sm + lw;
        dl->AddText(f.regular, type::caption, ImVec2(tx, y - 2), col, s.c_str(), nullptr, x1 - space::sm - tx);
        y += f.regular->CalcTextSizeA(type::caption, FLT_MAX, x1 - space::sm - tx, s.c_str()).y + space::xs;
    };

    // The scene's own script: onSceneCreationStart/End and anything scene-wide.
    {
        const float stop = y;
        const bool open = section("s_scenescript", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::script, kind::script, "Script",
                                  true, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        const std::string& lua = set.script;
        const bool found = !lua.empty() && doc.fileExists(lua);
        if (slotField(st, doc, static_cast<int>(AssetSlot::SceneLua), {}, "scenelua", "scene.lua", row("lscenelua", "File", "The script, blocks or Lua, that runs for the whole scene. Click to pick one."),
                       icon::fileCode, lua.empty() || found ? kind::script : color::warn, lua.empty() ? "None" : fileName(lua).c_str(),
                       nullptr))
            pickAsset(AssetSlot::SceneLua, {});
        const ImVec2 at(x0 + space::sm + lw, y + space::xxs);
        if (lua.empty()) {
            if (auto lang = newScriptButtons("newsceneblocks", "newscenelua", at, x1 - space::sm,
                                             "Writes scripts/<scene name>.blocks with a when-the-scene-starts stack, and opens it.",
                                             "Writes scripts/<scene name>.lua with onSceneCreationStart and onSceneCreationEnd, and opens it."))
                newScript(st, doc, nullptr, *lang);
        } else {
            float ew = 0;
            if (button("editscenelua", at, icon::fileCode, found ? "Edit script" : "Create script", ButtonKind::Secondary, &ew,
                       "Opens the file in the script editor, beside the Scene."))
                openScript(st, doc, lua);
            if (button("removescenelua", ImVec2(at.x + ew + space::sm, at.y), icon::trash, "Remove", ButtonKind::Ghost, nullptr,
                       "The scene runs no script; the file stays on disk (Ctrl+Z brings it back)"))
                doc.editSettings([](splash::SceneSettings& s) { s.script.clear(); });
        }
        y += size::field + space::sm;
        if (!open) {
            ImGui::PopClipRect();
            y = stop + 34 + space::md;
        } else {
            dl->AddRect(ImVec2(x0, stop), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
            y += space::sm + space::md;
        }
    }

    // Cutscenes and animations, each with Edit in timeline.
    {
        const float stop = y;
        const bool open = section("s_sequences", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::camera, rgb(0x5ccfe0),
                                  "Cutscenes and animations", true, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y = st.timeline.sequenceList(dl, x0 + space::sm, x1 - space::sm, y + 34 + space::xs, doc);
        if (!open) {
            ImGui::PopClipRect();
            y = stop + 34 + space::md;
        } else {
            dl->AddRect(ImVec2(x0, stop), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
            y += space::sm + space::md;
        }
    }

    // Fog, GTE scaling and scene type: what the old exporter inspector had.
    {
        const float stop = y;
        const bool open = section("s_rendering", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::eye, color::textDim, "Rendering",
                                  true, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        const float gteNow = set.gteScaling > 0 ? set.gteScaling : 100.f;
        // psxsplash clears the screen to this colour every frame (renderer.cpp
        // SetFog), fog or not; the pack keeps it in the fog block.
        const ImRect colRow = row("lfogcol", "Background",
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
            if (ImGui::ColorPicker3("##fogcolwheel", c, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex |
                                                            ImGuiColorEditFlags_NoAlpha))
                doc.editSettings([&](splash::SceneSettings& s) { s.fog.color = {c[0], c[1], c[2]}; }, "fogcol");
            if (ImGui::IsItemDeactivated()) doc.endMerge();
            nameRect("scene.fogcolpick", ImGui::GetCurrentWindow()->Rect());
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor(2);
        ImRect v = row("lfog", "Fog", "Fades distant triangles to the background colour, and culls anything wholly past the fog wall.");
        const ImRect fogSw(ImVec2(v.Min.x, v.GetCenter().y - 8), ImVec2(v.Min.x + 30, v.GetCenter().y + 8));
        nameRect("scene.fog", fogSw);
        if (toggle("fogon", fogSw, set.fog.enabled))
            doc.editSettings([](splash::SceneSettings& s) { s.fog.enabled = !s.fog.enabled; });
        const int density = std::clamp(set.fog.density, 1, 10), wall = 20000 / density;
        char tip[256];
        std::snprintf(tip, sizeof tip,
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
        // psxsplash reverb.hh: the preset wherever no Room or reverb zone sets one.
        static const std::string sceneReverbTip =
            reverbTip("SPU reverb wherever no Room or trigger zone sets its own. The largest preset the scene uses keeps "
                      "its work area free at the top of sound RAM (the SPU RAM meter counts it).");
        const ImRect revRow = row("lreverb", "Reverb", sceneReverbTip.c_str());
        const int rp = reverbCombo("scene.reverb", revRow, set.reverb, "Off");
        if (rp >= 0) doc.editSettings([rp](splash::SceneSettings& s) { s.reverb = rp; });
        v = row("lcdreverb", "CD music reverb", "CD audio (Audio.PlayCDDA) goes through the reverb too, when a preset is on.");
        const ImRect cdSw(ImVec2(v.Min.x, v.GetCenter().y - 8), ImVec2(v.Min.x + 30, v.GetCenter().y + 8));
        nameRect("scene.cdreverb", cdSw);
        if (toggle("cdreverbon", cdSw, set.cdReverb))
            doc.editSettings([](splash::SceneSettings& s) { s.cdReverb = !s.cdReverb; });
        scriptLine("scene.reverb", std::string("reverb: scene ") + reverbKey(set.reverb) + " cd " + (set.cdReverb ? "on" : "off"));
        const ImRect gteRow = row("lgte", "GTE scaling",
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
        const ImRect typeRow = row("lscenetype", "Scene type",
                                   "Written to the pack, but psxsplash does not read it: culling follows the Room objects. With "
                                   "any Room the scene draws room by room through portals; with none it frustum-culls the "
                                   "BVH. Both types draw the same way.");
        nameRect("scene.scenetype", typeRow);
        const bool interior = set.sceneType == splash::SceneType::Interior;
        int pick = dropdownMenu("scenetype", typeRow, nullptr, interior ? "Interior" : "Exterior", {"Exterior", "Interior"}, interior);
        if (pick >= 0) {
            const splash::SceneType t = pick ? splash::SceneType::Interior : splash::SceneType::Exterior;
            if (t != set.sceneType) doc.editSettings([t](splash::SceneSettings& s) { s.sceneType = t; });
        }
        // The screen psxsplash runs this scene at (SceneSettings::videoMode).
        const ImRect modeRow = row("lvideomode", "Video mode",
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
        caption(roomCount ? "Culling: rooms and portals, " + std::to_string(roomCount) + (roomCount == 1 ? " room." : " rooms.")
                          : std::string("Culling: frustum (BVH). Add a Room to cull by rooms and portals."),
                color::textFaint);
        nameRect("scene.culling", ImRect(ImVec2(x0, cullTop - 2), ImVec2(x1, y)));
        if (namedRectsOn()) {
            // Scripted tests: the section's values when they change.
            char now[160];
            std::snprintf(now, sizeof now, "scene: fog %d density %d colour %s gte %g type %s culling %s edgefade %d",
                          set.fog.enabled ? 1 : 0, set.fog.density, colourHex(set.fog.color).c_str(), double(set.gteScaling),
                          interior ? "interior" : "exterior", roomCount ? ("rooms " + std::to_string(roomCount)).c_str() : "frustum",
                          set.edgeFade ? 1 : 0);
            static std::string reported;
            if (reported != now) {
                reported = now;
                std::printf("%s\n", now);
                std::fflush(stdout);
            }
        }
        if (!open) {
            ImGui::PopClipRect();
            y = stop + 34 + space::md;
        } else {
            dl->AddRect(ImVec2(x0, stop), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
            y += space::sm + space::md;
        }
    }

    // The loading screen: one of the scene's UI canvases, shown by psxsplash
    // while the scene loads and left out of the scene itself.
    {
        const float stop = y;
        const bool open = section("s_loading", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::layoutTemplate, color::textDim,
                                  "Loading screen", true, true, false);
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
        const ImRect canvasRow = row("lloading", "Canvas",
                                     "A UI canvas of this scene that psxsplash draws while the scene loads. Its progress bar "
                                     "named \"loading\" fills as the scene comes in.");
        nameRect("scene.loading", canvasRow);
        const int pick = dropdownMenu("scene.loading", canvasRow, icon::layoutTemplate, pickName.empty() ? "None" : pickName.c_str(),
                                      items, current);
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
            caption("Canvas \"" + pickName + "\" no longer exists: export stops until another canvas or None is picked.",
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
        if (isPick && chosen != pickName) doc.editSettings([chosen](splash::SceneSettings& s) { s.loadingCanvas = chosen; });
        if (!open) {
            ImGui::PopClipRect();
            y = stop + 34 + space::md;
        } else {
            dl->AddRect(ImVec2(x0, stop), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
            y += space::sm + space::md;
        }
    }

    float top = y;
    // Closed, the body runs under an empty clip rect (see the object inspector's fold).
    const bool renderOpen = section("s_render", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::cpu, color::textDim, "Render buffers",
                                    true, true, false);
    if (!renderOpen) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
    y += 34 + space::xs;

    // One buffer: an integer field showing the size the export uses, "auto"
    // while the exporter picks it, and a reset button once overridden.
    struct Buf {
        const char* id;
        const char* label;
        const char* tip;
        const char* unit;  // shown once overridden
        int setting;
        uint32_t need;  // 0 = no export yet
        uint32_t used;  // what the export writes
        int splash::SceneSettings::*field;
    };
    auto buffer = [&](const Buf& b) {
        ImRect vr = row(b.id, b.label, b.tip);
        const bool over = b.setting > 0;
        ImRect field = over ? ImRect(vr.Min, ImVec2(vr.Max.x - 28, vr.Max.y)) : vr;
        std::string shown = b.used ? std::to_string(b.used) : over ? std::to_string(b.setting) : std::string("...");
        float v = float(b.used ? b.used : std::max(b.setting, 0));
        FieldEdit fe = numberField((std::string(b.id) + "f").c_str(), field, shown.c_str(), over ? b.unit : "auto", 0, nullptr, &v);
        if (fe.changed) {
            int n = std::max(1, int(std::lround(v)));
            doc.editSettings([&](splash::SceneSettings& s) { s.*b.field = n; }, b.id);
        }
        if (fe.done) doc.endMerge();
        if (over) {
            if (iconButton((std::string(b.id) + "r").c_str(), ImRect(ImVec2(vr.Max.x - 24, vr.Min.y + 4), ImVec2(vr.Max.x, vr.Max.y - 4)),
                           icon::undo, false, "Size automatically again"))
                doc.editSettings([&](splash::SceneSettings& s) { s.*b.field = 0; });
        }
    };

    const float gte = set.gteScaling > 0 ? set.gteScaling : 100.f;
    auto metres = [&](uint32_t depth) {
        char m[32];
        std::snprintf(m, sizeof m, "%.1f m", double(depth) * gte / 4096.0);
        return std::string(m);
    };

    const uint32_t otNeed = stats ? stats->orderingTableNeed : 0, otUsed = stats ? stats->orderingTableSize : 0;
    buffer({"ot", "Ordering table",
            "Depth slots the renderer sorts triangles into, back to front. One slot per depth step, so this is also how far "
            "the camera sees: anything farther away is not drawn. Larger costs 8 bytes of RAM per slot.",
            "slots", set.orderingTableSize, otNeed, otUsed, &splash::SceneSettings::orderingTableSize});
    const editor::RenderPeak* peak = st.play.peak && st.play.peakScene == doc.loadId() ? &*st.play.peak : nullptr;
    if (otUsed) caption("Draws up to " + metres(otUsed) + " away", color::textFaint);
    if (peak) {
        // The peak is the farthest corner of any triangle the fog let through.
        // psxsplash drops a triangle only when all three corners are past the
        // table and clamps the rest into its last slot, and fog already culls
        // anything wholly past the fog wall (20000 / density), so with that
        // wall inside the table nothing past it is lost.
        const bool past = otUsed && uint32_t(peak->depth) >= otUsed;
        const bool fogInside = set.fog.enabled && 20000 / std::clamp(set.fog.density, 1, 10) <= int(otUsed);
        std::string s = "In Play: farthest drawn at " + std::to_string(peak->depth) + " (" + metres(uint32_t(peak->depth)) + ")";
        if (past) s += fogInside ? ", past the table. The fog hides everything that far, so nothing is lost."
                                 : ", past the table: triangles wholly beyond it are not drawn.";
        caption(s, past && !fogInside ? color::warn : color::accentHover);
    }
    const uint32_t buNeed = stats ? stats->bumpAllocatorNeed : 0, buUsed = stats ? stats->bumpAllocatorSize : 0;
    buffer({"bump", "Primitive buffer",
            "Bytes of GPU commands one frame can build: every triangle drawn, plus sprites and text. When it runs out, "
            "the triangles that do not fit are not drawn (Play counts them); sprites, text and effects that do not fit stop "
            "the game with \"Out of memory\". Larger costs twice its size in RAM, one per frame being drawn. "
            "psxsplash calls it the bump allocator.",
            "bytes", set.bumpAllocatorSize, buNeed, buUsed, &splash::SceneSettings::bumpAllocatorSize});
    if (buUsed) caption("Up to " + std::to_string(buUsed / 28) + " plain triangles per frame", color::textFaint);
    if (peak)
        caption("In Play: busiest frame used " + std::to_string(peak->bump) + " bytes" +
                    (buUsed ? " (" + std::to_string(int(100.0 * peak->bump / buUsed + 0.5)) + "%)" : std::string()),
                buUsed && peak->bump > buUsed ? color::warn : color::accentHover);
    if (st.play.peakScene == doc.loadId() && st.play.lostMax.any()) {
        // Per cause, the most any one report (60 frames) had: the causes' maxima
        // may come from different reports, so this is not one window's total.
        const editor::RenderLost& m = st.play.lostMax;
        const std::string s = "In Play, most in any 60 frames: " + editor::describeRenderLost(m) + ".";
        const float at = y;
        caption(s, m.full || m.ot || m.skinNear ? color::warn : color::accentHover);
        nameRect("render.lost", ImRect(ImVec2(x0, at), ImVec2(x1, y)));
        scriptLine("render.lost", "render: " + s);
    }
    if (stats) caption(kb(stats->rendererBytes()) + " KB of RAM for both, double-buffered", color::textFaint);
    else caption("Sizes appear once the scene exports.", color::textFaint);
    {
        // psxsplash allocates the buffers once, from the scene it boots in, and
        // Play/Export give that scene the build's largest (splash::exportBuild).
        namespace fs = std::filesystem;
        static fs::path cachedRoot, cachedOpen;
        static std::vector<fs::path> build;
        static double readAt = -1;
        const double now = ImGui::GetTime();
        const fs::path open = openSceneFile(doc);
        if (doc.projectRoot() != cachedRoot || open != cachedOpen || now - readAt > 1.0) {
            cachedRoot = doc.projectRoot();
            cachedOpen = open;
            readAt = now;
            build = doc.projectRoot().empty() ? std::vector<fs::path>{} : editor::buildScenes(doc.projectRoot(), open);
        }
        if (build.size() > 1) {
            const bool boot = !open.empty() && build.front().lexically_normal() == open.lexically_normal();
            caption(boot ? "Boot scene: psxsplash allocates these once, from this scene, so Play and Export raise them to the "
                           "largest any scene of the build needs."
                         : "psxsplash keeps the boot scene's buffers for every scene; Play and Export raise those to fit "
                           "this one.",
                    color::textFaint);
        }
    }
    if (!renderOpen) {
        ImGui::PopClipRect();
        y = top + 34 + space::md;
    } else {
        dl->AddRect(ImVec2(x0, top), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
        y += space::sm + space::md;
    }

    // The exported BVH, which psxsplash culls static geometry with. Its
    // boxes can be drawn in the viewport, down to a chosen depth.
    {
        const float stop = y;
        const bool open = section("s_bvh", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::layers, color::textDim, "BVH",
                                  false, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        if (stats) {
            int leaves = 0;
            for (const auto& b : stats->bvhBoxes) leaves += b.leaf ? 1 : 0;
            caption(std::to_string(stats->bvhBoxes.size()) + " nodes, " + std::to_string(leaves) + " leaves, depth " +
                        std::to_string(stats->bvhDepth) + ", " + std::to_string(stats->bvhTriangleRefs) + " triangle refs",
                    color::textFaint);
        } else {
            caption("Appears once the scene exports.", color::textFaint);
        }
        ImRect v = row("lbvhshow", "Show in viewport",
                       "Draws the BVH's boxes over the scene, one colour per level; leaves are brighter. psxsplash draws "
                       "only the triangles in boxes the camera can see.");
        const ImRect sw(ImVec2(v.Min.x, v.GetCenter().y - 8), ImVec2(v.Min.x + 30, v.GetCenter().y + 8));
        nameRect("bvh.show", sw);
        if (toggle("bvhshow", sw, st.bvhShow)) st.bvhShow = !st.bvhShow;
        const int maxDepth = stats ? stats->bvhDepth : 0;
        const int shownDepth = stats ? bvhShownDepth(st, *stats) : std::max(st.bvhDepth, 0);
        const ImRect dr = row("lbvhdepth", "Depth", "The deepest level drawn: 0 is the root box around the whole scene.");
        nameRect("bvh.depth", dr);
        float dv = float(shownDepth);
        FieldEdit fe = numberField("bvhdepth", dr, std::to_string(shownDepth).c_str(), nullptr, 0, nullptr, &dv);
        if (fe.changed) st.bvhDepth = std::clamp(int(std::lround(dv)), 0, maxDepth);
        if (!open) {
            ImGui::PopClipRect();
            y = stop + 34 + space::md;
        } else {
            dl->AddRect(ImVec2(x0, stop), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
            y += space::sm + space::md;
        }
    }

    // The nav bake: its regions and portals, drawn in the viewport, with the
    // selected region's floor, room, surface and neighbours. Every line has
    // its space from the first frame, so nothing moves when the export lands.
    {
        const float stop = y;
        const bool open = section("s_nav", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::user, kind::nav, "Navigation",
                                  false, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        const float lineH = type::caption + 4 + space::xs;
        auto line = [&](const std::string& t, ImU32 col) {
            const float tx = x0 + space::sm + lw;
            const ImVec4 clip(tx, y - 4, x1 - space::sm, y + lineH);
            if (!t.empty()) dl->AddText(f.regular, type::caption, ImVec2(tx, y - 2), col, t.c_str(), nullptr, 0, &clip);
            y += lineH;
        };
        const bool baked = stats && stats->navWanted;
        constexpr int kNavPortalLines = 3;
        line(!stats ? std::string("measuring...")
             : !stats->navWanted
                 ? std::string("no nav bake")
                 : std::to_string(stats->navRegions) + " regions, " + std::to_string(stats->navPortals) + " portals",
             color::textFaint);
        auto sw = [&](const char* id, const char* name, const char* label, const char* tip, bool& v) {
            const ImRect rr = row(id, label, tip);
            const ImRect t(ImVec2(rr.Min.x, rr.GetCenter().y - 8), ImVec2(rr.Min.x + 30, rr.GetCenter().y + 8));
            nameRect(name, t);
            if (toggle(name, t, v)) v = !v;
        };
        sw("lnavshow", "nav.show", "Show in viewport", "Draws each nav region's outline over the scene.", st.navShow);
        sw("lnavlabels", "nav.labels", "Labels", "Names each region R<k> at its centre; click a label to select the region.",
           st.navLabels);
        sw("lnavportals", "nav.portals", "Portals", "Draws the edges the player can cross from one region into the next.",
           st.navPortals);
        const int count = baked ? stats->navRegions : 0;
        const ImRect rr = row("lnavregion", "Region", "The region detailed below; -1 for none.");
        nameRect("nav.region", rr);
        float rv = float(st.navRegion);
        FieldEdit fe = numberField("navregion", rr, st.navRegion < 0 ? "none" : std::to_string(st.navRegion).c_str(), nullptr, 0,
                                   nullptr, &rv);
        if (fe.changed) st.navRegion = std::clamp(int(std::lround(rv)), -1, count - 1);
        const float detailTop = y;
        const splash::ExportStats::NavRegionInfo* info =
            baked && st.navRegion >= 0 && size_t(st.navRegion) < stats->navInfo.size() ? &stats->navInfo[size_t(st.navRegion)]
                                                                                       : nullptr;
        if (info) {
            static const char* const surfaces[] = {"flat", "ramp", "stairs"};
            line("Floor Y " + fmtFixed(info->floorY) + " m", color::textDim);
            line(navRoomName(*stats, *info, false), color::textDim);
            line(std::string("Surface ") + (info->surface >= 0 && info->surface < 3 ? surfaces[info->surface] : "?"), color::textDim);
            line(info->platform ? "Platform" : "", color::textDim);
            // The neighbours, wrapped over kNavPortalLines lines; what does not fit is counted.
            const float wrapW = x1 - space::sm - (x0 + space::sm + lw);
            std::vector<std::string> rows(1, info->portals.empty() ? "No portals" : "Portals ->");
            for (size_t k = 0; k < info->portals.size(); k++) {
                char b[48];
                std::snprintf(b, sizeof b, " R%d (step %+.2f)%s", info->portals[k].neighbor, double(info->portals[k].heightDelta),
                              k + 1 < info->portals.size() ? "," : "");
                if (measure(f.regular, type::caption, (rows.back() + b).c_str()).x > wrapW) {
                    if (rows.size() == size_t(kNavPortalLines)) {
                        rows.back() += " +" + std::to_string(info->portals.size() - k) + " more";
                        break;
                    }
                    rows.emplace_back();
                }
                rows.back() += rows.back().empty() ? b + 1 : b;
            }
            for (int k = 0; k < kNavPortalLines; k++) line(size_t(k) < rows.size() ? rows[size_t(k)] : "", color::textDim);
        } else {
            line(baked ? "Click a label in the viewport." : "", color::textFaint);
            for (int k = 0; k < 3 + kNavPortalLines; k++) line("", 0);
        }
        nameRect("nav.details", ImRect(ImVec2(x0 + space::sm + lw, detailTop), ImVec2(x1 - space::sm, y)));
        if (!open) {
            ImGui::PopClipRect();
            y = stop + 34 + space::md;
        } else {
            dl->AddRect(ImVec2(x0, stop), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
            y += space::sm + space::md;
        }
    }

    // An override below the estimate is allowed (the estimate has margin)
    // but deserves a word.
    auto warn = [&](const char* id, const char* title, const std::string& body, int splash::SceneSettings::*field) {
        bool fix = false;
        float h = problemCard(id, ImVec2(x0, y), x1 - x0, title, body.c_str(), "Size automatically", &fix);
        y += h + space::sm;
        if (fix) doc.editSettings([&](splash::SceneSettings& s) { s.*field = 0; });
    };
    if (set.orderingTableSize > 0 && otNeed && otUsed < otNeed)
        warn("otwarn", "Ordering table may cut off the scene",
             "The scene reaches " + metres(otNeed) + " from end to end, but only what is within " + metres(otUsed) +
                 " of the camera is drawn. Fine if the camera never sees that far.",
             &splash::SceneSettings::orderingTableSize);
    if (set.bumpAllocatorSize > 0 && buNeed && buUsed < buNeed)
        warn("bumpwarn", "Primitive buffer may run out",
             "The estimate for this scene is " + std::to_string(buNeed) + " bytes: every triangle, plus a margin. With " +
                 std::to_string(buUsed) + ", a frame that draws more stops the game. Play the scene to see what a frame really uses.",
             &splash::SceneSettings::bumpAllocatorSize);

    // Every object costs heap when the scene loads, however small: past some
    // count that, not the geometry, is what keeps a scene from fitting.
    if (stats && splash::objectsBindRam(*stats)) {
        bool fix = false;
        const std::string body = splash::objectRamWarning(*stats);
        float h = problemCard("objramwarn", ImVec2(x0, y), x1 - x0, "Too many objects for RAM", body.c_str(),
                              "Select the biggest group", &fix);
        y += h + space::sm;
        if (fix) {
            // The object with the most children: usually a scatter of props to merge.
            editor::ObjectPath best, path;
            size_t most = 0;
            std::function<void(const std::vector<splash::Object>&)> walk = [&](const std::vector<splash::Object>& objs) {
                for (size_t i = 0; i < objs.size(); i++) {
                    path.push_back(int(i));
                    if (objs[i].children.size() > most) most = objs[i].children.size(), best = path;
                    walk(objs[i].children);
                    path.pop_back();
                }
            };
            walk(doc.scene().objects);
            if (most) {
                doc.select(best);
                st.frameRequest = true;
            }
        }
    }

    // World streaming: one switch, everything else is worked out by the export.
    {
        const float stop = y;
        const bool open = section("s_stream", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::globe, color::textDim,
                                  "World streaming", true, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        ImRect v = row("lstream", "Stream world",
                       "For worlds bigger than RAM. Scenery far from the camera stays on the disc and loads while the player "
                       "moves; anything a script, animation or interaction can reach stays loaded. The world is split into "
                       "regions automatically, and big meshes are cut at region edges.");
        if (toggle("streamworld", ImRect(ImVec2(v.Min.x, v.GetCenter().y - 8), ImVec2(v.Min.x + 30, v.GetCenter().y + 8)),
                   set.streamWorld))
            doc.editSettings([](splash::SceneSettings& s) { s.streamWorld = !s.streamWorld; });
        y += space::xs;
        if (!set.streamWorld) {
            caption("Off: the whole scene loads into RAM at once.", color::textFaint);
        } else if (!stats) {
            caption("Regions appear once the scene exports.", color::textFaint);
        } else if (stats->streamRegions) {
            caption(std::to_string(stats->streamRegions) + " regions of about " + metres(uint32_t(stats->streamRegionSize)) +
                        ", " + std::to_string(stats->streamedObjects) + " objects stream" +
                        (stats->streamSplitObjects ? " (" + std::to_string(stats->streamSplitObjects) + " cut pieces)" : std::string()),
                    color::textFaint);
            caption("Loads scenery within " + metres(uint32_t(stats->streamLoadRadius)) + " of the camera", color::textFaint);
            caption(std::to_string(stats->streamSlots) + " slots of " + kb(stats->streamSlotBytes) + " KB = " +
                        kb(stats->streamPoolBytes()) + " KB of RAM while playing",
                    color::textFaint);
            const long long saved = stats->streamRamSaved();
            if (saved > 0) caption("Saves " + kb(size_t(saved)) + " KB of RAM", color::accentHover);
        }
        if (!open) {
            ImGui::PopClipRect();
            y = stop + 34 + space::md;
        } else {
            dl->AddRect(ImVec2(x0, stop), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
            y += space::sm + space::md;
        }
        if (set.streamWorld && stats)
            for (size_t i = 0; i < stats->streamWarnings.size(); i++) {
                const splash::StreamWarning& sw = stats->streamWarnings[i];
                const bool shorter = sw.kind == splash::StreamProblem::LargeRegion || sw.kind == splash::StreamProblem::TooManyNear;
                if (sw.kind == splash::StreamProblem::UnevenRegions) {
                    caption(sw.title + ": " + sw.body, color::warn);
                    continue;
                }
                const bool fog = sw.kind == splash::StreamProblem::FarPopIn;
                bool fix = false;
                std::string id = "streamwarn" + std::to_string(i);
                scriptLine(id.c_str(), "stream: " + id + " " + sw.title);
                float h = problemCard(id.c_str(), ImVec2(x0, y), x1 - x0, sw.title.c_str(), sw.body.c_str(),
                                      fog ? "Turn fog on" : shorter ? "Shorten draw distance" : "Turn streaming off", &fix);
                y += h + space::sm;
                if (fix && fog) {
                    // The thinnest fog whose far wall is within the draw distance.
                    const uint32_t now = otUsed ? otUsed : splash::kStreamDrawDistance;
                    doc.editSettings([&](splash::SceneSettings& s) {
                        s.fog.enabled = true;
                        s.fog.density = splash::fogDensityWithin(now);
                    });
                } else if (fix && shorter) {
                    const int now = int(otUsed ? otUsed : splash::kStreamDrawDistance);
                    doc.editSettings([&](splash::SceneSettings& s) { s.orderingTableSize = std::max(int(splash::kOtMin), now * 3 / 4); });
                } else if (fix) {
                    doc.editSettings([](splash::SceneSettings& s) { s.streamWorld = false; });
                }
            }
    }

    // Memory card: what MemCard.Save files are called and how the console's
    // memory card screen shows them. Off, the fields stay editable, dimmed.
    {
        const splash::MemCardSettings& mc = set.memCard;
        auto edit = [&](const std::function<void(splash::MemCardSettings&)>& fn) {
            doc.editSettings([&](splash::SceneSettings& s) { fn(s.memCard); });
        };
        // Each field's tip; while saves are off it says so first.
        auto tip = [&](const char* t) { return mc.enabled ? std::string(t) : "Not used: turn on Enable saves first. " + std::string(t); };
        const float stop = y;
        const bool open = section("s_memcard", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::hardDrive, color::textDim, "Memory card",
                                  true, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        ImRect ev = row("lmcenable", "Enable saves",
                        "Pack memory card settings into this scene. Off, the console keeps the last scene's settings. Use the same "
                        "values in every scene.");
        const ImRect mcSw(ImVec2(ev.Min.x, ev.GetCenter().y - 8), ImVec2(ev.Min.x + 30, ev.GetCenter().y + 8));
        nameRect("scene.mcenable", mcSw);
        if (toggle("mcenable", mcSw, mc.enabled))
            edit([](splash::MemCardSettings& m) { m.enabled = !m.enabled; });
        const float dimTop = y;

        static const char* const regions[3] = {"BA", "BE", "BI"};
        int cur = -1;
        for (int i = 0; i < 3; i++)
            if (mc.region == regions[i]) cur = i;
        static const char* const regionNames[3] = {"BA  America", "BE  Europe", "BI  Japan"};
        const std::string shown = cur >= 0 ? regionNames[cur] : mc.region.empty() ? "None" : mc.region + "  (not a BIOS region)";
        int pick = dropdownMenu("mcregion", row("lmcregion", "Region", tip("Starts every save filename.").c_str()), nullptr,
                                shown.c_str(), {regionNames[0], regionNames[1], regionNames[2]}, cur);
        if (pick >= 0 && pick != cur) edit([&](splash::MemCardSettings& m) { m.region = regions[pick]; });

        std::string typed;
        if (textField("mcproduct",
                      row("lmcproduct", "Product code",
                          tip("e.g. SLUS-00000. The save filename is region + product + the Lua key, cut at 20 characters.").c_str()),
                      mc.product, &typed, "SLUS-00000", splash::kMemCardProductMax))
            edit([&](splash::MemCardSettings& m) { m.product = typed; });
        const int room = editor::memCardKeyRoom(mc);
        if (room > 0)
            caption("File " + editor::memCardFilename(mc, "SAVE1") + " for key SAVE1\nKeys keep their first " + std::to_string(room) +
                        " characters.",
                    color::textFaint);
        else
            caption("Region and product fill all 20 characters of the filename, so every key saves to the same file.", color::warn);
        y += space::xs;

        const ImRect titleRow = row("lmctitle", "Save title",
                                    tip("Shown in the console's memory card screen. ASCII only; \" ' - \\ ~ show as ?. MemCard.Save's "
                                        "4th argument overrides it per save.")
                                        .c_str());
        nameRect("scene.mctitle", titleRow);
        if (textField("mctitle", titleRow, mc.title, &typed, "No title", splash::kMemCardTitleMax))
            edit([&](splash::MemCardSettings& m) { m.title = typed; });

        // Icon: up to 3 frames, each drawn 4x as the console shows it, after
        // the shared 16-colour palette.
        static struct {
            std::vector<std::string> icons;
            unsigned assets = ~0u;
            std::filesystem::path root;
            editor::MemCardIcon icon;
        } cache;
        if (cache.icons != mc.icons || cache.assets != doc.assetsId() || cache.root != doc.projectRoot()) {
            cache.icons = mc.icons;
            cache.assets = doc.assetsId();
            cache.root = doc.projectRoot();
            cache.icon = editor::memCardIcon(mc.icons, doc.projectRoot());
        }
        const editor::MemCardIcon& icn = cache.icon;
        const char* iconTip = "16x16 images; 2 or 3 frames animate. All frames share one 16-colour palette. Alpha below 0.5 is "
                              "transparent. Click a frame to pick another image.";
        ImRect iv = row("lmcicon", "Icon", tip(iconTip).c_str());
        const float tile = 4.0f * splash::kMemCardIconSize, gap = 4;
        const float ty = iv.Min.y;
        const int nFrames = int(icn.frames.size());
        for (int i = 0; i < nFrames + (nFrames < int(splash::kMemCardIconsMax) ? 1 : 0); i++) {
            ImRect tr(ImVec2(iv.Min.x + i * (tile + gap), ty), ImVec2(iv.Min.x + i * (tile + gap) + tile, ty + tile));
            ImGui::PushID(i);
            // An image dragged from the Project panel lands on a frame (replacing
            // it) or on Add (a new frame), as on a Texture field (#160).
            ImRect shownTile = tr;
            shownTile.ClipWith(ImRect(dl->GetClipRectMin(), dl->GetClipRectMax()));
            slotTarget(st, static_cast<int>(AssetSlot::MemCardIcon), {}, tr, shownTile, i == nFrames ? -1 : i);
            if (i == nFrames) {
                Hit h = interact("mcadd", tr);
                tooltip(nFrames ? "Add a frame: 2 or 3 frames animate. Pick several images to add them at once." : iconTip);
                dl->AddRectFilled(tr.Min, tr.Max, lerpColor(color::field, color::hover, h.hover), radius::field);
                dl->AddRect(tr.Min, tr.Max, lerpColor(color::border, color::borderStrong, h.hover), radius::field);
                textCentered(dl, ImRect(tr.Min, ImVec2(tr.Max.x, tr.Max.y - 14)), f.medium, type::icon, color::textDim, icon::plus);
                textCentered(dl, ImRect(ImVec2(tr.Min.x, tr.Max.y - 26), ImVec2(tr.Max.x, tr.Max.y - 6)), f.regular, type::caption,
                             color::textFaint, nFrames ? "Add frame" : "Add icon");
                nameRect("scene.mcicon.add", tr);
                if (h.clicked) pickAsset(AssetSlot::MemCardIcon, {}, -1);
            } else {
                const editor::MemCardIcon::Frame& fr = icn.frames[size_t(i)];
                Hit h = interact("mcframe", tr);
                const std::string ft = "Frame " + std::to_string(i + 1) + ": " + fr.path +
                                       (fr.error.empty() ? "" : " (" + fr.error + ")") + ". Click to pick another image.";
                tooltip(ft.c_str());
                // Transparent texels show a checkerboard, as in image editors.
                for (int cy = 0; cy < 4; cy++)
                    for (int cx = 0; cx < 4; cx++)
                        dl->AddRectFilled(tr.Min + ImVec2(cx * 16.f, cy * 16.f), tr.Min + ImVec2(cx * 16.f + 16, cy * 16.f + 16),
                                          (cx + cy) % 2 ? rgb(0x2a2f39) : rgb(0x1f232b));
                if (!fr.rgba.empty()) {
                    const int n = splash::kMemCardIconSize;
                    for (int py = 0; py < n; py++)
                        for (int px = 0; px < n; px++) {
                            const ImU32 c = fr.rgba[size_t(py) * n + px];
                            if (c) dl->AddRectFilled(tr.Min + ImVec2(px * 4.f, py * 4.f), tr.Min + ImVec2(px * 4.f + 4, py * 4.f + 4), c);
                        }
                } else {
                    textCentered(dl, tr, f.medium, type::icon, color::warn, icon::warning);
                }
                dl->AddRect(tr.Min, tr.Max,
                            !fr.error.empty() ? color::warn : lerpColor(color::border, color::borderStrong, h.hover), radius::field);
                // The file fields' right-click menu; its Clear takes the frame out, as the x under it does.
                const std::string mcName = "scene.mcicon." + std::to_string(i);
                nameRect(mcName, tr);
                const AssetAction ma = assetMenu("mcframe", tr, h.hovered, mcName.c_str(), !fr.path.empty());
                if (h.clicked || assetAction(st, doc, ma, mcName.c_str(), static_cast<int>(AssetSlot::MemCardIcon), {}, i))
                    pickAsset(AssetSlot::MemCardIcon, {}, i);
                // Under it: its number and a button that takes it out.
                const float ly = tr.Max.y + 2;
                text(dl, ImVec2(tr.Min.x + 2, ly + 2), f.regular, type::caption, color::textFaint, std::to_string(i + 1).c_str());
                const std::string rt = "Remove frame " + std::to_string(i + 1);
                if (iconButton("mcremove", ImRect(ImVec2(tr.Max.x - 18, ly), ImVec2(tr.Max.x, ly + 18)), icon::x, false, rt.c_str()))
                    edit([&](splash::MemCardSettings& m) {
                        if (size_t(i) < m.icons.size()) m.icons.erase(m.icons.begin() + i);
                    });
            }
            ImGui::PopID();
        }
        y = ty + tile + 22 + space::xs;
        if (nFrames)
            caption(nFrames == 1 ? "1 frame: still" : std::to_string(nFrames) + " frames: animated", color::textFaint);
        if (icn.colors > icn.paletteColors)
            caption("The frames use " + std::to_string(icn.colors) + " colours and share a palette of " +
                        std::to_string(icn.paletteColors) + (icn.paletteColors == 15 ? " (one more is transparent)" : "") +
                        ", so close colours merge. The frames above show the result.",
                    color::warn);
        y += space::xs;
        // Off: dimmed like other settings that do nothing yet, still editable.
        if (!mc.enabled) dl->AddRectFilled(ImVec2(x0 + space::sm, dimTop), ImVec2(x1 - space::sm, y), rgb(0x1b1e24, 150));
        if (!open) {
            ImGui::PopClipRect();
            y = stop + 34 + space::md;
        } else {
            dl->AddRect(ImVec2(x0, stop), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
            y += space::sm + space::md;
        }

        // What the export would refuse or warn about, each with its fix.
        if (mc.enabled) {
            auto problemAt = [&](const std::string& id, const std::string& title, const std::string& body, const char* fixLabel) {
                bool fix = false;
                float h = problemCard(id.c_str(), ImVec2(x0, y), x1 - x0, title.c_str(), body.c_str(), fixLabel, &fix);
                y += h + space::sm;
                return fix;
            };
            for (int i = 0; i < nFrames; i++) {
                const editor::MemCardIcon::Frame& fr = icn.frames[size_t(i)];
                if (fr.error.empty()) continue;
                const bool missing = fr.error == "not found";
                const std::string title = "Icon frame " + std::to_string(i + 1) + (missing ? " not found" : " can't be used");
                const std::string body =
                    missing ? fr.path + " is not in the project. The export stops until it is found or replaced."
                    : fr.width ? fr.path + " is " + std::to_string(fr.width) + "x" + std::to_string(fr.height) +
                                     ", the BIOS icon is 16x16: resize it or pick another image. The export stops until then."
                               : fr.path + ": " + fr.error + ". The export stops until it is replaced.";
                if (problemAt("mcframefix" + std::to_string(i), title, body, missing ? "Locate file" : "Pick another image"))
                    pickAsset(AssetSlot::MemCardIcon, {}, i);
            }
            const std::vector<editor::MemCardProblem> problems = editor::memCardProblems(mc);
            for (size_t i = 0; i < problems.size(); i++) {
                const editor::MemCardProblem& p = problems[i];
                const std::string body = p.error ? p.body + ". The export stops until it is fixed." : p.body + ".";
                if (p.fix == editor::MemCardFix::None) {
                    caption(body, p.error ? color::bad : color::warn);
                    continue;
                }
                if (!problemAt("mcfix" + std::to_string(i), p.title, body, p.fixLabel)) continue;
                if (p.fix == editor::MemCardFix::AddIcon) pickAsset(AssetSlot::MemCardIcon, {}, -1);
                else edit([&](splash::MemCardSettings& m) { editor::applyMemCardFix(m, p.fix, doc.sceneStem()); });
            }
        }
    }

    // Network: the id two consoles compare before they link (empty, the
    // engine derives one from the scene index and object count; one click
    // locks it to the scene's name), then how many consoles Play boots and
    // whether 2 go through the relay: the Players list's own settings.
    {
        const float stop = y;
        const bool open = section("s_network", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::globe, color::textDim, "Network",
                                  true, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        const ImRect idRow = row("lnetid", "Network id",
                                 "Consoles linked with Net.Connect only connect when their scenes have the same id. Name the scene "
                                 "here to keep the id stable between builds.");
        nameRect("scene.netid", idRow);
        std::string typed;
        if (textField("netid", idRow, set.networkId, &typed, "Derived from the scene"))
            doc.editSettings([&](splash::SceneSettings& s) { s.networkId = typed; });
        const uint32_t hash = splash::hashSceneId(set.networkId);
        char hex[16];
        std::snprintf(hex, sizeof hex, "0x%08X", unsigned(hash));
        scriptLine("network", set.networkId.empty() ? std::string("network: derived")
                                                     : "network: locked " + set.networkId + " hash " + hex);
        if (set.networkId.empty()) {
            caption("Derived at run time: it changes when objects are added, so consoles running different builds may not "
                    "connect.",
                    color::textFaint);
            // One click locks it to the scene's name: stable, and the same on every build of it.
            const std::string stem = doc.sceneStem();
            const std::string label = "Use \"" + stem + "\"";
            const std::string tip = "Sets the Network id to the scene's name, " + stem + ". Ctrl+Z puts it back.";
            if (!stem.empty() && button("scene.netid.fill", ImVec2(x0 + space::sm + lw, y), icon::lock, label.c_str(), ButtonKind::Secondary,
                                        nullptr, tip.c_str()))
                doc.editSettings([stem](splash::SceneSettings& s) { s.networkId = stem; });
            if (!stem.empty()) y += size::field + 6 + space::xs;
        } else
            caption(std::string("Locked: hash ") + hex + ".", color::good);

        // Play's consoles: the Players list (toolbar), saved for this user, not in the scene.
        y += space::sm;
        State::Play& play = st.play;
        const ImRect playersRow = row("lnetplayers", "Play boots",
                                      "How many consoles Play starts for this scene's network code: the toolbar's Players list. "
                                      "Saved for you in the editor's settings, not in the scene.");
        nameRect("scene.players", playersRow);
        std::vector<std::string> counts;
        for (int n = 1; n <= editor::kMaxPlayers; ++n)
            counts.push_back(n == 1 ? std::string("1 Console") : n == 2 ? std::string("2 Linked Consoles") : std::to_string(n) + " Consoles");
        std::vector<const char*> countItems;
        for (const std::string& c : counts) countItems.push_back(c.c_str());
        const int cur = std::clamp(play.tools.players, 1, editor::kMaxPlayers) - 1;
        const int pickPlayers = dropdownMenu("scene.players", playersRow, icon::users, countItems[size_t(cur)], countItems, cur);
        if (pickPlayers >= 0 && pickPlayers != cur) setPlayers(st, pickPlayers + 1);
        const ImRect relayRow = row("lnetrelay", "Relay",
                                    "Route 2 consoles through the editor's relay instead of linking them directly: the Players "
                                    "list's Use the Relay for 2 Consoles. 3 or more always use it.");
        {
            // 3 or more have no choice: no switch then, only what happens.
            float tx = relayRow.Min.x;
            if (play.tools.players < 3) {
                const ImRect relaySw(ImVec2(relayRow.Min.x, relayRow.GetCenter().y - 8), ImVec2(relayRow.Min.x + 30, relayRow.GetCenter().y + 8));
                nameRect("scene.relay", relaySw);
                if (toggle("scene.relay", relaySw, play.tools.relay)) setRelay(st, !play.tools.relay);
                tx = relaySw.Max.x + space::sm;
            }
            const char* what = play.tools.players >= 3 ? "Always, for 3 or more consoles" : "Use it for 2 consoles";
            const float ty = relayRow.GetCenter().y - measure(f.regular, type::caption, what).y * 0.5f;
            text(dl, ImVec2(tx, ty), f.regular, type::caption, editor::usesRelay(play.tools) ? color::textDim : color::textFaint, what);
        }
        caption("2 consoles link directly, 3 or more through the relay.", color::textFaint);
        scriptLine("scene.play", "scene: play " + std::to_string(play.tools.players) + (play.tools.relay ? " relay on" : " relay off") +
                                     (editor::usesRelay(play.tools) ? " via relay" : ""));
        y += space::xs;
        if (!open) {
            ImGui::PopClipRect();
            y = stop + 34 + space::md;
        } else {
            dl->AddRect(ImVec2(x0, stop), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
            y += space::sm + space::md;
        }
    }

    // Controllers: what Play plugs in for each player, and the multitaps.
    // Saved for this user with the Players list, not in the scene; the
    // exported game reads what is plugged in.
    {
        const float stop = y;
        const bool open = section("s_controllers", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::gamepad, color::textDim,
                                  "Controllers", true, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        const editor::PlayInput pi = st.play.tools.input;
        std::string line = "scene: controllers";
        for (int port = 0; port < 2; ++port) {
            const std::string id = "scene.multitap." + std::to_string(port + 1);
            const std::string label = "Multitap " + std::to_string(port + 1);
            const std::string tip = "Play plugs a multitap into port " + std::to_string(port + 1) + ", for players " +
                                    (port ? "6 to 8" : "3 to 5") + " in its slots B to D.";
            const ImRect tapRow = row(("ltap" + std::to_string(port)).c_str(), label.c_str(), tip.c_str());
            const ImRect sw(ImVec2(tapRow.Min.x, tapRow.GetCenter().y - 8), ImVec2(tapRow.Min.x + 30, tapRow.GetCenter().y + 8));
            nameRect(id, sw);
            if (toggle(id.c_str(), sw, pi.multitap[size_t(port)]))
            {
                editor::PlayInput next = pi;
                next.multitap[size_t(port)] = !next.multitap[size_t(port)];
                setPlayInput(st, next);
            }
            const char* what = port ? "Port 2: players 6, 7 and 8" : "Port 1: players 3, 4 and 5";
            const float ty = tapRow.GetCenter().y - measure(f.regular, type::caption, what).y * 0.5f;
            text(dl, ImVec2(sw.Max.x + space::sm, ty), f.regular, type::caption,
                 pi.multitap[size_t(port)] ? color::textDim : color::textFaint, what);
            line += std::string(" tap") + char('1' + port) + (pi.multitap[size_t(port)] ? " on" : " off");
        }
        static const char* const kDeviceNames[] = {"Pad", "Analog pad", "Mouse", "None"};
        for (int p = 1; p <= editor::kPlayInputPlayers; ++p) {
            // A multitap slot is there only with its tap, and holds a pad or nothing.
            const bool slot = p >= 3;
            if (slot && !pi.multitap[p <= 5 ? 0 : 1]) continue;
            const std::string id = "scene.playdevice." + std::to_string(p);
            const std::string label = "Player " + std::to_string(p);
            const std::string tip = slot ? "What Play plugs into this multitap slot: a pad, fed by a gamepad, or nothing."
                                         : "What Play plugs into port " + std::to_string(p) +
                                               ": a pad or an analog pad, fed by the keyboard and gamepads, a mouse, fed by "
                                               "the host mouse over the Game view, or nothing.";
            const ImRect devRow = row(("lplay" + std::to_string(p)).c_str(), label.c_str(), tip.c_str());
            nameRect(id, devRow);
            std::vector<const char*> items(kDeviceNames, kDeviceNames + 4);
            if (slot) items = {"Pad", "None"};
            const editor::PlayDevice d = pi.device[size_t(p - 1)];
            int cur = int(d);
            if (slot) cur = d == editor::PlayDevice::None ? 1 : 0;
            const int pick = dropdownMenu(id.c_str(), devRow, icon::gamepad, items[size_t(cur)], items, cur);
            if (pick >= 0 && pick != cur) {
                editor::PlayInput next = pi;
                next.device[size_t(p - 1)] = slot ? (pick ? editor::PlayDevice::None : editor::PlayDevice::Pad) : editor::PlayDevice(pick);
                setPlayInput(st, next);
            }
            line += " p" + std::to_string(p) + " " + editor::playDeviceName(d);
        }
        caption("Only Play plugs these in, saved for you in the editor's settings; the exported game reads whatever is in "
                "the console's ports.",
                color::textFaint);
        scriptLine("scene.controllers", line);
        y += space::xs;
        if (!open) {
            ImGui::PopClipRect();
            y = stop + 34 + space::md;
        } else {
            dl->AddRect(ImVec2(x0, stop), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
            y += space::sm + space::md;
        }
    }

    spriteSheetsSection(st, dl, doc, x0, x1, y, lw, row, caption);
    tilemapSection(st, dl, doc, x0, x1, y, lw, row, caption);

    const char* hint = "Pick an object in the Scene panel to edit it.";
    ImVec2 hs = measure(f.regular, type::label, hint);
    text(dl, ImVec2((r.Min.x + r.Max.x - hs.x) * 0.5f, std::max(y + space::lg, r.Max.y - space::xl - hs.y)), f.regular, type::label,
         color::textFaint, hint);
    ImGui::PopClipRect();

    const float content = y + space::lg + hs.y + space::xl - (top0 - scroll), view = r.Max.y - top0;
    const float maxScroll = std::max(0.0f, content - view);
    if (maxScroll > 0 && ImGui::IsMouseHoveringRect(r.Min, r.Max) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
        scroll -= ImGui::GetIO().MouseWheel * 48.0f;
    scroll = std::clamp(scroll, 0.0f, maxScroll);
    if (maxScroll > 0) {
        // A thin bar at the right edge: where the view sits in the settings.
        const float h = view * view / content, t = top0 + (view - h) * (scroll / maxScroll);
        dl->AddRectFilled(ImVec2(r.Max.x - 5, t + 2), ImVec2(r.Max.x - 2, t + h - 2), rgb(0xffffff, 40), 2);
    }
}

}  // namespace mockup
