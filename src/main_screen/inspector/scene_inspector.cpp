#include "main_screen/inspector/scene_sections/scene_sections.h"
#include "main_screen/main_screen_internal.h"
#include "main_screen/project_settings/sections.hh"

namespace mainscreen {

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
    // What the settings sections below read and advance (scene_sections/scene_sections.h).
    SceneInspector cx{.st = st,
                      .dl = dl,
                      .y = y,
                      .doc = doc,
                      .f = f,
                      .x0 = x0,
                      .x1 = x1,
                      .set = set,
                      .stats = stats,
                      .lw = lw,
                      .row = row,
                      .caption = caption};

    // The scene's own script: onSceneCreationStart/End and anything scene-wide.
    sceneScriptSection(cx);

    // Cutscenes and animations, each with Edit in timeline.
    sceneTimelinesSection(cx);

    // Fog, GTE scaling and scene type: what the old exporter inspector had.
    sceneFogSection(cx);

    // The loading screen: one of the scene's UI canvases, shown by psxsplash
    // while the scene loads and left out of the scene itself.
    loadingScreenSection(cx);

    // The project's sound banks this scene loads with it (Project Settings).
    sceneSoundBanksSection(cx);

    float top = y;
    // Closed, the body runs under an empty clip rect (see the object inspector's fold).
    const bool renderOpen = section("s_render", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::cpu, color::textDim,
                                    "Render buffers", true, true, false);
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
        FieldEdit fe = numberField((std::string(b.id) + "f").c_str(), field, shown.c_str(), over ? b.unit : "auto", 0,
                                   nullptr, &v);
        if (fe.changed) {
            int n = std::max(1, int(std::lround(v)));
            doc.editSettings([&](splash::SceneSettings& s) { s.*b.field = n; }, b.id);
        }
        if (fe.done) doc.endMerge();
        if (over) {
            if (iconButton((std::string(b.id) + "r").c_str(),
                           ImRect(ImVec2(vr.Max.x - 24, vr.Min.y + 4), ImVec2(vr.Max.x, vr.Max.y - 4)), icon::undo,
                           false, "Size automatically again"))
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
            "Depth slots the renderer sorts triangles into, back to front. One slot per depth step, so this is also "
            "how far "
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
        std::string s =
            "In Play: farthest drawn at " + std::to_string(peak->depth) + " (" + metres(uint32_t(peak->depth)) + ")";
        if (past)
            s += fogInside ? ", past the table. The fog hides everything that far, so nothing is lost."
                           : ", past the table: triangles wholly beyond it are not drawn.";
        caption(s, past && !fogInside ? color::warn : color::accentHover);
    }
    const uint32_t buAuto = stats ? stats->bumpAllocatorAuto : 0, buUsed = stats ? stats->bumpAllocatorSize : 0;
    buffer({"bump", "Primitive buffer",
            "Bytes of GPU commands one frame can build: every triangle drawn, plus sprites and text. When it runs out, "
            "the triangles that do not fit are not drawn (Play counts them); sprites, text and effects that do not fit "
            "stop "
            "the game with \"Out of memory\". Larger costs twice its size in RAM, one per frame being drawn. "
            "psxsplash calls it the bump allocator. Auto has room for every triangle of a small scene, and for half of "
            "what a larger "
            "one has over 64 KB, as a view seldom shows a whole level.",
            "bytes", set.bumpAllocatorSize, buAuto, buUsed, &splash::SceneSettings::bumpAllocatorSize});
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
    if (stats)
        caption(kb(stats->rendererBytes()) + " KB of RAM for both, double-buffered", color::textFaint);
    else
        caption("Sizes appear once the scene exports.", color::textFaint);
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
            caption(
                boot ? "Boot scene: psxsplash allocates these once, from this scene, so Play and Export raise them to "
                       "the "
                       "largest any scene of the build needs."
                     : "psxsplash keeps the boot scene's buffers for every scene; Play and Export raise those to fit "
                       "this one.",
                color::textFaint);
        }
    }
    endSectionCard(dl, renderOpen, x0, x1, top, y);

    // The exported BVH, which psxsplash culls static geometry with. Its
    // boxes can be drawn in the viewport, down to a chosen depth.
    bvhSection(cx);

    // The nav bake: its regions and portals, drawn in the viewport, with the
    // selected region's floor, room, surface and neighbours. Every line has
    // its space from the first frame, so nothing moves when the export lands.
    navBakeSection(cx);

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
    if (set.bumpAllocatorSize > 0 && buAuto && buUsed < buAuto)
        warn("bumpwarn", "Primitive buffer may run out",
             "Auto would be " + std::to_string(buAuto) + " bytes. With " + std::to_string(buUsed) +
                 ", a busy frame leaves triangles out, and sprites, text and effects that do not fit stop the game. "
                 "Play the scene "
                 "to see what a frame really uses.",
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
            std::function<void(const std::vector<splash::Object>&)> walk =
                [&](const std::vector<splash::Object>& objs) {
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
        ImRect v =
            row("lstream", "Stream world",
                "For worlds bigger than RAM. Scenery far from the camera stays on the disc and loads while the player "
                "moves; anything a script, animation or interaction can reach stays loaded. The world is split into "
                "regions automatically, and big meshes are cut at region edges.");
        if (toggle("streamworld",
                   ImRect(ImVec2(v.Min.x, v.GetCenter().y - 8), ImVec2(v.Min.x + 30, v.GetCenter().y + 8)),
                   set.streamWorld))
            doc.editSettings([](splash::SceneSettings& s) { s.streamWorld = !s.streamWorld; });
        y += space::xs;
        if (!set.streamWorld) {
            caption("Off: the whole scene loads into RAM at once.", color::textFaint);
        } else if (!stats) {
            caption("Regions appear once the scene exports.", color::textFaint);
        } else if (stats->streamRegions) {
            caption(std::to_string(stats->streamRegions) + " regions of about " +
                        metres(uint32_t(stats->streamRegionSize)) + ", " + std::to_string(stats->streamedObjects) +
                        " objects stream" +
                        (stats->streamSplitObjects ? " (" + std::to_string(stats->streamSplitObjects) + " cut pieces)"
                                                   : std::string()),
                    color::textFaint);
            caption("Loads scenery within " + metres(uint32_t(stats->streamLoadRadius)) + " of the camera",
                    color::textFaint);
            caption(std::to_string(stats->streamSlots) + " slots of " + kb(stats->streamSlotBytes) +
                        " KB = " + kb(stats->streamPoolBytes()) + " KB of RAM while playing",
                    color::textFaint);
            const long long saved = stats->streamRamSaved();
            if (saved > 0) caption("Saves " + kb(size_t(saved)) + " KB of RAM", color::accentHover);
        }
        endSectionCard(dl, open, x0, x1, stop, y);
        if (set.streamWorld && stats)
            for (size_t i = 0; i < stats->streamWarnings.size(); i++) {
                const splash::StreamWarning& sw = stats->streamWarnings[i];
                const bool shorter =
                    sw.kind == splash::StreamProblem::LargeRegion || sw.kind == splash::StreamProblem::TooManyNear;
                if (sw.kind == splash::StreamProblem::UnevenRegions) {
                    caption(sw.title + ": " + sw.body, color::warn);
                    continue;
                }
                const bool fog = sw.kind == splash::StreamProblem::FarPopIn;
                bool fix = false;
                std::string id = "streamwarn" + std::to_string(i);
                scriptLine(id.c_str(), "stream: " + id + " " + sw.title);
                float h = problemCard(id.c_str(), ImVec2(x0, y), x1 - x0, sw.title.c_str(), sw.body.c_str(),
                                      fog       ? "Turn fog on"
                                      : shorter ? "Shorten draw distance"
                                                : "Turn streaming off",
                                      &fix);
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
                    doc.editSettings([&](splash::SceneSettings& s) {
                        s.orderingTableSize = std::max(int(splash::kOtMin), now * 3 / 4);
                    });
                } else if (fix) {
                    doc.editSettings([](splash::SceneSettings& s) { s.streamWorld = false; });
                }
            }
    }

    // Memory card: what MemCard.Save files are called and how the console's
    // memory card screen shows them. Off, the fields stay editable, dimmed.
    memoryCardSection(cx);

    // Network: the id two consoles compare before they link (empty, the
    // engine derives one from the scene index and object count; one click
    // locks it to the scene's name), then how many consoles Play boots and
    // whether 2 go through the relay: the Players list's own settings.
    networkSection(cx);

    // Controllers: what Play plugs in for each player, and the multitaps.
    // Saved for this user with the Players list, not in the scene; the
    // exported game reads what is plugged in.
    controllersSection(cx);

    spriteSheetsSection(st, dl, doc, x0, x1, y, lw, row, caption);
    tilemapSection(st, dl, doc, x0, x1, y, lw, row, caption);

    const char* hint = "Pick an object in the Scene panel to edit it.";
    ImVec2 hs = measure(f.regular, type::label, hint);
    text(dl, ImVec2((r.Min.x + r.Max.x - hs.x) * 0.5f, std::max(y + space::lg, r.Max.y - space::xl - hs.y)), f.regular,
         type::label, color::textFaint, hint);
    ImGui::PopClipRect();

    scrollPanelBody(dl, r, top0, y + space::lg + hs.y + space::xl - (top0 - scroll), scroll);
}

}  // namespace mainscreen
