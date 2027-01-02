#include "main_screen/main_screen_internal.h"

namespace mainscreen {

// Status bar entry for Run on hardware: building, uploading, running (click
// for what the console printed and the files it asked for), or why it stopped.
static float hardwareStatus(ImDrawList* dl, ImRect bar, float x, float maxX, State& st) {
    State::Play& p = st.play;
    Fonts& f = fonts();
    using Phase = editor::HardwareRun::Phase;
    std::string label;
    ImU32 tone = color::textDim, dot = 0;
    const Phase ph = p.hw.phase();
    if (p.hwBuild.valid()) {
        label = "Building for the console";
    } else if (ph == Phase::Connecting) {
        label = "Connecting to " + p.hwPort;
    } else if (ph == Phase::Uploading) {
        label = "Uploading " + std::to_string(p.hw.progress()) + "%";
        dot = color::warn;
    } else if (ph == Phase::Running) {
        label = "Running on " + p.hwPort;
        dot = color::good;
    } else if (ph == Phase::Failed) {
        label = p.hw.error();
        tone = color::bad;
    } else if (ph == Phase::Stopped) {
        label = "Hardware run stopped";
        tone = color::textFaint;
    } else {
        return x;
    }
    float pad = dot ? 22 : 10;
    const std::string whole = label;
    label = cutTo(f.medium, type::caption, label, std::max(60.0f, maxX - x - pad - 10));
    ImVec2 ls = measure(f.medium, type::caption, label.c_str());
    ImRect r(ImVec2(x, bar.Min.y + 5), ImVec2(x + pad + ls.x + 10, bar.Max.y - 5));
    Hit h = interact("hwstatus", r);
    nameRect("hwstatus", r);
    if (label != whole) tooltip(whole.c_str());
    const bool hasOutput = p.hw.lineCount() > 0;
    if (hasOutput) {
        dl->AddRectFilled(r.Min, r.Max, lerpColor(color::raised, color::hover, h.hover), radius::pill);
        if (h.clicked) ImGui::OpenPopup("##hwoutput");
    }
    if (dot) dl->AddCircleFilled(ImVec2(r.Min.x + 12, r.GetCenter().y), 3.5f, dot, 12);
    text(dl, ImVec2(r.Min.x + pad, bar.Min.y + (size::statusBar - ls.y) * 0.5f), f.medium, type::caption, tone,
         label.c_str());

    ImGui::SetNextWindowPos(ImVec2(r.Min.x, r.Min.y - space::xs), ImGuiCond_Always, ImVec2(0, 1));
    ImGui::SetNextWindowSize(ImVec2(720, 0));
    pushPopupStyle();
    const bool open = ImGui::BeginPopup("##hwoutput", ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    if (!open) return r.Max.x + space::md;
    uint64_t total = 0;
    const std::deque<std::string> lines = p.hw.lines(&total);
    outputLog(st, "hw", lines, total, p.hwLog);
    if (p.hw.active()) {
        ImVec2 c = ImGui::GetCursorScreenPos();
        if (button("stophw", c, icon::square, "Stop", ButtonKind::Secondary)) p.hw.stop();
        ImGui::Dummy(ImVec2(1, size::field + 6));
    }
    ImGui::EndPopup();
    return r.Max.x + space::md;
}

// Status bar entry while a model imports: a spinner, which file (and
// "with Blender" while Blender converts a .blend), the seconds so far (wall
// clock: the import runs in real time), how many more wait, a bar with the
// share done while the build knows it (not while Blender converts), and
// Cancel, which stops it with nothing imported.
static float importStatus(ImDrawList* dl, ImRect bar, float x, State& st) {
    st.importCancel = ImRect();
    st.importProgress = -1;
    const editor::ModelImports::Request* rq = st.imports.current();
    if (!rq) return x;
    Fonts& f = fonts();
    const double secs = st.imports.seconds();
    const bool blender = st.imports.stage() == editor::ModelImports::Stage::Blender;
    std::string label = (rq->reimport.empty() ? "Importing " : "Reimporting ") +
                        utf8((rq->reimport.empty() ? rq->file : rq->reimport).filename()) +
                        (blender ? " with Blender... " : "... ") + std::to_string(static_cast<int>(secs)) + " s";
    if (st.imports.size() > 1) label += " (" + std::to_string(st.imports.size() - 1) + " more waiting)";
    const ImVec2 ls = measure(f.medium, type::caption, label.c_str());
    const float cy = bar.GetCenter().y;
    const float a0 = static_cast<float>(std::fmod(secs, 1.0) * 2 * IM_PI);
    dl->PathArcTo(ImVec2(x + 10, cy), 5.5f, a0, a0 + IM_PI * 1.5f, 18);
    dl->PathStroke(color::accent, ImDrawFlags_None, 2.0f);
    text(dl, ImVec2(x + 24, bar.Min.y + (size::statusBar - ls.y) * 0.5f), f.medium, type::caption, color::text,
         label.c_str());
    float px = x + 24 + ls.x + space::sm;
    st.importProgress = st.imports.fraction();
    if (st.importProgress >= 0) {
        const float done = std::clamp(st.importProgress, 0.0f, 1.0f);
        const ImRect track(ImVec2(px, cy - 3), ImVec2(px + 64, cy + 3));
        dl->AddRectFilled(track.Min, track.Max, color::borderStrong, radius::pill);
        if (done > 0)
            dl->AddRectFilled(track.Min, ImVec2(track.Min.x + track.GetWidth() * done, track.Max.y), color::accent,
                              radius::pill);
        const std::string pct = std::to_string(static_cast<int>(done * 100)) + "%";
        const ImVec2 ps = measure(f.medium, type::caption, pct.c_str());
        text(dl, ImVec2(track.Max.x + space::sm, bar.Min.y + (size::statusBar - ps.y) * 0.5f), f.medium, type::caption,
             color::textDim, pct.c_str());
        px = track.Max.x + space::sm + ps.x + space::sm;
    }
    const char* cl = st.imports.finishing() ? "Finishing" : "Cancel";
    const ImVec2 cs = measure(f.medium, type::caption, cl);
    const float cx = px;
    const ImRect r(ImVec2(cx, bar.Min.y + 5), ImVec2(cx + cs.x + 20, bar.Max.y - 5));
    const Hit h = interact("importcancel", r);
    dl->AddRectFilled(r.Min, r.Max, lerpColor(color::raised, color::hover, h.hover), radius::pill);
    text(dl, ImVec2(r.Min.x + 10, bar.Min.y + (size::statusBar - cs.y) * 0.5f), f.medium, type::caption, color::text,
         cl);
    if (h.hover)
        tooltip(blender ? "Stop Blender. Nothing is imported and nothing is added to the project."
                        : "Stop the import. Nothing is imported and nothing is added to the project.");
    if (h.clicked) st.imports.cancel();
    st.importCancel = r;
    return r.Max.x + space::xl;
}

// What a fix saves on meter `m`, as the list shows it.
static std::string fixSaving(editor::FixMeter m, long long bytes) {
    char b[48];
    if (m == editor::FixMeter::Tris)
        std::snprintf(b, sizeof b, "\xe2\x88\x92%lld tris", bytes);
    else
        std::snprintf(b, sizeof b, "\xe2\x88\x92%.1f KB", double(bytes) / 1024.0);
    return b;
}

// The fixes under an amber or red meter (statusBar opens it): each with what
// it saves, measured by exporting the scene with it (editor/meter_fixes.hh).
// Apply makes the edit as one undo step; the selected texture fix shows the
// texture as the console draws it now and after. A Triangles fix sets the
// model's import settings' Triangles to what halves the mesh and imports it
// again, the files it rewrites in the same undo step; one that cannot (not
// from an imported model, skinned) only has Select, which picks the mesh.
// Scripted runs print `meterfix: <meter> measuring`, then `meterfix: <meter>
// <i> <title> saves <n> [apply|select][ about]` per row and `meterfix: <meter>
// N fixes`; an Apply prints `meterfix: applied <meter> <i> saves <n>` (or
// `meterfix: failed <meter> <i> <why>`).
void meterFixPanel(State& st, editor::Document& doc) {
    State::MeterFixes& mf = st.meterFixes;
    if (mf.open < 0) return;
    const editor::FixMeter meter = editor::FixMeter(mf.open);
    const char* mname = editor::meterName(meter);
    const char* popupId = "##meterfixes";
    if (mf.openNow) {
        ImGui::OpenPopup(popupId);
        mf.openNow = false;
    }
    const ImRect anchor = mf.meters[size_t(mf.open)];
    const float w = 520;
    ImGui::SetNextWindowPos(ImVec2(anchor.Min.x - space::sm, anchor.Min.y - space::xs), ImGuiCond_Always, ImVec2(0, 1));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    pushPopupStyle();
    const bool open = ImGui::BeginPopup(popupId, ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    if (!open) {
        mf.open = -1;
        return;
    }
    mf.finder.request(doc);
    const editor::MeterFixFinder::State fs = mf.finder.state();
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 top = ImGui::GetCursorScreenPos();
    const float x0 = top.x, x1 = top.x + w - 2 * space::lg;
    float y = top.y;
    static const char* titles[] = {"VRAM fixes", "RAM fixes", "Triangles"};
    text(dl, ImVec2(x0, y), f.medium, type::title, color::text, titles[mf.open]);
    y += measure(f.medium, type::title, "Ag").y + space::xs;
    auto caption = [&](const std::string& s, ImU32 col) {
        text(dl, ImVec2(x0, y), f.regular, type::caption, col, s.c_str());
        y += measure(f.regular, type::caption, "Ag").y + space::xs;
    };
    const bool current = fs.done && fs.revision == doc.revision();
    if (!current) {
        caption(fs.total > 0 ? "Measuring each fix by exporting the scene with it: " + std::to_string(fs.measured) +
                                   " of " + std::to_string(fs.total) + "..."
                             : std::string("Measuring each fix by exporting the scene with it..."),
                color::textDim);
        scriptLine("meterfix.state", std::string("meterfix: ") + mname + " measuring");
    } else if (!fs.result.ok) {
        caption("The scene does not export: see problems.", color::bad);
        scriptLine("meterfix.state", std::string("meterfix: ") + mname + " export failed");
    } else {
        const std::vector<const editor::MeterFix*> fixes = editor::fixesFor(fs.result, meter);
        caption(meter == editor::FixMeter::Tris
                    ? "Meshes putting the most triangles in view, simplified to half. Ctrl+Z undoes an Apply."
                    : "Each saving was measured by exporting the scene with the fix. Ctrl+Z undoes an Apply.",
                color::textDim);
        if (fixes.empty())
            caption(meter == editor::FixMeter::Ram ? "No texture or render buffer change lowers RAM in this scene."
                                                   : "No texture can drop to a lower bit depth and save VRAM.",
                    color::textFaint);
        mf.selected = std::clamp(mf.selected, 0, std::max(0, int(fixes.size()) - 1));
        const size_t shown = std::min<size_t>(fixes.size(), 6);
        for (size_t i = 0; i < shown; i++) {
            const editor::MeterFix& fx = *fixes[i];
            const long long save = fx.saving(meter);
            const std::string id = "meterfix." + std::string(mname) + "." + std::to_string(i);
            const bool sel = int(i) == mf.selected;
            const float rowH = 44;
            const ImRect row(ImVec2(x0 - space::sm, y), ImVec2(x1 + space::sm, y + rowH));
            const std::string action = fx.oneClick() ? "Apply" : "Select";
            const float bw = buttonWidth(nullptr, action.c_str());
            // A simplify fix that applies keeps Select beside it, to find the mesh first.
            const bool alsoSelect =
                fx.kind == editor::MeterFix::Kind::SimplifyMesh && fx.oneClick() && !fx.objects.empty();
            const float sw = alsoSelect ? buttonWidth(nullptr, "Select") + space::xs : 0;
            const ImRect hitR(row.Min, ImVec2(row.Max.x - bw - sw - space::md, row.Max.y));
            const Hit h = interact((id + ".row").c_str(), hitR);
            nameRect(id + ".row", hitR);
            if (h.clicked) mf.selected = int(i);
            dl->AddRectFilled(row.Min, row.Max, sel ? color::active : lerpColor(color::raised, color::hover, h.hover),
                              radius::field);
            text(dl, ImVec2(x0, y + 5), f.medium, type::body, color::text, fx.title.c_str());
            text(dl, ImVec2(x0, y + 25), f.regular, type::caption, color::textDim, fx.detail.c_str());
            const std::string sv = (fx.approximate ? "about " : "") + fixSaving(meter, save);
            const ImVec2 ss = measure(f.medium, type::body, sv.c_str());
            const float bx = x1 - bw;
            text(dl, ImVec2(bx - sw - space::md - ss.x, y + (rowH - ss.y) * 0.5f), f.medium, type::body, color::good,
                 sv.c_str());
            const float by = y + (rowH - size::field - 6) * 0.5f;
            const bool selectHit = alsoSelect && button((id + ".select").c_str(), ImVec2(bx - sw, by), nullptr,
                                                        "Select", ButtonKind::Secondary);
            const bool hit = button((id + ".apply").c_str(), ImVec2(bx, by), nullptr, action.c_str(),
                                    fx.oneClick() ? ButtonKind::Primary : ButtonKind::Secondary);
            scriptLine(("meterfix." + id).c_str(), "meterfix: " + std::string(mname) + " " + std::to_string(i) + " " +
                                                       fx.title + " saves " + std::to_string(save) + " " +
                                                       (fx.oneClick() ? "apply" : "select") +
                                                       (fx.approximate ? " about" : ""));
            if (hit && fx.oneClick()) {
                const editor::MeterFix copy = fx;  // the list is rebuilt from the next revision
                std::string error;
                if (editor::applyFix(doc, copy, &error)) {
                    scriptLine(nullptr, "meterfix: applied " + std::string(mname) + " " + std::to_string(i) +
                                            " saves " + std::to_string(save));
                    notify(st, "Applied " + copy.title + ": Ctrl+Z undoes it", false);
                } else if (!error.empty()) {
                    scriptLine(nullptr,
                               "meterfix: failed " + std::string(mname) + " " + std::to_string(i) + " " + error);
                    notify(st, copy.title + ": " + error, true);
                }
            } else if ((hit || selectHit) && !fx.objects.empty()) {
                doc.select(fx.objects[0]);
                scriptLine(nullptr, "meterfix: selected " + fx.mesh);
            }
            y = row.Max.y + space::xs;
        }
        if (fixes.size() > shown)
            caption(std::to_string(fixes.size() - shown) + " more with smaller savings.", color::textFaint);
        scriptLine("meterfix.state", std::string("meterfix: ") + mname + " " + std::to_string(fixes.size()) + " fixes");
        // Before and after for the selected texture fix: the largest of its
        // textures as the console draws it at each depth.
        if (!fixes.empty() && fixes[size_t(mf.selected)]->kind == editor::MeterFix::Kind::TextureDepth) {
            const editor::MeterFix& fx = *fixes[size_t(mf.selected)];
            const editor::TextureInfo* ti = doc.texture(fx.textures[0]);
            const bool holes = ti && ti->holes;
            const std::string& settings = editor::textureSettings(doc, fx.textures[0]).text;
            const editor::TexturePreviewKey kb{doc.resolve(fx.textures[0]), fx.from, holes, {}, {}, settings},
                ka{doc.resolve(fx.textures[0]), fx.to, holes, {}, {}, settings};
            mf.before.request(kb);
            mf.after.request(ka);
            std::shared_ptr<const editor::TexturePreview> pb = mf.before.latest(), pa = mf.after.latest();
            if (pb && pb->error.empty() && mf.before.generation() != mf.beforeGen) {
                ui::uploadNearest(mf.beforeTex, pb->width, pb->height, pb->ps1);
                mf.beforeGen = mf.before.generation();
            }
            if (pa && pa->error.empty() && mf.after.generation() != mf.afterGen) {
                ui::uploadNearest(mf.afterTex, pa->width, pa->height, pa->ps1);
                mf.afterGen = mf.after.generation();
            }
            y += space::xs;
            const float paneW = (x1 - x0 - space::md) / 2, paneH = 128;
            for (int k = 0; k < 2; k++) {
                const auto& p = k == 0 ? pb : pa;
                const editor::TexturePreviewKey& key = k == 0 ? kb : ka;
                const float px = x0 + k * (paneW + space::md);
                const std::string label =
                    std::to_string(int(key.depth)) + " bpp" + (k == 0 ? " now" : " after") +
                    (p && p->key == key && p->error.empty() ? ", " + std::to_string(p->ps1Colors) + " colours" : "");
                text(dl, ImVec2(px, y), f.medium, type::caption, color::textDim, label.c_str());
                const ImRect pane(ImVec2(px, y + 18), ImVec2(px + paneW, y + 18 + paneH));
                dl->AddRectFilled(pane.Min, pane.Max, color::chrome, radius::field);
                const unsigned tex = k == 0 ? mf.beforeTex : mf.afterTex;
                if (p && p->key == key && p->error.empty() && tex) {
                    // Fits the pane, centred, at a whole-pixel zoom when it is magnified.
                    float z = std::min(paneW / p->width, paneH / p->height);
                    if (z >= 1) z = std::floor(z);
                    const float iw = p->width * z, ih = p->height * z;
                    const ImVec2 o(pane.Min.x + (paneW - iw) * 0.5f, pane.Min.y + (paneH - ih) * 0.5f);
                    ui::addTextureImage(dl, ImTextureID(intptr_t(tex)), o, o + ImVec2(iw, ih));
                    nameRect(std::string("meterfix.preview.") + (k == 0 ? "before" : "after"),
                             ImRect(o, o + ImVec2(iw, ih)));
                } else {
                    textCentered(dl, pane, f.regular, type::caption, color::textFaint, "Converting...");
                }
            }
            const bool ready = pb && pa && pb->key == kb && pa->key == ka && pb->error.empty() && pa->error.empty();
            if (ready)
                scriptLine("meterfix.preview",
                           "meterfix: preview " + fx.textures[0] + " " + std::to_string(int(fx.from)) + " bpp " +
                               std::to_string(pb->ps1Colors) + " colours -> " + std::to_string(int(fx.to)) + " bpp " +
                               std::to_string(pa->ps1Colors) + " colours");
            y += 18 + paneH + space::xs;
        }
    }
    // interact() moved the cursor down to each row: size the popup from the top.
    ImGui::SetCursorScreenPos(top);
    ImGui::Dummy(ImVec2(w - 2 * space::lg, y - top.y));
    ImGui::EndPopup();
}

void statusBar(ImDrawList* dl, ImVec2 size, const editor::Document& doc, State& st) {
    Fonts& f = fonts();
    ImRect bar(ImVec2(0, size.y - size::statusBar), size);
    dl->AddRectFilled(bar.Min, bar.Max, color::chrome);
    float x = space::md;
    const std::optional<splash::ExportResult>& res = st.live.result();
    // A failed export keeps the last good one's meters up, marked as such.
    const splash::ExportResult* shownRes = res && res->ok()     ? &*res
                                           : st.live.lastGood() ? &*st.live.lastGood()
                                                                : nullptr;
    if (shownRes) {
        const splash::ExportStats& s = shownRes->stats;
        splash::Budget v = splash::vramBudget(s), a = splash::spuBudget(s), r = splash::ramBudget(s),
                       t = splash::triangleBudget(s);
        std::string vs = kb(v.used) + " / " + kb(v.capacity) + " KB";
        std::string as = kb(a.used) + " / " + kb(a.capacity) + " KB";
        std::string rs = mb(r.used) + " / " + mb(r.capacity) + " MB";
        std::string ts = std::to_string(s.triangles);
        if (s.trianglesInView != uint64_t(s.triangles))
            ts += ", up to " + std::to_string(s.trianglesInView) + " in view";
        // A shiny triangle draws twice: trianglesInView counts its overlay.
        if (s.shineTriangles > 0) ts += ", " + std::to_string(s.shineTriangles) + " shiny";
        // Amber or red: a click lists fixes found in the scene (meterFixPanel).
        auto fixable = [&](editor::FixMeter m, float fr, std::string tip, const char* id, const char* ic,
                           const char* label, const std::string& value) {
            const bool over = splash::budgetBandOf(fr) != splash::BudgetBand::Good;
            if (over) tip += " Click for fixes found in this scene.";
            bool clicked = false;
            const float w = meter(id, ImVec2(x, bar.Min.y), ic, label, fr, value.c_str(), tip.c_str(), &clicked);
            st.meterFixes.meters[size_t(m)] = ImRect(ImVec2(x, bar.Min.y), ImVec2(x + w, bar.Max.y));
            if (clicked && over) {
                st.meterFixes.open = int(m);
                st.meterFixes.openNow = true;
                st.meterFixes.selected = 0;
            }
            return w;
        };
        x += fixable(editor::FixMeter::Vram, v.fraction(),
                     "Framebuffers, texture atlases, palettes and fonts, as the export packs them.", "m_vram",
                     icon::grid, "VRAM", vs) +
             space::xl;
        // The reverb work area sits above the clips: the largest preset the
        // scene uses sets its size.
        std::string spuTip =
            s.reverbBytes
                ? "Sound samples, placed the way psxsplash uploads them, and " + std::to_string(s.reverbBytes / 1024) +
                      " KB of reverb work area above them for " + splash::kReverbPresets[s.reverbPreset].label +
                      ", the largest reverb preset the scene uses."
                : std::string("Sound samples, placed the way psxsplash uploads them. No reverb, so no work area.");
        if (const splash::SongSize* song = splash::largestSong(s, &splash::SongSize::samples)) {
            const size_t top = (s.spuEnd + splash::spuTopBytes(s)), room = top < a.capacity ? a.capacity - top : 0;
            spuTip = "Sound samples, placed the way psxsplash uploads them, and above them the " +
                     std::to_string(splash::songSpuBytes(s) / 1024) + " KB of " + song->name +
                     ", the project's largest song, under the " + std::to_string(splash::kSongReverbBytes / 1024) +
                     " KB kept for reverb while the project has songs.";
            if (a.used > a.capacity)
                spuTip += " They do not all fit: the clips leave a song " + std::to_string(room / 1024) +
                          " KB. Started here it does not play, and one already playing keeps out the clips that reach "
                          "into it.";
        }
        x += meter("m_spu", ImVec2(x, bar.Min.y), icon::music, "SPU RAM", a.fraction(), as.c_str(), spuTip.c_str()) +
             space::xl;
        scriptLine("statusbar.reverb", std::string("statusbar: spu reverb ") + reverbKey(s.reverbPreset) + " " +
                                           std::to_string(s.reverbBytes) + " clips " + std::to_string(s.spuEnd));
        // The tooltip lists each part of the estimate that the scene has.
        std::string ramTip = "What the scene takes of psxsplash's heap at the peak of loading:";
        std::string ramParts;
        for (const splash::RamPart& p : splash::ramParts(s)) {
            ramParts += std::string(ramParts.empty() ? "" : " ") + p.name + "=" + std::to_string(p.bytes);
            if (!p.bytes) continue;
            char line[96];
            std::snprintf(line, sizeof line, "\n  %-18s %7.1f KB", p.name, double(p.bytes) / 1024.0);
            ramTip += line;
        }
        if (!s.songs.empty())
            ramTip += s.musicPlay.empty()
                          ? "\nSong: the patterns of the project's largest, which may be playing when this scene loads."
                          : "\nSong: the project's largest as it starts, for " + s.musicPlay +
                                ": its patterns, and its samples on their way to sound RAM.";
        if (!s.memCardUse.empty()) ramTip += "\nMemory card: the save buffer, for " + s.memCardUse + ".";
        if (const size_t more = s.engine.optionalBytes(s.unusedFeatures))
            ramTip += "\nThe heap has " + std::to_string(more / 1024) +
                      " KB more because no scene of the build list uses these parts of the engine: " +
                      splash::featureNames(s.unusedFeatures) + ".";
        x += fixable(editor::FixMeter::Ram, r.fraction(), ramTip, "m_ram", icon::hardDrive, "RAM", rs) + space::xl;
        scriptLine("statusbar.ramparts", "statusbar: ram parts " + ramParts);
        x +=
            fixable(editor::FixMeter::Tris, t.fraction(),
                    "Triangles in the exported meshes, and the most that can be in view at once (what the meter "
                    "measures). A shiny triangle counts twice: its reflection is drawn as one more. The psxsplash docs "
                    "suggest 1000 to 2000 visible triangles per frame at 30 fps.",
                    "m_tris", icon::box, "Triangles", ts) +
            space::xl;
        auto meterLine = [](const char* name, const splash::Budget& m) {
            scriptLine((std::string("statusbar.") + name).c_str(),
                       std::string("statusbar: ") + name + " " + std::to_string(m.used) + "/" +
                           std::to_string(m.capacity) + " " + splash::budgetBand(m.fraction()));
        };
        meterLine("vram", v);
        meterLine("spu", a);
        meterLine("ram", r);
        meterLine("tris", t);
        if (!s.rooms.empty()) {
            char rs2[64];
            std::snprintf(rs2, sizeof rs2, "%d, catch-all %d tris", int(s.rooms.size()), s.roomCatchAllTris);
            x += meter("m_rooms", ImVec2(x, bar.Min.y), icon::layoutTemplate, "Rooms", -1, rs2,
                       "Rooms the export built, and the triangles no Room box holds. Those go to the catch-all room, "
                       "which psxsplash draws every frame wherever the camera is.") +
                 space::xl;
        }
        if (s.particleEmitters > 0) {
            char ps[96];
            std::snprintf(ps, sizeof ps, "%d, up to %d quads, %.1f KB", s.particleEmitters, s.particleMax,
                          double(s.particlePoolBytes) / 1024.0);
            x += meter("m_particles", ImVec2(x, bar.Min.y), icon::zap, "Particles", -1, ps,
                       "Particle emitters the export wrote and the most particles they hold at once. Their pools take "
                       "that much RAM when the scene loads (in the RAM meter), and each drawn particle a quad of the "
                       "render buffer every frame (in the size the export gives it).") +
                 space::xl;
            scriptLine("statusbar.particles",
                       "statusbar: particles emitters " + std::to_string(s.particleEmitters) + " max " +
                           std::to_string(s.particleMax) + " pool " + std::to_string(s.particlePoolBytes) + " bump " +
                           std::to_string(s.particleBumpBytes) + " ram " + std::to_string(r.used) + " bumpsize " +
                           std::to_string(s.bumpAllocatorSize));
        }
    }
    if (!res || !res->ok()) {
        std::string msg =
            !res ? (doc.inPrefabMode() ? "Editing a prefab: Back shows the scene's budgets" : "Measuring...")
                 : "Export failed: see problems";
        if (res && shownRes) msg += " (meters from the last good export)";
        ImVec2 ms = measure(f.regular, type::caption, msg.c_str());
        text(dl, ImVec2(x, bar.Min.y + (size::statusBar - ms.y) * 0.5f), f.regular, type::caption,
             res ? color::bad : color::textFaint, msg.c_str());
        x += ms.x + space::xl;
    }
    if (res)
        scriptLine("statusbar.export", res->ok()  ? "statusbar: export ok"
                                       : shownRes ? "statusbar: export failed, meters from last good"
                                                  : "statusbar: export failed, no meters");
    // Right side: problems and save state. Play's and Run on hardware's
    // entries are cut to stop short of it (a failed build's first error can be
    // long), and shown whole on hover.
    const bool showNotice = st.saveError.empty() && !st.notice.empty() && ImGui::GetTime() < st.noticeUntil;
    const char* saved = !st.saveError.empty() ? st.saveError.c_str()
                        : showNotice          ? st.notice.c_str()
                        : doc.dirty()         ? "Unsaved changes"
                                              : "All changes saved";
    // A notice about a written file leads with a link that shows it in its folder.
    const bool reveal = showNotice && !st.noticeReveal.empty();
    const char* revealLabel = "Show in folder";
    const float revealW = reveal ? measure(f.medium, type::caption, revealLabel).x + 20 + space::sm : 0.0f;
    const float leftMax = size.x - space::md - (res ? 200.0f : 0.0f) - space::xl - revealW -
                          std::min(measure(f.regular, type::caption, saved).x, 240.0f);
    x = importStatus(dl, bar, x, st);
    x = playStatus(dl, bar, x, leftMax, st, doc);
    x = hardwareStatus(dl, bar, x, leftMax, st);
    // A long message (an import error with its fix) is cut to the room left
    // of it, beside the problems pill, and shown whole on hover.
    std::string shown = saved;
    ImVec2 s = measure(f.regular, type::caption, shown.c_str());
    const float room = size.x - space::md - x - (res ? 200.0f : 0.0f) - revealW;
    const bool cut = s.x > room && room > 0;
    if (cut) {
        while (!shown.empty() && measure(f.regular, type::caption, (shown + "...").c_str()).x > room) {
            while (!shown.empty() && (static_cast<unsigned char>(shown.back()) & 0xC0) == 0x80) shown.pop_back();
            if (!shown.empty()) shown.pop_back();  // a whole UTF-8 character
        }
        shown += "...";
        s = measure(f.regular, type::caption, shown.c_str());
    }
    float rx = size.x - space::md - s.x;
    text(dl, ImVec2(rx, bar.Min.y + (size::statusBar - s.y) * 0.5f), f.regular, type::caption,
         !st.saveError.empty() || (showNotice && st.noticeBad) ? color::bad
         : showNotice                                          ? color::text
                                                               : color::textFaint,
         shown.c_str());
    if (cut) {
        interact("notice", ImRect(ImVec2(rx, bar.Min.y), bar.Max));
        tooltip(saved);
    }
    if (reveal) {
        ImVec2 ls = measure(f.medium, type::caption, revealLabel);
        ImRect lr(ImVec2(rx - revealW, bar.Min.y + 5), ImVec2(rx - space::sm, bar.Max.y - 5));
        Hit lh = interact("notice.reveal", lr);
        nameRect("notice.reveal", lr);
        tooltip(("Open the folder holding " + utf8(st.noticeReveal.filename())).c_str());
        dl->AddRectFilled(lr.Min, lr.Max, lerpColor(color::raised, color::hover, lh.hover), radius::pill);
        text(dl, ImVec2(lr.Min.x + 10, bar.Min.y + (size::statusBar - ls.y) * 0.5f), f.medium, type::caption,
             color::accent, revealLabel);
        if (lh.clicked) revealInFolder(st.noticeReveal);
        rx = lr.Min.x;
    }
    if (!res) return;
    const editor::BuildReport& built = st.play.built;
    const size_t nErr = res->errors.size() + built.errors.size(), nWarn = res->warnings.size() + built.warnings.size();
    std::string prob = nErr    ? std::to_string(nErr) + (nErr == 1 ? " error" : " errors")
                       : nWarn ? std::to_string(nWarn) + (nWarn == 1 ? " warning" : " warnings")
                               : "No problems";
    if (nErr && nWarn) prob += ", " + std::to_string(nWarn) + (nWarn == 1 ? " warning" : " warnings");
    scriptLine("problems", "problems: " + prob);
    ImVec2 ps = measure(f.medium, type::caption, prob.c_str());
    ImRect pr(ImVec2(rx - space::xl - ps.x - 22, bar.Min.y + 5), ImVec2(rx - space::xl + 8, bar.Max.y - 5));
    const bool any = nErr || nWarn;
    const ImU32 tone = nErr ? color::bad : nWarn ? color::warn : color::textFaint;
    Hit h = interact("problems", pr);
    nameRect("problems", pr);
    if (any) {
        dl->AddRectFilled(pr.Min, pr.Max,
                          nErr ? rgb(0xef5a6f, (int)(30 + 30 * h.hover)) : rgb(0xf0a43a, (int)(30 + 30 * h.hover)),
                          radius::pill);
        text(dl, ImVec2(pr.Min.x + 8, bar.Min.y + 7), f.medium, type::label, tone, icon::warning);
        if (h.clicked) ImGui::OpenPopup("##problems");
    }
    text(dl, ImVec2(pr.Min.x + 26, bar.Min.y + (size::statusBar - ps.y) * 0.5f), f.medium, type::caption, tone,
         prob.c_str());

    ImGui::SetNextWindowPos(ImVec2(pr.Max.x, pr.Min.y - space::xs), ImGuiCond_Always, ImVec2(1, 1));
    ImGui::SetNextWindowSizeConstraints(ImVec2(320, 0), ImVec2(560, size.y * 0.5f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::raised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::borderStrong);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space::md, space::md));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, radius::card);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(space::sm, space::sm));
    const bool problemsOpen = ImGui::BeginPopup("##problems", ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    if (problemsOpen) {
        ImGui::PushFont(f.regular, type::caption);
        ImGui::PushTextWrapPos(540);
        for (const std::string& e : res->errors) {
            ImGui::PushStyleColor(ImGuiCol_Text, color::bad);
            ImGui::TextUnformatted(e.c_str());
            ImGui::PopStyleColor();
        }
        for (size_t wi = 0; wi < res->warnings.size(); wi++) {
            ImGui::PushStyleColor(ImGuiCol_Text, color::warn);
            ImGui::TextUnformatted(res->warnings[wi].c_str());
            ImGui::PopStyleColor();
            // A draw order problem has a place to look from.
            for (size_t i = 0; i < res->stats.sortErrors.size(); i++) {
                const splash::ExportStats::SortError& e = res->stats.sortErrors[i];
                if (e.warning != int(wi)) continue;
                const char* label = "Show where";
                const ImVec2 at = ImGui::GetCursorScreenPos(), ls = measure(f.medium, type::caption, label);
                const ImRect link(at, at + ls);
                ImGui::Dummy(ls);
                const std::string id = "problems.show" + std::to_string(wi);
                const Hit lh = interact(id.c_str(), link);
                nameRect(id, link);
                tooltip("Puts the Scene view's camera where the game draws the most of it wrong");
                text(ImGui::GetWindowDrawList(), at, f.medium, type::caption,
                     lh.hover > 0 ? color::text : color::accent, label);
                if (lh.clicked) {
                    st.lookFrom = LookFrom{e.eye, e.yaw, e.pitch};
                    ImGui::CloseCurrentPopup();
                }
                break;
            }
        }
        if (!built.empty()) {
            // The other scenes of the last build over the build list (and its own errors, like a file that does not
            // load).
            if (!res->errors.empty() || !res->warnings.empty()) ImGui::Separator();
            const std::string head = "Last " + built.what + " build, " + std::to_string(built.scenes) +
                                     (built.scenes == 1 ? " scene" : " scenes");
            ImGui::PushFont(f.medium, type::caption);
            ImGui::PushStyleColor(ImGuiCol_Text, color::textDim);
            ImGui::TextUnformatted(head.c_str());
            ImGui::PopStyleColor();
            ImGui::PopFont();
            nameRect("problems.build", ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
            for (const std::string& e : built.errors) {
                ImGui::PushStyleColor(ImGuiCol_Text, color::bad);
                ImGui::TextUnformatted(e.c_str());
                ImGui::PopStyleColor();
            }
            for (const std::string& w : built.warnings) {
                ImGui::PushStyleColor(ImGuiCol_Text, color::warn);
                ImGui::TextUnformatted(w.c_str());
                ImGui::PopStyleColor();
            }
        }
        ImGui::PopTextWrapPos();
        ImGui::PopFont();
        ImGui::EndPopup();
    }
}

}  // namespace mainscreen
