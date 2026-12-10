#include "mockup/main_screen_internal.h"

namespace mockup {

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
        st.inspectorTab = segmented("inspector.tab", ImVec2(r.Min.x + space::sm, r.Min.y + (size::panelHeader - h) * 0.5f),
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
    if (iconButton("lockinsp", ImRect(ImVec2(r.Max.x - 32, r.Min.y + 5), ImVec2(r.Max.x - 6, r.Min.y + 29)), icon::lock, pinned,
                   pinned ? "Pinned: click to follow the selection again" : "Keep showing this object", color::textDim,
                   pinned || doc.selection()))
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
        text(dl, ImVec2(card.Min.x + space::md, card.Min.y + space::sm + 1), f.medium, type::icon - 1, kind::prefab, icon::package);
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
        if (button("obj.prefabpartselect", bp + ImVec2(bw + space::sm, 0), nullptr, "Select instance", ButtonKind::Ghost, nullptr,
                   ("Select " + instName + ", the instance this belongs to").c_str()))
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
    tooltip("Off leaves the object out of the game entirely. To have it in the game but switched off, turn off Start active.");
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
        if (folded) {
            ImGui::PopClipRect();
            folded = false;
            y = top + 34 + space::md;
            return;
        }
        dl->AddRect(ImVec2(x0, top), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
        y += space::sm + space::md;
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
        if (st == editor::AssetStatus::Missing) return card(id, "File not found", path.empty() ? "No file is set." : path, "Locate file");
        return card(id, "File could not be read", error, "Locate file");
    };

    // Start active: the object is in the game either way; off loads it hidden,
    // with no collision, until a script or cutscene switches it on.
    if (o->active) {
        ImRect v = row("lstartactive", "Start active",
                       "Off loads the object hidden and without collision. Scripts (Entity.SetActive) and cutscenes can switch it on.");
        if (toggle("startactive", ImRect(ImVec2(v.Min.x, v.GetCenter().y - 8), ImVec2(v.Min.x + 30, v.GetCenter().y + 8)), o->startActive))
            doc.edit(path, [](splash::Object& ob) { ob.startActive = !ob.startActive; });
        y += space::md;
    }

    // Transform.
    const splash::Transform& t = o->transform;
    splash::Vec3 e = eulerDegrees(t.rotation);
    float top = y;
    fold(section("s_transform", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::move, color::textDim, "Transform", true, true, false));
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
    bool removedFlags[static_cast<int>(editor::ComponentKind::Decal) + 1] = {};
    auto removeFlag = [&](editor::ComponentKind k) { return &removedFlags[static_cast<int>(k)]; };
    float pos[3] = {t.position.x, t.position.y, t.position.z};
    FieldEdit fe = vec3Field("pos", row("lpos", "Position", "Where the object sits, in metres, relative to its parent."),
                             fmtFixed(t.position.x).c_str(), fmtFixed(t.position.y).c_str(), fmtFixed(t.position.z).c_str(), nullptr, pos);
    commit(fe, "pos", [&](splash::Object& ob) { ob.transform.position = {pos[0], pos[1], pos[2]}; });
    float rot[3] = {e.x, e.y, e.z};
    fe = vec3Field("rot", row("lrot", "Rotation", "Rotation around each axis, in degrees."), fmtShort(e.x).c_str(), fmtShort(e.y).c_str(),
                   fmtShort(e.z).c_str(), nullptr, rot);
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
        const bool flip = iconButton("scllock", lr, icon::scaleLock(on), on,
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
            nameRect(std::string("obj.scl.") + "xyz"[i], ImRect(ImVec2(sclRow.Min.x + i * (w + space::xs), sclRow.Min.y),
                                                                ImVec2(sclRow.Min.x + i * (w + space::xs) + w, sclRow.Max.y)));
    }
    fe = vec3Field("scl", sclRow, fmtFixed(t.scale.x).c_str(), fmtFixed(t.scale.y).c_str(), fmtFixed(t.scale.z).c_str(), nullptr, scl);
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

    // A prefab instance: its file, Open (prefab mode) and Unpack. Its
    // components below come from the file, so they show disabled.
    if (!o->prefab.empty() && !partOfPrefab) {
        const std::string file = o->prefab;
        const float h = o->prefabResolved ? 90 : 108;
        ImRect card(ImVec2(x0, y), ImVec2(x1, y + h));
        nameRect("obj.prefab", card);
        dl->AddRectFilled(card.Min, card.Max, (kind::prefab & 0x00ffffffu) | (24u << IM_COL32_A_SHIFT), radius::card);
        dl->AddRect(card.Min, card.Max, (kind::prefab & 0x00ffffffu) | (80u << IM_COL32_A_SHIFT), radius::card);
        ImGui::PushClipRect(card.Min, card.Max, true);
        text(dl, ImVec2(card.Min.x + space::md, card.Min.y + space::sm + 1), f.medium, type::icon - 1, kind::prefab, icon::package);
        text(dl, ImVec2(card.Min.x + space::md + 24, card.Min.y + space::sm + 2), f.semibold, type::body, color::text, "Prefab");
        const ImVec2 fp(card.Min.x + space::md + 24 + measure(f.semibold, type::body, "Prefab").x + space::sm, card.Min.y + space::sm + 4);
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

    // Import settings of the model the object's mesh came from; for the top
    // of a placed model, the first mesh below it.
    {
        std::function<const splash::Object*(const splash::Object&)> withMesh = [&](const splash::Object& ob) -> const splash::Object* {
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
                text(dl, ImVec2(std::max(fx, fr - fsz.x), centerY(f.regular, type::caption, head.Min.y, head.Max.y)), f.regular, type::caption,
                     color::textFaint, file.c_str());
                ImGui::PopClipRect();
                interact("s_import#file", ImRect(ImVec2(std::max(fx, fr - fsz.x), head.Min.y), ImVec2(fr, head.Max.y)));
                tooltip(("Imported from models/" + file + (ip.settings.source.empty() ? std::string() : ", copied from " + ip.settings.source) +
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
                    st.reimports.push_back({ip.model, was != next.mergeMeshes ? std::optional<bool>(was) : std::nullopt});
                };
                // A scrub shows its value as it goes and applies on release.
                auto scrub = [&](const FieldEdit& fe, float v, const std::function<void(splash::ImportSettings&, float)>& set) {
                    if (fe.changed) {
                        if (!ip.editing) ip.editing = ip.settings;
                        set(*ip.editing, v);
                    }
                    if (fe.done && ip.editing) apply(*ip.editing);
                };
                float sv = cur.scale;
                FieldEdit sfe = numberField("iscale", irow("liscale", "Scale",
                                                           "Multiplies the model's size: every position in it and every part's offset. "
                                                           "1 keeps the size in the file, in metres."),
                                            fmtShort(cur.scale).c_str(), nullptr, 0, nullptr, &sv);
                scrub(sfe, sv, [](splash::ImportSettings& s, float v) { s.scale = splash::clampv(v, 0.001f, 1000.0f); });
                ImRect uv = irow("liunits", "Convert units",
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
                ImRect dv = irow("libake", "Bake surface detail",
                                 "Bake each material's normal map and ambient occlusion map into its texture as light and shade. "
                                 "The PS1 lights per vertex, so the texture is the only place that detail can stay.");
                const ImRect dt(ImVec2(dv.Min.x, dv.GetCenter().y - 8), ImVec2(dv.Min.x + 30, dv.GetCenter().y + 8));
                nameRect("ibake", dt);  // --click @ibake
                if (toggle("ibake", dt, cur.bakeDetail)) {
                    splash::ImportSettings next = ip.settings;
                    next.bakeDetail = !next.bakeDetail;
                    apply(next);
                }
                scriptLine("import.bake", std::string("import bake surface detail: ") + (cur.bakeDetail ? "on" : "off"));
                const splash::UpAxis ups[3] = {splash::UpAxis::File, splash::UpAxis::YUp, splash::UpAxis::ZUp};
                const char* upNames[3] = {"From file", "Y up", "Z up"};
                int upCur = (int)(std::find(std::begin(ups), std::end(ups), cur.up) - std::begin(ups));
                int upPick = dropdownMenu("iup", irow("liup", "Up axis",
                                                      "Which way is up in the file. From file believes what the file says; Y up or Z up "
                                                      "overrides it, for a model that comes in lying on its back."),
                                          nullptr, upNames[upCur], {"From file", "Y up", "Z up"}, upCur);
                if (upPick >= 0 && ups[upPick] != cur.up) {
                    splash::ImportSettings next = ip.settings;
                    next.up = ups[upPick];
                    apply(next);
                }
                const bool recompute = cur.normals == splash::Normals::Recompute;
                int nPick = dropdownMenu("inormals", irow("linormals", "Normals",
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
                FieldEdit afe = numberField("ismooth", irow("lismooth", "Smoothing angle",
                                                            recompute || cur.targetTriangles > 0
                                                                ? "Faces meeting at less than this many degrees are shaded smooth across "
                                                                  "the edge; sharper edges stay hard. Also used for the normals of a "
                                                                  "simplified model (Triangles)."
                                                                : "Not used: set Normals to Recompute first. Faces meeting at less than "
                                                                  "this many degrees are shaded smooth across the edge."),
                                            fmtShort(cur.smoothingAngle).c_str(), "deg", 0, nullptr, &av);
                scrub(afe, av, [](splash::ImportSettings& s, float v) { s.smoothingAngle = splash::clampv(v, 0.0f, 180.0f); });
                if (!recompute && cur.targetTriangles == 0)
                    dl->AddRectFilled(ImVec2(x0 + space::sm, angleTop), ImVec2(x1 - space::sm, y), rgb(0x1b1e24, 150));
                // Triangles: the target (All keeps every one), then what the last
                // import made of the model and its share of the in-view guide.
                {
                    ImRect tr = irow("litris", "Triangles",
                                     "Simplifies the model to about this many triangles as it is imported; All keeps every one. "
                                     "UV seams, material edges and open borders stay, so a model can stop above the target. "
                                     "Simplified meshes get their normals recomputed at the smoothing angle. The share is of the "
                                     "2000 triangles the psxsplash docs suggest at most in view at once.");
                    const float fw = tr.GetWidth();
                    const std::string tval = cur.targetTriangles > 0 ? std::to_string(cur.targetTriangles) : std::string("All");
                    float tv = float(cur.targetTriangles);
                    FieldEdit tfe = numberField("itris", ImRect(tr.Min, ImVec2(tr.Min.x + fw, tr.Max.y)), tval.c_str(), nullptr, 0,
                                                nullptr, &tv, true);
                    nameRect("itris", ImRect(tr.Min, ImVec2(tr.Min.x + fw, tr.Max.y)));  // --dblclick @itris
                    scrub(tfe, tv, [](splash::ImportSettings& s, float v) {
                        s.targetTriangles = int(splash::clampv(std::lround(v), 0L, 1000000L));
                    });
                    const std::string baked = "models/" + splash::importName(ip.model) + ".mesh";
                    if (!doc.mesh(baked)) doc.refreshAssets({baked});  // a model placed as parts: its baked mesh, once
                    const editor::MeshInfo* bi = doc.mesh(baked);
                    if (bi && bi->status == editor::AssetStatus::Ok) {
                        const int result = bi->triangles;
                        const int source = cur.targetTriangles > 0 && cur.sourceTriangles > 0 ? cur.sourceTriangles : result;
                        const float share = float(result) / float(splash::kVisibleTriangleGuide);
                        const splash::BudgetBand band = splash::budgetBandOf(share);
                        const ImU32 col = band == splash::BudgetBand::Good ? color::good
                                          : band == splash::BudgetBand::Warn ? color::warn
                                                                             : color::bad;
                        const std::string pct = std::to_string(int(std::lround(share * 100))) + "% of the " +
                                                std::to_string(splash::kVisibleTriangleGuide) + " in view";
                        const std::string counts = (source != result ? std::to_string(source) + " \xe2\x86\x92 " : std::string()) +
                                                   std::to_string(result) + " triangles \xc2\xb7";
                        // A caption line under the row, label column included for room: the
                        // counts, then the share in its band's colour.
                        const float lh = measure(f.regular, type::caption, counts.c_str()).y;
                        const ImRect info(ImVec2(x0 + space::sm, y), ImVec2(tr.Max.x, y + lh + space::xs));
                        y = info.Max.y + space::xs;
                        ImGui::PushClipRect(info.Min, info.Max, true);
                        text(dl, info.Min, f.regular, type::caption, color::textDim, counts.c_str());
                        const float px = info.Min.x + measure(f.regular, type::caption, counts.c_str()).x + space::xs * 2;
                        text(dl, ImVec2(px, info.Min.y), f.medium, type::caption, col, pct.c_str());
                        ImGui::PopClipRect();
                        interact("itrisinfo", info);
                        tooltip((std::to_string(source) + " triangles in the model, " + std::to_string(result) +
                                 " after simplifying: " + pct + " of the triangles the psxsplash docs suggest at most in view at once.")
                                    .c_str());
                        scriptLine("import.tris", "import triangles: " + std::to_string(source) + " -> " + std::to_string(result) +
                                                      " target " + std::to_string(cur.targetTriangles) + " " +
                                                      splash::budgetBand(share));
                    }
                }
                ImRect lv = irow("libakelost", "Bake lost detail",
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
                                 "On makes each placed copy of the model one object drawing a single mesh. Off keeps the file's parts as "
                                 "child objects. Changing it rebuilds the copies already in the scene.");
                if (toggle("imerge", ImRect(ImVec2(mv.Min.x, mv.GetCenter().y - 8), ImVec2(mv.Min.x + 30, mv.GetCenter().y + 8)),
                           cur.mergeMeshes)) {
                    splash::ImportSettings next = ip.settings;
                    next.mergeMeshes = !next.mergeMeshes;
                    apply(next);
                }
                const splash::BitDepth depths[3] = {splash::BitDepth::Bpp4, splash::BitDepth::Bpp8, splash::BitDepth::Bpp16};
                int dCur = (int)(std::find(std::begin(depths), std::end(depths), cur.bitDepth) - std::begin(depths));
                int dPick = dropdownMenu("idepth", irow("lidepth", "Bit depth for new objects",
                                                        "Texture bit depth of the objects made from this model from now on, including "
                                                        "ones Merge meshes rebuilds. Objects already placed keep theirs."),
                                         nullptr, bppLabel(cur.bitDepth), {"4 bpp", "8 bpp", "16 bpp"}, dCur);
                if (dPick >= 0 && depths[dPick] != cur.bitDepth) {
                    splash::ImportSettings next = ip.settings;
                    next.bitDepth = depths[dPick];
                    apply(next);
                }
                const splash::DynamicLighting lights[4] = {splash::DynamicLighting::Auto, splash::DynamicLighting::On,
                                                           splash::DynamicLighting::Off, splash::DynamicLighting::Smooth};
                const char* lightNames[4] = {"Auto", "On", "Off", "Smooth"};
                int lCur = (int)(std::find(std::begin(lights), std::end(lights), cur.lighting) - std::begin(lights));
                int lPick = dropdownMenu("ilight", irow("lilight", "Lighting for new objects",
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
                        if (ip.pivotFor != target) ip.pivotCustom = false;
                        ip.pivotFor = target;
                        ip.pivotChecked = ip.checked;
                        ip.pivotBlocked = target ? editor::pivotBlocker(doc, *target) : std::string("no object is selected");
                        if (!o->mesh || o->mesh->mesh.empty())
                            ip.pivotBlocked = "this object draws no mesh itself: select the part of the model that does";
                    }
                    const std::string why = ip.pivotBlocked;
                    auto setIt = [&](editor::PivotMode mode, splash::Vec3 at) {
                        ip.pivotRequest = State::ImportPanel::PivotRequest{*target, int(mode), at};
                    };
                    ImRect pr = irow("lipivot", "Pivot",
                                     "Moves the origin of the mesh this object draws, without moving anything: Centre puts it "
                                     "in the middle of the mesh, Bottom centre in the middle of its base, Custom at a point "
                                     "given in the mesh's own space (0, 0, 0 changes nothing). Every object drawing the mesh "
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
                        if (pick == 2 && !ip.pivotCustom) {
                            ip.pivotCustom = true;
                            ip.pivotAt[0] = ip.pivotAt[1] = ip.pivotAt[2] = 0;
                        }
                        scriptLine("import.pivot", std::string("import pivot: ready") + (ip.pivotCustom ? " custom" : ""));
                    }
                    if (ip.pivotCustom && why.empty()) {
                        ImRect cr = irow("lipivotat", "New origin",
                                         "Where the new origin goes, in the mesh's own space as it is now, in metres. "
                                         "Apply moves it there.");
                        const float bw = buttonWidth(nullptr, "Apply");
                        const ImRect fr(cr.Min, ImVec2(cr.Max.x - bw - space::sm, cr.Max.y));
                        vec3Field("ipivotat", fr, fmtShort(ip.pivotAt[0]).c_str(), fmtShort(ip.pivotAt[1]).c_str(),
                                  fmtShort(ip.pivotAt[2]).c_str(), nullptr, ip.pivotAt);
                        const ImVec2 bp(cr.Max.x - bw, cr.GetCenter().y - (size::field + 6) * 0.5f);
                        nameRect("ipivotapply", ImRect(bp, ImVec2(bp.x + bw, bp.y + size::field + 6)));  // --click @ipivotapply
                        if (button("ipivotapply", bp, nullptr, "Apply", ButtonKind::Secondary, nullptr,
                                   "Move the mesh's origin to this point; nothing in the scene moves."))
                            setIt(editor::PivotMode::Custom, {ip.pivotAt[0], ip.pivotAt[1], ip.pivotAt[2]});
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
                        if (!problem.empty() && problem[0] >= 'a' && problem[0] <= 'z') problem[0] = char(problem[0] - 'a' + 'A');
                        dl->AddCircleFilled(ImVec2(ix + 8, y + 7), 2.5f, color::warn);
                        dl->AddText(f.regular, type::label, ImVec2(tx, y), color::text, problem.c_str(), nullptr, tw);
                        y += f.regular->CalcTextSizeA(type::label, FLT_MAX, tw, problem.c_str()).y + 2;
                        if (!e.fix.empty()) {
                            const std::string fix = "Fix: " + e.fix;
                            dl->AddText(f.regular, type::label, ImVec2(tx, y), color::textDim, fix.c_str(), nullptr, tw);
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
    report("offvia", offVia.empty() ? std::string() : "object: " + o->name + " off via " + offVia);
    // This object's mesh colour, audio and skin lines; cleared when it has none.
    std::string meshColLine, materialLines, uvOffLine, audioLine, skinLine, interactLine, texHolesLine, flatColLine, paintLine,
        paletteLine;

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
    // Shades rows from `from` down to y: settings that stay editable but do
    // nothing until another one is turned on.
    auto dimFrom = [&](float from) { dl->AddRectFilled(ImVec2(x0 + space::sm, from), ImVec2(x1 - space::sm, y), rgb(0x1b1e24, 150)); };
    if (o->mesh) {
        const splash::MeshComponent& m = *o->mesh;
        const editor::MeshInfo* mi = doc.mesh(m.mesh);
        editor::AssetStatus meshSt = mi ? mi->status : editor::AssetStatus::Missing;
        std::string tris = meshSt == editor::AssetStatus::Ok ? std::to_string(mi->triangles) + " tris" : std::string();
        std::string modelName = m.mesh.empty() ? std::string("None") : fileName(m.mesh);

        const size_t nMat = m.materials.size();
        const std::string texPath = m.materials.empty() ? std::string() : m.materials[0].texture;
        const editor::TextureInfo* ti = texPath.empty() ? nullptr : doc.texture(texPath);
        editor::AssetStatus texSt = ti ? ti->status : editor::AssetStatus::Ok;
        bool to4 = doc.couldBe4bpp(m);
        std::string texName = texPath.empty() ? std::string("None") : fileName(texPath);
        std::string texMeta = bppLabel(m.materials.empty() ? m.bitDepth : splash::materialDepth(m, m.materials[0]));
        if (ti && ti->status == editor::AssetStatus::Ok)
            texMeta = std::to_string(ti->width) + " x " + std::to_string(ti->height) + "  \xc2\xb7  " + texMeta;

        top = y;
        fold(section("s_mesh", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::box, kind::mesh, "Mesh", true, true, true,
                     removeFlag(editor::ComponentKind::Mesh)));
        y += 34 + space::xs;
        if (o->terrain) {
            // A terrain draws the mesh its grid builds; its materials are the layers.
            const ImRect modelRow = row("lmodel", "Model", "Built from the Terrain grid below: sculpt it in the Scene view.");
            const std::string tt = std::to_string(splash::terrainTriangles(*o->terrain)) + " tris";
            slotField(st, doc, -1, path, "model", nullptr, modelRow, icon::layers, kind::terrain, "Terrain grid", tt.c_str());
            st.modelField = ImRect();
            st.modelFieldPath = path;
        } else {
        const ImRect modelRow = row("lmodel", "Model", "The 3D model to draw. Click to pick a .glb, .gltf, .fbx, .obj or .blend file (.blend needs Blender installed), or drop one here.");
        bool pickModel = slotField(st, doc, -1, path, "model", "obj.model", modelRow, icon::box, meshSt == editor::AssetStatus::Ok ? kind::mesh : color::warn,
                                    modelName.c_str(), tris.empty() ? nullptr : tris.c_str());
        st.modelField = folded ? ImRect() : modelRow;
        st.modelField.ClipWith(r);
        st.modelFieldPath = path;
        if (st.drop.hovering && st.modelField.Contains(st.drop.pos))
            dl->AddRect(modelRow.Min - ImVec2(1, 1), modelRow.Max + ImVec2(1, 1), color::accent, radius::field + 1, 0, 2.0f);
        if (fileCard("fixmesh", meshSt, m.mesh, mi ? mi->error : std::string())) pickModel = true;
        if (pickModel) {
            {
                std::lock_guard<std::mutex> lock(g_pickMutex);
                g_modelTarget = path;
            }
            static const SDL_DialogFileFilter modelFilter[] = {{"Models", "glb;gltf;fbx;obj;blend"}};
            ui::showOpenFileDialog("model", onModelPicked, nullptr, modelFilter, 1, nullptr, false);
        }
        }
        // An untextured material's tint, from a colour well and its picker
        // (named obj.matcol.<i> and obj.matcolpick.<i>); a drag is one undo step.
        auto matColour = [&](size_t i) {
            const std::array<float, 4>& c4 = m.materials[i].color;
            const std::array<float, 3> c3{c4[0], c4[1], c4[2]};
            const std::string is = std::to_string(i);
            const ImRect colRow = row(("lmatcol." + is).c_str(), "Colour",
                                      "Tints this untextured part of the model. Ignored while it has a texture.");
            nameRect("obj.matcol." + is, colRow);
            const std::string popup = "##matcolpick" + is;
            const ColorFieldHit matHit = colorField(("matcol." + is).c_str(), colRow, c3, ("obj.matcol." + is).c_str());
            if (matHit.clicked) ImGui::OpenPopup(popup.c_str());
            // Paste from the field's right-click menu: one undo step.
            if (matHit.pasted)
                doc.edit(path, [&](splash::Object& ob) {
                    if (!ob.mesh || i >= ob.mesh->materials.size()) return;
                    std::array<float, 4>& col = ob.mesh->materials[i].color;
                    col = {(*matHit.pasted)[0], (*matHit.pasted)[1], (*matHit.pasted)[2], col[3]};
                });
            // Right-aligned under the field (above it near the screen's bottom), so it stays on screen.
            placePopupBelow(popup.c_str(), colRow, ImVec2(1, 0));
            pushPopupStyle();
            if (ImGui::BeginPopup(popup.c_str())) {
                float c[3] = {c3[0], c3[1], c3[2]};
                ImGui::SetNextItemWidth(220);
                if (ImGui::ColorPicker3("##matcolwheel", c, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex |
                                                                ImGuiColorEditFlags_NoAlpha))
                    doc.edit(path, [&](splash::Object& ob) {
                        if (!ob.mesh || i >= ob.mesh->materials.size()) return;
                        std::array<float, 4>& col = ob.mesh->materials[i].color;
                        col = {c[0], c[1], c[2], col[3]};
                    }, "matcol." + is);
                nameRect("obj.matcolpick." + is, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                if (ImGui::IsItemDeactivated()) doc.endMerge();
                ImGui::EndPopup();
            }
            ImGui::PopStyleVar(4);
            ImGui::PopStyleColor(2);
        };
        // For scripted tests: the materials, one line each.
        int textured = 0;
        for (const splash::Material& mat : m.materials) textured += !mat.texture.empty();
        std::string matLines = "materials: " + std::to_string(nMat) + " textured " + std::to_string(textured);
        for (size_t i = 0; i < nMat; i++) {
            const std::array<float, 4>& c4 = m.materials[i].color;
            const splash::Shine& sh = m.materials[i].shine;
            matLines += "\nmaterial " + std::to_string(i) + ": texture " +
                        (m.materials[i].texture.empty() ? std::string("none") : fileName(m.materials[i].texture)) + " colour " +
                        colourHex({c4[0], c4[1], c4[2]}) + " shine " +
                        (sh.texture.empty() ? std::string("none")
                                            : fileName(sh.texture) + " strength " + fmtShort(sh.strength * 100.f) + " blend " +
                                                  (sh.blend == splash::ShineBlend::Half ? "half" : "add"));
        }
        materialLines = matLines;
        // A textured material's palette group (obj.palgroup.<i>), at 4 and 8
        // bpp only, and under it the group's size. Prints "palgroup: <i>
        // <group> members <others> colours <n>" when that changes. Material
        // 0's shared CLUT also feeds the texture preview.
        std::vector<uint16_t> sharedPal0;
        auto palGroup = [&](size_t i) {
            const splash::Material& mat = m.materials[i];
            const splash::BitDepth depth = splash::materialDepth(m, mat);
            if (depth == splash::BitDepth::Bpp16) return;
            const std::string is = std::to_string(i);
            const ImRect gRow = row(("lpalgroup." + is).c_str(), "Palette group",
                                    "Textures with the same group name share one palette (one CLUT in VRAM), built from all "
                                    "of them. Empty: this texture has its own.");
            nameRect("obj.palgroup." + is, gRow);
            std::string typed;
            if (textField(("palgroup." + is).c_str(), gRow, mat.paletteGroup, &typed, "None", 32))
                doc.edit(path, [&](splash::Object& ob) {
                    if (ob.mesh && i < ob.mesh->materials.size()) ob.mesh->materials[i].paletteGroup = typed;
                });
            if (mat.paletteGroup.empty()) return;
            const editor::TextureInfo* t = doc.texture(mat.texture);
            const PalGroupInfo g = palGroupInfo(doc, mat.paletteGroup, depth, t && t->holes);
            const int others = std::max(0, int(g.members.size()) - 1);
            if (i == 0) sharedPal0 = g.palette;
            std::string cap = "Shared with " + std::to_string(others) + (others == 1 ? " texture, " : " textures, ") +
                              std::to_string(g.colours) + (g.colours == 1 ? " colour" : " colours");
            if (g.elsewhere > 0)
                cap += "; " + std::to_string(g.elsewhere) + " at another depth or cutout get their own";
            const ImVec2 at(x0 + space::sm + lw, y + space::xxs);
            text(dl, at, f.regular, type::caption, color::textDim, cap.c_str());
            nameRect("obj.palgroupinfo." + is, ImRect(at, at + measure(f.regular, type::caption, cap.c_str())));
            y += 16 + space::xs;
            char crc[9];
            std::snprintf(crc, sizeof crc, "%08x", unsigned(paletteCrc(g.palette)));
            scriptLine(("palgroup." + o->name + "." + is).c_str(), "palgroup: " + is + " " + mat.paletteGroup + " members " +
                                                                   std::to_string(others) + " colours " + std::to_string(g.colours) +
                                                                   " crc " + crc);
        };
        if (nMat <= 1) {
            const ImRect texRow = row("ltex", "Texture", "Image painted on the model. Click to pick an image. Converted to PS1 colours on export.");
            nameRect("obj.texture", texRow);
            if (slotField(st, doc, static_cast<int>(AssetSlot::Texture), path, "texture", "obj.texture", texRow, icon::grid,
                          texSt != editor::AssetStatus::Ok || to4 ? color::warn : color::textDim, texName.c_str(), texMeta.c_str(), 0) |
                fileCard("fixtex", texSt, texPath, ti ? ti->error : std::string()))
                pickAsset(AssetSlot::Texture, path, 0);
            if (nMat == 1 && texPath.empty()) matColour(0);
            if (nMat == 1 && !texPath.empty()) palGroup(0);
        } else {
            std::string cap = std::to_string(nMat) + " materials, " + std::to_string(textured) + " textured";
            if (meshSt == editor::AssetStatus::Ok && nMat > size_t(mi->submeshes)) {
                const size_t unused = nMat - size_t(mi->submeshes);
                cap += ", " + std::to_string(unused) + " unused (the model has " + std::to_string(mi->submeshes) +
                       (mi->submeshes == 1 ? " part)" : " parts)");
            }
            const ImVec2 at(x0 + space::sm, y + space::xs);
            text(dl, at, f.regular, type::caption, color::textDim, cap.c_str());
            nameRect("obj.matcount", ImRect(at, at + measure(f.regular, type::caption, cap.c_str())));
            y += 16 + space::sm;
            for (size_t i = 0; i < nMat; i++) {
                const std::string is = std::to_string(i);
                const std::string& tp = m.materials[i].texture;
                const editor::TextureInfo* mt = tp.empty() ? nullptr : doc.texture(tp);
                const editor::AssetStatus mSt = mt ? mt->status : tp.empty() ? editor::AssetStatus::Ok : editor::AssetStatus::Missing;
                std::string meta = mt && mt->status == editor::AssetStatus::Ok
                                       ? std::to_string(mt->width) + " x " + std::to_string(mt->height)
                                       : std::string();
                const std::string label = "Material " + std::to_string(i + 1);
                const ImRect texRow = row(("ltex." + is).c_str(), label.c_str(),
                                          "Image painted on this part of the model. Click to pick an image, or drop one here. Converted to PS1 colours on export.");
                nameRect("obj.texture." + is, texRow);
                if (slotField(st, doc, static_cast<int>(AssetSlot::Texture), path, ("texture." + is).c_str(), ("obj.texture." + is).c_str(), texRow, icon::grid,
                              mSt != editor::AssetStatus::Ok || to4 ? color::warn : color::textDim,
                              tp.empty() ? "None" : fileName(tp).c_str(), meta.empty() ? nullptr : meta.c_str(), int(i)) |
                    fileCard(("fixtex." + is).c_str(), mSt, tp, mt ? mt->error : std::string()))
                    pickAsset(AssetSlot::Texture, path, int(i));
                if (tp.empty()) matColour(i);
                else {
                    // The depth this material's texture exports at: the object's unless set here.
                    const std::optional<splash::BitDepth> own = m.materials[i].bitDepth;
                    const std::string objLabel = std::string("Object (") + bppLabel(m.bitDepth) + ")";
                    const splash::BitDepth depths[3] = {splash::BitDepth::Bpp4, splash::BitDepth::Bpp8, splash::BitDepth::Bpp16};
                    const int dCur = own ? 1 + int(std::find(std::begin(depths), std::end(depths), *own) - std::begin(depths)) : 0;
                    const ImRect dRow = row(("lmatdepth." + is).c_str(), "Depth",
                                            "Bit depth of this material's texture. Object uses the object's; one image at two depths "
                                            "takes VRAM twice.");
                    nameRect("obj.matdepth." + is, dRow);
                    const int dPick = dropdownMenu(("obj.matdepth." + is).c_str(), dRow, nullptr, own ? bppLabel(*own) : objLabel.c_str(),
                                                   {objLabel.c_str(), "4 bpp", "8 bpp", "16 bpp"}, dCur);
                    if (dPick >= 0)
                        doc.edit(path, [&](splash::Object& ob) {
                            if (!ob.mesh || i >= ob.mesh->materials.size()) return;
                            ob.mesh->materials[i].bitDepth = dPick == 0 ? std::nullopt : std::optional<splash::BitDepth>(depths[dPick - 1]);
                        });
                    palGroup(i);
                }
            }
        }
        if (to4) {
            // The totals the 4 bpp check compared (Document::meshTextureBytes).
            int most = 0;
            std::set<std::string> textures;
            std::string one;
            for (const splash::Material& mat : m.materials) {
                const editor::TextureInfo* t = mat.texture.empty() ? nullptr : doc.texture(mat.texture);
                if (!t) continue;
                textures.insert(mat.texture);
                one = fileName(mat.texture);
                most = std::max(most, t->colors15);
            }
            const int n = int(textures.size());
            const int cur = doc.meshTextureBytes(m), at4 = doc.meshTextureBytes(m, splash::BitDepth::Bpp4);
            std::string body = n == 1 ? one + " has " + std::to_string(most) + (most == 1 ? " colour" : " colours") + " and takes " +
                                            fmtKB(cur) + " of VRAM. At 4 bpp it keeps every colour and takes " + fmtKB(at4) + "."
                                      : "The " + std::to_string(n) + " textures have at most " + std::to_string(most) +
                                            (most == 1 ? " colour" : " colours") + " each and take " + fmtKB(cur) +
                                            " of VRAM together. At 4 bpp they keep every colour and take " + fmtKB(at4) + ".";
            if (card("fix4bpp", n == 1 ? "Texture could be 4 bpp" : "Textures could be 4 bpp", body, "Convert to 4 bpp"))
                doc.edit(path, [](splash::Object& ob) {
                    ob.mesh->bitDepth = splash::BitDepth::Bpp4;
                    for (splash::Material& mat : ob.mesh->materials) mat.bitDepth.reset();
                });
        }
        // What the console will show, next to the source. A mesh texture is
        // cutout when it has texels under half alpha (splash::hasCutoutTexels).
        if (nMat <= 1 && !folded && texSt == editor::AssetStatus::Ok && !texPath.empty()) {
            const bool holes = ti && ti->holes;
            const splash::BitDepth depth0 = splash::materialDepth(m, m.materials[0]);
            y += texturePreview(st.texPreview, dl, x0 + space::sm, x1 - space::sm, y, doc, texPath, depth0, holes, sharedPal0,
                                 sharedPal0.empty()) +
                 space::sm;
            if (holes) {
                // Word-wrapped to the inspector's width.
                const char* const msg = "Texels under half alpha are see-through on the console. At 4 and 8 bpp this costs one palette colour.";
                const float wrapW = x1 - space::sm - (x0 + space::sm);
                std::vector<std::string> rows(1);
                std::string rest = msg;
                while (!rest.empty()) {
                    const size_t sp = rest.find(' ');
                    const std::string word = rest.substr(0, sp);
                    rest = sp == std::string::npos ? std::string() : rest.substr(sp + 1);
                    const std::string tryRow = rows.back().empty() ? word : rows.back() + " " + word;
                    if (!rows.back().empty() && measure(f.regular, type::caption, tryRow.c_str()).x > wrapW) rows.push_back(word);
                    else rows.back() = tryRow;
                }
                const float top = y;
                float w = 0;
                for (const std::string& r : rows) {
                    text(dl, ImVec2(x0 + space::sm, y + space::xxs), f.regular, type::caption, color::textDim, r.c_str());
                    w = std::max(w, measure(f.regular, type::caption, r.c_str()).x);
                    y += 16;
                }
                nameRect("obj.texholes", ImRect(ImVec2(x0 + space::sm, top), ImVec2(x0 + space::sm + w, y)));
                y += space::sm;
            }
        }
        // Whether each texture of this mesh has see-through texels.
        for (const splash::Material& mat : m.materials) {
            const editor::TextureInfo* t = mat.texture.empty() ? nullptr : doc.texture(mat.texture);
            if (!t || t->status != editor::AssetStatus::Ok) continue;
            const std::string l = std::string("texture: holes ") + (t->holes ? "yes " : "no ") + mat.texture;
            if (texHolesLine.find(l) == std::string::npos) texHolesLine += (texHolesLine.empty() ? "" : "\n") + l;
        }
        // Which part a cutscene's UV offset track scrolls. One item per distinct
        // texture, numbered as the exporter numbers them (splash::uvTextureSlot).
        {
            std::vector<std::vector<size_t>> slotMats;
            for (size_t i = 0; i < nMat; i++) {
                const int sl = splash::uvTextureSlot(m, i);
                if (sl < 0) continue;
                if (size_t(sl) >= slotMats.size()) slotMats.resize(size_t(sl) + 1);
                slotMats[size_t(sl)].push_back(i);
            }
            if (!slotMats.empty()) {
                std::vector<std::string> labels;
                for (const std::vector<size_t>& ms : slotMats) {
                    std::string l = ms.size() == 1 ? "Material " : "Materials ";
                    for (size_t k = 0; k < ms.size(); k++)
                        l += (k == 0 ? "" : k + 1 == ms.size() ? " and " : ", ") + std::to_string(ms[k] + 1);
                    labels.push_back(l + " (" + fileName(m.materials[ms[0]].texture) + ")");
                }
                std::vector<const char*> items;
                for (const std::string& l : labels) items.push_back(l.c_str());
                const int cur = m.uvOffsetMaterial;
                const bool valid = cur >= 0 && size_t(cur) < labels.size();
                const ImRect uvRow = row("luvoff", "UV offset",
                                         "The part of the model a cutscene's UV offset track scrolls, by its texture. Parts sharing an image scroll together.");
                nameRect("obj.uvoff", uvRow);
                const int pick = dropdownMenu("obj.uvoff", uvRow, icon::grid, valid ? labels[size_t(cur)].c_str() : "Nothing", items,
                                              valid ? cur : -1);
                if (pick >= 0 && pick != cur) doc.edit(path, [pick](splash::Object& ob) { ob.mesh->uvOffsetMaterial = pick; });
                if (!valid) {
                    const std::string warn = "Texture " + std::to_string(cur) + " does not exist, so nothing scrolls.";
                    const ImVec2 at(x0 + space::sm, y + space::xxs);
                    text(dl, at, f.regular, type::caption, color::warn, warn.c_str());
                    nameRect("obj.uvoff.warn", ImRect(at, at + measure(f.regular, type::caption, warn.c_str())));
                    y += 16 + space::sm;
                }
                std::string ml;
                for (size_t i : splash::uvOffsetMaterials(m, cur)) ml += (ml.empty() ? "" : ",") + std::to_string(i);
                uvOffLine = "uvoffset: " + std::to_string(cur) + " materials " + (ml.empty() ? std::string("none") : ml);
            }
        }
        // The object's texture depth; a material's own Depth row overrides it.
        {
            const splash::BitDepth depths[3] = {splash::BitDepth::Bpp4, splash::BitDepth::Bpp8, splash::BitDepth::Bpp16};
            const int dCur = (int)(std::find(std::begin(depths), std::end(depths), m.bitDepth) - std::begin(depths));
            const ImRect bppRow = row("lbpp", "Bit depth", "Colours the textures keep in VRAM. 4 bpp costs a quarter of 16 bpp.");
            nameRect("obj.bpp", bppRow);  // its items are obj.bpp/<label>
            const int dPick = dropdownMenu("obj.bpp", bppRow, nullptr, bppLabel(m.bitDepth), {"4 bpp", "8 bpp", "16 bpp"}, dCur);
            if (dPick >= 0 && depths[dPick] != m.bitDepth)
                doc.edit(path, [d = depths[dPick]](splash::Object& ob) { ob.mesh->bitDepth = d; });
        }
        // Menu order follows the labels' enum: Baked vertex, Flat, Mesh colours, Painted.
        const splash::VertexColorMode modes[4] = {splash::VertexColorMode::Baked, splash::VertexColorMode::Flat,
                                                  splash::VertexColorMode::Mesh, splash::VertexColorMode::Painted};
        int curMode = (int)(std::find(std::begin(modes), std::end(modes), m.vertexColors) - std::begin(modes));
        const ImRect lightRow =
            row("llight", "Lighting",
                "How light reaches this mesh. Baked vertex lighting costs nothing at runtime. Painted uses the colours painted with "
                "the Scene view's Paint tool (B).");
        nameRect("obj.lighting", lightRow);  // its items are lighting/<label>
        int pickMode = dropdownMenu("lighting", lightRow, icon::sun, lightingLabel(m.vertexColors),
                                    {"Baked vertex", "Flat", "Mesh colours", "Painted"}, curMode);
        if (pickMode >= 0 && modes[pickMode] != m.vertexColors) {
            // Painted starts from what the mesh shows now when it has no layer that fits.
            if (modes[pickMode] == splash::VertexColorMode::Painted) editor::setPaintedMode(doc, path);
            else doc.edit(path, [&](splash::Object& ob) { ob.mesh->vertexColors = modes[pickMode]; });
        }
        // Flat lighting's one colour, from a colour well and its picker (named
        // obj.flatcolor and obj.flatcolorpick, as the material Colour row); a drag is one undo step.
        if (m.vertexColors == splash::VertexColorMode::Flat) {
            const std::array<float, 3> fc{m.flatColor[0] / 255.f, m.flatColor[1] / 255.f, m.flatColor[2] / 255.f};
            const ImRect fcRow = row("lflatcol", "Flat colour", "The colour every vertex of this mesh gets on the console.");
            nameRect("obj.flatcolor", fcRow);
            auto setFlat = [&](const std::array<float, 3>& c) {
                return [c](splash::Object& ob) {
                    if (!ob.mesh) return;
                    for (int k = 0; k < 3; k++) ob.mesh->flatColor[k] = uint8_t(std::lround(std::clamp(c[k], 0.f, 1.f) * 255));
                };
            };
            const ColorFieldHit fcHit = colorField("flatcol", fcRow, fc, "obj.flatcolor");
            if (fcHit.clicked) ImGui::OpenPopup("##flatcolpick");
            if (fcHit.pasted) doc.edit(path, setFlat({(*fcHit.pasted)[0], (*fcHit.pasted)[1], (*fcHit.pasted)[2]}));
            placePopupBelow("##flatcolpick", fcRow, ImVec2(1, 0));
            pushPopupStyle();
            if (ImGui::BeginPopup("##flatcolpick")) {
                float c[3] = {fc[0], fc[1], fc[2]};
                ImGui::SetNextItemWidth(220);
                if (ImGui::ColorPicker3("##flatcolwheel", c, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex |
                                                                 ImGuiColorEditFlags_NoAlpha))
                    doc.edit(path, setFlat({c[0], c[1], c[2]}), "flatcolor");
                nameRect("obj.flatcolorpick", ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                if (ImGui::IsItemDeactivated()) doc.endMerge();
                ImGui::EndPopup();
            }
            ImGui::PopStyleVar(4);
            ImGui::PopStyleColor(2);
            flatColLine = "flatcolor: " + std::to_string(m.flatColor[0]) + "," + std::to_string(m.flatColor[1]) + "," +
                          std::to_string(m.flatColor[2]);
        }
        if (doc.missingMeshColors(m)) {
            meshColLine = "mesh: colours missing " + m.mesh;
            std::string body = modelName + " has no vertex colours, so it shows flat grey (127, 127, 127) on the console.";
            if (card("fixmeshcol", "No mesh colours", body, "Use baked lighting"))
                doc.edit(path, [](splash::Object& ob) { ob.mesh->vertexColors = splash::VertexColorMode::Baked; });
        }
        // The painted layer (#199): a warning when it does not fit the mesh,
        // and while there is one, a row to drop it. Only drawn for a painted
        // mesh, so the rows below stay where they were on any other.
        if (doc.paintMismatch(m)) {
            const std::string body = m.paint.empty() ? "Nothing is painted on this mesh yet, so it exports baked lighting."
                                                     : modelName + " has a different number of vertices than were painted (" +
                                                           std::to_string(m.paint.size()) + "), so it exports baked lighting.";
            if (card("fixpaint", "Painted colours do not fit", body, "Use baked lighting")) editor::clearPaint(doc, path);
        }
        if (!m.paint.empty()) {
            const ImRect pr = row("lpaint", "Painted colours",
                                  "Vertex colours painted with the Scene view's Paint tool (B). Painted lighting exports them. "
                                  "Clear paint removes them; a Painted mesh goes back to Baked vertex lighting.");
            const std::string n = std::to_string(m.paint.size()) + " vertices";
            text(dl, ImVec2(pr.Min.x, pr.Min.y + (pr.GetHeight() - type::caption) / 2 - 1), f.regular, type::caption, color::textDim,
                 n.c_str());
            const float bw = buttonWidth(icon::trash, "Clear paint");
            if (button("obj.clearpaint", ImVec2(pr.Max.x - bw, pr.Min.y + (pr.GetHeight() - size::field - 6) / 2), icon::trash,
                       "Clear paint", ButtonKind::Secondary))
                editor::clearPaint(doc, path);
        }
        paintLine = "paint: " + o->name + " " + lightingLabel(m.vertexColors) + " layer " + std::to_string(m.paint.size()) +
                    (doc.paintMismatch(m) ? " mismatch" : "");
        // Smoothed normals only feed baked vertex lighting.
        const bool baked = m.vertexColors == splash::VertexColorMode::Baked;
        const float smoothTop = y;
        toggleRow("smooth", "Smooth normals",
                  baked ? "Bakes the lighting as if the surface were smoothly curved, instead of shading each face flat. Off keeps the model's own normals, for hard edges."
                        : "Not used: only Baked vertex lighting uses it. Bakes the lighting as if the surface were smoothly curved.",
                  m.smoothNormals, [](splash::Object& ob) { ob.mesh->smoothNormals = !ob.mesh->smoothNormals; });
        if (!baked) dimFrom(smoothTop);
        // A blob shadow on the floor under the object (core/shadow.hh), drawn
        // by the console and previewed in the scene view.
        {
            const bool blob = m.shadow == splash::ShadowMode::Blob;
            const ImRect shRow =
                row("lshadow", "Shadow",
                    "Blob draws a soft dark disc on the floor under this object on the console: on the nav floor, or under the "
                    "object's bounds when it has none. It shrinks and fades as the object rises and is gone 2.5 m up. At most "
                    "32 per scene.");
            nameRect("obj.shadow", shRow);
            const int shPick = dropdownMenu("obj.shadow", shRow, nullptr, blob ? "Blob" : "Off", {"Off", "Blob"}, blob ? 1 : 0);
            if (shPick >= 0 && (shPick == 1) != blob) {
                const float size = shPick == 1 ? blobShadowSize(doc, *o) : m.shadowSize;
                doc.edit(path, [shPick, size](splash::Object& ob) {
                    ob.mesh->shadow = shPick == 1 ? splash::ShadowMode::Blob : splash::ShadowMode::Off;
                    if (shPick == 1) ob.mesh->shadowSize = size;
                });
            }
            if (blob) {
                float sv = m.shadowSize;
                const ImRect sizeRow = row("lshsize", "Size",
                                           "Radius of the blob on the floor while the object stands on it. The console "
                                           "draws it as an eight-sided fan, so very large blobs show their corners.");
                nameRect("obj.shadowsize", sizeRow);
                commit(numberField("shsize", sizeRow, fmtShort(m.shadowSize).c_str(), "m", 0, nullptr, &sv), "shsize",
                       [&](splash::Object& ob) {
                           ob.mesh->shadowSize = splash::clampv(sv, splash::shadow::kMinSize, splash::shadow::kMaxSize);
                       });
                float dv = m.shadowDarkness;
                const ImRect darkRow = row("lshdark", "Darkness",
                                           "How much the blob darkens the floor at its centre: 0 leaves it as it is, 100 "
                                           "turns it black. The console subtracts this from the floor's colour, fading "
                                           "to nothing at the rim.");
                nameRect("obj.shadowdark", darkRow);
                commit(numberField("shdark", darkRow, fmtShort(m.shadowDarkness).c_str(), "%", 0, nullptr, &dv), "shdark",
                       [&](splash::Object& ob) { ob.mesh->shadowDarkness = splash::clampv(dv, 0.f, 100.f); });
            }
            report("shadow", blob ? "shadow: blob size " + fmtShort(m.shadowSize) + " darkness " +
                                        fmtShort(m.shadowDarkness) + " " + o->name
                                  : std::string());
        }
        // Only asked once the scene has a Fixed camera to bake it into.
        if (sceneHasFixedCamera(doc.scene().objects))
            toggleRow("keep3d", "Keep 3D in fixed cameras",
                      "Off, a static mesh is baked into each Fixed camera's background and not drawn while one shows. On, it stays "
                      "3D there (it moves, or must sort with the characters around it).",
                      m.keep3dInFixedCameras, [](splash::Object& ob) { ob.mesh->keep3dInFixedCameras = !ob.mesh->keep3dInFixedCameras; });
        // The texture's palette sidecar (export reads it for mesh textures outside a palette group), and
        // who shares it. Last in the Mesh section, so every mesh row above it keeps its place.
        if (nMat <= 1 && !folded && texSt == editor::AssetStatus::Ok && !texPath.empty() && sharedPal0.empty()) {
            const splash::BitDepth depth0 = splash::materialDepth(m, m.materials[0]);
            ui::PaletteUsers users;
            for (const splash::FlatObject& fo : splash::flatten(doc.scene())) {
                if (fo.object == o || !fo.object->mesh) continue;
                const splash::MeshComponent& om = *fo.object->mesh;
                bool same = false, at16 = false, other = false;
                for (const splash::Material& mt : om.materials) {
                    if (mt.texture != texPath) continue;
                    const splash::BitDepth d = splash::materialDepth(om, mt);
                    if (d == depth0) same = true;
                    else if (d == splash::BitDepth::Bpp16) at16 = true;
                    else other = true;
                }
                if (same) users.sameDepth++;
                else if (at16) users.at16++;
                else if (other) users.otherDepth++;
            }
            y += texturePalette(st.texPreview, dl, x0 + space::sm, x1 - space::sm, y, doc, texPath, depth0, ti && ti->holes, users) +
                 space::sm;
            paletteLine = st.texPreview.paletteShown;
        }
        sectionEnd(top);
    }

    // Collider.
    if (o->collider) {
        top = y;
        fold(section("s_col", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::square, kind::collider, "Collider", true, true, true,
                     removeFlag(editor::ComponentKind::Collider)));
        y += 34 + space::xs;
        // Menu order follows the tooltip: Static, Dynamic, None.
        const splash::ColliderKind kinds[3] = {splash::ColliderKind::Static, splash::ColliderKind::Dynamic, splash::ColliderKind::None};
        int cur = (int)(std::find(std::begin(kinds), std::end(kinds), o->collider->kind) - std::begin(kinds));
        int pick = dropdownMenu("shape", row("lshape", "Shape", "Static never moves. Dynamic can be moved by scripts. None turns collision off."),
                                nullptr, colliderLabel(o->collider->kind), {"Static", "Dynamic", "None"}, cur);
        if (pick >= 0) doc.edit(path, [&](splash::Object& ob) { ob.collider->kind = kinds[pick]; });
        sectionEnd(top);
    }

    // Light.
    if (o->light) {
        const splash::LightComponent& l = *o->light;
        top = y;
        bool flipLight = false;
        fold(section("s_light", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::lightbulb, kind::light, "Light", true, l.enabled, true,
                     removeFlag(editor::ComponentKind::Light), &flipLight));
        if (flipLight) doc.edit(path, [](splash::Object& ob) { ob.light->enabled = !ob.light->enabled; });
        y += 34 + space::xs;
        // Menu order follows the tooltip: Point, Spot, Directional.
        const splash::LightKind kinds[3] = {splash::LightKind::Point, splash::LightKind::Spot, splash::LightKind::Directional};
        int cur = (int)(std::find(std::begin(kinds), std::end(kinds), l.kind) - std::begin(kinds));
        int pick = dropdownMenu("lkind", row("llkind", "Type", "Point shines in every direction, spot in a cone, directional from far away."),
                                nullptr, lightKindLabel(l.kind), {"Point", "Spot", "Directional"}, cur);
        // Only point lights can be runtime lights (the scene file refuses others).
        if (pick >= 0) doc.edit(path, [&](splash::Object& ob) {
            ob.light->kind = kinds[pick];
            if (ob.light->kind != splash::LightKind::Point) ob.light->runtime = false;
        });
        if (l.kind == splash::LightKind::Point) {
            toggleRow("lruntime", "Runtime",
                      "Lit on the console instead of baked into vertex colours, so Lua, blocks and timeline light tracks can find "
                      "this light by its object name and switch, move or recolour it. At most 16 per scene.",
                      l.runtime, [](splash::Object& ob) { ob.light->runtime = !ob.light->runtime; });
            // The export ships the first 16 active runtime lights in tree order
            // (splashpack.cpp, kMaxSceneLights) and warns about the rest.
            std::vector<std::string> runtimeNames;
            for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
                if (fo.activeInHierarchy && fo.object->light && fo.object->light->runtime) runtimeNames.push_back(fo.object->name);
            constexpr size_t kMaxRuntimeLights = 16;
            std::string over;
            if (l.runtime && runtimeNames.size() > kMaxRuntimeLights) {
                std::string dropped;
                for (size_t i = kMaxRuntimeLights; i < runtimeNames.size(); i++) dropped += (dropped.empty() ? "" : ", ") + runtimeNames[i];
                over = "The scene has " + std::to_string(runtimeNames.size()) + " runtime point lights and the PS1 holds " +
                       std::to_string(kMaxRuntimeLights) + "; left out: " + dropped +
                       ". Turn Runtime off on lights that never change while the game runs.";
                if (card("lruntimemax", "Too many runtime lights", over, "Turn Runtime off"))
                    doc.edit(path, [](splash::Object& ob) { ob.light->runtime = false; });
            }
            report("runtimelights", over.empty() ? std::string() : "light: " + over);
        }
        const ImRect colRow = row("llcol", "Colour", "The colour of the light. Click to pick one.");
        nameRect("obj.lcol", colRow);
        const ColorFieldHit lHit = colorField("lcol", colRow, l.color, "obj.lcol");
        if (lHit.clicked) ImGui::OpenPopup("##lcolpick");
        // Paste from the field's right-click menu: one undo step.
        if (lHit.pasted) doc.edit(path, [&](splash::Object& ob) { ob.light->color = *lHit.pasted; });
        // Right-aligned under the field (above it near the screen's bottom), so it stays on screen.
        placePopupBelow("##lcolpick", colRow, ImVec2(1, 0));
        pushPopupStyle();
        if (ImGui::BeginPopup("##lcolpick")) {
            float c[3] = {l.color[0], l.color[1], l.color[2]};
            ImGui::SetNextItemWidth(220);
            if (ImGui::ColorPicker3("##lcolwheel", c, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex |
                                                          ImGuiColorEditFlags_NoAlpha))
                doc.edit(path, [&](splash::Object& ob) { ob.light->color = {c[0], c[1], c[2]}; }, "lcol");
            if (ImGui::IsItemDeactivated()) doc.endMerge();
            nameRect("obj.lcolpick", ImGui::GetCurrentWindow()->Rect());
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor(2);
        float lv = l.intensity;
        commit(numberField("lint", row("llint", "Intensity", "How bright the light is. 1 is normal."), fmtShort(l.intensity).c_str(),
                           nullptr, 0, nullptr, &lv),
               "lint", [&](splash::Object& ob) { ob.light->intensity = std::max(0.0f, lv); });
        if (l.kind != splash::LightKind::Directional) {
            float rv = l.range;
            commit(numberField("lrange", row("llrange", "Range", "How far the light reaches before it fades out."), fmtShort(l.range).c_str(),
                               "m", 0, nullptr, &rv),
                   "lrange", [&](splash::Object& ob) { ob.light->range = std::max(0.0f, rv); });
        }
        if (l.kind == splash::LightKind::Spot) {
            float sv = l.spotAngle;
            commit(numberField("lspot", row("llspot", "Spot angle", "Width of the cone of light."), fmtShort(l.spotAngle).c_str(),
                               "\xc2\xb0", 0, nullptr, &sv),
                   "lspot", [&](splash::Object& ob) { ob.light->spotAngle = splash::clampv(sv, 1.0f, 179.0f); });
            float iv = l.innerSpotAngle;
            const ImRect innerRow = row("llinner", "Inner angle",
                                        "Inside this cone the light is at full strength; it fades out toward the spot angle. 0 fades from 80% of the spot angle.");
            nameRect("obj.linner", innerRow);
            commit(numberField("linner", innerRow, fmtShort(l.innerSpotAngle).c_str(), "\xc2\xb0", 0, nullptr, &iv), "linner",
                   [&](splash::Object& ob) { ob.light->innerSpotAngle = splash::clampv(iv, 0.0f, ob.light->spotAngle); });
        }
        sectionEnd(top);
    }

    // Script.
    if (o->script) {
        const std::string& lua = o->script->lua;
        top = y;
        fold(section("s_script", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::script, kind::script, "Script", true, true, true,
                     removeFlag(editor::ComponentKind::Script)));
        y += 34 + space::xs;
        bool found = doc.fileExists(lua);
        if (slotField(st, doc, static_cast<int>(AssetSlot::Lua), path, "lua", "obj.lua", row("llua", "File", "The script, blocks or Lua, that runs for this object. Click to pick one."), icon::fileCode,
                       found ? kind::script : color::warn, lua.empty() ? "None" : fileName(lua).c_str(), nullptr) |
            // No file yet: the field and New blocks / New Lua below say so, a "not found" card would not.
            fileCard("fixlua", found || lua.empty() ? editor::AssetStatus::Ok : editor::AssetStatus::Missing, lua, std::string()))
            pickAsset(AssetSlot::Lua, path);
        if (!lua.empty()) {
            if (button("editlua", ImVec2(x0 + space::sm + lw, y + space::xxs), icon::fileCode, found ? "Edit script" : "Create script",
                       ButtonKind::Secondary, nullptr, "Opens the file in the script editor, beside the Scene."))
                openScript(st, doc, lua);
        } else {
            if (auto lang = newScriptButtons("newblocks", "newlua", ImVec2(x0 + space::sm + lw, y + space::xxs), x1 - space::sm,
                                             o->interactable ? "Writes scripts/<object name>.blocks with 'when created' and 'when the player interacts' stacks, and opens it."
                                                             : "Writes scripts/<object name>.blocks with a when-created stack, and opens it.",
                                             o->interactable ? "Writes scripts/<object name>.lua with onCreate and onInteract ready to fill in, and opens it."
                                                             : "Writes scripts/<object name>.lua with onCreate ready to fill in, and opens it."))
                newScript(st, doc, &path, *lang);
        }
        y += size::field + space::sm;
        sectionEnd(top);
    }

    // Components the inspector shows a few fields of.
    auto compSection = [&](const char* id, editor::ComponentKind k) {
        ObjectLook lk = lookOf(k);
        fold(section(id, ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), lk.icon, lk.color, editor::info(k).label, true, true, true,
                     removeFlag(k)));
        y += 34 + space::xs;
    };
    auto number = [&](const char* id, const char* label, const char* tip, float v, const char* unit, const char* key, float lo, float hi,
                      const std::function<void(splash::Object&, float)>& set, int decimals = 2) {
        float nv = v;
        const std::string shown = fmtShort(v, decimals);
        std::string lid = std::string("l") + id;
        const ImRect fr = row(lid.c_str(), label, tip);
        nameRect(std::string("obj.") + id, fr);
        commit(numberField(id, fr, shown.c_str(), unit, 0, nullptr, &nv), key,
               [&](splash::Object& ob) { set(ob, splash::clampv(nv, lo, hi)); });
        return shown;
    };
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
            std::function<void(const std::vector<splash::Object>&)> walk = [&](const std::vector<splash::Object>& objs) {
                for (size_t i = 0; i < objs.size(); i++) {
                    at.push_back(int(i));
                    const splash::Object& ob = objs[i];
                    if (ob.active && ob.mesh && !ob.skin && (!ob.collider || ob.collider->kind == splash::ColliderKind::None))
                        meshes.push_back(at);
                    walk(ob.children);
                    at.pop_back();
                }
            };
            walk(doc.scene().objects);
            std::string body =
                "The nav bake found no ground to stand on, so the game keeps the camera at the origin and ignores the "
                "controller. The player walks on meshes with a Static collider that are flat enough and wider than the player.";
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
            std::snprintf(buf, sizeof buf,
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
                const std::string t = (over == 1 ? std::string("1 nav region is") : std::to_string(over) + " nav regions are") +
                                      " more than " + limit +
                                      " m off " + (over == 1 ? "its" : "their") +
                                      " floor plane, so the player may float or sink there. Try the Terrain preset or a lower "
                                      "Merge region area.";
                const float tx = x0 + space::sm, w = x1 - space::sm - tx;
                const float th = f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t.c_str()).y;
                nameRect("obj.navplane", ImRect(ImVec2(tx, y), ImVec2(tx + w, y + th)));
                note(t, color::warn);
            }
        }
    };
    // The voxel size of the nav bake, and what the bake makes of the agent in
    // those voxels (core/navregion.cpp: height and climb in cell heights,
    // radius in cell sizes). A step lower than one cell height climbs nothing.
    auto navCells = [&](const char* prefix, const char* who, const splash::NavBakeSettings& nb, float agentHeight,
                        float agentRadius, splash::NavBakeSettings* (*bakeOf)(splash::Object&)) {
        const std::string cid = std::string(prefix) + "cell", hid = std::string(prefix) + "cellh";
        const std::string over = std::string(who) == "player" ? " A Navigation component in the scene overrides it." : "";
        const std::string ctip = "Width of the nav bake's voxels. Smaller follows walls and ledges more closely and bakes slower; a "
                                 "large walkable area gets bigger cells to keep export fast." + over;
        const std::string htip = "Height of the nav bake's voxels. Step height and headroom are rounded down and up to it." + over;
        const std::string shownCs = number(cid.c_str(), "Cell size", ctip.c_str(), nb.cellSize, "m", cid.c_str(), 0.01f, 1,
               [bakeOf](splash::Object& ob, float v) { bakeOf(ob)->cellSize = v; }, 3);
        const std::string shownCh = number(hid.c_str(), "Cell height", htip.c_str(), nb.cellHeight, "m", hid.c_str(), 0.01f, 1, [bakeOf](splash::Object& ob, float v) { bakeOf(ob)->cellHeight = v; }, 3);
        const int vh = int(std::ceil(double(agentHeight) / nb.cellHeight));
        const int vr = int(std::ceil(double(agentRadius) / nb.cellSize));
        const int vc = int(std::floor(double(nb.maxStepHeight) / nb.cellHeight));
        char buf[160];
        std::snprintf(buf, sizeof buf, "Voxels: height %d, radius %d, climb %d (%.3f m)", vh, vr, vc, double(vc) * nb.cellHeight);
        const float tx = x0 + space::sm + lw, w = x1 - space::sm - tx;
        const float th = f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, buf).y;
        nameRect(std::string("obj.") + prefix + "voxels", ImRect(ImVec2(tx, y), ImVec2(x1 - space::sm, y + th)));
        dl->AddText(f.regular, type::caption, ImVec2(tx, y), vc == 0 ? color::warn : color::textFaint, buf, nullptr, w);
        y += th + space::sm;
        report((std::string(prefix) + "vox").c_str(), std::string(who) + " cells: " + shownCs + " x " + shownCh + " voxels: height " + std::to_string(vh) + " radius " + std::to_string(vr) + " climb " +
                           std::to_string(vc));
    };
    // The nav bake's region settings: SplashEdit's three presets, and the
    // fields themselves under a Bake details disclosure (closed at first).
    auto navBake = [&](const char* prefix, const char* who, const splash::NavBakeSettings& live,
                       splash::NavBakeSettings* (*bakeOf)(splash::Object&)) {
        // A copy: a preset click edits the component mid-frame, and the
        // caption, fields and scripted line all show the frame's start.
        const splash::NavBakeSettings nb = live;
        const std::string p = prefix;
        const std::string over = std::string(who) == "player" ? " A Navigation component in the scene overrides it." : "";
        // Preset: what the settings match now in the field column, the three
        // buttons on the line under it (they need the panel's full width).
        const ImRect fr = row(("l" + p + "preset").c_str(), "Preset",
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
            {"indoor", "Indoor", "For architectural and indoor scenes with flat floors and walls.", splash::NavPreset::Indoor},
            {"terrain", "Terrain", "For natural terrain, hills and outdoor scenes.", splash::NavPreset::Terrain},
            {"multilevel", "Multi-Level", "For multi-storey buildings, bridges and overlapping floors.", splash::NavPreset::MultiLevel}};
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
            tooltip("The settings the presets change: how the walkable ground is split into regions and how closely each region's floor follows the ground.");
            if (h.clicked) open = !open;
            const ImU32 col = lerpColor(color::textDim, color::text, h.hover);
            text(dl, ImVec2(dr.Min.x, centerY(f.medium, type::icon, dr.Min.y, dr.Max.y)), f.medium, type::icon - 2, col,
                 open ? icon::chevronDown : icon::chevronRight);
            text(dl, ImVec2(dr.Min.x + 18, centerY(f.regular, type::label, dr.Min.y, dr.Max.y)), f.regular, type::label, col,
                 "Bake details");
            y += 24 + space::xs;
        }
        static const char* const partNames[3] = {"Watershed", "Monotone", "Layer"};
        static const char* const partKeys[3] = {"watershed", "monotone", "layer"};
        const int part = std::clamp(int(nb.partition), 0, 2);
        std::string sMin = fmtShort(float(nb.minRegionArea), 0), sMerge = fmtShort(float(nb.mergeRegionArea), 0),
                    sSimp = fmtShort(nb.maxSimplifyError), sEdge = fmtShort(nb.maxEdgeLength), sDist = fmtShort(nb.detailSampleDist),
                    sErr = fmtShort(nb.detailMaxError, 3), sPlane = fmtShort(nb.maxPlaneError, 3);
        if (open) {
            const std::string pid = "obj." + p + "part";
            const ImRect mr = row(("l" + p + "part").c_str(), "Method",
                                  ("Watershed: classic, best for indoor and architectural scenes; can make oversized regions on rolling "
                                   "terrain. Monotone: more uniform regions, better for open terrain. Layer: keeps overlapping floors and "
                                   "bridges apart." + over).c_str());
            nameRect(pid, mr);
            const int pick = dropdownMenu(pid.c_str(), mr, nullptr, partNames[part], {partNames[0], partNames[1], partNames[2]}, part);
            if (pick >= 0 && pick != part)
                doc.edit(path, [bakeOf, pick](splash::Object& ob) { bakeOf(ob)->partition = splash::NavPartition(pick); });
            auto num = [&](const char* suffix, const char* label, const std::string& tip, float v, const char* unit, float lo, float hi,
                           void (*set)(splash::NavBakeSettings&, float), int decimals) {
                const std::string id = p + suffix;
                return number(id.c_str(), label, (tip + over).c_str(), v, unit, id.c_str(), lo, hi,
                              [bakeOf, set](splash::Object& ob, float x) { set(*bakeOf(ob), x); }, decimals);
            };
            sMin = num("minarea", "Min region area", "Regions smaller than this many voxels are removed. Typical 4 to 16.",
                       float(nb.minRegionArea), "voxels", 1, 1000,
                       [](splash::NavBakeSettings& n, float x) { n.minRegionArea = int(std::lround(x)); }, 0);
            sMerge = num("mergearea", "Merge region area",
                         "Regions smaller than this many voxels merge into their largest neighbour. The most important setting for "
                         "terrain: high values make big regions whose single floor plane can't follow hills; 4 to 8 keeps floors "
                         "accurate at the cost of more regions.",
                         float(nb.mergeRegionArea), "voxels", 1, 1000,
                         [](splash::NavBakeSettings& n, float x) { n.mergeRegionArea = int(std::lround(x)); }, 0);
            sSimp = num("simplify", "Max simplify error",
                        "How far region edges may stray from the voxel outline, in metres. Flat floors 1 to 2, terrain 0.3 to 0.6.",
                        nb.maxSimplifyError, "m", 0.1f, 10, [](splash::NavBakeSettings& n, float x) { n.maxSimplifyError = x; }, 2);
            sEdge = num("edgelen", "Max edge length",
                        "Longest region edge, in metres. Shorter gives smaller regions with better floor fits. Terrain 4 to 6, "
                        "indoors 8 to 16.",
                        nb.maxEdgeLength, "m", 0, 100, [](splash::NavBakeSettings& n, float x) { n.maxEdgeLength = x; }, 2);
            sDist = num("detdist", "Detail sample dist",
                        "Height sampling distance, in cell sizes. Lower follows slopes more closely. Typical 4 to 8.",
                        nb.detailSampleDist, "x cells", 0, 32, [](splash::NavBakeSettings& n, float x) { n.detailSampleDist = x; }, 2);
            sErr = num("deterr", "Detail max error",
                       "Largest height error allowed when sampling the floor, in metres. Typical 0.01 to 0.05.", nb.detailMaxError, "m",
                       0.001f, 1, [](splash::NavBakeSettings& n, float x) { n.detailMaxError = x; }, 3);
            sPlane = num("planeerr", "Max plane error",
                         "Regions whose floor plane is further than this from the ground get a warning: the player may float or sink "
                         "there. Typical 0.05 to 0.2.",
                         nb.maxPlaneError, "m", 0.001f, 10, [](splash::NavBakeSettings& n, float x) { n.maxPlaneError = x; }, 3);
        }
        report((p + "bake").c_str(), std::string(who) + " bake: preset " + (match < 0 ? std::string("custom") : matchKeys[match]) +
                                         " method " + partKeys[part] + " area " + sMin + "/" + sMerge + " simplify " + sSimp +
                                         " edge " + sEdge + " detail " + sDist + "/" + sErr + " plane " + sPlane);
    };
    if (o->player) {
        const splash::PlayerComponent& p = *o->player;
        top = y;
        compSection("s_player", editor::ComponentKind::Player);
        number("pheight", "Height", "Eye height of the player.", p.playerHeight, "m", "pheight", 0.1f, 100,
               [](splash::Object& ob, float v) { ob.player->playerHeight = v; });
        number("pradius", "Radius", "How wide the player is, for walls and the nav bake.", p.playerRadius, "m", "pradius", 0.01f, 100,
               [](splash::Object& ob, float v) { ob.player->playerRadius = v; });
        number("pspeed", "Move speed", "Walking speed.", p.moveSpeed, "m/s", "pspeed", 0, 1000,
               [](splash::Object& ob, float v) { ob.player->moveSpeed = v; });
        number("pjump", "Jump height", "How high a jump goes.", p.jumpHeight, "m", "pjump", 0, 1000,
               [](splash::Object& ob, float v) { ob.player->jumpHeight = v; });
        number("psprint", "Sprint speed", "Running speed, while the sprint button is held.", p.sprintSpeed, "m/s", "psprint", 0, 1000,
               [](splash::Object& ob, float v) { ob.player->sprintSpeed = v; });
        number("pgravity", "Gravity", "How fast the player falls. Earth is about 9.8; higher feels snappier.", p.gravity,
               "m/s\xc2\xb2", "pgravity", 0, 1000, [](splash::Object& ob, float v) { ob.player->gravity = v; });
        number("pstep", "Step height", "Tallest step or ledge the player walks up without jumping. For the nav bake; a Navigation component in the scene overrides it.",
               p.nav.maxStepHeight, "m", "pstep", 0, 100, [](splash::Object& ob, float v) { ob.player->nav.maxStepHeight = v; });
        number("pslope", "Max slope", "Steepest ground the player can walk on. For the nav bake; a Navigation component in the scene overrides it.",
               p.nav.walkableSlopeAngle, "deg", "pslope", 0, 90, [](splash::Object& ob, float v) { ob.player->nav.walkableSlopeAngle = v; });
        navCells("p", "player", p.nav, p.playerHeight, p.playerRadius, [](splash::Object& ob) { return &ob.player->nav; });
        navBake("p", "player", p.nav, [](splash::Object& ob) { return &ob.player->nav; });
        navNotes();
        sectionEnd(top);
    }
    if (o->navigation) {
        const splash::NavigationComponent& n = *o->navigation;
        top = y;
        compSection("s_nav", editor::ComponentKind::Navigation);
        number("nheight", "Agent height", "Headroom an agent needs to walk somewhere.", n.agentHeight, "m", "nheight", 0.1f, 100,
               [](splash::Object& ob, float v) { ob.navigation->agentHeight = v; });
        number("nradius", "Agent radius", "How far walkable ground keeps from walls.", n.agentRadius, "m", "nradius", 0.01f, 100,
               [](splash::Object& ob, float v) { ob.navigation->agentRadius = v; });
        number("nstep", "Step height", "Tallest step or ledge an agent walks up. Overrides the Player's.", n.nav.maxStepHeight, "m",
               "nstep", 0, 100, [](splash::Object& ob, float v) { ob.navigation->nav.maxStepHeight = v; });
        number("nslope", "Max slope", "Steepest walkable ground. Overrides the Player's.", n.nav.walkableSlopeAngle, "deg", "nslope",
               0, 90, [](splash::Object& ob, float v) { ob.navigation->nav.walkableSlopeAngle = v; });
        navCells("n", "navigation", n.nav, n.agentHeight, n.agentRadius, [](splash::Object& ob) { return &ob.navigation->nav; });
        navBake("n", "navigation", n.nav, [](splash::Object& ob) { return &ob.navigation->nav; });
        if (!o->player) navNotes();
        sectionEnd(top);
    }
    if (o->trigger) {
        const splash::TriggerComponent& tr = *o->trigger;
        top = y;
        compSection("s_trigger", editor::ComponentKind::Trigger);
        float sz[3] = {tr.size.x, tr.size.y, tr.size.z};
        commit(vec3Field("tsize", row("ltsize", "Size", "The box, in metres, centred on the object."), fmtFixed(tr.size.x).c_str(),
                         fmtFixed(tr.size.y).c_str(), fmtFixed(tr.size.z).c_str(), nullptr, sz),
               "tsize", [&](splash::Object& ob) { ob.trigger->size = {std::max(0.0f, sz[0]), std::max(0.0f, sz[1]), std::max(0.0f, sz[2])}; });
        bool found = !tr.lua.empty() && doc.fileExists(tr.lua);
        if (slotField(st, doc, static_cast<int>(AssetSlot::TriggerLua), path, "tlua", "obj.tlua", row("ltlua", "Script", "The script, blocks or Lua, that gets the enter and exit calls. Click to pick one."), icon::fileCode,
                       tr.lua.empty() || found ? kind::script : color::warn, tr.lua.empty() ? "None" : fileName(tr.lua).c_str(), nullptr))
            pickAsset(AssetSlot::TriggerLua, path);
        if (!tr.lua.empty()) {
            if (button("edittlua", ImVec2(x0 + space::sm + lw, y + space::xxs), icon::fileCode, found ? "Edit script" : "Create script",
                       ButtonKind::Secondary, nullptr, "Opens the file in the script editor, beside the Scene."))
                openScript(st, doc, tr.lua);
        } else {
            if (auto lang = newScriptButtons("newtblocks", "newtlua", ImVec2(x0 + space::sm + lw, y + space::xxs), x1 - space::sm,
                                             "Writes scripts/<object name>_trigger.blocks with when-the-player-enters and -leaves stacks, and opens it.",
                                             "Writes scripts/<object name>_trigger.lua with onTriggerEnter and onTriggerExit, and opens it."))
                newScript(st, doc, &path, *lang, true);
        }
        y += size::field + space::sm;
        {
            // The index the scripts get: this box's place in the splashpack's
            // trigger records (splash::exportedTriggers, the export's order).
            // Looked up again: a new script above may have edited the scene.
            const splash::Object* self = doc.object(path);
            const int ti = doc.inPrefabMode() ? -1 : splash::exportedTriggerIndex(doc.scene(), self);
            std::string shown;
            ImU32 col = color::textDim;
            if (doc.inPrefabMode()) {
                shown = "Per instance: open the scene to see it", col = color::textFaint;
            } else if (ti < 0) {
                shown = !self || !self->active ? "None: off, not exported"
                        : offVia.empty()           ? "None: not exported"
                                                   : "None: not exported, '" + offVia + "' is off";
                col = color::textFaint;
            } else {
                shown = std::to_string(ti);
                if (ti >= splash::kEngineTriggerBoxes)
                    shown += ": past psxsplash's " + std::to_string(splash::kEngineTriggerBoxes) + " trigger boxes, it never fires", col = color::warn;
            }
            const ImRect fr = row("ltindex", "Index", "The index psxsplash passes to onTriggerEnter(index) and onTriggerExit(index) for this box: "
                                                      "its place among the scene's exported Trigger boxes, in hierarchy order. Adding, moving or "
                                                      "turning off a Trigger above it changes it.");
            nameRect("obj.tindex", fr);
            text(dl, ImVec2(fr.Min.x, centerY(f.regular, type::body, fr.Min.y, fr.Max.y)), f.regular, type::body, col, shown.c_str());
            report("tindex", "trigger: " + (self ? self->name : std::string()) + " index " + (ti < 0 ? std::string("none") : std::to_string(ti)));
        }
        static const std::string zoneTip = reverbTip(
            "SPU reverb while the player is in the box: a reverb zone. The smallest zone around the player wins over Rooms "
            "and the scene's. None: the box only runs its script.");
        const int zp = reverbCombo("obj.treverb", row("ltreverb", "Reverb", zoneTip.c_str()), tr.reverb, "None");
        if (zp >= 0) doc.edit(path, [zp](splash::Object& ob) { ob.trigger->reverb = zp; });
        report("triggerreverb", "reverb: trigger " + o->name + " " + reverbKey(tr.reverb));
        sectionEnd(top);
    }
    // Scripted checks name each axis of a vec3Field: <name>.x/.y/.z.
    auto nameVec3 = [&](const std::string& name, ImRect r) {
        const float gap = space::xs, w = (r.GetWidth() - gap * 2) / 3;
        for (int i = 0; i < 3; ++i)
            nameRect(name + "." + "xyz"[i],
                     ImRect(ImVec2(r.Min.x + i * (w + gap), r.Min.y), ImVec2(r.Min.x + i * (w + gap) + w, r.Max.y)));
    };
    if (o->room) {
        const splash::RoomComponent& rm = *o->room;
        top = y;
        compSection("s_room", editor::ComponentKind::Room);
        float sz[3] = {rm.size.x, rm.size.y, rm.size.z};
        const ImRect szr = row("lrsize", "Size", "The room's box, in metres. Static geometry mostly inside it belongs to the room.");
        nameVec3("obj.rsize", szr);
        commit(vec3Field("rsize", szr, fmtFixed(rm.size.x).c_str(), fmtFixed(rm.size.y).c_str(), fmtFixed(rm.size.z).c_str(), nullptr, sz),
               "rsize", [&](splash::Object& ob) { ob.room->size = {std::max(0.0f, sz[0]), std::max(0.0f, sz[1]), std::max(0.0f, sz[2])}; });
        float off[3] = {rm.offset.x, rm.offset.y, rm.offset.z};
        const ImRect ofr = row("lroffset", "Offset", "Where the box's centre sits, in metres, from the object.");
        nameVec3("obj.roffset", ofr);
        commit(vec3Field("roffset", ofr, fmtFixed(rm.offset.x).c_str(), fmtFixed(rm.offset.y).c_str(), fmtFixed(rm.offset.z).c_str(), nullptr, off),
               "roffset", [&](splash::Object& ob) { ob.room->offset = {off[0], off[1], off[2]}; });
        static const std::string roomTip = reverbTip(
            "SPU reverb while the camera is in this room; switched at the portals. Scene's: the scene's preset. A trigger "
            "zone with a preset wins inside it.");
        const int rvp = reverbCombo("obj.rreverb", row("lrreverb", "Reverb", roomTip.c_str()), rm.reverb, "Scene's");
        if (rvp >= 0) doc.edit(path, [rvp](splash::Object& ob) { ob.room->reverb = rvp; });
        report("roomreverb", "reverb: room " + o->name + " " + reverbKey(rm.reverb));
        // What the last live export made of this room. Drawn from the first
        // frame, so nothing below moves when the export lands.
        const std::optional<splash::ExportResult>& res = st.live.result();
        std::string line = "Not exported yet";
        ImU32 tone = color::textFaint;
        if (res && !res->ok()) {
            line = "Export failed: see problems";
            tone = color::bad;
        } else if (res) {
            line = !o->active        ? "Not exported: the object is off"
                   : !offVia.empty() ? "Not exported: '" + offVia + "' is off"
                                     : "Not in the last export";
            for (const splash::ExportStats::RoomSummary& rs : res->stats.rooms)
                if (rs.name == o->name) {
                    line = std::to_string(rs.triRefs) + (rs.triRefs == 1 ? " triangle, " : " triangles, ") + std::to_string(rs.cells) +
                           (rs.cells == 1 ? " cell, " : " cells, ") + std::to_string(rs.portals) + (rs.portals == 1 ? " portal" : " portals");
                    tone = color::textDim;
                }
        }
        const ImRect sr = row("lrstats", "Exported", "From the last export: the triangles drawn with this room (shared ones near a portal "
                                                     "count in both rooms), the cells it is split into for culling, and its portals.");
        nameRect("obj.rstats", sr);
        text(dl, ImVec2(sr.Min.x, centerY(f.regular, type::body, sr.Min.y, sr.Max.y)), f.regular, type::body, tone, line.c_str());
        report("room", "room: " + o->name + " " + line);
        sectionEnd(top);
    }
    if (o->terrain) {
        // Copies: the edits below go through doc.edit and may move the object.
        const splash::TerrainComponent tc = *o->terrain;
        const std::vector<splash::Material> mats = o->mesh ? o->mesh->materials : std::vector<splash::Material>{};
        const std::string name = o->name;
        const bool editableHere = o->prefab.empty() && !doc.inInstance(path);
        top = y;
        compSection("s_terrain", editor::ComponentKind::Terrain);
        auto caption = [&](const std::string& t, ImU32 col, const char* id) {
            const float tx = x0 + space::sm, w = x1 - space::sm - tx;
            const ImVec2 at(tx, y);
            const ImVec2 ts = f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t.c_str());
            dl->AddText(f.regular, type::caption, at, col, t.c_str(), nullptr, w);
            if (id) nameRect(id, ImRect(at, at + ts));
            y += ts.y + space::sm;
        };
        if (!splash::terrainLoaded(tc)) {
            caption("The grid in " + (tc.data.empty() ? std::string("(no file)") : tc.data) +
                        " does not load: it exports nothing until the file is back.",
                    color::bad, "obj.terrainmissing");
        } else {
            {
                const ImRect fr = row("ltdata", "Data file", "Where the height grid and painted layers are saved, with the scene.");
                nameRect("obj.tdata", fr);
                text(dl, ImVec2(fr.Min.x, centerY(f.regular, type::body, fr.Min.y, fr.Max.y)), f.regular, type::body, color::textDim,
                     tc.data.c_str());
            }
            number("tsizex", "Size X", "Width of the terrain along X, centred on the object.", tc.sizeX, "m", "tsizex", 0.5f, 4000.f,
                   [](splash::Object& ob, float v) { if (ob.terrain) ob.terrain->sizeX = v; });
            number("tsizez", "Size Z", "Depth of the terrain along Z, centred on the object.", tc.sizeZ, "m", "tsizez", 0.5f, 4000.f,
                   [](splash::Object& ob, float v) { if (ob.terrain) ob.terrain->sizeZ = v; });
            {
                // Resolution: changing it resamples the heights and layers (one undo step).
                const ImRect fr = row("ltres", "Resolution", "Cells per side, 1 to 64. Two triangles a cell; changing it resamples the heights.");
                nameRect("obj.tres", fr);
                float nv = float(tc.resolution);
                const std::string shown = std::to_string(tc.resolution);
                const FieldEdit fe = numberField("tres", fr, shown.c_str(), "cells", 0, nullptr, &nv, true);
                if (fe.changed && editableHere) editor::setTerrainResolution(doc, path, int(std::lround(nv)));
                if (fe.done) doc.endMerge();
            }
            number("ttile", "Texture repeat", "The layer textures repeat every this many cells.", float(tc.tileCells), "cells", "ttile", 1, 256,
                   [](splash::Object& ob, float v) { if (ob.terrain) ob.terrain->tileCells = int(std::lround(v)); }, 0);
            // What it costs: triangles, stream regions, and the measured frame rate.
            const int tris = splash::terrainTriangles(tc);
            int regions = -1;
            const std::optional<splash::ExportResult>& res = st.live.result();
            if (res && res->ok() && doc.scene().settings.streamWorld) {
                // Regions whose ground box meets this terrain's footprint.
                regions = 0;
                const float gte = doc.scene().settings.gteScaling > 0 ? doc.scene().settings.gteScaling : 100.f;
                for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
                    if (fo.object == doc.object(path)) {
                        float mnx = 1e30f, mnz = 1e30f, mxx = -1e30f, mxz = -1e30f;
                        for (int k = 0; k < 4; k++) {
                            const splash::Vec3 c = fo.localToWorld.point({(k & 1 ? 0.5f : -0.5f) * tc.sizeX, 0, (k & 2 ? 0.5f : -0.5f) * tc.sizeZ});
                            mnx = std::min(mnx, c.x), mxx = std::max(mxx, c.x), mnz = std::min(mnz, c.z), mxz = std::max(mxz, c.z);
                        }
                        for (const auto& b : res->stats.streamRegionBounds) {
                            const float x0r = b[0] * gte / 4096.f, z0r = b[1] * gte / 4096.f, x1r = b[2] * gte / 4096.f, z1r = b[3] * gte / 4096.f;
                            if (x1r > mnx && x0r < mxx && z1r > mnz && z0r < mxz) regions++;
                        }
                    }
            }
            std::string info = editor::terrainInfoLine(tris, regions);
            if (regions < 0) info += doc.scene().settings.streamWorld ? "" : " (not streamed: World streaming is off)";
            caption(info + ".", color::textDim, "obj.tinfo");
            if (tc.resolution >= 48)
                caption("Measured on a 100 m terrain in Redux with all of it in view: 64 x 64 cells ran at about 12 fps, 32 x 32 at about 24 fps.",
                        color::warn, "obj.tfps");
            const float cellX = tc.sizeX / float(tc.resolution), cellZ = tc.sizeZ / float(tc.resolution);
            std::vector<std::string> warns;
            if (std::min(cellX, cellZ) < 0.5f)
                warns.push_back("Cells are " + fmtShort(cellX, 2) + " x " + fmtShort(cellZ, 2) +
                                " m, under 0.5 m: that spends triangles on detail the PS1 cannot show. Lower the resolution.");
            if (tris > int(splash::kVisibleTriangleGuide))
                warns.push_back(std::to_string(tris) + " triangles is over the " + std::to_string(splash::kVisibleTriangleGuide) +
                                " a frame can draw at 30 fps when the whole terrain is in view.");
            if (res && res->ok()) {
                const splash::Budget ram = splash::ramBudget(res->stats);
                // Is this terrain the scene's biggest triangle source?
                int biggestOther = 0;
                std::function<void(const std::vector<splash::Object>&)> walk = [&](const std::vector<splash::Object>& objs) {
                    for (const splash::Object& ob : objs) {
                        if (&ob != doc.object(path)) {
                            int t = 0;
                            if (ob.terrain) t = splash::terrainTriangles(*ob.terrain);
                            else if (ob.mesh)
                                if (const editor::MeshInfo* mi = doc.mesh(ob.mesh->mesh); mi && mi->status == editor::AssetStatus::Ok) t = mi->triangles;
                            biggestOther = std::max(biggestOther, t);
                        }
                        walk(ob.children);
                    }
                };
                walk(doc.scene().objects);
                if (ram.used > ram.capacity && tris >= biggestOther)
                    warns.push_back("The scene needs " + std::to_string(ram.used / 1024) + " of " + std::to_string(ram.capacity / 1024) +
                                    " KB of RAM and this terrain is its biggest triangle source: lower the resolution, or turn on fog "
                                    "(a shorter draw distance) with World streaming so far regions can unload.");
            }
            for (size_t i = 0; i < warns.size(); i++) caption(warns[i], color::warn, ("obj.twarn." + std::to_string(i)).c_str());

            // Layers: the mesh component's materials, one texture each.
            int painted[splash::kTerrainMaxLayers] = {};
            for (uint8_t l : tc.cellLayers) painted[std::min<int>(l, std::max<int>(1, int(mats.size())) - 1)]++;
            st.terrainBrush.layer = std::clamp(st.terrainBrush.layer, 0, std::max(0, int(mats.size()) - 1));
            for (size_t i = 0; i < mats.size() && i < size_t(splash::kTerrainMaxLayers); i++) {
                const std::string is = std::to_string(i);
                const std::string& tp = mats[i].texture;
                const editor::TextureInfo* mt = tp.empty() ? nullptr : doc.texture(tp);
                const std::string label = "Layer " + std::to_string(i + 1);
                const ImRect lr = row(("ltlayer." + is).c_str(), label.c_str(),
                                      "This layer's texture (the Mesh section's material). Click to pick an image; click the dot to paint with it.");
                // The paint pick: a dot left of the slot.
                const ImRect dot(ImVec2(lr.Min.x, lr.Min.y + 6), ImVec2(lr.Min.x + 20, lr.Max.y - 6));
                const ImRect slot(ImVec2(dot.Max.x + space::xs, lr.Min.y), lr.Max);
                nameRect("obj.tpaint." + is, dot);
                ImGui::SetCursorScreenPos(dot.Min);
                ImGui::PushID(int(i));
                if (ImGui::InvisibleButton("tpaint", dot.GetSize())) st.terrainBrush.layer = int(i);
                ImGui::PopID();
                const bool on = st.terrainBrush.layer == int(i);
                dl->AddCircle(dot.GetCenter(), 6, on ? kind::terrain : color::textFaint, 0, 1.5f);
                if (on) dl->AddCircleFilled(dot.GetCenter(), 3.5f, kind::terrain);
                nameRect("obj.tlayer." + is, slot);
                const std::string meta = std::to_string(painted[i]) + " cells";
                if (slotField(st, doc, static_cast<int>(AssetSlot::Texture), path, ("tlayer." + is).c_str(), ("obj.tlayer." + is).c_str(), slot, icon::grid, color::textDim,
                              tp.empty() ? "None" : fileName(tp).c_str(), meta.c_str(), int(i)))
                    pickAsset(AssetSlot::Texture, path, int(i));
                (void)mt;
            }
            if (mats.size() < size_t(splash::kTerrainMaxLayers) && editableHere) {
                float bw = 0;
                if (button("taddlayer", ImVec2(x0 + space::sm + lw, y + space::xxs), icon::plus, "Add layer", ButtonKind::Secondary, &bw,
                           "A new texture layer to paint with (a new material on the Mesh)."))
                    doc.edit(path, [](splash::Object& ob) {
                        if (ob.mesh && ob.mesh->materials.size() < size_t(splash::kTerrainMaxLayers)) ob.mesh->materials.emplace_back();
                    });
                nameRect("obj.taddlayer", ImRect(ImVec2(x0 + space::sm + lw, y + space::xxs), ImVec2(x0 + space::sm + lw + bw, y + size::field)));
                y += size::field + space::sm;
            }
            // Brush settings for the Scene view's terrain tools (not saved).
            const ImRect rr = row("ltradius", "Brush radius", "Size of the brush circle in the Scene view.");
            nameRect("obj.tradius", rr);
            {
                float nv = st.terrainBrush.radius;
                if (numberField("tradius", rr, fmtShort(nv, 2).c_str(), "m", 0, nullptr, &nv, true).changed) {
                    st.terrainBrush.radius = std::clamp(nv, 0.1f, 200.f);
                    st.terrainRadiusSet = true;
                }
            }
            const ImRect sr = row("ltstrength", "Brush strength", "Raise and Lower: metres a second at the centre. Smooth and Flatten: how fast they pull.");
            nameRect("obj.tstrength", sr);
            {
                float nv = st.terrainBrush.strength;
                if (numberField("tstrength", sr, fmtShort(nv, 2).c_str(), nullptr, 0, nullptr, &nv, true).changed)
                    st.terrainBrush.strength = std::clamp(nv, 0.01f, 100.f);
            }
            const ImRect fr2 = row("ltfalloff", "Brush falloff", "0: hard edge. 1: fades out from the centre.");
            nameRect("obj.tfalloff", fr2);
            {
                float nv = st.terrainBrush.falloff;
                if (numberField("tfalloff", fr2, fmtShort(nv, 2).c_str(), nullptr, 0, nullptr, &nv, true).changed)
                    st.terrainBrush.falloff = std::clamp(nv, 0.f, 1.f);
            }
            caption(st.terrainTool < 0 ? "Pick a tool at the top left of the Scene view to sculpt or paint."
                                       : "Hold the left button over the terrain to apply the tool.",
                    color::textFaint, "obj.thint");
            // Scripted tests: the grid's shape.
            float hmin = 1e30f, hmax = -1e30f;
            double hsum = 0;
            for (float hgt : tc.heights) hmin = std::min(hmin, hgt), hmax = std::max(hmax, hgt), hsum += hgt;
            std::string layerCounts;
            for (size_t i = 0; i < mats.size() && i < size_t(splash::kTerrainMaxLayers); i++)
                layerCounts += (i ? "," : "") + std::to_string(painted[i]);
            char buf[256];
            std::snprintf(buf, sizeof buf, "terrain: %s res %d size %g %g tris %d hmin %.3f hmax %.3f hsum %.2f layers %s brush %d", name.c_str(),
                          tc.resolution, double(tc.sizeX), double(tc.sizeZ), tris, double(hmin), double(hmax), hsum, layerCounts.c_str(),
                          st.terrainBrush.layer);
            report("terrain", buf);
            report("terrainwarn", warns.empty() ? std::string() : "terrain: warnings " + std::to_string(warns.size()));
        }
        sectionEnd(top);
    }
    if (o->walkoff) {
        // Copies: the size edit below goes through doc.edit.
        const splash::WalkoffComponent wk = *o->walkoff;
        const std::string name = o->name;
        const bool selfActive = o->active;
        top = y;
        compSection("s_walkoff", editor::ComponentKind::Walkoff);
        float sz[3] = {wk.size.x, wk.size.y, wk.size.z};
        const ImRect szr = row("lwsize", "Size", "Box that opens nav edges whose midpoint is inside it.");
        nameVec3("obj.wsize", szr);
        commit(vec3Field("wsize", szr, fmtFixed(wk.size.x).c_str(), fmtFixed(wk.size.y).c_str(), fmtFixed(wk.size.z).c_str(), nullptr, sz),
               "wsize", [&](splash::Object& ob) { ob.walkoff->size = {std::max(0.0f, sz[0]), std::max(0.0f, sz[1]), std::max(0.0f, sz[2])}; });
        // What the last live export made of this zone, matched by its place
        // in flatten order and its name.
        int flatIndex = -1;
        {
            const splash::Object* self = doc.object(path);
            const std::vector<splash::FlatObject> fl = splash::flatten(doc.scene());
            for (size_t i = 0; i < fl.size(); i++)
                if (fl[i].object == self) flatIndex = int(i);
        }
        const std::optional<splash::ExportResult>& res = st.live.result();
        int edges = -1;
        std::string line = "Not exported yet";
        ImU32 tone = color::textFaint;
        if (res && !res->ok()) {
            line = "Export failed: see problems";
            tone = color::bad;
        } else if (res) {
            line = !selfActive       ? "Not exported: the object is off"
                   : !offVia.empty() ? "Not exported: '" + offVia + "' is off"
                                     : "Not in the last export";
            for (const splash::ExportStats::WalkoffInfo& wi : res->stats.walkoffZones)
                if (wi.flatIndex == flatIndex && wi.object == name) edges = wi.edges;
        }
        if (edges > 0) {
            line = "Opens " + std::to_string(edges) + (edges == 1 ? " nav edge." : " nav edges.");
            tone = color::textDim;
        }
        if (edges == 0) {
            // Long: wrapped across the section from its left edge.
            const std::string warn = "Opens no nav edges: place the box across the edge of a walkable floor.";
            const float tx = x0 + space::sm, w = x1 - space::sm - tx;
            const ImVec2 at(tx, y + space::xs);
            const ImVec2 ts = f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, warn.c_str());
            dl->AddText(f.regular, type::caption, at, color::warn, warn.c_str(), nullptr, w);
            nameRect("obj.wstats", ImRect(at, at + ts));
            y += ts.y + space::xs + space::sm;
        } else {
            const ImRect sr = row("lwstats", "Exported", "From the last export: the nav edges this box lets the player walk off.");
            nameRect("obj.wstats", sr);
            text(dl, ImVec2(sr.Min.x, centerY(f.regular, type::body, sr.Min.y, sr.Max.y)), f.regular, type::body, tone, line.c_str());
        }
        report("walkoff", "walkoff: " + name + (edges >= 0 ? " edges " + std::to_string(edges) : std::string(" no export")));
        sectionEnd(top);
    }
    if (o->portal) {
        const splash::PortalComponent& pc = *o->portal;
        top = y;
        compSection("s_portal", editor::ComponentKind::Portal);
        // Every Room object in the scene, by name, for the two pickers. A name is
        // on when some Room carrying it is exported (on, under parents that are
        // on); the rest stay pickable but are marked, since the export skips them.
        std::vector<std::pair<std::string, bool>> roomNames;
        for (const splash::FlatObject& fo : splash::flatten(doc.scene())) {
            if (!fo.object->room) continue;
            const bool on = fo.activeInHierarchy && fo.object->active;
            auto it = std::find_if(roomNames.begin(), roomNames.end(), [&](const auto& r) { return r.first == fo.object->name; });
            if (it == roomNames.end())
                roomNames.push_back({fo.object->name, on});
            else
                it->second = it->second || on;
        }
        auto roomOff = [&](const std::string& n) {
            for (const auto& r : roomNames)
                if (r.first == n) return !r.second;
            return false;
        };
        auto roomPicker = [&](const char* id, const char* label, const char* tip, const std::string& cur, bool isA) {
            std::vector<std::string> labels{"None"};
            int at = cur.empty() ? 0 : -1;
            for (const auto& [n, on] : roomNames) {
                if (n == cur) at = int(labels.size());
                labels.push_back(on ? n : n + "  (off)");
            }
            std::vector<const char*> items;
            for (const std::string& l : labels) items.push_back(l.c_str());
            const std::string shown = cur.empty() ? std::string("None") : at < 0 ? cur + "  (no such Room)" : labels[size_t(at)];
            const std::string lid = std::string("l") + id;
            const ImRect rr = row(lid.c_str(), label, tip);
            nameRect(std::string("obj.") + id, rr);
            const int pick = dropdownMenu(id, rr, icon::layoutTemplate, shown.c_str(), items, at);
            if (pick >= 0) {
                const std::string name = pick == 0 ? std::string() : roomNames[size_t(pick) - 1].first;
                doc.edit(path, [name, isA](splash::Object& ob) { (isA ? ob.portal->roomA : ob.portal->roomB) = name; });
            }
        };
        roomPicker("pa", "Room A", "One side of the opening. The camera in either room sees into the other through it.", pc.roomA, true);
        roomPicker("pb", "Room B", "The other side. The viewport's arrow points from Room A into Room B.", pc.roomB, false);
        number("pw", "Width", "The opening's width along the object's X axis, before scale.", pc.width, "m", "pw", 0.01f, 1000,
               [](splash::Object& ob, float v) { ob.portal->width = v; });
        number("ph", "Height", "The opening's height along the object's Y axis, before scale.", pc.height, "m", "ph", 0.01f, 1000,
               [](splash::Object& ob, float v) { ob.portal->height = v; });
        // The exporter's own complaints about this portal, below the fields so they never move them.
        const std::vector<splash::FlatObject> flat = splash::flatten(doc.scene());
        std::vector<const splash::FlatObject*> rooms;
        const splash::FlatObject* self = nullptr;
        for (const splash::FlatObject& fo : flat) {
            if (fo.object == o) self = &fo;
            if (fo.activeInHierarchy && fo.object->active && fo.object->room) rooms.push_back(&fo);
        }
        size_t problems = 0;
        if (self) {
            const std::string prefix = "portal " + o->name;
            const std::vector<std::string> errs = splash::portalProblems(rooms, *self);
            problems = errs.size();
            for (std::string e : errs) {
                if (e.compare(0, prefix.size(), prefix) == 0) e.erase(0, prefix.size());
                e.erase(0, e.find_first_not_of(": "));
                if (!e.empty()) e[0] = char(std::toupper(static_cast<unsigned char>(e[0])));
                const std::string t = e + ". The export stops until this is fixed.";
                const float tx = x0 + space::sm, w = x1 - space::sm - tx;
                dl->AddText(f.regular, type::caption, ImVec2(tx, y), color::warn, t.c_str(), nullptr, w);
                y += f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t.c_str()).y + space::sm;
            }
        }
        char dims[64];
        std::snprintf(dims, sizeof dims, " %gx%g", double(pc.width), double(pc.height));
        report("portal", "portal: " + o->name + " a=" + pc.roomA + (roomOff(pc.roomA) ? "(off)" : "") + " b=" + pc.roomB +
                             (roomOff(pc.roomB) ? "(off)" : "") + dims +
                             (problems ? " problems " + std::to_string(problems) : std::string()));
        sectionEnd(top);
    }
    if (o->interactable) {
        const splash::InteractableComponent& in = *o->interactable;
        top = y;
        compSection("s_interact", editor::ComponentKind::Interactable);
        number("iradius", "Radius", "How close the player has to be.", in.radius, "m", "iradius", 0, 1000,
               [](splash::Object& ob, float v) { ob.interactable->radius = v; });
        {
            // Menu order: face buttons, shoulders, Start/Select, d-pad, sticks.
            // Values are psyqo's pad bits (AdvancedPad::Button), what psxsplash tests.
            static const int bits[16] = {14, 13, 15, 12, 10, 11, 8, 9, 3, 0, 4, 6, 7, 5, 1, 2};
            static const char* const names[16] = {"Cross", "Circle", "Square", "Triangle", "L1", "R1", "L2", "R2",
                                                  "Start", "Select", "Up", "Down", "Left", "Right", "L3", "R3"};
            int cur = -1;
            for (int i = 0; i < 16; i++)
                if (bits[i] == in.button) cur = i;
            const ImRect br = row("libutton", "Button", "The pad button that uses the object.");
            nameRect("obj.ibutton", br);
            int pick = dropdownMenu("ibutton", br, nullptr, cur >= 0 ? names[cur] : "None", std::vector<const char*>(names, names + 16), cur);
            if (pick >= 0) doc.edit(path, [&](splash::Object& ob) { ob.interactable->button = bits[pick]; });
        }
        toggleRow("irepeat", "Repeatable", "On, it can be used again after the cooldown. Off, it works once.", in.repeatable,
                  [](splash::Object& ob) { ob.interactable->repeatable = !ob.interactable->repeatable; });
        const float coolTop = y;
        number("icooldown", "Cooldown",
               in.repeatable ? "Wait before it can be used again. The console runs 60 frames a second (50 on PAL)."
                             : "Not used: turn on Repeatable first. Wait before it can be used again, in frames.",
               float(in.cooldownFrames), "frames", "icooldown", 0, 65535,
               [](splash::Object& ob, float v) { ob.interactable->cooldownFrames = static_cast<uint16_t>(std::lround(v)); });
        if (!in.repeatable) dimFrom(coolTop);
        toggleRow("iprompt", "Show prompt", "Shows a UI canvas while the player is close enough to use it.", in.showPrompt,
                  [](splash::Object& ob) { ob.interactable->showPrompt = !ob.interactable->showPrompt; });
        {
            const float promptTop = y;
            std::vector<const char*> items{"None"};
            int cur = in.promptCanvas.empty() ? 0 : -1;
            for (const splash::UICanvas& c : doc.scene().canvases) {
                if (c.name == in.promptCanvas) cur = int(items.size());
                items.push_back(c.name.c_str());
            }
            std::string shown = in.promptCanvas.empty() ? std::string("None")
                                : cur < 0                ? in.promptCanvas + "  (no such canvas)"
                                                         : in.promptCanvas;
            const ImRect cr = row("licanvas", "Prompt", in.showPrompt ? "The UI canvas shown as the prompt. Its name has to fit in 15 characters."
                                                                       : "Not used: turn on Show prompt first. The UI canvas shown as the prompt.");
            nameRect("obj.icanvas", cr);
            int pick = dropdownMenu("icanvas", cr, nullptr, shown.c_str(), items, cur);
            if (pick >= 0) {
                std::string name = pick == 0 ? std::string() : std::string(items[size_t(pick)]);
                doc.edit(path, [name](splash::Object& ob) { ob.interactable->promptCanvas = name; });
            }
            if (in.promptCanvas.size() > 15) {
                const std::string t = "Only 15 characters of the canvas name are kept, so the console will not find '" + in.promptCanvas +
                                      "'. Rename the canvas.";
                const float tx = x0 + space::sm, w = x1 - space::sm - tx;
                dl->AddText(f.regular, type::caption, ImVec2(tx, y), color::warn, t.c_str(), nullptr, w);
                y += f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t.c_str()).y + space::sm;
            }
            if (!in.showPrompt) dimFrom(promptTop);
        }
        ImRect fv = row("lifacing", "Require facing", "The player has to be looking toward the object to use it.");
        if (toggle("ifacing", ImRect(ImVec2(fv.Min.x, fv.GetCenter().y - 8), ImVec2(fv.Min.x + 30, fv.GetCenter().y + 8)), in.lineOfSight))
            doc.edit(path, [](splash::Object& ob) { ob.interactable->lineOfSight = !ob.interactable->lineOfSight; });
        // Facing angle only matters with Require facing on; it stays editable
        // when off, dimmed, so it can be set up front.
        float angleTop = y;
        number("iangle", "Facing angle",
               in.lineOfSight ? "How far to either side of straight ahead the object can be and still count as faced. 90 is anywhere in front, 180 is any direction."
                              : "Not used: turn on Require facing first. How far to either side of straight ahead the object can be and still count as faced.",
               in.facingAngle, "deg", "iangle", 0, 180, [](splash::Object& ob, float v) { ob.interactable->facingAngle = v; });
        if (!in.lineOfSight) dl->AddRectFilled(ImVec2(x0 + space::sm, angleTop), ImVec2(x1 - space::sm, y), rgb(0x1b1e24, 150));
        {
            // What using it runs: psxsplash calls onInteract(self) in the
            // object's own script.
            const ImRect er = row("lievent", "Event", "What the console calls when the player uses it.");
            nameRect("obj.ievent", er);
            const ImVec2 at(er.Min.x, er.Min.y - 3);
            std::string caption;
            bool warn = true;
            if (!o->script) {
                caption = "Nothing happens when it is used: the console calls onInteract(self) in this object's script.";
                interactLine = "interact: event none";
                if (auto lang = newScriptButtons("newiblocks", "newilua", at, x1 - space::sm,
                                                 "Adds a Script component with scripts/<object name>.blocks, a 'when the player interacts' stack ready, and opens it.",
                                                 "Adds a Script component with scripts/<object name>.lua, onInteract ready to fill in, and opens it."))
                    newScript(st, doc, &path, *lang, false, true);
            } else {
                const std::string& lua = o->script->lua;
                bool exists = false;
                const bool defined = !lua.empty() && interactDefined(st, doc, lua, &exists);
                if (defined) {
                    warn = false;
                    caption = "onInteract(self) in " + fileName(lua);
                    interactLine = "interact: event defined " + lua;
                    if (button("iedit", at, icon::fileCode, "Edit script", ButtonKind::Secondary, nullptr,
                               "Opens the script in the script editor, beside the Scene."))
                        openScript(st, doc, lua);
                } else {
                    interactLine = "interact: event missing " + (lua.empty() ? std::string("(no file)") : lua);
                    if (lua.empty()) {
                        caption = "The Script component has no file, so using it does nothing. Make one with New blocks or New Lua in the Script section.";
                    } else if (!exists) {
                        caption = fileName(lua) + " does not exist, so using it does nothing. Make it with Create script in the Script section.";
                    } else {
                        caption = fileName(lua) + " has no onInteract(self), so using it does nothing.";
                        if (button("iaddevent", at, icon::plus, "Add onInteract", ButtonKind::Secondary, nullptr,
                                   "Adds an empty onInteract(self) to the script and opens it."))
                            addInteractEvent(st, doc, lua);
                    }
                }
            }
            const float tx = x0 + space::sm, w = x1 - space::sm - tx;
            y += space::xs;
            dl->AddText(f.regular, type::caption, ImVec2(tx, y), warn ? color::warn : color::textDim, caption.c_str(), nullptr, w);
            y += f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, caption.c_str()).y + space::sm;
        }
        sectionEnd(top);
    }
    if (o->audio) {
        const splash::AudioComponent& a = *o->audio;
        top = y;
        compSection("s_audio", editor::ComponentKind::Audio);
        bool found = doc.fileExists(a.clip);
        if (slotField(st, doc, static_cast<int>(AssetSlot::Clip), path, "clip", "obj.clip", row("lclip", "Clip", "An audio file (WAV, AIFF, MP3, Ogg Vorbis or FLAC), converted to SPU ADPCM at export. Click to pick one."), icon::music,
                       found ? kind::audio : color::warn, a.clip.empty() ? "None" : fileName(a.clip).c_str(), nullptr) |
            fileCard("fixclip", found ? editor::AssetStatus::Ok : editor::AssetStatus::Missing, a.clip, std::string()))
            pickAsset(AssetSlot::Clip, path);
        // The source and what export makes of it: trim, resample, then ADPCM.
        if (const editor::AudioInfo* ai = found ? doc.audio(a.clip) : nullptr; ai && ai->status == editor::AssetStatus::Ok && ai->rate > 0) {
            const size_t bytes = splash::spuAdpcmBytes(splash::resampledCount(size_t(ai->frames), ai->rate, a.sampleRate), a.loop);
            const double secs = double(ai->frames) / double(ai->rate);
            char sec[32];
            std::snprintf(sec, sizeof sec, "%.2f", secs);
            const std::string chans = ai->channels == 1 ? "mono" : ai->channels == 2 ? "stereo" : std::to_string(ai->channels) + " ch";
            // Two lines, the source then the export, so it fits the field's width.
            const std::string src = std::to_string(ai->rate) + " Hz, " + sec + " s, " + chans;
            // Trimming can only shrink the clip, so the size is a bound then.
            const std::string bound = a.trimLeadingSilence ? "at most " : "";
            const std::string out = "-> " + std::to_string(a.sampleRate) + " Hz ADPCM, " + bound + fmtKB(int(bytes));
            const float lineH = 18;
            const ImRect ir = row("lainfo", "Source", "The audio file as it is, and the sound RAM the exported clip takes. With Trim silence "
                                                    "it can take less: how much depends on the file's quiet start.");
            y += lineH;
            nameRect("obj.ainfo", ImRect(ir.Min, ImVec2(ir.Max.x, ir.Max.y + lineH)));
            const float ty = centerY(f.regular, type::body, ir.Min.y, ir.Max.y);
            text(dl, ImVec2(ir.Min.x, ty), f.regular, type::body, color::textDim, src.c_str());
            text(dl, ImVec2(ir.Min.x, ty + lineH), f.regular, type::body, color::textDim, out.c_str());
            audioLine = "audio: source " + std::to_string(ai->rate) + " " + sec + " " + std::to_string(ai->channels) + " adpcm " + bound +
                        std::to_string(bytes);
        }
        std::string typed;
        const ImRect nr = row("laname", "Name", "What scripts play it by, as in Audio.Play(\"name\").");
        nameRect("obj.aname", nr);
        if (textField("aname", nr, a.clipName, &typed, "No name", 255))
            doc.edit(path, [typed](splash::Object& ob) { ob.audio->clipName = typed; });
        number("arate", "Sample rate", "The clip is resampled to this at export. Lower takes less sound RAM and sounds duller; 22050 is a good middle.",
               float(a.sampleRate), "Hz", "arate", 4000, 44100,
               [](splash::Object& ob, float v) { ob.audio->sampleRate = static_cast<int>(std::lround(v)); });
        toggleRow("aloop", "Loop", "Plays again from the start when it ends, until stopped.", a.loop,
                  [](splash::Object& ob) { ob.audio->loop = !ob.audio->loop; });
        toggleRow("atrim", "Trim silence", "Cuts the quiet part at the start of the file, so it plays the moment it is triggered.",
                  a.trimLeadingSilence, [](splash::Object& ob) { ob.audio->trimLeadingSilence = !ob.audio->trimLeadingSilence; });
        toggleRow("areverb", "Reverb send", "The clip goes through the room's or zone's reverb. Off for sounds that should stay "
                  "dry anywhere: menu blips, music stingers.",
                  a.reverbSend, [](splash::Object& ob) { ob.audio->reverbSend = !ob.audio->reverbSend; });
        report("audioreverb", "reverb: send " + o->name + " " + (a.reverbSend ? "on" : "off"));
        sectionEnd(top);
    }
    if (o->skin) {
        const splash::SkinComponent& sk = *o->skin;
        top = y;
        compSection("s_skin", editor::ComponentKind::Skin);
        std::string clips = std::to_string(sk.clips.size()) + (sk.clips.size() == 1 ? " clip" : " clips");
        if (slotField(st, doc, static_cast<int>(AssetSlot::SkinClips), path, "clips", "obj.skinclips", row("lclips", "Clips", "Animation clips, at most 32. Click to pick the .anim files; the pick replaces the list."),
                       icon::play, kind::camera, clips.c_str(), nullptr))
            pickAsset(AssetSlot::SkinClips, path);
        // Animations from other model files (Mixamo: one per file), named
        // obj.skinaddclips; a click picks the files, a model dropped on it adds its clips.
        {
            const size_t n = sk.clipSources.size();
            const std::string meta = n == 0 ? std::string() : std::to_string(n) + (n == 1 ? " file" : " files");
            const ImRect ar = row("lclipmodels", "From models",
                                  "Adds the animations of other model files made for the same rig (Mixamo writes one animation per "
                                  "file): matched by joint name and converted with this model's import settings. Click to pick "
                                  "the files, or drop them here. Changing either file imports them again.");
            nameRect("obj.skinaddclips", ar);
            if (slotField(st, doc, static_cast<int>(AssetSlot::ClipModels), path, "clipmodels", "obj.skinaddclips", ar, icon::box, kind::mesh, "Add clips from model...",
                          meta.empty() ? nullptr : meta.c_str()))
                pickAsset(AssetSlot::ClipModels, path);
        }
        // A row per clip: its name (obj.skinclip.<i>; double-click to rename,
        // the name SkinnedAnim.Play takes) and its loop flag, kept in its
        // .anim file (obj.skinloop.<i>). Either change is one undo step.
        static const char* const kLoopTip = "Looping clips start over when they end. A clip that plays once holds its last frame "
                                            "when it ends. Kept in the clip's .anim file.";
        for (size_t i = 0; i < sk.clips.size(); i++) {
            ImGui::PushID(int(i));
            const std::filesystem::path clipFile = doc.projectRoot() / std::filesystem::path(sk.clips[i]);
            const std::optional<ClipInfo> info = clipInfo(clipFile);
            const std::string clipName = info ? info->name : std::filesystem::path(sk.clips[i]).stem().string();
            const bool renaming = textEditing("skinclipname");
            const std::string label = renaming ? std::string() : fitWidth(clipName, lw - space::sm);
            const std::string nameTip = "SkinnedAnim.Play(\"" + clipName + "\") plays it. Double-click to rename, at most 24 characters. " +
                                        sk.clips[i];
            const ImRect lr = row("lskinloop", label.c_str(), nameTip.c_str());
            const ImRect nr(ImVec2(x0 + space::sm, lr.Min.y), ImVec2(lr.Min.x - space::xs, lr.Max.y));
            if (!renaming) {
                nameRect("obj.skinclip." + std::to_string(i), nr);
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) beginTextEdit("skinclipname", clipName);
            }
            std::string typed;
            const ImRect field(ImVec2(nr.Min.x - space::xs, lr.Min.y), lr.Max);
            const TextEdit te = textEdit("skinclipname", field, f.regular, type::body, field.Min.x + space::xs, field.Max.x - space::xs, &typed, 96);
            if (te == TextEdit::Commit && typed != clipName) {
                const std::string why = editor::renameSkinClip(doc, path, i, typed);
                scriptLine(nullptr, why.empty() ? "skinclip: renamed " + clipName + " -> " + typed : "skinclip: rename refused: " + why);
                if (!why.empty()) notify(st, "Can't rename the clip: " + why, true);
                st.importPanel.checked = -1;  // its sidecar may hold the name now
            }
            if (te != TextEdit::Inactive) {
                ImGui::PopID();
                continue;
            }
            const std::optional<bool> loops = info ? std::optional<bool>(info->loop) : std::nullopt;
            const float cy = lr.GetCenter().y;
            if (loops) {
                const ImRect sw(ImVec2(lr.Min.x, cy - 8), ImVec2(lr.Min.x + 30, cy + 8));
                nameRect("obj.skinloop." + std::to_string(i), sw);
                const bool flip = toggle("skinloop", sw, *loops);
                tooltip(kLoopTip);
                text(dl, ImVec2(sw.Max.x + space::sm, centerY(f.regular, type::body, lr.Min.y, lr.Max.y)), f.regular, type::body,
                     color::textDim, *loops ? "Loops" : "Plays once");
                if (flip)
                    if (std::string why = editor::setAnimLoop(doc, sk.clips[i], !*loops); !why.empty()) notify(st, "Can't change the clip: " + why, true);
            } else {
                text(dl, ImVec2(lr.Min.x, centerY(f.regular, type::body, lr.Min.y, lr.Max.y)), f.regular, type::body, color::textFaint,
                     "Clip file not readable");
            }
            ImGui::PopID();
        }
        number("sfps", "Bake rate", "Frames per second the clips are sampled at.", static_cast<float>(sk.fps), "fps", "sfps", 1, 30,
               [](splash::Object& ob, float v) { ob.skin->fps = static_cast<int>(std::lround(v)); });
        // What the last live export baked for this object, matched by name.
        // The height is fixed by the clip list, so nothing below moves when
        // the export lands.
        {
            const std::optional<splash::ExportResult>& lr = st.live.result();
            const splash::ExportStats::SkinInfo* si = nullptr;
            if (lr && lr->ok())
                for (const splash::ExportStats::SkinInfo& k : lr->stats.skins)
                    if (k.object == o->name && k.clips.size() == sk.clips.size()) si = &k;
            const float lineH = 18;
            const size_t lines = sk.clips.size() + 2;
            const ImRect ir = row("lsinfo", "Baked", "What the export makes of the clips at this bake rate: the bones, the triangles, "
                                                    "and the bytes each clip and the whole skin take in the splashpack.");
            y += lineH * float(lines - 1);
            nameRect("obj.skininfo", ImRect(ir.Min, ImVec2(ir.Max.x, ir.Max.y + lineH * float(lines - 1))));
            const float ty = centerY(f.regular, type::body, ir.Min.y, ir.Max.y);
            auto line = [&](size_t i, const std::string& t) {
                text(dl, ImVec2(ir.Min.x, ty + lineH * float(i)), f.regular, type::body, color::textDim, t.c_str());
            };
            if (!si) {
                line(0, "Sizes appear after the next export.");
            } else {
                line(0, "Bones " + std::to_string(si->bones) + ", " + std::to_string(si->triangles) + " triangles");
                skinLine = "skin: " + si->object + " bones " + std::to_string(si->bones) + " clips " +
                           std::to_string(si->clips.size()) + " bytes " + std::to_string(si->bytes);
                for (size_t i = 0; i < si->clips.size(); i++) {
                    const splash::ExportStats::SkinClipInfo& c = si->clips[i];
                    // The rate is the Bake rate's, above: the loop takes its place.
                    line(i + 1, c.name + "  " + std::to_string(c.frames) + " frames, " + fmtKB(int(c.bytes)) + (c.loop ? ", loops" : ", once"));
                    skinLine += "\nskin: clip " + c.name + " frames " + std::to_string(c.frames) + " bytes " + std::to_string(c.bytes) +
                                (c.loop ? " loops" : " once");
                }
                line(lines - 1, "Skin data " + fmtKB(int(si->bytes)));
                // A clip this long is most of the skin's RAM; usually the rate
                // or the clip's range is the mistake.
                std::string body;
                for (const splash::ExportStats::SkinClipInfo& c : si->clips)
                    if (c.frames > 1000)
                        body += std::string(body.empty() ? "" : " ") + "Clip '" + c.name + "' bakes " + std::to_string(c.frames) +
                                " frames (" + fmtKB(int(c.bytes)) + ").";
                if (!body.empty()) card("skinlong", "Long clip", body + " Lower the bake rate or trim the clip.", nullptr);
            }
        }
        // The Scene view preview (obj.skinprev, obj.skinframe, obj.skinplay,
        // obj.skinfrom, obj.skinfade): a clip as psxsplash plays it, maybe
        // crossfading from another, while this section is on screen. Not saved.
        {
            State::SkinPreview& sp = st.skinPreview;
            if (sp.object != o->name) sp = State::SkinPreview{}, sp.object = o->name, sp.pose.fadeFrames = 15;
            sp.drawnFrame = ImGui::GetFrameCount();
            const int n = int(sk.clips.size());
            if (sp.pose.clip >= n) sp.on = false, sp.pose.clip = 0;
            if (sp.pose.fromClip >= n) sp.pose.fromClip = -1;
            std::vector<std::string> names;
            for (const std::string& c : sk.clips) {
                const std::optional<ClipInfo> ci = clipInfo(doc.projectRoot() / std::filesystem::path(c));
                names.push_back(ci ? ci->name : std::filesystem::path(c).stem().string());
            }
            std::vector<const char*> clipItems{"Off"}, fromItems{"None"};
            for (const std::string& nm : names) clipItems.push_back(nm.c_str()), fromItems.push_back(nm.c_str());
            const ImRect pr = row("lskinprev", "Preview", "Shows a clip in the Scene view the way psxsplash plays it. Nothing is saved.");
            nameRect("obj.skinprev", pr);
            const int cur = sp.on ? sp.pose.clip + 1 : 0;
            if (const int pick = dropdownMenu("skinprev", pr, nullptr, clipItems[size_t(cur)], clipItems, cur); pick >= 0) {
                sp.on = pick > 0;
                sp.pose.clip = std::max(0, pick - 1);
                sp.pose.frames = 0;
                sp.playing = false;
            }
            const float dimTop = y;
            // Frames at 30 fps since the clip started; the button runs them on.
            const ImRect fr = row("lskinframe", "Frame", "30 fps frames since SkinnedAnim.Play started the clip. Drag to scrub, or play.");
            const float bw = fr.GetHeight();
            const ImRect nf(fr.Min, ImVec2(fr.Max.x - bw - space::xs, fr.Max.y)), pb(ImVec2(fr.Max.x - bw, fr.Min.y), fr.Max);
            nameRect("obj.skinframe", nf);
            nameRect("obj.skinplay", pb);
            float nv = float(sp.pose.frames);
            const std::string shown = std::to_string(sp.pose.frames);
            if (numberField("skinframe", nf, shown.c_str(), "frames", 0, nullptr, &nv, true).changed) {
                sp.pose.frames = uint16_t(std::clamp(std::lround(nv), 0l, 65535l));
                sp.playing = false;
            }
            if (iconButton("skinplay", pb, icon::play, sp.playing, sp.playing ? "Stop" : "Play at 30 fps") && sp.on)
                sp.playing = !sp.playing, sp.carry = 0;
            if (sp.playing && sp.on) {
                sp.carry += ImGui::GetIO().DeltaTime;
                for (; sp.carry >= 1.f / 30.f; sp.carry -= 1.f / 30.f) sp.pose.frames = uint16_t(sp.pose.frames == 65535 ? 0 : sp.pose.frames + 1);
            }
            const ImRect cr = row("lskinfrom", "Crossfade from", "The clip that was playing when this one started, from its first frame: "
                                                                "SkinnedAnim.Play's fade blends out of it over the frames below.");
            nameRect("obj.skinfrom", cr);
            const int fcur = sp.pose.fromClip + 1;
            if (const int pick = dropdownMenu("skinfrom", cr, nullptr, fromItems[size_t(fcur)], fromItems, fcur); pick >= 0)
                sp.pose.fromClip = pick - 1;
            const ImRect dr = row("lskinfade", "Fade", "The crossfade's length in 30 fps frames, as SkinnedAnim.Play takes it.");
            nameRect("obj.skinfade", dr);
            float fv = float(sp.pose.fadeFrames);
            const std::string fshown = std::to_string(sp.pose.fadeFrames);
            if (numberField("skinfade", dr, fshown.c_str(), "frames", 0, nullptr, &fv, true).changed)
                sp.pose.fadeFrames = uint16_t(std::clamp(std::lround(fv), 0l, 65535l));
            if (!sp.on) dimFrom(dimTop);
            report("skinprev", !sp.on ? "skinpreview: " + o->name + " off"
                                      : "skinpreview: " + o->name + " clip " + names[size_t(sp.pose.clip)] + " frame " +
                                            std::to_string(sp.pose.frames) + " from " +
                                            (sp.pose.fromClip < 0 ? std::string("none") : names[size_t(sp.pose.fromClip)]) + " fade " +
                                            std::to_string(sp.pose.fadeFrames));
        }
        sectionEnd(top);
    }

    if (o->agent) {
        // A copy: every edit below goes through doc.edit.
        const splash::AgentComponent ag = *o->agent;
        const std::string name = o->name;
        top = y;
        compSection("s_agent", editor::ComponentKind::Agent);
        // Wrapped text across the section from its left edge, named for scripted tests.
        auto caption = [&](const std::string& id, const std::string& t, ImU32 col) {
            const float tx = x0 + space::sm, w = x1 - space::sm - tx;
            const ImVec2 at(tx, y + space::xs);
            const ImVec2 ts = f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t.c_str());
            dl->AddText(f.regular, type::caption, at, col, t.c_str(), nullptr, w);
            nameRect(id, ImRect(at, at + ts));
            y += ts.y + space::xs + space::sm;
        };
        toggleRow("agenabled", "Start enabled", "On, the agent runs from the moment the scene loads. Off, it waits for Agent.SetEnabled(self, true).",
                  ag.startEnabled, [](splash::Object& ob) { ob.agent->startEnabled = !ob.agent->startEnabled; });
        number("agspeed", "Move speed", "How fast it walks, in metres per second (stored per frame at 30 fps).", ag.moveSpeed, "m/s",
               "agspeed", 0, 100, [](splash::Object& ob, float v) { ob.agent->moveSpeed = v; });
        number("agstop", "Stop distance", "How close to a waypoint or target counts as arrived.", ag.stopDistance, "m", "agstop", 0, 100,
               [](splash::Object& ob, float v) { ob.agent->stopDistance = v; });
        toggleRow("agvision", "Vision", "Sees the player (or its target) inside the cone drawn in the viewport.", ag.vision,
                  [](splash::Object& ob) { ob.agent->vision = !ob.agent->vision; });
        const float visTop = y;
        number("agrange", "Vision range",
               "How far it sees. The console measures the larger of the X and Z distances, so the range is a square around "
               "the agent, not a circle: the cone in the viewport is cut by that square. 0 sees nothing.",
               ag.visionRange, "m", "agrange", 0, 1000, [](splash::Object& ob, float v) { ob.agent->visionRange = v; });
        number("agfov", "Field of view", "The whole cone, in degrees, centred on the way the object faces (its local +Z). 360 sees all around.",
               ag.fov, "deg", "agfov", 1, 360, [](splash::Object& ob, float v) { ob.agent->fov = v; });
        number("agdepth", "Region hops",
               "How many nav regions away the target may be and still be seen: 0 is the agent's own region only, at most 8.",
               float(ag.visionRegionDepth), "hops", "agdepth", 0, 8,
               [](splash::Object& ob, float v) { ob.agent->visionRegionDepth = int(std::lround(v)); }, 0);
        if (!ag.vision) dimFrom(visTop);
        number("aghear", "Hearing range",
               "How far it hears, as a square like the vision range (drawn in blue). 0 hears nothing.", ag.hearingRange, "m",
               "aghear", 0, 1000, [](splash::Object& ob, float v) { ob.agent->hearingRange = v; });
        number("agalert", "Alert timeout",
               "Frames after it last sensed the target before onTargetLost runs. The console runs 60 frames a second (50 on PAL).",
               float(ag.alertTimeout), "frames", "agalert", 0, 65535,
               [](splash::Object& ob, float v) { ob.agent->alertTimeout = int(std::lround(v)); }, 0);

        // Waypoints: patrolled in order, then back to the first.
        {
            const ImRect hr = row("lagwps", "Waypoints",
                                  "Patrol points, in world metres. It walks them in order and loops; the PS1 keeps 8. "
                                  "Drag the numbered markers in the viewport to move them.");
            const std::string count = std::to_string(ag.waypoints.size()) + " of 8";
            text(dl, ImVec2(hr.Min.x, centerY(f.regular, type::body, hr.Min.y, hr.Max.y)), f.regular, type::body,
                 ag.waypoints.size() > 8 ? color::warn : color::textDim, count.c_str());
            // The object's own world position and the viewport's centre.
            splash::Vec3 here = o->transform.position;
            {
                const splash::Object* self = doc.object(path);
                for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
                    if (fo.object == self) here = fo.localToWorld.position();
            }
            const viewport::Vec3 pv = view.pivot();
            // On the object's own height: the camera's pivot is often up in the air.
            const splash::Vec3 centre{pv.x, here.y, -pv.z};
            // A waypoint dragged by its number moves along the patrol.
            RowDrag wpDrag("agwpdrag", int(ag.waypoints.size()));
            for (size_t i = 0; i < ag.waypoints.size(); i++) {
                ImGui::PushID(int(i));
                const std::string lid = "lagwp" + std::to_string(i), label = std::to_string(i + 1);
                // A narrow label (the number), so the three fields keep their width.
                const ImRect wrow(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + rowH));
                y += rowH;
                wpDrag.row(int(i), wrow, ImRect(wrow.Min, ImVec2(wrow.Min.x + 22, wrow.Max.y)), "Waypoint " + label);
                const ImRect wr = property(lid.c_str(), wrow, 22, label.c_str(),
                                           i < 8 ? "A waypoint's world position, in metres." : "Past the 8th: the export leaves it out.");
                const float bs = 24, gap = 2;
                const ImRect fr(wr.Min, ImVec2(wr.Max.x - 3 * (bs + gap), wr.Max.y));
                const std::string wn = "obj.agwp" + std::to_string(i);
                nameVec3(wn, fr);
                const splash::Vec3 p = ag.waypoints[i];
                float v[3] = {p.x, p.y, p.z};
                commit(vec3Field("agwp", fr, fmtFixed(p.x).c_str(), fmtFixed(p.y).c_str(), fmtFixed(p.z).c_str(), nullptr, v),
                       "agwp" + std::to_string(i), [&, i](splash::Object& ob) {
                           if (i < ob.agent->waypoints.size()) ob.agent->waypoints[i] = {v[0], v[1], v[2]};
                       });
                const float cy = wr.GetCenter().y;
                auto small = [&](int k) {
                    const float bx0 = fr.Max.x + gap + float(k) * (bs + gap);
                    return ImRect(ImVec2(bx0, cy - bs * 0.5f), ImVec2(bx0 + bs, cy + bs * 0.5f));
                };
                const ImRect ur = small(0), dr = small(1), xr = small(2);
                nameRect(wn + ".up", ur);
                nameRect(wn + ".down", dr);
                nameRect(wn + ".del", xr);
                if (iconButton("up", ur, icon::arrowUp, false, "Move it earlier in the patrol", color::textDim, i > 0))
                    doc.edit(path, [i](splash::Object& ob) { std::swap(ob.agent->waypoints[i], ob.agent->waypoints[i - 1]); });
                if (iconButton("down", dr, icon::arrowDown, false, "Move it later in the patrol", color::textDim, i + 1 < ag.waypoints.size()))
                    doc.edit(path, [i](splash::Object& ob) { std::swap(ob.agent->waypoints[i], ob.agent->waypoints[i + 1]); });
                if (iconButton("del", xr, icon::trash, false, "Delete the waypoint", color::textDim, true))
                    doc.edit(path, [i](splash::Object& ob) { ob.agent->waypoints.erase(ob.agent->waypoints.begin() + long(i)); });
                ImGui::PopID();
            }
            if (auto mv = wpDrag.end(dl))
                doc.edit(path, [mv](splash::Object& ob) { ui::moveItem(ob.agent->waypoints, mv->first, mv->second); });
            float bw = 0;
            const ImVec2 bat(x0 + space::sm, y + space::xs);
            if (button("agaddobj", bat, icon::plus, "At object", ButtonKind::Secondary, &bw,
                       "Adds a waypoint where the object stands."))
                doc.edit(path, [here](splash::Object& ob) { ob.agent->waypoints.push_back(here); });
            if (button("agaddview", bat + ImVec2(bw + space::sm, 0), icon::plus, "At view centre", ButtonKind::Secondary, nullptr,
                       "Adds a waypoint under the point the viewport camera orbits (the centre of the view), at the object's height."))
                doc.edit(path, [centre](splash::Object& ob) { ob.agent->waypoints.push_back(centre); });
            y += size::field + 6 + space::xs + space::sm;
        }

        // The clip each state plays, from the object's skin.
        std::string clipLine, clipOnce;
        if (!o->skin) {
            caption("obj.agclips", "State clips: add a Skinned animation component to this object to play a clip per state.",
                    color::textFaint);
        } else {
            const splash::SkinComponent& sk = *o->skin;
            // Clip names from the last export when it baked this skin, else the file names.
            std::vector<std::string> names;
            const std::optional<splash::ExportResult>& lr = st.live.result();
            if (lr && lr->ok())
                for (const splash::ExportStats::SkinInfo& k : lr->stats.skins)
                    if (k.object == name && k.clips.size() == sk.clips.size())
                        for (const auto& c : k.clips) names.push_back(c.name);
            if (names.size() != sk.clips.size()) {
                names.clear();
                for (const std::string& c : sk.clips) {
                    const std::optional<ClipInfo> ci = clipInfo(doc.projectRoot() / std::filesystem::path(c));
                    names.push_back(ci ? ci->name : std::filesystem::path(c).stem().string());
                }
            }
            // Whether each clip loops, from its file: a state's clip takes
            // its loop from there on the console.
            std::vector<std::optional<bool>> loops;
            for (const std::string& c : sk.clips) loops.push_back(clipLoops(doc.projectRoot() / std::filesystem::path(c)));
            auto withLoop = [&](size_t c) {
                return names[c] + (!loops[c] ? std::string() : *loops[c] ? " (loops)" : " (plays once)");
            };
            std::vector<std::string> labels;
            for (size_t c = 0; c < names.size(); c++) labels.push_back(withLoop(c));
            std::vector<const char*> items{"None"};
            for (const std::string& n : labels) items.push_back(n.c_str());
            for (int s = 0; s < splash::kAgentStates; s++) {
                const int c = ag.stateClips[size_t(s)];
                const std::string lid = std::string("lagclip") + std::to_string(s), id = "agclip" + std::to_string(s);
                const ImRect cr = row(lid.c_str(), splash::kAgentStateNames[s], "The skin clip the agent plays when it enters this state.");
                nameRect("obj." + id, cr);
                const std::string shown = c < 0 ? std::string("None") : c < int(names.size()) ? labels[size_t(c)] : "Clip " + std::to_string(c + 1) + " (missing)";
                const int pick = dropdownMenu(id.c_str(), cr, nullptr, shown.c_str(), items, c + 1);
                if (pick >= 0) doc.edit(path, [s, pick](splash::Object& ob) { ob.agent->stateClips[size_t(s)] = pick - 1; });
            }
            // A state it stays in for a while (Idle, Patrol, Seek, Flee,
            // Wander) on a clip that plays once freezes on its last frame.
            // One card per clip, naming the states; its fix makes it loop.
            for (size_t c = 0; c < names.size(); c++) {
                if (!loops[c] || *loops[c]) continue;
                std::vector<std::string> states;
                for (int s = 0; s < splash::kAgentStates; s++)
                    if (splash::agentStateHolds(s) && ag.stateClips[size_t(s)] == int(c)) states.push_back(splash::kAgentStateNames[s]);
                if (states.empty()) continue;
                std::string who = states[0];
                for (size_t k = 1; k < states.size(); k++) who += (k + 1 == states.size() ? " and " : ", ") + states[k];
                const std::string body = who + (states.size() > 1 ? " use '" : " uses '") + names[c] +
                                         "', which plays once: it will hold its last frame. Make the clip loop (Skinned animation) "
                                         "or pick another.";
                const std::string id = "agonce" + std::to_string(c);
                if (card(id.c_str(), "Clip plays once", body, "Make it loop"))
                    if (std::string why = editor::setAnimLoop(doc, sk.clips[c], true); !why.empty()) notify(st, "Can't change the clip: " + why, true);
                clipOnce += (clipOnce.empty() ? "" : ",") + names[c];
            }
        }
        for (int s = 0; s < splash::kAgentStates; s++) clipLine += (s ? "," : "") + std::to_string(ag.stateClips[size_t(s)]);
        // The clips held states play once, as the cards above warn.
        report("agentonce", o->skin ? "agent: " + name + " plays once: " + (clipOnce.empty() ? std::string("none") : clipOnce) : std::string());

        // What the export will warn about, and the nav bake agents need.
        std::vector<std::string> warns = splash::agentWarnings(*o);
        {
            const std::optional<splash::ExportResult>& lr = st.live.result();
            if (lr && lr->ok() && lr->stats.navRegions == 0) warns.push_back(splash::agentNoNavWarning(name));
        }
        std::string warnText;
        for (const std::string& wl : warns) {
            // "<name>: agent has 9 waypoints ..." reads as "Has 9 waypoints ..." here.
            std::string t = wl.rfind(name + ": agent ", 0) == 0 ? wl.substr(name.size() + 8) : wl;
            if (!t.empty()) t[0] = char(std::toupper(static_cast<unsigned char>(t[0])));
            warnText += (warnText.empty() ? "" : "\n") + t + (t.back() == '.' ? "" : ".");
        }
        if (!warnText.empty()) caption("obj.agwarn", warnText, color::warn);

        const size_t bytes = splash::agentBytes(ag);
        {
            const ImRect cr = row("lagcost", "Export", "What the agent adds to the splashpack: a 28-byte record and 12 bytes per waypoint.");
            nameRect("obj.agcost", cr);
            const std::string t = "28 + 12 x " + std::to_string(std::min<size_t>(ag.waypoints.size(), 8)) + " = " + std::to_string(bytes) + " bytes";
            text(dl, ImVec2(cr.Min.x, centerY(f.regular, type::body, cr.Min.y, cr.Max.y)), f.regular, type::body, color::textDim, t.c_str());
        }
        caption("obj.aglua",
                "Lua drives it with Agent.* on self or Actor.Find(\"" + name +
                    "\"): Agent.GetState, SetState, MoveTo, Stop, CanSee. Events: onStateEnter, onPatrolPoint, onTargetSeen, onTargetLost.",
                color::textFaint);
        report("agent", "agent: " + name + " enabled " + (ag.startEnabled ? "on" : "off") + " speed " + fmtShort(ag.moveSpeed) +
                            " stop " + fmtShort(ag.stopDistance) + " vision " + (ag.vision ? "on" : "off") + " range " +
                            fmtShort(ag.visionRange) + " fov " + fmtShort(ag.fov) + " depth " + std::to_string(ag.visionRegionDepth) +
                            " hearing " + fmtShort(ag.hearingRange) + " alert " + std::to_string(ag.alertTimeout) + " waypoints " +
                            std::to_string(ag.waypoints.size()) + " clips " + clipLine + " bytes " + std::to_string(bytes) +
                            " warnings " + std::to_string(warns.size()));
        sectionEnd(top);
    }

