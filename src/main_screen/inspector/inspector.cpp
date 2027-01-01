#include "main_screen/inspector/sections/sections.h"
#include "main_screen/main_screen_internal.h"

namespace mainscreen {

void inspector(State& st, ImDrawList* dl, ImRect r, editor::Document& doc, const viewport::Ps1View& view) {
    Fonts& f = fonts();
    panel(dl, r);
    float y = panelHeader(dl, r, "", nullptr);
    // Two tabs (#343): the selection or the open scene's own settings, and
    // the settings the whole project shares, reachable whatever is selected.
    {
        // Picking another object brings the Inspector tab back to show it.
        static std::optional<editor::ObjectPath> seen;
        if (doc.selection() != seen) {
            if (doc.selection()) st.inspectorTab = 0;
            seen = doc.selection();
        }
        const float h = size::field + 2;
        st.inspectorTab =
            segmented("inspector.tab", ImVec2(r.Min.x + space::sm, r.Min.y + (size::panelHeader - h) * 0.5f),
                      {"Inspector", "Project settings"}, st.inspectorTab);
        scriptLine("inspector.tab", std::string("inspector: tab ") + (st.inspectorTab == 1 ? "project" : "inspector"));
    }
    if (st.inspectorTab == 1) {
        projectSettings(st, dl, r, y, doc);
        return;
    }
    // The UI tab inspects its canvas and elements.
    if (st.scripts.uiShown()) {
        st.canvasView.inspector(dl, r, y, doc);
        // A UI image's Texture takes a texture dragged from the Project panel,
        // as the scene inspector's asset fields do (#160).
        const ui::CanvasView::TextureField& tf = st.canvasView.textureField;
        if (tf.canvas >= 0)
            slotTarget(st, static_cast<int>(AssetSlot::UiTexture), {tf.canvas, tf.element}, tf.rect, tf.rect);
        // So does each Scene fonts Source: a .ttf, .otf or bitmap font .png (#285).
        for (const ui::CanvasView::FontField& ff : st.canvasView.fontFields)
            slotTarget(st, static_cast<int>(AssetSlot::UiFont), {}, ff.rect, ff.rect, ff.font);
        return;
    }
    // The lock pins what the inspector shows; selecting other objects leaves it there.
    const bool pinned = doc.pinned().has_value();
    if (iconButton("lockinsp", ImRect(ImVec2(r.Max.x - 32, r.Min.y + 5), ImVec2(r.Max.x - 6, r.Min.y + 29)), icon::lock,
                   pinned, pinned ? "Pinned: click to follow the selection again" : "Keep showing this object",
                   color::textDim, pinned || doc.selection()))
        doc.pin(pinned ? std::nullopt : doc.selection());

    // Scripted tests: the selection, once per change (#263): how many, the
    // primary, and every selected object in the Scene panel's order.
    if (namedRectsOn()) {
        static std::string last;
        std::string line = "selection: " + std::to_string(doc.selectionCount());
        if (const splash::Object* p = doc.selected()) line += " primary=" + p->name;
        std::string names;
        for (const editor::ObjectPath& p : doc.flatPaths())
            if (doc.isSelected(p)) names += (names.empty() ? "" : ";") + doc.object(p)->name;
        line += " all=" + names;
        if (line != last) {
            last = line;
            std::printf("%s\n", line.c_str());
            std::fflush(stdout);
        }
    }
    // Several selected (and the inspector not pinned): what they share.
    if (!doc.pinned() && doc.selectionCount() > 1) {
        multiInspector(st, dl, r, y, doc);
        return;
    }
    const std::optional<editor::ObjectPath> target = doc.pinned() ? doc.pinned() : doc.selection();
    const splash::Object* o = target ? doc.object(*target) : nullptr;
    if (!o) {
        sceneInspector(st, dl, r, y, doc);
        return;
    }
    ImGui::PushClipRect(ImVec2(r.Min.x, y), ImVec2(r.Max.x, r.Max.y - 1), true);
    // The object inspector's visible body: scripted tests check controls lie in it.
    nameRect("obj.panel", ImRect(ImVec2(r.Min.x, y), ImVec2(r.Max.x, r.Max.y - 1)));
    // Taller than the panel (several components), it scrolls with the wheel;
    // inspecting another object starts back at the top.
    static float scroll = 0;
    static editor::ObjectPath scrolled;
    if (scrolled != *target) {
        scrolled = *target;
        scroll = 0;
    }
    const float top0 = y;
    y -= scroll;

    float x0 = r.Min.x + space::md, x1 = r.Max.x - space::md;
    // Prefabs: the content of an instance is shown, not edited (it comes
    // from the prefab file); on an instance only the name, the active flags
    // and the transform are its own. What cannot change is drawn disabled
    // from `lockedFrom` down, and the document refuses such edits anyway.
    const bool partOfPrefab = doc.inInstance(*target);
    std::optional<float> lockedFrom;
    if (partOfPrefab) {
        const editor::ObjectPath ip = *doc.instanceRoot(*target);
        const std::string instName = doc.object(ip)->name, file = doc.object(ip)->prefab;
        const float h = 96;
        ImRect card(ImVec2(x0, y), ImVec2(x1, y + h));
        nameRect("obj.prefabpart", card);
        dl->AddRectFilled(card.Min, card.Max, (kind::prefab & 0x00ffffffu) | (24u << IM_COL32_A_SHIFT), radius::card);
        dl->AddRect(card.Min, card.Max, (kind::prefab & 0x00ffffffu) | (80u << IM_COL32_A_SHIFT), radius::card);
        ImGui::PushClipRect(card.Min, card.Max, true);
        text(dl, ImVec2(card.Min.x + space::md, card.Min.y + space::sm + 1), f.medium, type::icon - 1, kind::prefab,
             icon::package);
        text(dl, ImVec2(card.Min.x + space::md + 24, card.Min.y + space::sm + 2), f.semibold, type::body, color::text,
             ("Part of " + instName).c_str());
        text(dl, ImVec2(card.Min.x + space::md, card.Min.y + space::sm + 24), f.regular, type::caption, color::textDim,
             ("From " + file + ". Open the prefab to change it.").c_str());
        ImGui::PopClipRect();
        float bw = 0;
        const ImVec2 bp(card.Min.x + space::md, card.Max.y - space::sm - size::field - 6);
        if (button("obj.prefabpartopen", bp, nullptr, "Open prefab", ButtonKind::Secondary, &bw,
                   ("Edit " + file + "; every instance of it updates").c_str()))
            openPrefabUi(st, doc, file);
        if (button("obj.prefabpartselect", bp + ImVec2(bw + space::sm, 0), nullptr, "Select instance",
                   ButtonKind::Ghost, nullptr, ("Select " + instName + ", the instance this belongs to").c_str()))
            doc.select(ip);
        y += h + space::md;
        lockedFrom = y;
        ImGui::BeginDisabled(true);
    }
    // Object header.
    ObjectLook look = lookOf(*o, true);
    if (!o->prefab.empty()) look = {icon::package, kind::prefab};
    const splash::Object* parent = doc.parent(*target);
    std::string where = "in " + (parent ? parent->name : doc.sceneStem());
    ImRect ic(ImVec2(x0, y), ImVec2(x0 + 40, y + 40));
    dl->AddRectFilled(ic.Min, ic.Max, (look.color & 0x00ffffffu) | (34u << IM_COL32_A_SHIFT), radius::card);
    textCentered(dl, ic, f.medium, type::icon + 3, look.color, look.icon);
    const editor::ObjectPath path = *target;
    // Name: double-click to rename.
    {
        ImVec2 np(ic.Max.x + space::md, y + 2);
        ImRect field(np - ImVec2(space::xs + 2, 2), ImVec2(x1 - 30 - space::md, np.y + 19));
        std::string typed;
        TextEdit res = textEdit("objname", field, f.semibold, type::title, np.x, field.Max.x - space::xs, &typed);
        if (res == TextEdit::Inactive) {
            ImVec2 ns = measure(f.semibold, type::title, o->name.c_str());
            ImRect hit(np, np + ImVec2(std::max(ns.x, 40.0f), ns.y));
            interact("objname", hit);
            nameRect("obj.name", hit);
            tooltip("Double-click to rename (F2)");
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) beginTextEdit("objname", o->name);
            text(dl, np, f.semibold, type::title, color::text, o->name.c_str());
        } else if (res == TextEdit::Commit && !typed.empty() && typed != o->name) {
            renameFromUi(doc, path, typed);
        }
    }
    text(dl, ImVec2(ic.Max.x + space::md, y + 22), f.regular, type::caption, color::textFaint, where.c_str());
    if (toggle("objactive", ImRect(ImVec2(x1 - 30, y + 12), ImVec2(x1, y + 28)), o->active))
        doc.edit(path, [](splash::Object& ob) { ob.active = !ob.active; });
    tooltip(
        "Off leaves the object out of the game entirely. To have it in the game but switched off, turn off Start "
        "active.");
    y += 40 + space::lg;
    // On, but under an off parent: it is left out all the same. The nearest
    // off ancestor, found by path (a name copy, no pointer kept past an edit).
    std::string offVia;
    if (const splash::Object* self = doc.object(path); self && self->active)
        for (size_t k = path.size(); k-- > 1;) {
            const splash::Object* a = doc.object(editor::ObjectPath(path.begin(), path.begin() + static_cast<long>(k)));
            if (a && !a->active) {
                offVia = a->name;
                break;
            }
        }
    if (!offVia.empty()) {
        const std::string s = "Off because '" + offVia + "' is off";
        const ImVec2 at(x0, y);
        text(dl, at, f.regular, type::caption, color::warn, s.c_str());
        nameRect("obj.inheritedoff", ImRect(at, at + measure(f.regular, type::caption, s.c_str())));
        y += 16 + space::md;
    }

