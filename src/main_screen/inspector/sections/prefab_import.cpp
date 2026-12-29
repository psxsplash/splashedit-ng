#include "main_screen/inspector/sections/sections.h"

namespace mainscreen {

void prefabInstanceSection(ObjectInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& partOfPrefab = cx.partOfPrefab;
    auto& lockedFrom = cx.lockedFrom;
    auto& path = cx.path;
    if (!o->prefab.empty() && !partOfPrefab) {
        const std::string file = o->prefab;
        const float h = o->prefabResolved ? 90 : 108;
        ImRect card(ImVec2(x0, y), ImVec2(x1, y + h));
        nameRect("obj.prefab", card);
        dl->AddRectFilled(card.Min, card.Max, (kind::prefab & 0x00ffffffu) | (24u << IM_COL32_A_SHIFT), radius::card);
        dl->AddRect(card.Min, card.Max, (kind::prefab & 0x00ffffffu) | (80u << IM_COL32_A_SHIFT), radius::card);
        ImGui::PushClipRect(card.Min, card.Max, true);
        text(dl, ImVec2(card.Min.x + space::md, card.Min.y + space::sm + 1), f.medium, type::icon - 1, kind::prefab,
             icon::package);
        text(dl, ImVec2(card.Min.x + space::md + 24, card.Min.y + space::sm + 2), f.semibold, type::body, color::text,
             "Prefab");
        const ImVec2 fp(card.Min.x + space::md + 24 + measure(f.semibold, type::body, "Prefab").x + space::sm,
                        card.Min.y + space::sm + 4);
        text(dl, fp, f.regular, type::caption, color::textDim, file.c_str());
        nameRect("obj.prefabfile", ImRect(fp, fp + measure(f.regular, type::caption, file.c_str())));
        float ty = card.Min.y + space::sm + 24;
        if (!o->prefabResolved) {
            text(dl, ImVec2(card.Min.x + space::md, ty), f.regular, type::caption, color::warn,
                 "The prefab file did not load: see Problems.");
            ty += 18;
        }
        text(dl, ImVec2(card.Min.x + space::md, ty), f.regular, type::caption, color::textFaint,
             "Name, position and on/off are this copy's own.");
        ImGui::PopClipRect();
        float bw = 0;
        const ImVec2 bp(card.Min.x + space::md, card.Max.y - space::sm - size::field - 6);
        if (button("obj.prefabopen", bp, nullptr, "Open", ButtonKind::Secondary, &bw,
                   ("Edit " + file + ": every instance of it updates when you go back").c_str()))
            openPrefabUi(st, doc, file);
        ImGui::BeginDisabled(!o->prefabResolved);
        if (button("obj.prefabunpack", bp + ImVec2(bw + space::sm, 0), nullptr, "Unpack", ButtonKind::Ghost, nullptr,
                   "Make this copy plain objects you can edit here. It no longer follows the prefab."))
            unpackPrefabUi(st, doc, path);
        ImGui::EndDisabled();
        y += h + space::md;
        lockedFrom = y;
        ImGui::BeginDisabled(true);
    }
}

void modelImportSection(ObjectInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& y = cx.y;
    auto& target = cx.target;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& rowH = cx.rowH;
    auto& folded = cx.folded;
    auto& top = cx.top;
    auto& fold = cx.fold;
    auto& sectionEnd = cx.sectionEnd;
    auto& card = cx.card;
    {
        std::function<const splash::Object*(const splash::Object&)> withMesh =
            [&](const splash::Object& ob) -> const splash::Object* {
            if (ob.mesh && !ob.mesh->mesh.empty()) return &ob;
            for (const splash::Object& c : ob.children)
                if (const splash::Object* found = withMesh(c)) return found;
            return nullptr;
        };
        const splash::Object* drawn = withMesh(*o);
        State::ImportPanel& ip = st.importPanel;
        const std::string mesh = drawn ? drawn->mesh->mesh : std::string();
        const double now = ImGui::GetTime();
        if (ip.editing && mesh != ip.mesh) ip.editing.reset();  // a scrub left unfinished on another object
        if (!ip.editing && (mesh != ip.mesh || ip.checked < 0 || now - ip.checked > 1.0)) {
            ip.mesh = mesh;
            ip.checked = now;
            ip.model = mesh.empty() ? std::filesystem::path() : editor::modelOfMesh(doc.projectRoot(), mesh);
            ip.error.clear();
            if (!ip.model.empty()) {
                try {
                    ip.settings = splash::loadImportSettings(ip.model);
                } catch (const std::exception& ex) {
                    ip.error = ex.what();
                }
            }
        }
        if (!ip.model.empty()) {
            top = y;
            const ImRect head(ImVec2(x0, y), ImVec2(x1, y + 34));
            fold(section("s_import", head, icon::box, kind::mesh, "Import settings", true, true, false));
            if (!folded) {
                const std::string file = utf8(ip.model.filename());
                ImVec2 ts = measure(f.semibold, type::body, "Import settings");
                const float fx = head.Min.x + space::sm + 41 + ts.x + space::md, fr = head.Max.x - space::sm;
                ImGui::PushClipRect(ImVec2(fx, head.Min.y), ImVec2(fr, head.Max.y), true);
                ImVec2 fsz = measure(f.regular, type::caption, file.c_str());
                text(dl, ImVec2(std::max(fx, fr - fsz.x), centerY(f.regular, type::caption, head.Min.y, head.Max.y)),
                     f.regular, type::caption, color::textFaint, file.c_str());
                ImGui::PopClipRect();
                interact("s_import#file", ImRect(ImVec2(std::max(fx, fr - fsz.x), head.Min.y), ImVec2(fr, head.Max.y)));
                tooltip(("Imported from models/" + file +
                         (ip.settings.source.empty() ? std::string() : ", copied from " + ip.settings.source) +
                         ". These settings are kept in " + file + ".import.json beside it.")
                            .c_str());
            }
            y += 34 + space::xs;
            // Rows with room for the longer labels.
            auto irow = [&](const char* id, const char* label, const char* tip) {
                ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + rowH));
                y += rowH;
                return property(id, rr, 150, label, tip);
            };
            if (!ip.error.empty()) {
                if (card("fiximport", "Import settings could not be read", ip.error, "Read again")) ip.checked = -1;
            } else {
                const splash::ImportSettings& cur = ip.editing ? *ip.editing : ip.settings;
                // Saved, and the model imported again next frame.
                auto apply = [&](splash::ImportSettings next) {
                    ip.editing.reset();
                    const bool was = ip.settings.mergeMeshes;
                    try {
                        // Clip names renamed and pivots set since these settings were read stay.
                        const splash::ImportSettings now = splash::loadImportSettings(ip.model);
                        next.clipNames = now.clipNames;
                        next.pivots = now.pivots;
                        splash::saveImportSettings(ip.model, next);
                    } catch (const std::exception& ex) {
                        notify(st, std::string("Import settings not saved: ") + ex.what(), true);
                        return;
                    }
                    ip.settings = next;
                    st.reimports.push_back(
                        {ip.model, was != next.mergeMeshes ? std::optional<bool>(was) : std::nullopt});
                };
                // A scrub shows its value as it goes and applies on release.
                auto scrub = [&](const FieldEdit& fe, float v,
                                 const std::function<void(splash::ImportSettings&, float)>& set) {
                    if (fe.changed) {
                        if (!ip.editing) ip.editing = ip.settings;
                        set(*ip.editing, v);
                    }
                    if (fe.done && ip.editing) apply(*ip.editing);
                };
                float sv = cur.scale;
                FieldEdit sfe =
                    numberField("iscale",
                                irow("liscale", "Scale",
                                     "Multiplies the model's size: every position in it and every part's offset. "
                                     "1 keeps the size in the file, in metres."),
                                fmtShort(cur.scale).c_str(), nullptr, 0, nullptr, &sv);
                scrub(sfe, sv,
                      [](splash::ImportSettings& s, float v) { s.scale = splash::clampv(v, 0.001f, 1000.0f); });
                ImRect uv = irow(
                    "liunits", "Convert units",
                    "Scale the file's units to metres, like Unity's Convert Units. Off takes the numbers in the file "
                    "as metres (an FBX in centimetres then comes in 100 times larger).");
                const ImRect ut(ImVec2(uv.Min.x, uv.GetCenter().y - 8), ImVec2(uv.Min.x + 30, uv.GetCenter().y + 8));
                nameRect("iunits", ut);  // --click @iunits
                if (toggle("iunits", ut, cur.convertUnits)) {
                    splash::ImportSettings next = ip.settings;
                    next.convertUnits = !next.convertUnits;
                    apply(next);
                }
                scriptLine("import.units", std::string("import convert units: ") + (cur.convertUnits ? "on" : "off"));
                ImRect dv = irow(
                    "libake", "Bake surface detail",
                    "Bake each material's normal map and ambient occlusion map into its texture as light and shade. "
                    "The PS1 lights per vertex, so the texture is the only place that detail can stay.");
                const ImRect dt(ImVec2(dv.Min.x, dv.GetCenter().y - 8), ImVec2(dv.Min.x + 30, dv.GetCenter().y + 8));
                nameRect("ibake", dt);  // --click @ibake
                if (toggle("ibake", dt, cur.bakeDetail)) {
                    splash::ImportSettings next = ip.settings;
                    next.bakeDetail = !next.bakeDetail;
                    apply(next);
                }
                scriptLine("import.bake",
                           std::string("import bake surface detail: ") + (cur.bakeDetail ? "on" : "off"));
                const splash::UpAxis ups[3] = {splash::UpAxis::File, splash::UpAxis::YUp, splash::UpAxis::ZUp};
                const char* upNames[3] = {"From file", "Y up", "Z up"};
                int upCur = (int)(std::find(std::begin(ups), std::end(ups), cur.up) - std::begin(ups));
                int upPick = dropdownMenu(
                    "iup",
                    irow("liup", "Up axis",
                         "Which way is up in the file. From file believes what the file says; Y up or Z up "
                         "overrides it, for a model that comes in lying on its back."),
                    nullptr, upNames[upCur], {"From file", "Y up", "Z up"}, upCur);
                if (upPick >= 0 && ups[upPick] != cur.up) {
                    splash::ImportSettings next = ip.settings;
                    next.up = ups[upPick];
                    apply(next);
                }
                const bool recompute = cur.normals == splash::Normals::Recompute;
                int nPick = dropdownMenu(
                    "inormals",
                    irow("linormals", "Normals",
                         "Import keeps the file's normals (flat shading where it has none). Recompute works "
                         "them out from the faces, smoothing edges gentler than the smoothing angle."),
                    nullptr, recompute ? "Recompute" : "Import", {"Import", "Recompute"}, recompute ? 1 : 0);
                if (nPick >= 0 && (nPick == 1) != recompute) {
                    splash::ImportSettings next = ip.settings;
                    next.normals = nPick == 1 ? splash::Normals::Recompute : splash::Normals::Import;
                    apply(next);
                }
                // Only used with Recompute; editable either way, dimmed when unused.
                const float angleTop = y;
                float av = cur.smoothingAngle;
                FieldEdit afe =
                    numberField("ismooth",
                                irow("lismooth", "Smoothing angle",
                                     recompute || cur.targetTriangles > 0
                                         ? "Faces meeting at less than this many degrees are shaded smooth across "
                                           "the edge; sharper edges stay hard. Also used for the normals of a "
                                           "simplified model (Triangles)."
                                         : "Not used: set Normals to Recompute first. Faces meeting at less than "
                                           "this many degrees are shaded smooth across the edge."),
                                fmtShort(cur.smoothingAngle).c_str(), "deg", 0, nullptr, &av);
                scrub(afe, av,
                      [](splash::ImportSettings& s, float v) { s.smoothingAngle = splash::clampv(v, 0.0f, 180.0f); });
                if (!recompute && cur.targetTriangles == 0)
                    dl->AddRectFilled(ImVec2(x0 + space::sm, angleTop), ImVec2(x1 - space::sm, y), rgb(0x1b1e24, 150));
                // Triangles: the target (All keeps every one), then what the last
                // import made of the model and its share of the in-view guide.
                {
                    ImRect tr = irow(
                        "litris", "Triangles",
                        "Simplifies the model to about this many triangles as it is imported; All keeps every one. "
                        "UV seams, material edges and open borders stay, so a model can stop above the target. "
                        "Simplified meshes get their normals recomputed at the smoothing angle. The share is of the "
                        "2000 triangles the psxsplash docs suggest at most in view at once.");
                    const float fw = tr.GetWidth();
                    const std::string tval =
                        cur.targetTriangles > 0 ? std::to_string(cur.targetTriangles) : std::string("All");
                    float tv = float(cur.targetTriangles);
                    FieldEdit tfe = numberField("itris", ImRect(tr.Min, ImVec2(tr.Min.x + fw, tr.Max.y)), tval.c_str(),
                                                nullptr, 0, nullptr, &tv, true);
                    nameRect("itris", ImRect(tr.Min, ImVec2(tr.Min.x + fw, tr.Max.y)));  // --dblclick @itris
                    scrub(tfe, tv, [](splash::ImportSettings& s, float v) {
                        s.targetTriangles = int(splash::clampv(std::lround(v), 0L, 1000000L));
                    });
                    const std::string baked = "models/" + splash::importName(ip.model) + ".mesh";
                    if (!doc.mesh(baked)) doc.refreshAssets({baked});  // a model placed as parts: its baked mesh, once
                    const editor::MeshInfo* bi = doc.mesh(baked);
                    if (bi && bi->status == editor::AssetStatus::Ok) {
                        const int result = bi->triangles;
                        const int source =
                            cur.targetTriangles > 0 && cur.sourceTriangles > 0 ? cur.sourceTriangles : result;
                        const float share = float(result) / float(splash::kVisibleTriangleGuide);
                        const splash::BudgetBand band = splash::budgetBandOf(share);
                        const ImU32 col = band == splash::BudgetBand::Good   ? color::good
                                          : band == splash::BudgetBand::Warn ? color::warn
                                                                             : color::bad;
                        const std::string pct = std::to_string(int(std::lround(share * 100))) + "% of the " +
                                                std::to_string(splash::kVisibleTriangleGuide) + " in view";
                        const std::string counts =
                            (source != result ? std::to_string(source) + " \xe2\x86\x92 " : std::string()) +
                            std::to_string(result) + " triangles \xc2\xb7";
                        // A caption line under the row, label column included for room: the
                        // counts, then the share in its band's colour.
                        const float lh = measure(f.regular, type::caption, counts.c_str()).y;
                        const ImRect info(ImVec2(x0 + space::sm, y), ImVec2(tr.Max.x, y + lh + space::xs));
                        y = info.Max.y + space::xs;
                        ImGui::PushClipRect(info.Min, info.Max, true);
                        text(dl, info.Min, f.regular, type::caption, color::textDim, counts.c_str());
                        const float px =
                            info.Min.x + measure(f.regular, type::caption, counts.c_str()).x + space::xs * 2;
                        text(dl, ImVec2(px, info.Min.y), f.medium, type::caption, col, pct.c_str());
                        ImGui::PopClipRect();
                        interact("itrisinfo", info);
                        tooltip((std::to_string(source) + " triangles in the model, " + std::to_string(result) +
                                 " after simplifying: " + pct +
                                 " of the triangles the psxsplash docs suggest at most in view at once.")
                                    .c_str());
                        scriptLine("import.tris", "import triangles: " + std::to_string(source) + " -> " +
                                                      std::to_string(result) + " target " +
                                                      std::to_string(cur.targetTriangles) + " " +
                                                      splash::budgetBand(share));
                    }
                }
                ImRect lv =
                    irow("libakelost", "Bake lost detail",
                         "Shade the texture with the detail that simplifying removed. Best on hard-surface models. "
                         "Used with a Triangles target.");
                const ImRect lt(ImVec2(lv.Min.x, lv.GetCenter().y - 8), ImVec2(lv.Min.x + 30, lv.GetCenter().y + 8));
                nameRect("ibakelost", lt);  // --click @ibakelost
                if (toggle("ibakelost", lt, cur.bakeLost)) {
                    splash::ImportSettings next = ip.settings;
                    next.bakeLost = !next.bakeLost;
                    apply(next);
                }
                scriptLine("import.bakelost", std::string("import bake lost detail: ") + (cur.bakeLost ? "on" : "off"));
                ImRect mv = irow("limerge", "Merge meshes",
                                 "On makes each placed copy of the model one object drawing a single mesh. Off keeps "
                                 "the file's parts as "
                                 "child objects. Changing it rebuilds the copies already in the scene.");
                if (toggle("imerge",
                           ImRect(ImVec2(mv.Min.x, mv.GetCenter().y - 8), ImVec2(mv.Min.x + 30, mv.GetCenter().y + 8)),
                           cur.mergeMeshes)) {
                    splash::ImportSettings next = ip.settings;
                    next.mergeMeshes = !next.mergeMeshes;
                    apply(next);
                }
                const splash::BitDepth depths[3] = {splash::BitDepth::Bpp4, splash::BitDepth::Bpp8,
                                                    splash::BitDepth::Bpp16};
                int dCur = (int)(std::find(std::begin(depths), std::end(depths), cur.bitDepth) - std::begin(depths));
                int dPick =
                    dropdownMenu("idepth",
                                 irow("lidepth", "Bit depth for new objects",
                                      "Texture bit depth of the objects made from this model from now on, including "
                                      "ones Merge meshes rebuilds. Objects already placed keep theirs."),
                                 nullptr, bppLabel(cur.bitDepth), {"4 bpp", "8 bpp", "16 bpp"}, dCur);
                if (dPick >= 0 && depths[dPick] != cur.bitDepth) {
                    splash::ImportSettings next = ip.settings;
                    next.bitDepth = depths[dPick];
                    apply(next);
                }
                const splash::DynamicLighting lights[4] = {splash::DynamicLighting::Auto, splash::DynamicLighting::On,
                                                           splash::DynamicLighting::Off,
                                                           splash::DynamicLighting::Smooth};
                const char* lightNames[4] = {"Auto", "On", "Off", "Smooth"};
                int lCur = (int)(std::find(std::begin(lights), std::end(lights), cur.lighting) - std::begin(lights));
                int lPick =
                    dropdownMenu("ilight",
                                 irow("lilight", "Lighting for new objects",
                                      "Runtime lighting of the objects made from this model from now on. Auto: lit by "
                                      "runtime lights that reach it. Objects already placed keep theirs."),
                                 nullptr, lightNames[lCur], {"Auto", "On", "Off", "Smooth"}, lCur);
                if (lPick >= 0 && lights[lPick] != cur.lighting) {
                    splash::ImportSettings next = ip.settings;
                    next.lighting = lights[lPick];
                    apply(next);
                }
                // Pivot: a new origin for the mesh this object draws, every
                // object drawing it kept where it is (editor::setPivot, one
                // undo step). Off, saying why, where setPivot would refuse.
                {
                    if (ip.pivotFor != target || ip.pivotChecked != ip.checked) {
                        if (ip.pivotFor != target) ip.pivotCustom = ip.pivotHandles = false;
                        ip.pivotFor = target;
                        ip.pivotChecked = ip.checked;
                        ip.pivotBlocked =
                            target ? editor::pivotBlocker(doc, *target) : std::string("no object is selected");
                        if (!o->mesh || o->mesh->mesh.empty())
                            ip.pivotBlocked =
                                "this object draws no mesh itself: select the part of the model that does";
                    }
                    const std::string why = ip.pivotBlocked;
                    auto setIt = [&](editor::PivotMode mode, splash::Vec3 at) {
                        ip.pivotRequest = State::ImportPanel::PivotRequest{*target, int(mode), at};
                    };
                    ImRect pr =
                        irow("lipivot", "Pivot",
                             "Moves the origin of the mesh this object draws, without moving anything: Centre puts it "
                             "in the middle of the mesh, Bottom centre in the middle of its base, Custom where you "
                             "put it, by numbers or in the Scene view. Every object drawing the mesh "
                             "stays where it is and importing again keeps it. One undo step.");
                    nameRect("ipivot", pr);  // --click @ipivot
                    if (!why.empty()) {
                        interact("ipivot#off", pr);
                        tooltip(("Set pivot is off: " + why + ".").c_str());
                        ImGui::BeginDisabled(true);
                        dropdown("ipivot", pr, nullptr, "Unavailable");
                        ImGui::EndDisabled();
                        scriptLine("import.pivot", "import pivot: off (" + why + ")");
                    } else {
                        int pick = dropdownMenu("ipivot", pr, nullptr, ip.pivotCustom ? "Custom" : "Set...",
                                                {"Centre", "Bottom centre", "Custom"}, ip.pivotCustom ? 2 : -1);
                        if (pick == 0) setIt(editor::PivotMode::Centre, {});
                        if (pick == 1) setIt(editor::PivotMode::BottomCentre, {});
                        if (pick == 0 || pick == 1) ip.pivotCustom = ip.pivotHandles = false;
                        if (pick == 2 && !ip.pivotCustom) {
                            ip.pivotCustom = true;
                            ip.pivotAt[0] = ip.pivotAt[1] = ip.pivotAt[2] = 0;
                        }
                        scriptLine("import.pivot",
                                   std::string("import pivot: ready") + (ip.pivotCustom ? " custom" : ""));
                    }
                    if (ip.pivotCustom && why.empty()) {
                        // Two readings of one point, with a short label so the
                        // fields have room: how far it moves from where it is,
                        // and where that puts it in the model as imported.
                        auto wide = [&](const char* id, const char* label, const char* tip) {
                            const ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + rowH));
                            y += rowH;
                            return property(id, rr, 56, label, tip);
                        };
                        const auto kept = ip.settings.pivots.find(o->mesh->mesh);
                        const splash::Vec3 now = kept == ip.settings.pivots.end() ? splash::Vec3{} : kept->second;
                        const ImRect br =
                            wide("lipivotby", "Move by",
                                 "How far the origin moves from where it is now, in the mesh's own space, in metres. "
                                 "0, 0, 0 leaves it.");
                        cx.nameVec3("ipivotby", br);
                        vec3Field("ipivotby", br, fmtShort(ip.pivotAt[0], 3).c_str(),
                                  fmtShort(ip.pivotAt[1], 3).c_str(), fmtShort(ip.pivotAt[2], 3).c_str(), nullptr,
                                  ip.pivotAt);
                        const ImRect ar =
                            wide("lipivotat", "Origin",
                                 "Where that puts the origin, measured from the origin in the model's file.");
                        cx.nameVec3("ipivotat", ar);
                        float at[3] = {now.x + ip.pivotAt[0], now.y + ip.pivotAt[1], now.z + ip.pivotAt[2]};
                        const FieldEdit fe =
                            vec3Field("ipivotat", ar, fmtShort(at[0], 3).c_str(), fmtShort(at[1], 3).c_str(),
                                      fmtShort(at[2], 3).c_str(), nullptr, at);
                        if (fe.changed || fe.done)
                            ip.pivotAt[fe.index] = at[fe.index] - (fe.index == 0   ? now.x
                                                                   : fe.index == 1 ? now.y
                                                                                   : now.z);
                        ip.pivotShown = ImGui::GetFrameCount();
                        const ImVec2 bp(ar.Min.x, y + space::xxs);
                        float bw = 0;
                        if (button("ipivothandles", bp, icon::move,
                                   ip.pivotHandles ? "Moving in scene" : "Move in scene",
                                   ip.pivotHandles ? ButtonKind::Primary : ButtonKind::Secondary, &bw,
                                   "Handles in the Scene view that move this point instead of the object; Ctrl snaps."))
                            ip.pivotHandles = !ip.pivotHandles;
                        nameRect("ipivothandles", ImRect(bp, bp + ImVec2(bw, size::field + 6)));
                        const float aw = buttonWidth(nullptr, "Apply");
                        const ImVec2 ap(ar.Max.x - aw, bp.y);
                        nameRect("ipivotapply", ImRect(ap, ap + ImVec2(aw, size::field + 6)));  // --click @ipivotapply
                        if (button("ipivotapply", ap, nullptr, "Apply", ButtonKind::Secondary, nullptr,
                                   "Move the mesh's origin to this point; nothing in the scene moves."))
                            setIt(editor::PivotMode::Custom, {ip.pivotAt[0], ip.pivotAt[1], ip.pivotAt[2]});
                        y = bp.y + size::field + 6 + space::sm;
                        char line[160];
                        std::snprintf(line, sizeof line, "import pivot: by %.3f,%.3f,%.3f at %.3f,%.3f,%.3f",
                                      double(ip.pivotAt[0]), double(ip.pivotAt[1]), double(ip.pivotAt[2]),
                                      double(now.x + ip.pivotAt[0]), double(now.y + ip.pivotAt[1]),
                                      double(now.z + ip.pivotAt[2]));
                        scriptLine("import.pivotat", line);
                    }
                }
                // Every warning of the model's last import, each with its fix.
                const std::vector<std::string>& warns = doc.importWarnings(ip.model);
                if (!warns.empty()) {
                    y += space::sm;
                    const float ix = x0 + space::sm, tx = ix + 22, tw = x1 - space::sm - tx;
                    const std::string head = "Warnings (" + std::to_string(warns.size()) + ")";
                    text(dl, ImVec2(ix, y), f.medium, type::label, color::warn, icon::warning);
                    text(dl, ImVec2(tx, y), f.semibold, type::label, color::text, head.c_str());
                    y += measure(f.semibold, type::label, head.c_str()).y + space::sm;
                    for (const std::string& w : warns) {
                        const editor::ImportWarning e = editor::explainImportWarning(w);
                        std::string problem = e.problem;
                        if (!problem.empty() && problem[0] >= 'a' && problem[0] <= 'z')
                            problem[0] = char(problem[0] - 'a' + 'A');
                        dl->AddCircleFilled(ImVec2(ix + 8, y + 7), 2.5f, color::warn);
                        dl->AddText(f.regular, type::label, ImVec2(tx, y), color::text, problem.c_str(), nullptr, tw);
                        y += f.regular->CalcTextSizeA(type::label, FLT_MAX, tw, problem.c_str()).y + 2;
                        if (!e.fix.empty()) {
                            const std::string fix = "Fix: " + e.fix;
                            dl->AddText(f.regular, type::label, ImVec2(tx, y), color::textDim, fix.c_str(), nullptr,
                                        tw);
                            y += f.regular->CalcTextSizeA(type::label, FLT_MAX, tw, fix.c_str()).y;
                        }
                        y += space::sm;
                        ip.shown.push_back(w);
                    }
                }
            }
            sectionEnd(top);
        }
    }
}

}  // namespace mainscreen