    if (o->path) {
        // A copy: every edit below goes through doc.edit.
        const splash::PathComponent pc = *o->path;
        const std::string name = o->name;
        top = y;
        compSection("s_path", editor::ComponentKind::Path);
        auto caption = [&](const std::string& id, const std::string& t, ImU32 col) {
            const float tx = x0 + space::sm, w = x1 - space::sm - tx;
            const ImVec2 at(tx, y + space::xs);
            const ImVec2 ts = f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t.c_str());
            dl->AddText(f.regular, type::caption, at, col, t.c_str(), nullptr, w);
            nameRect(id, ImRect(at, at + ts));
            y += ts.y + space::xs + space::sm;
        };
        // This object as the scene places it: the curve, and world <-> object space for new points.
        const splash::Object* self = doc.object(path);
        splash::FlatObject me{};
        bool found = false;
        int followers = 0;
        for (const splash::FlatObject& fo : splash::flatten(doc.scene())) {
            if (fo.object == self) me = fo, found = true;
            if (fo.object->followPath && fo.object->followPath->path == name) followers++;
        }
        const splash::PathCurve curve = found ? splash::worldCurve(me) : splash::PathCurve{};
        auto toLocal = [&](splash::Vec3 w) {
            if (!found) return w;
            const splash::Quat q = me.worldRotation;
            const splash::Vec3 rl = splash::rotate({-q.x, -q.y, -q.z, q.w}, w - me.worldPosition);
            auto dv = [](float a, float b) { return b != 0.f ? a / b : 0.f; };
            return splash::Vec3{dv(rl.x, me.lossyScale.x), dv(rl.y, me.lossyScale.y), dv(rl.z, me.lossyScale.z)};
        };
        toggleRow("pathclosed", "Closed", "Joins the last point back to the first, so a loop has no jump.", pc.closed,
                  [](splash::Object& ob) { ob.path->closed = !ob.path->closed; });
        number("pathspeed", "Speed", "How fast followers ride it, in metres per second; a follower can set its own.", pc.speed, "m/s",
               "pathspeed", 0, 100, [](splash::Object& ob, float v) { ob.path->speed = v; });
        {
            const char* modes[3] = {"Once", "Loop", "Ping-pong"};
            const int cur = int(pc.mode);
            const ImRect mr = row("lpathmode", "Mode",
                                  "Once stops at the end. Loop starts over (an open path jumps back to its first point). Ping-pong turns round at each end.");
            nameRect("obj.pathmode", mr);
            const int pick = dropdownMenu("pathmode", mr, nullptr, modes[cur], {modes[0], modes[1], modes[2]}, cur);
            if (pick >= 0 && pick != cur)
                doc.edit(path, [pick](splash::Object& ob) { ob.path->mode = splash::PathMode(pick); });
        }
        toggleRow("pathauto", "Autostart", "Followers start riding when the scene loads. Off, they wait for Path.Start.", pc.autostart,
                  [](splash::Object& ob) { ob.path->autostart = !ob.path->autostart; });
        {
            const ImRect hr = row("lpathpts", "Points",
                                  "The curve passes through these, in order, in the object's own space (they move with it). "
                                  "Drag the numbered dots in the viewport to move them.");
            const std::string count = std::to_string(pc.points.size());
            text(dl, ImVec2(hr.Min.x, centerY(f.regular, type::body, hr.Min.y, hr.Max.y)), f.regular, type::body,
                 pc.points.size() < 2 ? color::warn : color::textDim, count.c_str());
            // A point dragged by its number moves along the path.
            RowDrag ptDrag("pathptdrag", int(pc.points.size()));
            for (size_t i = 0; i < pc.points.size(); i++) {
                ImGui::PushID(int(i) + 4000);
                const std::string lid = "lpathpt" + std::to_string(i), label = std::to_string(i + 1);
                const ImRect wrow(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + rowH));
                y += rowH;
                ptDrag.row(int(i), wrow, ImRect(wrow.Min, ImVec2(wrow.Min.x + 22, wrow.Max.y)), "Point " + label);
                const ImRect wr = property(lid.c_str(), wrow, 22, label.c_str(), "A point, in the object's space, in metres.");
                const float bs = 24, gap = 2;
                const ImRect fr(wr.Min, ImVec2(wr.Max.x - 4 * (bs + gap), wr.Max.y));
                const std::string wn = "obj.pathpt" + std::to_string(i);
                nameVec3(wn, fr);
                const splash::Vec3 p = pc.points[i];
                float v[3] = {p.x, p.y, p.z};
                commit(vec3Field("pathpt", fr, fmtFixed(p.x).c_str(), fmtFixed(p.y).c_str(), fmtFixed(p.z).c_str(), nullptr, v),
                       "pathpt" + std::to_string(i), [&, i](splash::Object& ob) {
                           if (i < ob.path->points.size()) ob.path->points[i] = {v[0], v[1], v[2]};
                       });
                const float cy = wr.GetCenter().y;
                auto small = [&](int k) {
                    const float bx0 = fr.Max.x + gap + float(k) * (bs + gap);
                    return ImRect(ImVec2(bx0, cy - bs * 0.5f), ImVec2(bx0 + bs, cy + bs * 0.5f));
                };
                const ImRect ir = small(0), ur = small(1), dr = small(2), xr = small(3);
                nameRect(wn + ".ins", ir);
                nameRect(wn + ".up", ur);
                nameRect(wn + ".down", dr);
                nameRect(wn + ".del", xr);
                if (iconButton("ins", ir, icon::plus, false, "Insert a point after this one, half way to the next", color::textDim, true))
                    doc.edit(path, [i](splash::Object& ob) {
                        std::vector<splash::Vec3>& pts = ob.path->points;
                        if (i >= pts.size()) return;
                        splash::Vec3 np;
                        if (i + 1 < pts.size()) np = (pts[i] + pts[i + 1]) * 0.5f;
                        else if (ob.path->closed && pts.size() > 1) np = (pts[i] + pts[0]) * 0.5f;
                        else if (i > 0) np = pts[i] * 2.f - pts[i - 1];  // carry on the way the end points
                        else np = pts[i] + splash::Vec3{1, 0, 0};
                        pts.insert(pts.begin() + long(i) + 1, np);
                    });
                if (iconButton("up", ur, icon::arrowUp, false, "Move it earlier along the path", color::textDim, i > 0))
                    doc.edit(path, [i](splash::Object& ob) { std::swap(ob.path->points[i], ob.path->points[i - 1]); });
                if (iconButton("down", dr, icon::arrowDown, false, "Move it later along the path", color::textDim, i + 1 < pc.points.size()))
                    doc.edit(path, [i](splash::Object& ob) { std::swap(ob.path->points[i], ob.path->points[i + 1]); });
                if (iconButton("del", xr, icon::trash, false, "Delete the point", color::textDim, true))
                    doc.edit(path, [i](splash::Object& ob) { ob.path->points.erase(ob.path->points.begin() + long(i)); });
                ImGui::PopID();
            }
            if (auto mv = ptDrag.end(dl))
                doc.edit(path, [mv](splash::Object& ob) { ui::moveItem(ob.path->points, mv->first, mv->second); });
            const viewport::Vec3 pv = view.pivot();
            const float hereY = found ? me.worldPosition.y : o->transform.position.y;
            const splash::Vec3 centre = toLocal({pv.x, hereY, -pv.z});
            const ImVec2 bat(x0 + space::sm, y + space::xs);
            if (button("pathaddview", bat, icon::plus, "At view centre", ButtonKind::Secondary, nullptr,
                       "Adds a point at the end, under the point the viewport camera orbits, at the object's height."))
                doc.edit(path, [centre](splash::Object& ob) { ob.path->points.push_back(centre); });
            y += size::field + 6 + space::xs + space::sm;
        }
        const float lap = pc.speed > 0 ? curve.length / pc.speed : 0;
        {
            const ImRect cr = row("lpathlen", "Length", "Along the curve; a lap at the path's speed takes this long.");
            nameRect("obj.pathlen", cr);
            const std::string t = fmtShort(curve.length) + " m, " + (pc.speed > 0 ? fmtShort(lap) + " s a lap" : std::string("not moving")) +
                                  ", " + std::to_string(followers) + (followers == 1 ? " follower" : " followers");
            text(dl, ImVec2(cr.Min.x, centerY(f.regular, type::body, cr.Min.y, cr.Max.y)), f.regular, type::body, color::textDim, t.c_str());
        }
        if (pc.points.size() < 2) caption("obj.pathfew", "A path needs 2 points or more: nothing rides it yet.", color::warn);
        if (pc.speed > 0 && lap * 30 * (pc.mode == splash::PathMode::PingPong ? 2 : 1) > float(splash::kPathMaxFrames))
            caption("obj.pathlong", "A lap is longer than an animation plays (8191 frames, 4.5 minutes): followers moved by animation ride faster.",
                    color::warn);
        caption("obj.pathlua",
                "Lua: Path.Start(\"" + name + "\"), Path.Stop, Path.IsRunning, Path.GetProgress (percent), Path.RideCamera(\"" + name +
                    "\") and Path.StopCamera. Objects follow it with a Follow path component.",
                color::textFaint);
        static const char* const kModeNames[3] = {"once", "loop", "pingpong"};
        report("path", "path: " + name + " points " + std::to_string(pc.points.size()) + " closed " + (pc.closed ? "on" : "off") +
                           " speed " + fmtShort(pc.speed) + " mode " + kModeNames[int(pc.mode)] + " autostart " +
                           (pc.autostart ? "on" : "off") + " length " + fmtShort(curve.length) + " followers " + std::to_string(followers));
        sectionEnd(top);
    } else {
        report("path", std::string());
    }

    if (o->followPath) {
        const splash::FollowPathComponent fp = *o->followPath;
        const std::string name = o->name;
        top = y;
        compSection("s_followpath", editor::ComponentKind::FollowPath);
        auto caption = [&](const std::string& id, const std::string& t, ImU32 col) {
            const float tx = x0 + space::sm, w = x1 - space::sm - tx;
            const ImVec2 at(tx, y + space::xs);
            const ImVec2 ts = f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t.c_str());
            dl->AddText(f.regular, type::caption, at, col, t.c_str(), nullptr, w);
            nameRect(id, ImRect(at, at + ts));
            y += ts.y + space::xs + space::sm;
        };
        std::vector<std::string> paths;
        for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
            if (fo.object->path && fo.object != o) paths.push_back(fo.object->name);
        {
            std::vector<std::string> labels{"None"};
            int at = fp.path.empty() ? 0 : -1;
            for (const std::string& n : paths) {
                if (n == fp.path) at = int(labels.size());
                labels.push_back(n);
            }
            std::vector<const char*> items;
            for (const std::string& l : labels) items.push_back(l.c_str());
            const std::string shown = fp.path.empty() ? std::string("None") : at < 0 ? fp.path + "  (no such path)" : fp.path;
            const ImRect rr = row("lfollowpath", "Path", "The object with the Path component to ride.");
            nameRect("obj.followpath", rr);
            const int pick = dropdownMenu("followpath", rr, icon::move, shown.c_str(), items, at);
            if (pick >= 0 && pick != at) {
                const std::string pn = pick == 0 ? std::string() : paths[size_t(pick) - 1];
                doc.edit(path, [pn](splash::Object& ob) { ob.followPath->path = pn; });
            }
        }
        number("followspeed", "Speed", "Metres per second; 0 rides at the path's own speed.", fp.speed, "m/s", "followspeed", 0, 100,
               [](splash::Object& ob, float v) { ob.followPath->speed = v; });
        number("followoffset", "Start offset", "Where on the path it starts, 0 (the first point) to 1 (the end): spread several followers out.",
               fp.startOffset, "", "followoffset", 0, 1, [](splash::Object& ob, float v) { ob.followPath->startOffset = v; });
        toggleRow("followface", "Face along", "Turns the object to face the way it rides (about Y only).", fp.faceAlong,
                  [](splash::Object& ob) { ob.followPath->faceAlong = !ob.followPath->faceAlong; });
        const bool byAgent = bool(o->agent);
        caption("obj.followhow",
                byAgent ? "It has an Agent: on the PS1 it walks the nav regions to points along the path, at the agent's speed unless this one is set."
                        : "On the PS1 it rides a looping animation the export bakes (64 keys a lap): Path.SetProgress cannot jump it.",
                color::textFaint);
        if (!fp.path.empty() && std::find(paths.begin(), paths.end(), fp.path) == paths.end())
            caption("obj.followmissing", "No path named '" + fp.path + "' in this scene: it stays where it is.", color::warn);
        if (!byAgent && !o->mesh) caption("obj.followmesh", "It has no mesh: the console has nothing to move.", color::warn);
        report("follow", "follow: " + name + " path " + (fp.path.empty() ? std::string("-") : fp.path) + " speed " + fmtShort(fp.speed) +
                             " offset " + fmtShort(fp.startOffset) + " face " + (fp.faceAlong ? "on" : "off") + " by " +
                             (byAgent ? "agent" : "animation"));
        sectionEnd(top);
    } else {
        report("follow", std::string());
    }
    if (o->fixedCamera) {
        const splash::FixedCameraComponent fc = *o->fixedCamera;
        const std::string name = o->name;
        top = y;
        compSection("s_fixedcam", editor::ComponentKind::FixedCamera);
        const float fov = splash::fovForH(fc.h);
        number("fcfov", "Field of view", "How tall the view is, in degrees (stored as the projection distance H; 90 is H 120).", fov,
               "deg", "fcfov", 10, 170, [](splash::Object& ob, float v) { ob.fixedCamera->h = splash::hForFov(v); }, 1);
        number("fclayers", "Layers",
               "Depth slices per 16x16 tile of the bake, 0 to 8 (0: the image only). A tile's pixels within half a metre of "
               "each other are one slice, drawn at its nearest depth, so a character farther away passes behind it. Over this "
               "many, the closest slices merge. More take more VRAM and sprites.",
               float(fc.layers), "", "fclayers", 0, float(splash::kFixedCameraMaxLayers),
               [](splash::Object& ob, float v) { ob.fixedCamera->layers = int(std::lround(v)); }, 0);
        const int dCur = fc.bitDepth == splash::BitDepth::Bpp8 ? 1 : 0;
        const int dPick = dropdownMenu("fcdepth", row("lfcdepth", "Bit depth", "16 bpp keeps every colour; 8 bpp takes half the VRAM, 256 colours per tile."),
                                       icon::image, dCur ? "8 bpp" : "16 bpp", {"16 bpp", "8 bpp"}, dCur);
        if (dPick >= 0 && dPick != dCur)
            doc.edit(path, [dPick](splash::Object& ob) { ob.fixedCamera->bitDepth = dPick ? splash::BitDepth::Bpp8 : splash::BitDepth::Bpp16; });
        const std::string startTip = "On, the game starts on this background. Lua: Background.Show(\"" + name + "\") and Background.Hide().";
        toggleRow("fcstart", "Show at start", startTip.c_str(), fc.showAtStart, [](splash::Object& ob) { ob.fixedCamera->showAtStart = !ob.fixedCamera->showAtStart; });
        float bw = 0;
        const ImVec2 bat(x0 + space::sm, y + space::xs);
        if (button("fcbake", bat, icon::image, "Bake", ButtonKind::Primary, &bw,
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
                            line += ", " + std::to_string(bi.layerTiles) + " layer tiles, " + std::to_string((bi.vramBytes + 1023) / 1024) +
                                    " KB VRAM (" + std::to_string((bi.vramBytes * 100 + 524288) / 1048576) + "% of it)" +
                                    (bi.droppedTiles ? ", " + std::to_string(bi.droppedTiles) + " over the limit" : std::string());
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
                        kept += (kept.empty() ? "" : ", ") + obj + " (named in " + std::filesystem::path(script).filename().string() + ")";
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
        report("fixedcam", "fixedcam: " + name + " h " + std::to_string(fc.h) + " fov " + fmtShort(fov, 1) + " layers " +
                               std::to_string(fc.layers) + " bpp " + std::to_string(int(fc.bitDepth)) + " start " +
                               (fc.showAtStart ? "on" : "off") + " bake " + (fc.bake.empty() ? std::string("none") : fc.bake) + " status " + line);
        sectionEnd(top);
    }

    if (o->particles) {
        const splash::ParticleEmitterComponent pe = *o->particles;
        const std::string name = o->name;
        top = y;
        compSection("s_particles", editor::ComponentKind::Particles);
        auto caption = [&](const std::string& id, const std::string& t, ImU32 col) {
            const float tx = x0 + space::sm, w = x1 - space::sm - tx;
            const ImVec2 at(tx, y + space::xs);
            const ImVec2 ts = f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t.c_str());
            dl->AddText(f.regular, type::caption, at, col, t.c_str(), nullptr, w);
            nameRect(id, ImRect(at, at + ts));
            y += ts.y + space::xs + space::sm;
        };
        const std::vector<splash::SpriteSheet>& sheets = doc.scene().spriteSheets;
        const auto sit = std::find_if(sheets.begin(), sheets.end(), [&](const splash::SpriteSheet& s) { return s.name == pe.sheet; });
        {
            std::vector<const char*> items;
            int at = -1;
            for (size_t i = 0; i < sheets.size(); i++) {
                if (sheets[i].name == pe.sheet) at = int(i);
                items.push_back(sheets[i].name.c_str());
            }
            const std::string shown = pe.sheet.empty() ? std::string("None") : at < 0 ? pe.sheet + "  (no such sheet)" : pe.sheet;
            const ImRect rr = row("lptsheet", "Sprite sheet", "The scene sprite sheet the particles are cut from (Scene > Sprite sheets).");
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
            const std::string shown = pe.anim.empty() ? std::string("Still cell") : at < 0 ? pe.anim + "  (no such animation)" : pe.anim;
            const ImRect rr = row("lptanim", "Animation",
                                  "Played over each particle's life from its birth; a still cell shows the Cell below.");
            nameRect("obj.ptanim", rr);
            const int pick = dropdownMenu("ptanim", rr, icon::play, shown.c_str(), items, at);
            if (pick >= 0 && pick != at) {
                const std::string an = pick == 0 ? std::string() : labels[size_t(pick)];
                doc.edit(path, [an](splash::Object& ob) { ob.particles->anim = an; });
            }
        }
        if (pe.anim.empty())
            number("ptcell", "Cell", "The sheet cell each particle shows, row by row from 0.", float(pe.cell), "", "ptcell", 0, 255,
                   [](splash::Object& ob, float v) { ob.particles->cell = int(std::lround(v)); }, 0);
        number("ptrate", "Rate", "Particles spawned a second while it plays (0: only the burst).", pe.rate, "/s", "ptrate", 0, 600,
               [](splash::Object& ob, float v) { ob.particles->rate = v; });
        number("ptburst", "Burst", "Particles spawned at once when it starts (Particles.Play).", float(pe.burst), "", "ptburst", 0,
               float(splash::particles::kMaxPerEmitter), [](splash::Object& ob, float v) { ob.particles->burst = int(std::lround(v)); }, 0);
        number("ptlife", "Lifetime", "Seconds each particle lives.", pe.lifetime, "s", "ptlife", 1.0f / 60, 60,
               [](splash::Object& ob, float v) { ob.particles->lifetime = v; });
        auto vecRow = [&](const char* id, const char* label, const char* tip, splash::Vec3 vv, void (*set)(splash::Object&, splash::Vec3)) {
            const std::string lid = std::string("l") + id;
            const ImRect fr = row(lid.c_str(), label, tip);
            nameVec3(std::string("obj.") + id, fr);
            float v[3] = {vv.x, vv.y, vv.z};
            commit(vec3Field(id, fr, fmtShort(vv.x).c_str(), fmtShort(vv.y).c_str(), fmtShort(vv.z).c_str(), "m/s", v), id,
                   [&](splash::Object& ob) { set(ob, {v[0], v[1], v[2]}); });
        };
        vecRow("ptvel", "Velocity", "Start velocity in metres per second, in the object's space: rotate the object to aim it.",
               pe.velocity, [](splash::Object& ob, splash::Vec3 v) { ob.particles->velocity = v; });
        vecRow("ptspread", "Spread", "A random amount up to this, either way, added to each start velocity, per world axis.",
               pe.spread, [](splash::Object& ob, splash::Vec3 v) {
                   ob.particles->spread = {std::fabs(v.x), std::fabs(v.y), std::fabs(v.z)};
               });
        number("ptgrav", "Gravity", "Metres per second per second pulling the particles down (negative floats them up).", pe.gravity,
               "m/s2", "ptgrav", -100, 100, [](splash::Object& ob, float v) { ob.particles->gravity = v; });
        auto colourRow = [&](const char* id, const char* label, const char* tip, const std::array<float, 3>& c, bool start) {
            const std::string lid = std::string("l") + id, wid = std::string("obj.") + id, pop = std::string("##") + id + "pick";
            const ImRect colRow = row(lid.c_str(), label, tip);
            nameRect(wid, colRow);
            const ColorFieldHit hit = colorField(id, colRow, c, wid.c_str());
            if (hit.clicked) ImGui::OpenPopup(pop.c_str());
            if (hit.pasted) {
                const std::array<float, 3> pc = *hit.pasted;
                doc.edit(path, [pc, start](splash::Object& ob) { (start ? ob.particles->startColor : ob.particles->endColor) = pc; });
            }
            ImGui::SetNextWindowPos(ImVec2(colRow.Max.x, colRow.Max.y + space::xs), ImGuiCond_Always, ImVec2(1, 0));
            pushPopupStyle();
            if (ImGui::BeginPopup(pop.c_str())) {
                float cc[3] = {c[0], c[1], c[2]};
                ImGui::SetNextItemWidth(220);
                if (ImGui::ColorPicker3((pop + "wheel").c_str(), cc,
                                        ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_NoAlpha))
                    doc.edit(path, [cc, start](splash::Object& ob) {
                        (start ? ob.particles->startColor : ob.particles->endColor) = {cc[0], cc[1], cc[2]};
                    }, id);
                if (ImGui::IsItemDeactivated()) doc.endMerge();
                ImGui::EndPopup();
            }
            ImGui::PopStyleVar(4);
            ImGui::PopStyleColor(2);
        };
        colourRow("ptstart", "Start colour", "The tint at birth. 50% grey (#7F7F7F) draws the sheet's own colours; brighter doubles them.",
                  pe.startColor, true);
        colourRow("ptend", "End colour", "The tint at the end of its life; it changes evenly from the start colour.", pe.endColor, false);
        number("ptsize", "Size", "The billboard's width in metres; its height follows the cell's shape.", pe.size, "m", "ptsize", 0.01f,
               20, [](splash::Object& ob, float v) { ob.particles->size = v; });
        number("ptmax", "Max particles", "The pool the console sets aside when the scene loads; spawns past it are dropped.",
               float(pe.maxParticles), "", "ptmax", 1, float(splash::particles::kMaxPerEmitter),
               [](splash::Object& ob, float v) { ob.particles->maxParticles = int(std::lround(v)); }, 0);
        toggleRow("ptloop", "Looping", "Emits until Particles.Stop. Off, it emits for Duration each time it plays.", pe.loop,
                  [](splash::Object& ob) { ob.particles->loop = !ob.particles->loop; });
        if (!pe.loop)
            number("ptdur", "Duration", "Seconds a one-shot emitter spawns for after Particles.Play.", pe.duration, "s", "ptdur", 0, 600,
                   [](splash::Object& ob, float v) { ob.particles->duration = v; });
        toggleRow("ptauto", "Autoplay", "Plays when the scene loads. Off, it waits for Particles.Play (or a Blocks start).", pe.autoplay,
                  [](splash::Object& ob) { ob.particles->autoplay = !ob.particles->autoplay; });
        const int maxP = std::clamp(pe.maxParticles, 1, splash::particles::kMaxPerEmitter);
        const uint32_t pool = splash::particles::poolBytes(1, uint32_t(maxP));
        caption("obj.ptcost",
                "Costs " + std::to_string(pool) + " bytes of RAM (its pool) and up to " + std::to_string(maxP) + " quads, " +
                    std::to_string(uint32_t(maxP) * splash::particles::kBumpBytes) + " bytes of render buffer, a frame.",
                color::textFaint);
        caption("obj.ptlua", "Lua: Particles.Play(\"" + name + "\"), Particles.Stop(\"" + name + "\"), Particles.Burst(\"" + name + "\", n)",
                color::textFaint);
        if (pe.sheet.empty())
            caption("obj.ptnosheet",
                    sheets.empty() ? std::string("The scene has no sprite sheets: add one under Scene > Sprite sheets, then pick it here.")
                                   : std::string("Pick the sprite sheet its particles are cut from."),
                    color::warn);
        else if (sit == sheets.end())
            caption("obj.ptnosheet", "No sprite sheet named '" + pe.sheet + "' in this scene: the export fails.", color::warn);
        const double needed = double(pe.rate) * pe.lifetime + (pe.loop ? 0.0 : double(pe.burst));
        if (pe.loop && needed > maxP + 0.5)
            caption("obj.ptfull",
                    fmtShort(pe.rate) + " a second for " + fmtShort(pe.lifetime) + " s needs " + std::to_string(int(std::ceil(needed))) +
                        " particles; the pool holds " + std::to_string(maxP) + ", the rest are not spawned.",
                    color::warn);
        char hs[16], he[16];
        std::snprintf(hs, sizeof hs, "#%02x%02x%02x", splash::particles::tintByte(pe.startColor[0]),
                      splash::particles::tintByte(pe.startColor[1]), splash::particles::tintByte(pe.startColor[2]));
        std::snprintf(he, sizeof he, "#%02x%02x%02x", splash::particles::tintByte(pe.endColor[0]),
                      splash::particles::tintByte(pe.endColor[1]), splash::particles::tintByte(pe.endColor[2]));
        report("particles", "particles: " + name + " sheet " + (pe.sheet.empty() ? std::string("-") : pe.sheet) + " anim " +
                                (pe.anim.empty() ? std::string("-") : pe.anim) + " cell " + std::to_string(pe.cell) + " rate " +
                                fmtShort(pe.rate) + " burst " + std::to_string(pe.burst) + " life " + fmtShort(pe.lifetime) + " vel " +
                                fmtShort(pe.velocity.x) + "," + fmtShort(pe.velocity.y) + "," + fmtShort(pe.velocity.z) + " spread " +
                                fmtShort(pe.spread.x) + "," + fmtShort(pe.spread.y) + "," + fmtShort(pe.spread.z) + " gravity " +
                                fmtShort(pe.gravity) + " start " + hs + " end " + he + " size " + fmtShort(pe.size) + " max " +
                                std::to_string(pe.maxParticles) + " loop " + (pe.loop ? "on" : "off") + " autoplay " +
                                (pe.autoplay ? "on" : "off") + " pool " + std::to_string(pool));
        sectionEnd(top);
    } else {
        report("particles", std::string());
    }

    if (o->decal) {
        // A copy: every edit below goes through doc.edit.
        const splash::DecalComponent dc = *o->decal;
        const std::string name = o->name;
        top = y;
        compSection("s_decal", editor::ComponentKind::Decal);
        auto caption = [&](const std::string& id, const std::string& t, ImU32 col) {
            const float tx = x0 + space::sm, w = x1 - space::sm - tx;
            const ImVec2 at(tx, y + space::xs);
            const ImVec2 ts = f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t.c_str());
            dl->AddText(f.regular, type::caption, at, col, t.c_str(), nullptr, w);
            nameRect(id, ImRect(at, at + ts));
            y += ts.y + space::xs + space::sm;
        };
        const bool found = !dc.texture.empty() && doc.fileExists(dc.texture);
        const ImRect texRow = row("ldtex", "Texture",
                                  "The image projected onto the surfaces under the box. Texels under half alpha are "
                                  "holes; exported at 8 bpp. Click to pick an image, or drag one from the Project panel.");
        nameRect("obj.dtexture", texRow);
        if (slotField(st, doc, static_cast<int>(AssetSlot::DecalTexture), path, "dtexture", "obj.dtexture", texRow, icon::image,
                      found ? color::textDim : color::warn, dc.texture.empty() ? "None" : fileName(dc.texture).c_str(), nullptr))
            pickAsset(AssetSlot::DecalTexture, path);
        number("dwidth", "Width", "Width of the box along the object's X: how wide the texture lands.", dc.width, "m", "dwidth",
               0.01f, 1000, [](splash::Object& ob, float v) { ob.decal->width = v; });
        number("dheight", "Height", "Height of the box along the object's Y: how tall the texture lands.", dc.height, "m", "dheight",
               0.01f, 1000, [](splash::Object& ob, float v) { ob.decal->height = v; });
        number("ddepth", "Depth",
               "Thickness of the box along the object's Z: surfaces within half of it in front of or behind the object "
               "take the decal. The decal projects along the object's -Z.",
               dc.depth, "m", "ddepth", 0.01f, 1000, [](splash::Object& ob, float v) { ob.decal->depth = v; });
        {
            const ImRect colRow = row("ldcol", "Colour", "Tints the texture; white keeps it as it is. Lit like the surface under it.");
            nameRect("obj.dcol", colRow);
            const ColorFieldHit hit = colorField("dcol", colRow, dc.color, "obj.dcol");
            if (hit.clicked) ImGui::OpenPopup("##dcolpick");
            if (hit.pasted) doc.edit(path, [&](splash::Object& ob) { ob.decal->color = *hit.pasted; });
            ImGui::SetNextWindowPos(ImVec2(colRow.Max.x, colRow.Max.y + space::xs), ImGuiCond_Always, ImVec2(1, 0));
            pushPopupStyle();
            if (ImGui::BeginPopup("##dcolpick")) {
                float c[3] = {dc.color[0], dc.color[1], dc.color[2]};
                ImGui::SetNextItemWidth(220);
                if (ImGui::ColorPicker3("##dcolwheel", c, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex |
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
            const std::string line = "Covers " + std::to_string(di->triangles) + (di->triangles == 1 ? " triangle" : " triangles") +
                                     " on " + std::to_string(objects) + (objects == 1 ? " object." : " objects.");
            caption("obj.dcovers", line, di->triangles > 0 ? color::textDim : color::warn);
            if (di->triangles == 0)
                caption("obj.dnothing", "Nothing under it: move the box onto a wall or floor, or make it deeper.", color::warn);
            if (dc.texture.empty()) caption("obj.dnotex", "No texture: it draws nothing.", color::warn);
            for (const auto& [ex, why] : di->excluded)
                caption("obj.dexcluded." + ex, ex + " is " + why + " and is not decalled: only meshes that never move take decals.",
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

    for (const editor::ComponentInfo& c : editor::components())
        if (removedFlags[static_cast<int>(c.kind)]) toRemove = c.kind;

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
    if (o->mesh && !o->mesh->materials.empty()) {
        const splash::MeshComponent& m = *o->mesh;
        const size_t nMat = m.materials.size();
        y = add.Max.y + space::md;
        top = y;
        fold(section("s_shine", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::sun, kind::mesh, "Shine", true, true, false));
        y += 34 + space::xs;
        // A material's shine (splash::Shine): its reflection image, and once it
        // has one, strength and blend. `sfx` names the rows: "" with one
        // material (obj.shine, obj.shinestrength, obj.shineblend), else ".<i>";
        // `label` heads the image row.
        auto shineRows = [&](size_t i, const std::string& sfx, const char* label) {
            const splash::Shine& sh = m.materials[i].shine;
            const editor::TextureInfo* si = sh.texture.empty() ? nullptr : doc.texture(sh.texture);
            const editor::AssetStatus sSt = si ? si->status : sh.texture.empty() ? editor::AssetStatus::Ok : editor::AssetStatus::Missing;
            const std::string sMeta = si && si->status == editor::AssetStatus::Ok
                                          ? std::to_string(si->width) + " x " + std::to_string(si->height)
                                          : std::string();
            const ImRect shRow =
                row(("lshine" + sfx).c_str(), label,
                    "Reflection image for chrome, glass, wet floors or car paint. The console draws this part of the model "
                    "again through it, mapped by which way each vertex faces the camera: the top of the image is what "
                    "faces up, the middle what faces the camera, so the reflection slides over the surface as the camera "
                    "moves. A sky or studio picture works best. Costs about one more triangle per shiny triangle.");
            nameRect("obj.shine" + sfx, shRow);
            if (slotField(st, doc, static_cast<int>(AssetSlot::ShineTexture), path, ("shine" + sfx).c_str(), ("obj.shine" + sfx).c_str(),
                          shRow, icon::grid,
                          sSt != editor::AssetStatus::Ok ? color::warn : color::textDim,
                          sh.texture.empty() ? "None" : fileName(sh.texture).c_str(), sMeta.empty() ? nullptr : sMeta.c_str(),
                          int(i)) |
                fileCard(("fixshine" + sfx).c_str(), sSt, sh.texture, si ? si->error : std::string()))
                pickAsset(AssetSlot::ShineTexture, path, int(i));
            if (sh.texture.empty()) return;
            float sv = sh.strength * 100.f;
            const ImRect strRow = row(("lshinestr" + sfx).c_str(), "Strength",
                                      "How strongly the reflection shows: 100 draws the image as it is, 0 not at all. "
                                      "With Add blending, high values wash a dark colour out to the reflection's.");
            nameRect("obj.shinestrength" + sfx, strRow);
            commit(numberField(("shinestr" + sfx).c_str(), strRow, fmtShort(sv).c_str(), "%", 0, nullptr, &sv), "shinestr" + sfx,
                   [&](splash::Object& ob) {
                       if (!ob.mesh || i >= ob.mesh->materials.size()) return;
                       ob.mesh->materials[i].shine.strength = splash::clampv(sv / 100.f, 0.f, 1.f);
                   });
            const ImRect blRow = row(("lshineblend" + sfx).c_str(), "Blend",
                                     "Add brightens what is under it, for chrome, glass and highlights. Half averages the "
                                     "two 50/50, so paint keeps its colour under the reflection. Off removes the shine.");
            nameRect("obj.shineblend" + sfx, blRow);
            const bool half = sh.blend == splash::ShineBlend::Half;
            const int pick = dropdownMenu(("obj.shineblend" + sfx).c_str(), blRow, nullptr, half ? "Half" : "Add",
                                          {"Off", "Add", "Half"}, half ? 2 : 1);
            if (pick == 0)
                doc.edit(path, [i](splash::Object& ob) {
                    if (ob.mesh && i < ob.mesh->materials.size()) ob.mesh->materials[i].shine.texture.clear();
                });
            else if (pick > 0 && (pick == 2) != half)
                doc.edit(path, [i, pick](splash::Object& ob) {
                    if (ob.mesh && i < ob.mesh->materials.size())
                        ob.mesh->materials[i].shine.blend = pick == 2 ? splash::ShineBlend::Half : splash::ShineBlend::Add;
                });
        };
        for (size_t i = 0; i < nMat; i++) {
            const std::string label = nMat == 1 ? std::string("Image") : "Material " + std::to_string(i + 1);
            shineRows(i, nMat == 1 ? std::string() : "." + std::to_string(i), label.c_str());
        }
        sectionEnd(top);
        bottom = y - space::md;
    }
    if (lockedFrom) {
        ImGui::EndDisabled();
        // Drawn over what it covers: the custom-drawn fields ignore ImGui's disabled alpha.
        dl->AddRectFilled(ImVec2(r.Min.x, std::max(*lockedFrom, top0)), ImVec2(r.Max.x - 6, bottom + space::sm),
                          (color::panel & 0x00ffffffu) | (150u << IM_COL32_A_SHIFT));
        st.openAddComponent = false;
    }
    ImGui::PopClipRect();
    {
        const float content = bottom + space::xl - (top0 - scroll), view = r.Max.y - top0;
        const float maxScroll = std::max(0.0f, content - view);
        if (maxScroll > 0 && ImGui::IsMouseHoveringRect(r.Min, r.Max) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
            scroll -= ImGui::GetIO().MouseWheel * 48.0f;
        scroll = std::clamp(scroll, 0.0f, maxScroll);
        if (maxScroll > 0) {
            const float bh = view * view / content, t = top0 + (view - bh) * (scroll / maxScroll);
            dl->AddRectFilled(ImVec2(r.Max.x - 5, t + 2), ImVec2(r.Max.x - 2, t + bh - 2), rgb(0xffffff, 40), 2);
        }
    }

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
        int pick = picker(pid, ImVec2(add.Min.x, add.Max.y + space::xs), add.GetWidth(), "Add component", &st.pickQuery, items);
        if (pick >= 0) {
            editor::ComponentKind k = kinds[order[pick]];
            doc.edit(path, [k, &doc](splash::Object& ob) {
                if (editor::addComponent(ob, k) && k == editor::ComponentKind::Terrain) placeNewTerrain(doc, ob);
            });
        }
    }
    if (toRemove) {
        editor::ComponentKind k = *toRemove;
        doc.edit(path, [k](splash::Object& ob) { editor::removeComponent(ob, k); });
    }
}

}  // namespace mockup
