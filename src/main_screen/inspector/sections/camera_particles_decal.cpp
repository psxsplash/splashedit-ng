#include "main_screen/inspector/sections/sections.h"

namespace mainscreen {

void fixedCameraSection(ObjectInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& path = cx.path;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& sectionEnd = cx.sectionEnd;
    auto& report = cx.report;
    auto& toggleRow = cx.toggleRow;
    auto& compSection = cx.compSection;
    auto& number = cx.number;
    if (o->fixedCamera) {
        const splash::FixedCameraComponent fc = *o->fixedCamera;
        const std::string name = o->name;
        top = y;
        compSection("s_fixedcam", editor::ComponentKind::FixedCamera);
        const float fov = splash::fovForH(fc.h);
        number(
            "fcfov", "Field of view",
            "How tall the view is, in degrees (stored as the projection distance H; 90 is H 120).", fov, "deg", "fcfov",
            10, 170, [](splash::Object& ob, float v) { ob.fixedCamera->h = splash::hForFov(v); }, 1);
        number(
            "fclayers", "Layers",
            "Depth slices per 16x16 tile of the bake, 0 to 8 (0: the image only). A tile's pixels within half a metre "
            "of "
            "each other are one slice, drawn at its nearest depth, so a character farther away passes behind it. Over "
            "this "
            "many, the closest slices merge. More take more VRAM and sprites.",
            float(fc.layers), "", "fclayers", 0, float(splash::kFixedCameraMaxLayers),
            [](splash::Object& ob, float v) { ob.fixedCamera->layers = int(std::lround(v)); }, 0);
        const int dCur = fc.bitDepth == splash::BitDepth::Bpp8 ? 1 : 0;
        const int dPick = dropdownMenu(
            "fcdepth",
            row("lfcdepth", "Bit depth", "16 bpp keeps every colour; 8 bpp takes half the VRAM, 256 colours per tile."),
            icon::image, dCur ? "8 bpp" : "16 bpp", {"16 bpp", "8 bpp"}, dCur);
        if (dPick >= 0 && dPick != dCur)
            doc.edit(path, [dPick](splash::Object& ob) {
                ob.fixedCamera->bitDepth = dPick ? splash::BitDepth::Bpp8 : splash::BitDepth::Bpp16;
            });
        const int qCur = fc.quality == splash::BakeQuality::Full ? 0 : 1;
        const ImRect qRow =
            row("lfcquality", "Bake quality",
                "Full: lit per pixel by every light, with soft shadows, rendered four times larger and filtered down. "
                "PS1 look: drawn as the Scene view draws it, lit at the corners of each triangle as the console does.");
        nameRect("obj.fcquality", qRow);  // its items are fcquality/<label>
        const int qPick =
            dropdownMenu("fcquality", qRow, icon::image, qCur ? "PS1 look" : "Full", {"Full", "PS1 look"}, qCur);
        if (qPick >= 0 && qPick != qCur)
            doc.edit(path, [qPick](splash::Object& ob) {
                ob.fixedCamera->quality = qPick ? splash::BakeQuality::Ps1 : splash::BakeQuality::Full;
            });
        const std::string startTip =
            "On, the game starts on this background. Lua: Background.Show(\"" + name + "\") and Background.Hide().";
        toggleRow("fcstart", "Show at start", startTip.c_str(), fc.showAtStart,
                  [](splash::Object& ob) { ob.fixedCamera->showAtStart = !ob.fixedCamera->showAtStart; });
        float bw = 0;
        const ImVec2 bat(x0 + space::sm, y + space::xs);
        if (button(
                "fcbake", bat, icon::image, "Bake", ButtonKind::Primary, &bw,
                "Renders this camera's view into the background image and its depth layers, from the static meshes."))
            st.bakeRequest = path;
        if (button("fclook", bat + ImVec2(bw + space::sm, 0), icon::eye, "Look through", ButtonKind::Secondary, nullptr,
                   "Puts the viewport camera where this camera is, looking the same way."))
            st.lookThrough = path;
        y += size::field + 6 + space::xs + space::sm;

        // What the bake is, from its file, and whether the scene moved on since.
        std::string line = "Not baked yet: press Bake";
        ImU32 tone = color::textFaint;
        std::string thumbFile;
        std::error_code bakeEc;
        if (!fc.bake.empty() && !std::filesystem::exists(doc.resolve(fc.bake), bakeEc)) {
            line = "Not baked yet (" + fc.bake + " is missing): press Bake";
        } else if (!fc.bake.empty()) {
            try {
                const splash::BgBake b = splash::readBake(doc.resolve(fc.bake));
                line = "Baked";
                // What the last export made of it: layer tiles and VRAM.
                if (const std::optional<splash::ExportResult>& res = st.live.result(); res)
                    for (const splash::ExportStats::BackgroundInfo& bi : res->stats.backgroundInfo)
                        if (bi.object == name)
                            line += ", " + std::to_string(bi.layerTiles) + " layer tiles, " +
                                    std::to_string((bi.vramBytes + 1023) / 1024) + " KB VRAM (" +
                                    std::to_string((bi.vramBytes * 100 + 524288) / 1048576) + "% of it)" +
                                    (bi.droppedTiles ? ", " + std::to_string(bi.droppedTiles) + " over the limit"
                                                     : std::string());
                if (b.tops.empty()) line += "; bake again and the tops of tables hide who is behind them";
                tone = color::textDim;
                thumbFile = (std::filesystem::path(fc.bake).parent_path() / b.image).generic_string();
            } catch (const std::exception& ex) {
                line = std::string("Bake unreadable: ") + ex.what();
                tone = color::bad;
            }
            if (const std::optional<splash::ExportResult>& res = st.live.result(); res)
                for (const std::string& w : res->warnings)
                    if (w.rfind("Fixed camera '" + name + "': the scene changed", 0) == 0) {
                        line += "; the scene changed since, bake again";
                        tone = color::warn;
                    }
        }
        if (!st.bakeStatus.empty() && st.bakeStatus.rfind("bake failed", 0) == 0) {
            line = st.bakeStatus;
            tone = color::bad;
        }
        {
            const float tx = x0 + space::sm, w = x1 - space::sm - tx;
            const ImVec2 at(tx, y);
            const ImVec2 ts = f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, line.c_str());
            dl->AddText(f.regular, type::caption, at, tone, line.c_str(), nullptr, w);
            nameRect("obj.fcstatus", ImRect(at, at + ts));
            y += ts.y + space::sm;
        }
        // Static meshes the bake leaves 3D because a script names them.
        if (const std::optional<splash::ExportResult>& res = st.live.result(); res)
            for (const splash::ExportStats::BackgroundInfo& bi : res->stats.backgroundInfo)
                if (bi.object == name && !bi.keptForScripts.empty()) {
                    std::string kept;
                    for (const auto& [obj, script] : bi.keptForScripts)
                        kept += (kept.empty() ? "" : ", ") + obj + " (named in " +
                                std::filesystem::path(script).filename().string() + ")";
                    kept = "Kept 3D, a script can move them: " + kept;
                    const float tx = x0 + space::sm, w = x1 - space::sm - tx;
                    const ImVec2 at(tx, y);
                    const ImVec2 ts = f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, kept.c_str());
                    dl->AddText(f.regular, type::caption, at, color::textDim, kept.c_str(), nullptr, w);
                    nameRect("obj.fckept", ImRect(at, at + ts));
                    y += ts.y + space::sm;
                    report("fixedcamkept", "fixedcam: " + name + " " + kept);
                }
        if (!thumbFile.empty()) {
            BakeThumbView tv = bakeThumb(st, doc, thumbFile);
            if (tv.tex) {
                const float w = x1 - x0 - space::sm * 2, h = w * 0.75f;
                const ImRect tr(ImVec2(x0 + space::sm, y), ImVec2(x0 + space::sm + w, y + h));
                ui::addTextureImage(dl, (ImTextureID)(intptr_t)tv.tex, tr.Min, tr.Max);
                nameRect("obj.fcthumb", tr);
                y += h + space::sm;
            }
        }
        report("fixedcam", "fixedcam: " + name + " h " + std::to_string(fc.h) + " fov " + fmtShort(fov, 1) +
                               " layers " + std::to_string(fc.layers) + " bpp " + std::to_string(int(fc.bitDepth)) +
                               " quality " + (fc.quality == splash::BakeQuality::Full ? "full" : "ps1") + " start " +
                               (fc.showAtStart ? "on" : "off") + " bake " +
                               (fc.bake.empty() ? std::string("none") : fc.bake) + " status " + line);
        sectionEnd(top);
    }
}