    const float lw = 96, rowH = 32;
    auto row = [&](const char* id, const char* label, const char* tip) {
        ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + rowH));
        y += rowH;
        return property(id, rr, lw, label, tip);
    };
    // A closed section's body still runs, under an empty clip rect: nothing
    // in it draws or takes input, and sectionEnd puts y back under the header.
    bool folded = false;
    auto fold = [&](bool open) {
        folded = !open;
        if (folded) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
    };
    auto sectionEnd = [&](float top) {
        endSectionCard(dl, !folded, x0, x1, top, y);
        folded = false;
    };
    // Returns true on the frame its fix button is clicked. Named obj.<id>,
    // its fix button obj.<id>.fix, for scripted tests.
    auto card = [&](const char* id, const char* title, const std::string& body, const char* fix) {
        bool fixed = false;
        ImRect fr;
        const ImVec2 at(x0 + space::sm, y + space::xs);
        const float w = x1 - x0 - space::sm * 2;
        float h = problemCard(id, at, w, title, body.c_str(), fix, &fixed, &fr);
        nameRect(std::string("obj.") + id, ImRect(at, at + ImVec2(w, h)));
        nameRect(std::string("obj.") + id + ".fix", fr);
        y += h + space::sm;
        return fixed;
    };
    // Card for a referenced file that is missing or could not be read; its
    // Locate file button reopens the field's file dialog.
    auto fileCard = [&](const char* id, editor::AssetStatus st, const std::string& path, const std::string& error) {
        if (st == editor::AssetStatus::Ok) return false;
        if (st == editor::AssetStatus::Missing)
            return card(id, "File not found", path.empty() ? "No file is set." : path, "Locate file");
        return card(id, "File could not be read", error, "Locate file");
    };

    // Start active: the object is in the game either way; off loads it hidden,
    // with no collision, until a script or cutscene switches it on.
    if (o->active) {
        // A spawn pool's copies always load inactive, so its switch shows off
        // and takes no clicks; the object's own startActive is kept.
        const bool pooled = o->spawnPool > 0;
        ImRect v = row("lstartactive", "Start active",
                       pooled ? "A spawn pool's copies always load inactive: Scene.Spawn switches one on. Set Pool to "
                                "Off to choose here."
                              : "Off loads the object hidden and without collision. Scripts (Entity.SetActive) and "
                                "cutscenes can switch it on.");
        const ImRect sw(ImVec2(v.Min.x, v.GetCenter().y - 8), ImVec2(v.Min.x + 30, v.GetCenter().y + 8));
        nameRect("obj.startactive", sw);
        ImGui::BeginDisabled(pooled);
        if (toggle("startactive", sw, pooled ? false : o->startActive) && !pooled)
            doc.edit(path, [](splash::Object& ob) { ob.startActive = !ob.startActive; });
        ImGui::EndDisabled();
        // Spawn pool, on the same row at its right: the pack holds that many
        // inactive copies, which Scene.Spawn hands out by the pool's name.
        // Off (0) costs no height; the Pool name row shows only for a pool.
        {
            const float fw = 72;
            const ImRect pr(ImVec2(v.Max.x - fw, v.Min.y), v.Max);
            const char* pl = "Pool";
            const ImVec2 ls = measure(f.regular, type::label, pl);
            const ImRect lr(ImVec2(pr.Min.x - space::sm - ls.x, v.Min.y), ImVec2(pr.Min.x - space::sm, v.Max.y));
            const Hit lh = interact("lspawnpool", lr, ImGuiItemFlags_NoTabStop | ImGuiItemFlags_NoNav);
            tooltip(
                "Spawn pool: how many copies of this object the pack holds for Lua's Scene.Spawn(name, x, y, z) to "
                "hand out "
                "and Scene.Despawn to take back. They all load inactive. Off (0) = not a pool; at most 255.");
            text(dl, ImVec2(lr.Min.x, centerY(f.regular, type::label, lr.Min.y, lr.Max.y)), f.regular, type::label,
                 lerpColor(color::textDim, color::text, lh.hover), pl);
            nameRect("obj.spawnpool", pr);
            float pv = float(o->spawnPool);
            const std::string shown = pooled ? std::to_string(o->spawnPool) : std::string("Off");
            const FieldEdit pe = numberField("spawnpool", pr, shown.c_str(), nullptr, 0, nullptr, &pv, true);
            if (pe.changed)
                doc.edit(
                    path,
                    [pv](splash::Object& ob) {
                        ob.spawnPool = splash::clampv(int(std::lround(pv)), 0, splash::kMaxSpawnPoolCopies);
                    },
                    "spawnpool");
            if (pe.done) doc.endMerge();
        }
        if (pooled) {
            std::string typed;
            const ImRect nr = row("lspawnpoolname", "Pool name",
                                  "What scripts spawn it by, as in Scene.Spawn(\"name\", x, y, z). "
                                  "Empty uses the object's name.");
            nameRect("obj.spawnpoolname", nr);
            if (textField("spawnpoolname", nr, o->spawnPoolName, &typed, o->name.c_str(), 255))
                doc.edit(path, [typed](splash::Object& ob) { ob.spawnPoolName = typed; });
        }
        y += space::md;
    }

    // Transform.
    const splash::Transform& t = o->transform;
    splash::Vec3 e = eulerDegrees(t.rotation);
    float top = y;
    fold(section("s_transform", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::move, color::textDim, "Transform",
                 true, true, false));
    y += 34 + space::xs;
    // Edits go through the history; a scrub merges into one step per field
    // until it is released (FieldEdit::done).
    auto commit = [&](const FieldEdit& fe, const std::string& key, const std::function<void(splash::Object&)>& fn) {
        if (fe.changed) doc.edit(path, fn, key + "." + std::to_string(fe.index));
        if (fe.done) doc.endMerge();
    };
    // A component removed from its section menu goes once drawing is done,
    // since the sections below still read it this frame.
    std::optional<editor::ComponentKind> toRemove;
    SectionMenu sectionMenus[static_cast<int>(editor::ComponentKind::Decal) + 1];
    auto menuOf = [&](editor::ComponentKind k) { return &sectionMenus[static_cast<int>(k)]; };
    float pos[3] = {t.position.x, t.position.y, t.position.z};
    FieldEdit fe = vec3Field(
        "pos", row("lpos", "Position", "Where the object sits, in metres, relative to its parent."),
        fmtFixed(t.position.x).c_str(), fmtFixed(t.position.y).c_str(), fmtFixed(t.position.z).c_str(), nullptr, pos);
    commit(fe, "pos", [&](splash::Object& ob) { ob.transform.position = {pos[0], pos[1], pos[2]}; });
    float rot[3] = {e.x, e.y, e.z};
    fe = vec3Field("rot", row("lrot", "Rotation", "Rotation around each axis, in degrees."), fmtShort(e.x).c_str(),
                   fmtShort(e.y).c_str(), fmtShort(e.z).c_str(), nullptr, rot);
    commit(fe, "rot", [&](splash::Object& ob) { ob.transform.rotation = quatFromEuler({rot[0], rot[1], rot[2]}); });
    float scl[3] = {t.scale.x, t.scale.y, t.scale.z};
    // The lock sits at the end of the label column, in the row's own height,
    // so nothing below moves. Drawn before the row so it takes the hover
    // from the label's tooltip area under it.
    {
        const float lx = x0 + space::sm + lw - 4, ly = y + rowH * 0.5f;
        const ImRect lr(ImVec2(lx - 22, ly - 11), ImVec2(lx, ly + 11));
        nameRect("obj.scllock", lr);
        // Saved with Play's tools, like the Game view's toggles.
        // Tab goes from Rotation Z straight to Scale X past it (#158).
        bool& on = st.play.tools.scaleLock;
        ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
        const bool flip =
            iconButton("scllock", lr, icon::scaleLock(on), on,
                       on ? "Scale locked: editing one axis scales all three by the same factor"
                          : "Lock the scale's proportions: editing one axis scales all three by the same factor");
        ImGui::PopItemFlag();
        if (flip) {
            on = !on;
            st.scaleLockFrom.reset();
            if (!st.play.settingsFile.empty()) editor::savePlayTools(st.play.settingsFile, st.play.tools);
        }
    }
    const ImRect sclRow = row("lscl", "Scale", "Size multiplier on each axis.");
    {
        const float w = (sclRow.GetWidth() - space::xs * 2) / 3;
        for (int i = 0; i < 3; ++i)
            nameRect(std::string("obj.scl.") + "xyz"[i],
                     ImRect(ImVec2(sclRow.Min.x + i * (w + space::xs), sclRow.Min.y),
                            ImVec2(sclRow.Min.x + i * (w + space::xs) + w, sclRow.Max.y)));
    }
    fe = vec3Field("scl", sclRow, fmtFixed(t.scale.x).c_str(), fmtFixed(t.scale.y).c_str(), fmtFixed(t.scale.z).c_str(),
                   nullptr, scl);
    if (fe.changed && st.play.tools.scaleLock) {
        // Every frame of a scrub scales from where the edit began, so the
        // proportions survive a pass through zero; a typed value is one frame.
        if (!st.scaleLockFrom || !(t.scale == st.scaleLockWrote)) st.scaleLockFrom = t.scale;
        const splash::Vec3 ns = editor::lockedScale(*st.scaleLockFrom, fe.index, scl[fe.index]);
        scl[0] = ns.x, scl[1] = ns.y, scl[2] = ns.z;
        st.scaleLockWrote = ns;
    }
    if (fe.done) st.scaleLockFrom.reset();
    commit(fe, "scl", [&](splash::Object& ob) { ob.transform.scale = {scl[0], scl[1], scl[2]}; });
    sectionEnd(top);
    // What the component sections below read and advance (sections/sections.h).
    ObjectInspector cx{.st = st,
                       .dl = dl,
                       .r = r,
                       .doc = doc,
                       .view = view,
                       .f = f,
                       .y = y,
                       .target = target,
                       .o = o,
                       .x0 = x0,
                       .x1 = x1,
                       .partOfPrefab = partOfPrefab,
                       .lockedFrom = lockedFrom,
                       .path = path,
                       .offVia = offVia,
                       .lw = lw,
                       .rowH = rowH,
                       .folded = folded,
                       .top = top,
                       .row = row,
                       .fold = fold,
                       .sectionEnd = sectionEnd,
                       .card = card,
                       .fileCard = fileCard,
                       .commit = commit,
                       .menuOf = menuOf};

    // What the object is doing in the running game.
    inGameSection(cx);

    // A prefab instance: its file, Open (prefab mode) and Unpack. Its
    // components below come from the file, so they show disabled.
    prefabInstanceSection(cx);

    // Import settings of the model the object's mesh came from; for the top
    // of a placed model, the first mesh below it.
    auto nameVec3 = [&](const std::string& name, ImRect r) {
        const float gap = space::xs, w = (r.GetWidth() - gap * 2) / 3;
        for (int i = 0; i < 3; ++i)
            nameRect(name + "." + "xyz"[i],
                     ImRect(ImVec2(r.Min.x + i * (w + gap), r.Min.y), ImVec2(r.Min.x + i * (w + gap) + w, r.Max.y)));
    };
    cx.nameVec3 = nameVec3;
    modelImportSection(cx);

    // A line printed once per change under scripted runs (the scene: line's
    // pattern). An empty line prints nothing and lets the next one print again.
    auto report = [&](const char* tag, const std::string& line) {
        if (!namedRectsOn()) return;
        static std::map<std::string, std::string> reported;
        std::string& last = reported[tag];
        if (last == line) return;
        last = line;
        if (line.empty()) return;
        std::printf("%s\n", line.c_str());
        std::fflush(stdout);
    };
    cx.report = report;
    report("offvia", offVia.empty() ? std::string() : "object: " + o->name + " off via " + offVia);
    // This object's mesh colour, audio and skin lines; cleared when it has none.
    std::string meshColLine, materialLines, uvOffLine, audioLine, skinLine, interactLine, texHolesLine, flatColLine,
        paintLine, paletteLine;
    cx.meshColLine = &meshColLine;
    cx.materialLines = &materialLines;
    cx.uvOffLine = &uvOffLine;
    cx.audioLine = &audioLine;
    cx.skinLine = &skinLine;
    cx.interactLine = &interactLine;
    cx.texHolesLine = &texHolesLine;
    cx.flatColLine = &flatColLine;
    cx.paintLine = &paintLine;
    cx.paletteLine = &paletteLine;

    // Mesh.
    // A labelled on/off switch; a click flips it through `flip` (one undo step).
    // Named obj.<id> for scripted tests.
    auto toggleRow = [&](const char* id, const char* label, const char* tip, bool on, void (*flip)(splash::Object&)) {
        std::string lid = std::string("l") + id;
        ImRect fr = row(lid.c_str(), label, tip);
        ImRect sw(ImVec2(fr.Min.x, fr.GetCenter().y - 8), ImVec2(fr.Min.x + 30, fr.GetCenter().y + 8));
        nameRect(std::string("obj.") + id, sw);
        if (toggle(id, sw, on)) doc.edit(path, flip);
    };
    cx.toggleRow = toggleRow;
    // Shades rows from `from` down to y: settings that stay editable but do
    // nothing until another one is turned on.
    auto dimFrom = [&](float from) {
        dl->AddRectFilled(ImVec2(x0 + space::sm, from), ImVec2(x1 - space::sm, y), rgb(0x1b1e24, 150));
    };
    cx.dimFrom = dimFrom;
    meshSection(cx);

    // Collider.
    colliderSection(cx);

    // Light.
    lightSection(cx);

    // Script.
    scriptSection(cx);

    // Components the inspector shows a few fields of.
    auto compSection = [&](const char* id, editor::ComponentKind k) {
        ObjectLook lk = lookOf(k);
        fold(section(id, ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), lk.icon, lk.color, editor::info(k).label, true,
                     true, true, menuOf(k)));
        y += 34 + space::xs;
    };
    cx.compSection = compSection;
    auto number = [&](const char* id, const char* label, const char* tip, float v, const char* unit, const char* key,
                      float lo, float hi, const std::function<void(splash::Object&, float)>& set, int decimals = 2) {
        float nv = v;
        const std::string shown = fmtShort(v, decimals);
        std::string lid = std::string("l") + id;
        const ImRect fr = row(lid.c_str(), label, tip);
        nameRect(std::string("obj.") + id, fr);
        commit(numberField(id, fr, shown.c_str(), unit, 0, nullptr, &nv), key,
               [&](splash::Object& ob) { set(ob, splash::clampv(nv, lo, hi)); });
        return shown;
    };
    cx.number.fn = number;
    // What the last export's nav bake made of the scene: psxsplash only gives
    // the player the camera and the controller when there are nav regions.
    auto navNotes = [&]() {
        const std::optional<splash::ExportResult>& res = st.live.result();
        if (!res || !res->ok() || !res->stats.navWanted) return;
        const splash::ExportStats& s = res->stats;
        auto note = [&](const std::string& t, ImU32 col) {
            const float tx = x0 + space::sm, w = x1 - space::sm - tx;
            dl->AddText(f.regular, type::caption, ImVec2(tx, y), col, t.c_str(), nullptr, w);
            y += f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t.c_str()).y + space::sm;
        };
        if (s.navRegions == 0) {
            // Mesh objects the bake skips: no collider, or a collider that is not Static.
            std::vector<editor::ObjectPath> meshes;
            editor::ObjectPath at;
            std::function<void(const std::vector<splash::Object>&)> walk =
                [&](const std::vector<splash::Object>& objs) {
                    for (size_t i = 0; i < objs.size(); i++) {
                        at.push_back(int(i));
                        const splash::Object& ob = objs[i];
                        if (ob.active && ob.mesh && !ob.skin &&
                            (!ob.collider || ob.collider->kind == splash::ColliderKind::None))
                            meshes.push_back(at);
                        walk(ob.children);
                        at.pop_back();
                    }
                };
            walk(doc.scene().objects);
            std::string body =
                "The nav bake found no ground to stand on, so the game keeps the camera at the origin and ignores the "
                "controller. The player walks on meshes with a Static collider that are flat enough and wider than the "
                "player.";
            if (!meshes.empty()) {
                body += meshes.size() == 1 ? std::string(" 1 mesh has no collider: the fix gives it a Static one.")
                                           : " " + std::to_string(meshes.size()) +
                                                 " meshes have no collider: the fix gives them a Static one.";
                if (card("navempty", "The player can't walk", body, "Make meshes walkable"))
                    doc.editMany(meshes, [](splash::Object& ob) {
                        if (!ob.collider) ob.collider = splash::ColliderComponent{};
                        ob.collider->kind = splash::ColliderKind::Static;
                    });
            } else {
                note("The player can't walk. " + body, color::warn);
            }
        } else if (splash::navCoarsened(s)) {
            char buf[256];
            std::snprintf(
                buf, sizeof buf,
                "The walkable ground is %.0f x %.0f m, so the nav bake uses %.2f m cells instead of %.2f m to keep "
                "export fast. Walls and ledges are placed to about %.2f m.",
                double(s.navExtentX), double(s.navExtentZ), double(s.navCellSize), double(s.navCellSizeAsked),
                double(s.navCellSize));
            note(buf, color::textFaint);
        }
        // Regions whose one floor plane strays from the ground by more than
        // the bake's Max plane error: psxsplash stands the player on the plane.
        if (s.navRegions > 0) {
            int over = 0;
            for (const splash::ExportStats::NavRegionInfo& ri : s.navInfo)
                if (ri.planeDeviation > s.navMaxPlaneError + 1e-6f) over++;
            const std::string limit = fmtShort(s.navMaxPlaneError, 3);
            report("navplane", "nav plane: " + std::to_string(over) + " over " + limit);
            if (over > 0) {
                const std::string t =
                    (over == 1 ? std::string("1 nav region is") : std::to_string(over) + " nav regions are") +
                    " more than " + limit + " m off " + (over == 1 ? "its" : "their") +
                    " floor plane, so the player may float or sink there. Try the Terrain preset or a lower "
                    "Merge region area.";
                const float tx = x0 + space::sm, w = x1 - space::sm - tx;
                const float th = f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t.c_str()).y;
                nameRect("obj.navplane", ImRect(ImVec2(tx, y), ImVec2(tx + w, y + th)));
                note(t, color::warn);
            }
        }
    };
    cx.navNotes = navNotes;
    // The voxel size of the nav bake, and what the bake makes of the agent in
    // those voxels (core/navregion.cpp: height and climb in cell heights,
    // radius in cell sizes). A step lower than one cell height climbs nothing.
    auto navCells = [&](const char* prefix, const char* who, const splash::NavBakeSettings& nb, float agentHeight,
                        float agentRadius, splash::NavBakeSettings* (*bakeOf)(splash::Object&)) {
        const std::string cid = std::string(prefix) + "cell", hid = std::string(prefix) + "cellh";
        const std::string over =
            std::string(who) == "player" ? " A Navigation component in the scene overrides it." : "";
        const std::string ctip =
            "Width of the nav bake's voxels. Smaller follows walls and ledges more closely and bakes slower; a "
            "large walkable area gets bigger cells to keep export fast." +
            over;
        const std::string htip =
            "Height of the nav bake's voxels. Step height and headroom are rounded down and up to it." + over;
        const std::string shownCs = number(
            cid.c_str(), "Cell size", ctip.c_str(), nb.cellSize, "m", cid.c_str(), 0.01f, 1,
            [bakeOf](splash::Object& ob, float v) { bakeOf(ob)->cellSize = v; }, 3);
        const std::string shownCh = number(
            hid.c_str(), "Cell height", htip.c_str(), nb.cellHeight, "m", hid.c_str(), 0.01f, 1,
            [bakeOf](splash::Object& ob, float v) { bakeOf(ob)->cellHeight = v; }, 3);
        const int vh = int(std::ceil(double(agentHeight) / nb.cellHeight));
        const int vr = int(std::ceil(double(agentRadius) / nb.cellSize));
        const int vc = int(std::floor(double(nb.maxStepHeight) / nb.cellHeight));
        char buf[160];
        std::snprintf(buf, sizeof buf, "Voxels: height %d, radius %d, climb %d (%.3f m)", vh, vr, vc,
                      double(vc) * nb.cellHeight);
        const float tx = x0 + space::sm + lw, w = x1 - space::sm - tx;
        const float th = f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, buf).y;
        nameRect(std::string("obj.") + prefix + "voxels", ImRect(ImVec2(tx, y), ImVec2(x1 - space::sm, y + th)));
        dl->AddText(f.regular, type::caption, ImVec2(tx, y), vc == 0 ? color::warn : color::textFaint, buf, nullptr, w);
        y += th + space::sm;
        report((std::string(prefix) + "vox").c_str(), std::string(who) + " cells: " + shownCs + " x " + shownCh +
                                                          " voxels: height " + std::to_string(vh) + " radius " +
                                                          std::to_string(vr) + " climb " + std::to_string(vc));
    };
    cx.navCells = navCells;
    // The nav bake's region settings: SplashEdit's three presets, and the
    // fields themselves under a Bake details disclosure (closed at first).
    auto navBake = [&](const char* prefix, const char* who, const splash::NavBakeSettings& live,
                       splash::NavBakeSettings* (*bakeOf)(splash::Object&)) {
        // A copy: a preset click edits the component mid-frame, and the
        // caption, fields and scripted line all show the frame's start.
        const splash::NavBakeSettings nb = live;
        const std::string p = prefix;
        const std::string over =
            std::string(who) == "player" ? " A Navigation component in the scene overrides it." : "";
        // Preset: what the settings match now in the field column, the three
        // buttons on the line under it (they need the panel's full width).
        const ImRect fr =
            row(("l" + p + "preset").c_str(), "Preset",
                ("Sets the region settings below for a kind of scene. Step height and slope are kept." + over).c_str());
        const int match = splash::matchingNavPreset(nb);
        static const char* const matchNames[3] = {"Indoor", "Terrain", "Multi-Level"};
        static const char* const matchKeys[3] = {"indoor", "terrain", "multilevel"};
        const std::string now = match < 0 ? std::string("Custom") : std::string("Matches ") + matchNames[match];
        {
            const ImVec2 sz = measure(f.regular, type::label, now.c_str());
            const ImVec2 at(fr.Min.x, std::floor(fr.GetCenter().y - sz.y * 0.5f));
            text(dl, at, f.regular, type::label, match < 0 ? color::textDim : color::text, now.c_str());
            nameRect("obj." + p + "presetnow", ImRect(at, at + sz));
            report((p + "presetnow").c_str(), std::string(who) + " preset: " + now);
        }
        struct PresetButton {
            const char* key;
            const char* label;
            const char* tip;
            splash::NavPreset preset;
        };
        static const PresetButton presets[3] = {
            {"indoor", "Indoor", "For architectural and indoor scenes with flat floors and walls.",
             splash::NavPreset::Indoor},
            {"terrain", "Terrain", "For natural terrain, hills and outdoor scenes.", splash::NavPreset::Terrain},
            {"multilevel", "Multi-Level", "For multi-storey buildings, bridges and overlapping floors.",
             splash::NavPreset::MultiLevel}};
        float bx = x0 + space::sm;
        for (const PresetButton& pb : presets) {
            const std::string bid = "obj." + p + "preset." + pb.key;
            float bw = 0;
            if (button(bid.c_str(), ImVec2(bx, y), nullptr, pb.label, ButtonKind::Secondary, &bw, pb.tip)) {
                const splash::NavPreset pr = pb.preset;
                doc.edit(path, [bakeOf, pr](splash::Object& ob) { splash::applyNavPreset(*bakeOf(ob), pr); });
            }
            bx += bw + space::sm;
        }
        y += size::field + 6 + space::sm;
        // Bake details disclosure.
        bool& open = st.navBakeDetails[p == "p" ? 0 : 1];
        {
            const std::string did = "obj." + p + "bakedetails";
            const ImRect dr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + 24));
            const Hit h = interact(did.c_str(), dr);
            nameRect(did, dr);
            tooltip(
                "The settings the presets change: how the walkable ground is split into regions and how closely each "
                "region's floor follows the ground.");
            if (h.clicked) open = !open;
            const ImU32 col = lerpColor(color::textDim, color::text, h.hover);
            text(dl, ImVec2(dr.Min.x, centerY(f.medium, type::icon, dr.Min.y, dr.Max.y)), f.medium, type::icon - 2, col,
                 open ? icon::chevronDown : icon::chevronRight);
            text(dl, ImVec2(dr.Min.x + 18, centerY(f.regular, type::label, dr.Min.y, dr.Max.y)), f.regular, type::label,
                 col, "Bake details");
            y += 24 + space::xs;
        }
        static const char* const partNames[3] = {"Watershed", "Monotone", "Layer"};
        static const char* const partKeys[3] = {"watershed", "monotone", "layer"};
        const int part = std::clamp(int(nb.partition), 0, 2);
        std::string sMin = fmtShort(float(nb.minRegionArea), 0), sMerge = fmtShort(float(nb.mergeRegionArea), 0),
                    sSimp = fmtShort(nb.maxSimplifyError), sEdge = fmtShort(nb.maxEdgeLength),
                    sDist = fmtShort(nb.detailSampleDist), sErr = fmtShort(nb.detailMaxError, 3),
                    sPlane = fmtShort(nb.maxPlaneError, 3);
        if (open) {
            const std::string pid = "obj." + p + "part";
            const ImRect mr = row(
                ("l" + p + "part").c_str(), "Method",
                ("Watershed: classic, best for indoor and architectural scenes; can make oversized regions on rolling "
                 "terrain. Monotone: more uniform regions, better for open terrain. Layer: keeps overlapping floors "
                 "and "
                 "bridges apart." +
                 over)
                    .c_str());
            nameRect(pid, mr);
            const int pick = dropdownMenu(pid.c_str(), mr, nullptr, partNames[part],
                                          {partNames[0], partNames[1], partNames[2]}, part);
            if (pick >= 0 && pick != part)
                doc.edit(path,
                         [bakeOf, pick](splash::Object& ob) { bakeOf(ob)->partition = splash::NavPartition(pick); });
            auto num = [&](const char* suffix, const char* label, const std::string& tip, float v, const char* unit,
                           float lo, float hi, void (*set)(splash::NavBakeSettings&, float), int decimals) {
                const std::string id = p + suffix;
                return number(
                    id.c_str(), label, (tip + over).c_str(), v, unit, id.c_str(), lo, hi,
                    [bakeOf, set](splash::Object& ob, float x) { set(*bakeOf(ob), x); }, decimals);
            };
            sMin = num(
                "minarea", "Min region area", "Regions smaller than this many voxels are removed. Typical 4 to 16.",
                float(nb.minRegionArea), "voxels", 1, 1000,
                [](splash::NavBakeSettings& n, float x) { n.minRegionArea = int(std::lround(x)); }, 0);
            sMerge = num(
                "mergearea", "Merge region area",
                "Regions smaller than this many voxels merge into their largest neighbour. The most important setting "
                "for "
                "terrain: high values make big regions whose single floor plane can't follow hills; 4 to 8 keeps "
                "floors "
                "accurate at the cost of more regions.",
                float(nb.mergeRegionArea), "voxels", 1, 1000,
                [](splash::NavBakeSettings& n, float x) { n.mergeRegionArea = int(std::lround(x)); }, 0);
            sSimp = num(
                "simplify", "Max simplify error",
                "How far region edges may stray from the voxel outline, in metres. Flat floors 1 to 2, terrain 0.3 to "
                "0.6.",
                nb.maxSimplifyError, "m", 0.1f, 10, [](splash::NavBakeSettings& n, float x) { n.maxSimplifyError = x; },
                2);
            sEdge = num(
                "edgelen", "Max edge length",
                "Longest region edge, in metres. Shorter gives smaller regions with better floor fits. Terrain 4 to 6, "
                "indoors 8 to 16.",
                nb.maxEdgeLength, "m", 0, 100, [](splash::NavBakeSettings& n, float x) { n.maxEdgeLength = x; }, 2);
            sDist = num(
                "detdist", "Detail sample dist",
                "Height sampling distance, in cell sizes. Lower follows slopes more closely. Typical 4 to 8.",
                nb.detailSampleDist, "x cells", 0, 32,
                [](splash::NavBakeSettings& n, float x) { n.detailSampleDist = x; }, 2);
            sErr = num(
                "deterr", "Detail max error",
                "Largest height error allowed when sampling the floor, in metres. Typical 0.01 to 0.05.",
                nb.detailMaxError, "m", 0.001f, 1, [](splash::NavBakeSettings& n, float x) { n.detailMaxError = x; },
                3);
            sPlane = num(
                "planeerr", "Max plane error",
                "Regions whose floor plane is further than this from the ground get a warning: the player may float or "
                "sink "
                "there. Typical 0.05 to 0.2.",
                nb.maxPlaneError, "m", 0.001f, 10, [](splash::NavBakeSettings& n, float x) { n.maxPlaneError = x; }, 3);
        }
        report((p + "bake").c_str(), std::string(who) + " bake: preset " +
                                         (match < 0 ? std::string("custom") : matchKeys[match]) + " method " +
                                         partKeys[part] + " area " + sMin + "/" + sMerge + " simplify " + sSimp +
                                         " edge " + sEdge + " detail " + sDist + "/" + sErr + " plane " + sPlane);
    };
    cx.navBake = navBake;
    playerSection(cx);
    navigationSection(cx);
    triggerSection(cx);
    hitBoxSection(cx);
    // Scripted checks name each axis of a vec3Field: <name>.x/.y/.z.
    roomSection(cx);
    terrainSection(cx);
    walkoffSection(cx);
    portalSection(cx);
    interactableSection(cx);
    audioSection(cx);
    skinSection(cx);

    agentSection(cx);

    pathSection(cx);

    followPathSection(cx);
    fixedCameraSection(cx);

    particlesSection(cx);

    decalSection(cx);

    for (const editor::ComponentInfo& c : editor::components()) {
        const SectionMenu& m = sectionMenus[static_cast<int>(c.kind)];
        if (m.remove) toRemove = c.kind;
        if (m.copy) copyComponent(st, *o, c.kind);
    }

    report("meshcol", meshColLine);
    report("flatcolor", flatColLine);
    report("paint", paintLine);
    report("materials", materialLines);
    report("uvoffset", uvOffLine);
    report("texholes", texHolesLine);
    report("palette", paletteLine);
    report("audio", audioLine);
    report("skin", skinLine);
    report("interact", interactLine);

    // Add component.
    ImRect add(ImVec2(x0, y), ImVec2(x1, y + 34));
    if (const editor::ComponentClip* clip = copiedComponent(st)) {
        add.Max.x = x0 + 150;
        pasteButton(st, doc, {path}, *clip, ImRect(ImVec2(add.Max.x + space::sm, y), ImVec2(x1, y + 34)));
    }
    Hit h = interact("addcomp", add);
    nameRect("obj.addcomp", add);
    dl->AddRect(add.Min, add.Max, h.hover > 0.5f ? color::accent : color::borderStrong, radius::card, 0, 1.0f);
    if (h.hover > 0) dl->AddRectFilled(add.Min, add.Max, rgb(0x8b7bff, (int)(28 * h.hover)), radius::card);
    const char* lbl = "Add component";
    float lwid = measure(f.medium, type::body, lbl).x + 22;
    float lx = add.GetCenter().x - lwid * 0.5f;
    text(dl, ImVec2(lx, add.Min.y + 8), f.medium, type::icon, color::textDim, icon::plus);
    text(dl, ImVec2(lx + 22, add.Min.y + 8), f.medium, type::body, color::textDim, lbl);
    if (h.clicked) st.openAddComponent = true;
    // Shine, its own section after everything else (Add component included),
    // so an object without shine draws every other row where it always did.
    float bottom = add.Max.y;
    shineSection(cx, add, bottom);
    lodSection(cx, bottom);
    if (lockedFrom) {
        ImGui::EndDisabled();
        // Drawn over what it covers: the custom-drawn fields ignore ImGui's disabled alpha.
        dl->AddRectFilled(ImVec2(r.Min.x, std::max(*lockedFrom, top0)), ImVec2(r.Max.x - 6, bottom + space::sm),
                          (color::panel & 0x00ffffffu) | (150u << IM_COL32_A_SHIFT));
        st.openAddComponent = false;
    }
    ImGui::PopClipRect();
    scrollPanelBody(dl, r, top0, bottom + space::xl - (top0 - scroll), scroll);

    // The Add component picker, under the button. Components already on the
    // object are left out; ones it cannot take yet show why.
    const char* pid = "##addcomponent";
    if (st.openAddComponent) {
        st.openAddComponent = false;
        st.pickQuery.clear();
        ImGui::OpenPopup(pid);
    }
    if (ImGui::IsPopupOpen(pid)) {
        std::vector<editor::ComponentKind> kinds;
        std::vector<std::pair<const char*, const char*>> keys;
        for (const editor::ComponentInfo& c : editor::components()) {
            if (editor::hasComponent(*o, c.kind)) continue;
            kinds.push_back(c.kind);
            keys.push_back({c.label, c.keywords});
        }
        std::vector<int> order = editor::rank(st.pickQuery, keys);
        std::vector<std::string> why;
        why.reserve(order.size());
        std::vector<PickerItem> items;
        for (int i : order) {
            const editor::ComponentInfo& c = editor::info(kinds[i]);
            ObjectLook lk = lookOf(c.kind);
            why.push_back(editor::cannotAdd(*o, c.kind));
            items.push_back({lk.icon, lk.color, c.label, c.blurb, why.back().empty() ? nullptr : why.back().c_str()});
        }
        int pick =
            picker(pid, ImVec2(add.Min.x, add.Max.y + space::xs), x1 - x0, "Add component", &st.pickQuery, items);
        if (pick >= 0) {
            editor::ComponentKind k = kinds[order[pick]];
            doc.edit(path, [k, &doc](splash::Object& ob) {
                if (!editor::addComponent(ob, k)) return;
                if (k == editor::ComponentKind::Terrain) placeNewTerrain(doc, ob);
                if (k == editor::ComponentKind::HitBox) fitHitBox(doc, ob);
            });
        }
    }
    if (toRemove) {
        editor::ComponentKind k = *toRemove;
        doc.edit(path, [k](splash::Object& ob) { editor::removeComponent(ob, k); });
    }
}

}  // namespace mainscreen