void particlesSection(ObjectInspector& cx) {
    auto& dl = cx.dl;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& path = cx.path;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& sectionEnd = cx.sectionEnd;
    auto& commit = cx.commit;
    auto& report = cx.report;
    auto& toggleRow = cx.toggleRow;
    auto& compSection = cx.compSection;
    auto& number = cx.number;
    auto& nameVec3 = cx.nameVec3;
    if (o->particles) {
        const splash::ParticleEmitterComponent pe = *o->particles;
        const std::string name = o->name;
        top = y;
        compSection("s_particles", editor::ComponentKind::Particles);
        auto caption = [&](const std::string& id, const std::string& t, ImU32 col) {
            namedCaption(dl, f, x0, x1, y, id, t, col);
        };
        const std::vector<splash::SpriteSheet>& sheets = doc.scene().spriteSheets;
        const auto sit = std::find_if(sheets.begin(), sheets.end(),
                                      [&](const splash::SpriteSheet& s) { return s.name == pe.sheet; });
        // Plays this emitter in the Scene view, hidden emitters or not (#525).
        if (sit != sheets.end()) {
            using Ask = State::ParticleAsk;
            const ImRect rr = row(
                "lptpreview", "Preview",
                "Plays this emitter in the Scene view as the console would, even with the view's particles hidden.");
            const ImVec2 at(rr.Min.x, rr.GetCenter().y - (size::field + 6) * 0.5f);
            const bool on = cx.st.particlesAsked.count(name) > 0;
            float bw = 0;
            if (button(
                    "ptplay", at, on ? icon::square : icon::play, on ? "Stop" : "Play", ButtonKind::Secondary, &bw,
                    on ? "Stop emitting; the particles already out live on to their end." : "Play it from its start."))
                cx.st.particleAsk = {name, on ? Ask::Stop : Ask::Play};
            nameRect("obj.ptplay", ImRect(at, at + ImVec2(bw, size::field + 6)));
            if (pe.burst > 0) {
                const ImVec2 bat = at + ImVec2(bw + space::sm, 0);
                const std::string tip =
                    "Spawn its Burst of " + std::to_string(pe.burst) + " at once, over what is already out.";
                if (button("ptburstnow", bat, icon::zap, "Burst", ButtonKind::Secondary, &bw, tip.c_str()))
                    cx.st.particleAsk = {name, Ask::Burst};
                nameRect("obj.ptburstnow", ImRect(bat, bat + ImVec2(bw, size::field + 6)));
            }
            y += 6;
        }
        {
            std::vector<const char*> items;
            int at = -1;
            for (size_t i = 0; i < sheets.size(); i++) {
                if (sheets[i].name == pe.sheet) at = int(i);
                items.push_back(sheets[i].name.c_str());
            }
            const std::string shown = pe.sheet.empty() ? std::string("None")
                                      : at < 0         ? pe.sheet + "  (no such sheet)"
                                                       : pe.sheet;
            const ImRect rr = row("lptsheet", "Sprite sheet",
                                  "The scene sprite sheet the particles are cut from (Scene > Sprite sheets).");
            nameRect("obj.ptsheet", rr);
            const int pick = dropdownMenu("ptsheet", rr, icon::image, shown.c_str(), items, at);
            if (pick >= 0 && pick != at) {
                const std::string sn = sheets[size_t(pick)].name;
                doc.edit(path, [sn](splash::Object& ob) {
                    ob.particles->sheet = sn;
                    ob.particles->anim.clear();
                });
            }
        }
        if (sit != sheets.end()) {
            std::vector<std::string> labels{"Still cell"};
            int at = pe.anim.empty() ? 0 : -1;
            for (const splash::SpriteAnim& a : sit->anims) {
                if (a.name == pe.anim) at = int(labels.size());
                labels.push_back(a.name);
            }
            std::vector<const char*> items;
            for (const std::string& l : labels) items.push_back(l.c_str());
            const std::string shown = pe.anim.empty() ? std::string("Still cell")
                                      : at < 0        ? pe.anim + "  (no such animation)"
                                                      : pe.anim;
            const ImRect rr =
                row("lptanim", "Animation",
                    "Played over each particle's life from its birth; a still cell shows the Cell below.");
            nameRect("obj.ptanim", rr);
            const int pick = dropdownMenu("ptanim", rr, icon::play, shown.c_str(), items, at);
            if (pick >= 0 && pick != at) {
                const std::string an = pick == 0 ? std::string() : labels[size_t(pick)];
                doc.edit(path, [an](splash::Object& ob) { ob.particles->anim = an; });
            }
        }
        if (pe.anim.empty())
            number(
                "ptcell", "Cell", "The sheet cell each particle shows, row by row from 0.", float(pe.cell), "",
                "ptcell", 0, 255, [](splash::Object& ob, float v) { ob.particles->cell = int(std::lround(v)); }, 0);
        number("ptrate", "Rate", "Particles spawned a second while it plays (0: only the burst).", pe.rate, "/s",
               "ptrate", 0, 600, [](splash::Object& ob, float v) { ob.particles->rate = v; });
        number(
            "ptburst", "Burst", "Particles spawned at once when it starts (Particles.Play).", float(pe.burst), "",
            "ptburst", 0, float(splash::particles::kMaxPerEmitter),
            [](splash::Object& ob, float v) { ob.particles->burst = int(std::lround(v)); }, 0);
        number("ptlife", "Lifetime", "Seconds each particle lives.", pe.lifetime, "s", "ptlife", 1.0f / 60, 60,
               [](splash::Object& ob, float v) { ob.particles->lifetime = v; });
        auto vecRow = [&](const char* id, const char* label, const char* tip, splash::Vec3 vv,
                          void (*set)(splash::Object&, splash::Vec3)) {
            const std::string lid = std::string("l") + id;
            const ImRect fr = row(lid.c_str(), label, tip);
            nameVec3(std::string("obj.") + id, fr);
            float v[3] = {vv.x, vv.y, vv.z};
            commit(vec3Field(id, fr, fmtShort(vv.x).c_str(), fmtShort(vv.y).c_str(), fmtShort(vv.z).c_str(), "m/s", v),
                   id, [&](splash::Object& ob) { set(ob, {v[0], v[1], v[2]}); });
        };
        vecRow("ptvel", "Velocity",
               "Start velocity in metres per second, in the object's space: rotate the object to aim it.", pe.velocity,
               [](splash::Object& ob, splash::Vec3 v) { ob.particles->velocity = v; });
        vecRow("ptspread", "Spread",
               "A random amount up to this, either way, added to each start velocity, per world axis.", pe.spread,
               [](splash::Object& ob, splash::Vec3 v) {
                   ob.particles->spread = {std::fabs(v.x), std::fabs(v.y), std::fabs(v.z)};
               });
        number("ptgrav", "Gravity",
               "Metres per second per second pulling the particles down (negative floats them up).", pe.gravity, "m/s2",
               "ptgrav", -100, 100, [](splash::Object& ob, float v) { ob.particles->gravity = v; });
        auto colourRow = [&](const char* id, const char* label, const char* tip, const std::array<float, 3>& c,
                             bool start) {
            const std::string lid = std::string("l") + id, wid = std::string("obj.") + id,
                              pop = std::string("##") + id + "pick";
            const ImRect colRow = row(lid.c_str(), label, tip);
            nameRect(wid, colRow);
            const ColorFieldHit hit = colorField(id, colRow, c, wid.c_str());
            if (hit.clicked) ImGui::OpenPopup(pop.c_str());
            if (hit.pasted) {
                const std::array<float, 3> pc = *hit.pasted;
                doc.edit(path, [pc, start](splash::Object& ob) {
                    (start ? ob.particles->startColor : ob.particles->endColor) = pc;
                });
            }
            ImGui::SetNextWindowPos(ImVec2(colRow.Max.x, colRow.Max.y + space::xs), ImGuiCond_Always, ImVec2(1, 0));
            pushPopupStyle();
            if (ImGui::BeginPopup(pop.c_str())) {
                float cc[3] = {c[0], c[1], c[2]};
                ImGui::SetNextItemWidth(220);
                if (ImGui::ColorPicker3((pop + "wheel").c_str(), cc,
                                        ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex |
                                            ImGuiColorEditFlags_NoAlpha))
                    doc.edit(
                        path,
                        [cc, start](splash::Object& ob) {
                            (start ? ob.particles->startColor : ob.particles->endColor) = {cc[0], cc[1], cc[2]};
                        },
                        id);
                if (ImGui::IsItemDeactivated()) doc.endMerge();
                ImGui::EndPopup();
            }
            ImGui::PopStyleVar(4);
            ImGui::PopStyleColor(2);
        };
        colourRow("ptstart", "Start colour",
                  "The tint at birth. 50% grey (#7F7F7F) draws the sheet's own colours; brighter doubles them.",
                  pe.startColor, true);
        colourRow("ptend", "End colour", "The tint at the end of its life; it changes evenly from the start colour.",
                  pe.endColor, false);
        number("ptsize", "Size", "The billboard's width in metres; its height follows the cell's shape.", pe.size, "m",
               "ptsize", 0.01f, 20, [](splash::Object& ob, float v) { ob.particles->size = v; });
        number("ptendsize", "End size",
               "The width at the end of its life; it changes evenly from Size. The same as Size: it keeps its size.",
               pe.endSize.value_or(pe.size), "m", "ptendsize", 0, 20, [](splash::Object& ob, float v) {
                   ob.particles->endSize = v == ob.particles->size ? std::nullopt : std::optional<float>(v);
               });
        {
            const ImRect bRow =
                row("lptblend", "Blend",
                    "How a particle mixes with what is behind it. 50% (half) averages the two. Add brightens what is "
                    "behind it, Subtract darkens it, Add 25% adds a quarter of the colour. With these three, a "
                    "particle fades out when its end colour is black.");
            nameRect("obj.ptblend", bRow);
            const char* const labels[5] = {"Opaque", "50% (half)", "Add", "Subtract", "Add 25%"};
            const int cur = int(pe.blend);
            const int pick = dropdownMenu("obj.ptblend", bRow, nullptr, labels[cur],
                                          {labels[0], labels[1], labels[2], labels[3], labels[4]}, cur);
            if (pick >= 0 && pick != cur)
                doc.edit(path, [pick](splash::Object& ob) { ob.particles->blend = splash::Blend(pick); });
        }
        number(
            "ptmax", "Max particles",
            "The pool the console sets aside when the scene loads; spawns past it are dropped.", float(pe.maxParticles),
            "", "ptmax", 1, float(splash::particles::kMaxPerEmitter),
            [](splash::Object& ob, float v) { ob.particles->maxParticles = int(std::lround(v)); }, 0);
        toggleRow("ptloop", "Looping", "Emits until Particles.Stop. Off, it emits for Duration each time it plays.",
                  pe.loop, [](splash::Object& ob) { ob.particles->loop = !ob.particles->loop; });
        if (!pe.loop)
            number("ptdur", "Duration", "Seconds a one-shot emitter spawns for after Particles.Play.", pe.duration, "s",
                   "ptdur", 0, 600, [](splash::Object& ob, float v) { ob.particles->duration = v; });
        toggleRow("ptauto", "Autoplay",
                  "Plays when the scene loads. Off, it waits for Particles.Play (or a Blocks start).", pe.autoplay,
                  [](splash::Object& ob) { ob.particles->autoplay = !ob.particles->autoplay; });
        const int maxP = std::clamp(pe.maxParticles, 1, splash::particles::kMaxPerEmitter);
        const uint32_t pool = splash::particles::poolBytes(1, uint32_t(maxP));
        caption("obj.ptcost",
                "Costs " + std::to_string(pool) + " bytes of RAM (its pool) and up to " + std::to_string(maxP) +
                    " quads, " + std::to_string(uint32_t(maxP) * splash::particles::kBumpBytes) +
                    " bytes of render buffer, a frame.",
                color::textFaint);
        caption("obj.ptlua",
                "Lua: Particles.Play(\"" + name + "\"), Particles.Stop(\"" + name + "\"), Particles.Burst(\"" + name +
                    "\", n)",
                color::textFaint);
        if (pe.sheet.empty())
            caption("obj.ptnosheet",
                    sheets.empty()
                        ? std::string(
                              "The scene has no sprite sheets: add one under Scene > Sprite sheets, then pick it here.")
                        : std::string("Pick the sprite sheet its particles are cut from."),
                    color::warn);
        else if (sit == sheets.end())
            caption("obj.ptnosheet", "No sprite sheet named '" + pe.sheet + "' in this scene: the export fails.",
                    color::warn);
        const double needed = double(pe.rate) * pe.lifetime + (pe.loop ? 0.0 : double(pe.burst));
        if (pe.loop && needed > maxP + 0.5)
            caption("obj.ptfull",
                    fmtShort(pe.rate) + " a second for " + fmtShort(pe.lifetime) + " s needs " +
                        std::to_string(int(std::ceil(needed))) + " particles; the pool holds " + std::to_string(maxP) +
                        ", the rest are not spawned.",
                    color::warn);
        char hs[16], he[16];
        std::snprintf(hs, sizeof hs, "#%02x%02x%02x", splash::particles::tintByte(pe.startColor[0]),
                      splash::particles::tintByte(pe.startColor[1]), splash::particles::tintByte(pe.startColor[2]));
        std::snprintf(he, sizeof he, "#%02x%02x%02x", splash::particles::tintByte(pe.endColor[0]),
                      splash::particles::tintByte(pe.endColor[1]), splash::particles::tintByte(pe.endColor[2]));
        report("particles",
               "particles: " + name + " sheet " + (pe.sheet.empty() ? std::string("-") : pe.sheet) + " anim " +
                   (pe.anim.empty() ? std::string("-") : pe.anim) + " cell " + std::to_string(pe.cell) + " rate " +
                   fmtShort(pe.rate) + " burst " + std::to_string(pe.burst) + " life " + fmtShort(pe.lifetime) +
                   " vel " + fmtShort(pe.velocity.x) + "," + fmtShort(pe.velocity.y) + "," + fmtShort(pe.velocity.z) +
                   " spread " + fmtShort(pe.spread.x) + "," + fmtShort(pe.spread.y) + "," + fmtShort(pe.spread.z) +
                   " gravity " + fmtShort(pe.gravity) + " start " + hs + " end " + he + " size " + fmtShort(pe.size) +
                   (pe.endSize ? " to " + fmtShort(*pe.endSize) : std::string()) + " blend " +
                   std::to_string(int(pe.blend)) + " max " + std::to_string(pe.maxParticles) + " loop " +
                   (pe.loop ? "on" : "off") + " autoplay " + (pe.autoplay ? "on" : "off") + " pool " +
                   std::to_string(pool));
        sectionEnd(top);
    } else {
        report("particles", std::string());
    }
}

void decalSection(ObjectInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& doc = cx.doc;
    auto& view = cx.view;
    auto& f = cx.f;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& path = cx.path;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& sectionEnd = cx.sectionEnd;
    auto& report = cx.report;
    auto& compSection = cx.compSection;
    auto& number = cx.number;
    if (o->decal) {
        // A copy: every edit below goes through doc.edit.
        const splash::DecalComponent dc = *o->decal;
        const std::string name = o->name;
        top = y;
        compSection("s_decal", editor::ComponentKind::Decal);
        auto caption = [&](const std::string& id, const std::string& t, ImU32 col) {
            namedCaption(dl, f, x0, x1, y, id, t, col);
        };
        const bool found = !dc.texture.empty() && doc.fileExists(dc.texture);
        const ImRect texRow =
            row("ldtex", "Texture",
                "The image projected onto the surfaces under the box. Texels under half alpha are "
                "holes; exported at 8 bpp. Click to pick an image, or drag one from the Project panel.");
        nameRect("obj.dtexture", texRow);
        if (slotField(st, doc, static_cast<int>(AssetSlot::DecalTexture), path, "dtexture", "obj.dtexture", texRow,
                      icon::image, found ? color::textDim : color::warn,
                      dc.texture.empty() ? "None" : fileName(dc.texture).c_str(), nullptr))
            pickAsset(AssetSlot::DecalTexture, path);
        if (found) y += textureKeyRow(dl, x0 + space::sm, x1 - space::sm, y, doc, dc.texture, "obj.dtexkey");
        number("dwidth", "Width", "Width of the box along the object's X: how wide the texture lands.", dc.width, "m",
               "dwidth", 0.01f, 1000, [](splash::Object& ob, float v) { ob.decal->width = v; });
        number("dheight", "Height", "Height of the box along the object's Y: how tall the texture lands.", dc.height,
               "m", "dheight", 0.01f, 1000, [](splash::Object& ob, float v) { ob.decal->height = v; });
        number("ddepth", "Depth",
               "Thickness of the box along the object's Z: surfaces within half of it in front of or behind the object "
               "take the decal. The decal projects along the object's -Z.",
               dc.depth, "m", "ddepth", 0.01f, 1000, [](splash::Object& ob, float v) { ob.decal->depth = v; });
        {
            const ImRect colRow =
                row("ldcol", "Colour", "Tints the texture; white keeps it as it is. Lit like the surface under it.");
            nameRect("obj.dcol", colRow);
            const ColorFieldHit hit = colorField("dcol", colRow, dc.color, "obj.dcol");
            if (hit.clicked) ImGui::OpenPopup("##dcolpick");
            if (hit.pasted) doc.edit(path, [&](splash::Object& ob) { ob.decal->color = *hit.pasted; });
            ImGui::SetNextWindowPos(ImVec2(colRow.Max.x, colRow.Max.y + space::xs), ImGuiCond_Always, ImVec2(1, 0));
            pushPopupStyle();
            if (ImGui::BeginPopup("##dcolpick")) {
                float c[3] = {dc.color[0], dc.color[1], dc.color[2]};
                ImGui::SetNextItemWidth(220);
                if (ImGui::ColorPicker3("##dcolwheel", c,
                                        ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex |
                                            ImGuiColorEditFlags_NoAlpha))
                    doc.edit(path, [&](splash::Object& ob) { ob.decal->color = {c[0], c[1], c[2]}; }, "dcol");
                if (ImGui::IsItemDeactivated()) doc.endMerge();
                ImGui::EndPopup();
            }
            ImGui::PopStyleVar(4);
            ImGui::PopStyleColor(2);
        }
        // What the scene view's preview (the exporter's own clipping) found under the box.
        const viewport::Ps1View::DecalInfo* di = view.decalInfo(o);
        std::string covers;  // empty until the scene view has drawn it
        if (!di) {
            caption("obj.dcovers", "Not drawn: the object or a parent is off.", color::textFaint);
        } else {
            covers = "decal: " + name;
            const int objects = int(di->covered.size());
            const std::string line = "Covers " + std::to_string(di->triangles) +
                                     (di->triangles == 1 ? " triangle" : " triangles") + " on " +
                                     std::to_string(objects) + (objects == 1 ? " object." : " objects.");
            caption("obj.dcovers", line, di->triangles > 0 ? color::textDim : color::warn);
            if (di->triangles == 0)
                caption("obj.dnothing", "Nothing under it: move the box onto a wall or floor, or make it deeper.",
                        color::warn);
            if (dc.texture.empty()) caption("obj.dnotex", "No texture: it draws nothing.", color::warn);
            for (const auto& [ex, why] : di->excluded)
                caption("obj.dexcluded." + ex,
                        ex + " is " + why + " and is not decalled: only meshes that never move take decals.",
                        color::warn);
            covers += " texture " + (dc.texture.empty() ? std::string("none") : fileName(dc.texture)) + " size " +
                      fmtShort(dc.width) + "x" + fmtShort(dc.height) + " depth " + fmtShort(dc.depth) + " colour " +
                      colourHex({dc.color[0], dc.color[1], dc.color[2]}) + " covers " + std::to_string(di->triangles) +
                      " triangles on " + std::to_string(objects) + " objects pieces " + std::to_string(di->pieces);
            for (const auto& [ob, n] : di->covered) covers += " | " + ob + " " + std::to_string(n);
            for (const auto& [ex, why] : di->excluded) covers += " | skipped " + ex + " " + why;
        }
        report("decal", covers);
        sectionEnd(top);
    }
}

}  // namespace mainscreen
