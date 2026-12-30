#include "main_screen/main_screen_internal.h"

namespace mainscreen {

// Where a model dropped on the viewport at `pos` lands, Unity world space: on
// the first drawn surface under the pointer, else on the level plane through
// the pivot, else the pivot itself.
static splash::Vec3 dropPoint(const viewport::Ps1View& view, ImRect r, ImVec2 pos) {
    if (std::optional<viewport::Vec3> hit = view.pickPoint(pos, r.Min, r.GetSize())) return {hit->x, hit->y, -hit->z};
    viewport::Vec3 o, d, p = view.pivot();
    view.ray(pos, r.Min, r.GetSize(), &o, &d);
    if (std::fabs(d.y) > 1e-4f) {
        float t = (p.y - o.y) / d.y;
        if (t > 0) return {o.x + d.x * t, o.y + d.y * t, -(o.z + d.z * t)};
    }
    return {p.x, p.y, -p.z};
}

// The scene tree row drawn this frame under `pos`, if any.
std::optional<editor::ObjectPath> treeRowAt(const State& st, ImVec2 pos) {
    for (const auto& [rect, path] : st.treeRows)
        if (rect.Contains(pos)) return path;
    return std::nullopt;
}

// The status bar's word on an import's warnings: one is shown whole; more are
// counted, the inspector's Import settings listing them all with their fixes.
std::string importNote(const std::vector<std::string>& warnings) {
    if (warnings.empty()) return {};
    if (warnings.size() == 1) return ". Note: " + warnings.front();
    return ". " + std::to_string(warnings.size()) + " import warnings, see the inspector";
}

// Where a model placed now goes, worked out from `to` against the scene as it
// is now: a .blend is placed when Blender is done, after any edits made meanwhile.
static void modelPlace(editor::Document& doc, const viewport::Ps1View& view, const ModelTarget& to,
                       editor::ObjectPath& at, splash::Vec3& pos) {
    pos = {};
    if (to.under && doc.object(*to.under)) {
        at = *to.under;
        at.push_back(static_cast<int>(doc.object(*to.under)->children.size()));
    } else if (to.at) {
        at = {static_cast<int>(doc.scene().objects.size())};
        pos = *to.at;
    } else {
        if (const std::optional<editor::ObjectPath>& sel = doc.selection(); sel && doc.object(*sel)) {
            at = *sel;
            at.back() += 1;
        } else {
            at = {static_cast<int>(doc.scene().objects.size())};
        }
        pos = spawnPoint(view, doc, editor::ObjectPath(at.begin(), at.end() - 1));
    }
    // Not into a prefab instance (its children come from its prefab): beside it.
    if (std::optional<editor::ObjectPath> inst = doc.instanceRoot(editor::ObjectPath(at.begin(), at.end() - 1))) {
        at = *inst;
        at.back() += 1;
    }
}

// Places a model built on the worker thread (see editor::applyPlace), as one undo step.
void placeModelFile(State& st, editor::Document& doc, const viewport::Ps1View& view, const std::filesystem::path& src,
                    const ModelTarget& to, editor::StagedModel& staged) {
    editor::ObjectPath at;
    splash::Vec3 pos{};
    modelPlace(doc, view, to, at, pos);
    editor::PlacedModel placed = editor::applyPlace(doc, staged, to.replace, at, pos);
    if (!placed.error.empty()) {
        notify(st, "Import failed: " + placed.error, true);
        return;
    }
    // Show what was added: its parent row open.
    const editor::ObjectPath parentPath(placed.path.begin(), placed.path.end() - 1);
    if (!doc.expanded(parentPath)) doc.toggleExpanded(parentPath);
    const splash::ImportedModel& m = placed.model;
    std::string msg = "Imported " + utf8(src.filename()) + ", " + std::to_string(m.triangles) +
                      (m.triangles == 1 ? " triangle" : " triangles");
    if (m.nodes.size() > 1 && !to.replace) msg += " in " + std::to_string(m.nodes.size()) + " parts";
    if (!placed.renamed.empty()) msg += ", as " + placed.renamed + " (its name was taken in models/ while it imported)";
    msg += importNote(m.warnings);
    notify(st, msg, false);
}

// A model file dropped or picked: queued, to be imported in the background
// (see updateImports).
static void importModelFile(State& st, editor::Document& doc, const viewport::Ps1View&, const std::string& file,
                            const ModelTarget& to) {
    editor::ModelImports::Request r;
    r.file = fromUtf8(file);
    r.to = to;
    r.loadId = doc.loadId();
    st.imports.add(std::move(r));
}

// Files released over the window and files picked in the Model field's
// dialog, once this frame's inspector has placed the field.
void importPending(State& st, editor::Document& doc, const viewport::Ps1View& view) {
    std::string picked;
    editor::ObjectPath pickedFor;
    {
        std::lock_guard<std::mutex> lock(g_pickMutex);
        picked.swap(g_modelPicked);
        pickedFor = g_modelTarget;
    }
    if (!picked.empty()) importModelFile(st, doc, view, picked, ModelTarget{pickedFor, std::nullopt, std::nullopt});
    applyPickedAssets(st, doc);
    std::vector<std::pair<std::string, ImVec2>> files;
    files.swap(st.drop.files);
    for (const auto& [file, pos] : files) {
        if (openDropped(st, doc, fromUtf8(file))) continue;
        // On a skin's Add clips from model: its animations, not a new object.
        const State::AssetSlotTarget* clipSlot = nullptr;
        for (const State::AssetSlotTarget& t : st.assetSlots)
            if (t.slot == static_cast<int>(AssetSlot::ClipModels) && t.rect.Contains(pos)) clipSlot = &t;
        if (clipSlot) {
            addClipModels(st, doc, clipSlot->path, {file});
            continue;
        }
        ModelTarget to;
        if (st.modelField.GetWidth() > 0 && st.modelField.Contains(pos))
            to.replace = st.modelFieldPath;
        else if (std::optional<editor::ObjectPath> row = treeRowAt(st, pos))
            to.under = row;
        else if (st.viewportRect.GetWidth() > 0 && st.viewportRect.Contains(pos))
            to.at = dropPoint(view, st.viewportRect, pos);
        importModelFile(st, doc, view, file, to);
    }
    // On the Scene view out in its own window: where the pointer met the scene there.
    std::vector<std::pair<std::string, ImVec2>> viewFiles;
    viewFiles.swap(st.drop.viewFiles);
    for (const auto& [file, pos] : viewFiles) {
        if (openDropped(st, doc, fromUtf8(file))) continue;
        ModelTarget to;
        if (st.viewWindowRect.GetWidth() > 0 && st.viewWindowRect.Contains(pos))
            to.at = dropPoint(view, st.viewWindowRect, pos);
        importModelFile(st, doc, view, file, to);
    }
}

// A .mesh from the Project panel: a new object drawing it, placed the way an
// imported model is, with the mesh settings and materials of an object that
// already draws it when there is one. On the Model field, that object draws it
// instead. One undo step either way.
static void placeMesh(State& st, editor::Document& doc, const viewport::Ps1View& view, const std::string& mesh,
                      const ModelTarget& to) {
    std::optional<splash::MeshComponent> like;
    for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
        if (fo.object->mesh && fo.object->mesh->mesh == mesh) {
            like = *fo.object->mesh;
            break;
        }
    std::vector<std::string> assets{mesh};
    if (like)
        for (const splash::Material& m : like->materials)
            if (!m.texture.empty()) assets.push_back(m.texture);
    if (to.replace && doc.object(*to.replace) && doc.object(*to.replace)->mesh) {
        doc.edit(*to.replace, [&](splash::Object& o) {
            if (o.mesh->mesh != mesh) o.mesh->lods.clear();  // versions of the mesh before
            o.mesh->mesh = mesh;
            if (like) o.mesh->materials = like->materials;
        });
        doc.endMerge();
        doc.refreshAssets(assets);
        return;
    }
    editor::ObjectPath at;
    splash::Vec3 pos{};
    modelPlace(doc, view, to, at, pos);
    const editor::ObjectPath parentPath(at.begin(), at.end() - 1);
    const splash::Object* parent = doc.object(parentPath);
    splash::Object obj;
    obj.name = editor::uniqueName(utf8(std::filesystem::path(std::u8string(mesh.begin(), mesh.end())).stem()),
                                  parent ? parent->children : doc.scene().objects);
    obj.mesh = like ? *like : splash::MeshComponent{};
    obj.mesh->mesh = mesh;
    obj.transform.position = pos;
    const std::string name = obj.name;
    if (!doc.insertObject(at, std::move(obj))) {
        notify(st, "There is no object to put " + mesh + " in", true);
        return;
    }
    doc.refreshAssets(assets);
    if (!doc.expanded(parentPath)) doc.toggleExpanded(parentPath);
    notify(st, "Added " + name, false);
}

// A .prefab from the Project panel: an instance of it, placed the way a mesh
// is (on a row: as its child; on the viewport: at the surface). One undo step.
static void placePrefab(State& st, editor::Document& doc, const viewport::Ps1View& view, const std::string& file,
                        const ModelTarget& to) {
    ModelTarget where = to;
    where.replace.reset();  // a Model field takes meshes, not prefabs: placed as if dropped nowhere in particular
    editor::ObjectPath at;
    splash::Vec3 pos{};
    modelPlace(doc, view, where, at, pos);  // on an instance's row: beside the instance
    std::string err;
    if (!doc.insertPrefab(at, file, pos, &err)) {
        notify(st, "Could not place " + file + ": " + err, true);
        return;
    }
    const editor::ObjectPath parentPath(at.begin(), at.end() - 1);
    if (!doc.expanded(parentPath)) doc.toggleExpanded(parentPath);
    if (doc.selected()) {
        scriptLine(nullptr, "prefab: placed " + doc.selected()->name + " from " + file);
        notify(st, "Added " + doc.selected()->name, false);
    }
}

// Where a model or mesh dragged from the Project panel would land: the Model
// field, a scene tree row (as its child) or the viewport (at the surface
// under the pointer). Nothing elsewhere.
static std::optional<ModelTarget> modelTargetAt(State& st, const viewport::Ps1View& view, ImVec2 pos) {
    ModelTarget to;
    for (const State::AssetSlotTarget& t : st.assetSlots)
        if (t.slot < 0 && t.rect.Contains(pos)) {
            to.replace = t.path;
            return to;
        }
    if (std::optional<editor::ObjectPath> row = treeRowAt(st, pos)) {
        to.under = row;
        return to;
    }
    if (st.viewportRect.GetWidth() > 0 && st.viewportRect.Contains(pos)) {
        to.at = dropPoint(view, st.viewportRect, pos);
        return to;
    }
    return std::nullopt;
}

// While a model or mesh is dragged out of the Project panel: the tree row or
// the viewport it would land on, outlined, and a hint saying so.
void assetDragHint(State& st, ImDrawList* dl, const editor::Document& doc) {
    const editor::AssetEntry* e = st.assets.dragging();
    if (!e || (e->type != editor::AssetType::Model && e->type != editor::AssetType::Mesh &&
               e->type != editor::AssetType::Prefab && e->type != editor::AssetType::Texture))
        return;
    const ImVec2 pos = ImGui::GetIO().MousePos;
    std::string hint;
    ImRect zone;
    if (e->type == editor::AssetType::Texture) {
        // A texture goes on an asset field (outlined by the field) or, on the scene view, becomes a decal.
        for (const State::AssetSlotTarget& t : st.assetSlots)
            if (t.rect.Contains(pos)) return;
        if (st.viewportRect.GetWidth() <= 0 || !st.viewportRect.Contains(pos)) return;
        zone = st.viewportRect;
        hint = "Drop on a wall or floor to place " + e->name + " as a decal";
    }
    for (const State::AssetSlotTarget& t : st.assetSlots)
        if (t.slot < 0 && t.rect.Contains(pos)) return;  // the Model field outlines itself
    if (!hint.empty()) {
        // the texture's decal hint, above
    } else if (std::optional<editor::ObjectPath> rowPath = treeRowAt(st, pos)) {
        for (const auto& [rect, path] : st.treeRows)
            if (path == *rowPath && doc.object(path)) {
                zone = rect;
                // A prefab instance takes no children: what lands there goes beside it (see modelPlace).
                if (std::optional<editor::ObjectPath> inst = doc.instanceRoot(path))
                    hint = "Drop to add " + e->name + " next to " + doc.object(*inst)->name;
                else
                    hint = "Drop to add " + e->name + " under " + doc.object(path)->name;
            }
    } else if (st.viewportRect.GetWidth() > 0 && st.viewportRect.Contains(pos)) {
        zone = st.viewportRect;
        hint = "Drop to add " + e->name + " to the scene";
    }
    if (hint.empty()) return;
    dl->AddRect(zone.Min, zone.Max, color::accent, radius::card, 0, 2.0f);
    if (zone.GetHeight() < 100) return;
    Fonts& f = fonts();
    ImVec2 hs = measure(f.medium, type::body, hint.c_str());
    ImRect pill(ImVec2((zone.Min.x + zone.Max.x - hs.x) * 0.5f - space::md, zone.Max.y - 56),
                ImVec2((zone.Min.x + zone.Max.x + hs.x) * 0.5f + space::md, zone.Max.y - 24));
    dl->AddRectFilled(pill.Min, pill.Max, color::raised, radius::pill);
    dl->AddRect(pill.Min, pill.Max, color::accent, radius::pill);
    textCentered(dl, pill, f.medium, type::body, color::text, hint.c_str());
}

// A texture dropped on a surface in the scene view: a new object with a Decal
// of it at the hit point, its +Z out of the surface and its top up a wall or
// away from the viewer on a floor (splash::decalPlacement), 1 m wide and as
// tall as the image's aspect, selected. One undo step.
static void placeDecal(State& st, editor::Document& doc, const viewport::Ps1View& view, const std::string& texture,
                       ImVec2 pos, const ImRect& in) {
    const std::optional<viewport::Ps1View::SurfaceHit> hit = view.pickSurface(pos, in.Min, in.GetSize());
    if (!hit) {
        notify(st, "Drop the texture on a wall or floor to place a decal there", true);
        return;
    }
    viewport::Vec3 right, up, fwd;
    view.basis(&right, &up, &fwd);
    const std::vector<splash::FlatObject> flats = splash::flatten(doc.scene());
    const std::string onto =
        hit->object >= 0 && size_t(hit->object) < flats.size() ? flats[size_t(hit->object)].object->name : "?";
    splash::DecalComponent d;
    d.texture = texture;
    int w = 0, h = 0;
    if (const editor::TextureInfo* ti = doc.texture(texture); ti && ti->width > 0) {
        w = ti->width;
        h = ti->height;
    } else {
        try {
            const splash::Image img = splash::loadImage(doc.resolve(texture));
            w = img.width;
            h = img.height;
        } catch (const std::exception&) {
        }
    }
    if (w > 0 && h > 0) d.height = d.width * float(h) / float(w);
    splash::Object obj;
    obj.name =
        editor::uniqueName("Decal " + utf8(std::filesystem::path(std::u8string(texture.begin(), texture.end())).stem()),
                           doc.scene().objects);
    obj.transform.position = hit->point;
    obj.transform.rotation = splash::decalPlacement(hit->normal, {fwd.x, fwd.y, -fwd.z});
    obj.decal = d;
    const std::string name = obj.name;
    if (!doc.insertObject({int(doc.scene().objects.size())}, std::move(obj))) {
        notify(st, "There is nowhere to put the decal", true);
        return;
    }
    doc.refreshAssets({texture});
    auto f2 = [](float v) {
        char b[32];
        std::snprintf(b, sizeof b, "%.2f", double(v) == 0.0 ? 0.0 : double(v));  // no "-0.00"
        return std::string(b);
    };
    scriptLine(nullptr, "decal: placed " + name + " on " + onto + " at " + f2(hit->point.x) + " " + f2(hit->point.y) +
                            " " + f2(hit->point.z) + " normal " + f2(hit->normal.x) + " " + f2(hit->normal.y) + " " +
                            f2(hit->normal.z) + " size " + f2(d.width) + "x" + f2(d.height));
    notify(st, "Added " + name, false);
}

// A drag out of the Project panel let go over the Scene view out in its own
// window (#345): where, in that window's coordinates, when on its view.
static std::optional<ImVec2> onViewWindow(const State& st, ImVec2 pos) {
    if (!viewOut(st) || !st.toViewWindow || st.viewWindowRect.GetWidth() <= 0) return std::nullopt;
    const std::optional<ImVec2> at = st.toViewWindow(pos);
    if (!at || !st.viewWindowRect.Contains(*at)) return std::nullopt;
    return at;
}

// What the Project panel asked for this frame: files dropped on the scene or
// an asset field, opened, reimported, or an object to show.
void assetRequests(State& st, editor::Document& doc, const viewport::Ps1View& view) {
    using T = editor::AssetType;
    for (const ui::AssetBrowser::Request& r : st.assets.takeRequests()) {
        const std::filesystem::path abs = doc.resolve(r.path);
        switch (r.kind) {
            case ui::AssetBrowser::Request::Drop: {
                // Released in the Project panel's own window (#345): its
                // position is that window's, not this one's.
                if (projectOut(st)) break;
                const State::AssetSlotTarget* slot = nullptr;
                for (const State::AssetSlotTarget& t : st.assetSlots)
                    if (t.rect.Contains(r.pos)) slot = &t;
                if (slot && slot->slot >= 0) {
                    if (slotTakes(slot->slot, r.type, r.path))
                        applyAssetFiles(st, doc, static_cast<AssetSlot>(slot->slot), slot->path, {utf8(abs)}, true,
                                        slot->index, slot->many);
                    else {
                        std::string what = editor::assetTypeName(r.type, true);
                        for (char& c : what) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        notify(st, "That field does not take " + what, true);
                    }
                    break;
                }
                // Not on one of this window's targets: maybe on the Scene view's own window.
                const std::optional<ImVec2> there = onViewWindow(st, r.pos);
                if (r.type == T::Texture) {
                    if (st.viewportRect.GetWidth() > 0 && st.viewportRect.Contains(r.pos))
                        placeDecal(st, doc, view, r.path, r.pos, st.viewportRect);
                    else if (there)
                        placeDecal(st, doc, view, r.path, *there, st.viewWindowRect);
                    break;
                }
                if (r.type != T::Model && r.type != T::Mesh && r.type != T::Prefab) break;
                std::optional<ModelTarget> to = modelTargetAt(st, view, r.pos);
                if (!to && there) to = ModelTarget{.at = dropPoint(view, st.viewWindowRect, *there)};
                if (!to) break;
                if (r.type == T::Model)
                    importModelFile(st, doc, view, utf8(abs), *to);
                else if (r.type == T::Prefab)
                    placePrefab(st, doc, view, r.path, *to);
                else
                    placeMesh(st, doc, view, r.path, *to);
                break;
            }
            case ui::AssetBrowser::Request::Open:
                if (r.type == T::Script)
                    openScript(st, doc, r.path);
                else if (r.type == T::Scene)
                    request(st, doc, State::Pending::Recent, abs);
                else if (r.type == T::Prefab)
                    openPrefabUi(st, doc, r.path);
                else if (r.type == T::Model)
                    importModelFile(st, doc, view, utf8(abs), ModelTarget{});
                else if (r.type == T::Mesh)
                    placeMesh(st, doc, view, r.path, ModelTarget{});
                else
                    SDL_OpenURL(editor::fileUrl(abs).c_str());
                break;
            case ui::AssetBrowser::Request::Reimport:
                st.reimports.push_back({abs, std::nullopt});
                break;
            case ui::AssetBrowser::Request::Select:
                if (doc.object(r.object)) {
                    for (size_t n = 1; n < r.object.size(); ++n) {
                        const editor::ObjectPath parent(r.object.begin(),
                                                        r.object.begin() + static_cast<std::ptrdiff_t>(n));
                        if (!doc.expanded(parent)) doc.toggleExpanded(parent);
                    }
                    doc.select(r.object);
                    st.frameRequest = true;
                }
                break;
            case ui::AssetBrowser::Request::Notice:
                notify(st, r.text, r.bad);
                break;
        }
    }
}

// --- prefabs ---

// Right-click > Create Prefab: the object and its children into
// prefabs/<name>.prefab, the object an instance of it. One undo step.
void createPrefabUi(State& st, editor::Document& doc, const editor::ObjectPath& p) {
    std::string err;
    const std::string made = doc.createPrefab(p, &err);
    if (made.empty()) {
        notify(st, "Could not create a prefab: " + err, true);
        return;
    }
    scriptLine(nullptr, "prefab: created " + made);
    notify(st, "Created " + made + ". Drag it from the Project panel to place it again.", false);
}

void unpackPrefabUi(State& st, editor::Document& doc, const editor::ObjectPath& p) {
    const splash::Object* o = doc.object(p);
    if (!o) return;
    const std::string name = o->name, file = o->prefab;
    if (!doc.unpackPrefab(p)) {
        notify(st, "Could not unpack " + name + ": its prefab " + file + " did not load", true);
        return;
    }
    scriptLine(nullptr, "prefab: unpacked " + name);
    notify(st, "Unpacked " + name + ": its objects are plain objects of the scene now, no longer linked to " + file,
           false);
}

// Prefab mode: the scene waits, with its unsaved changes, while the prefab is edited.
void openPrefabUi(State& st, editor::Document& doc, const std::string& file) {
    if (auto err = doc.openPrefab(file)) {
        notify(st, "Could not open " + file + ": " + *err, true);
        return;
    }
    st.renaming = false;
    st.treeFilter.clear();
    scriptLine(nullptr, "prefab: opened " + file);
    notify(st, "Editing the prefab " + file + ". Back returns to " + doc.outerName() + " and updates every instance.",
           false);
}

// Back: the prefab is saved first when it has changes, the way Unity's prefab
// mode saves on leaving. False, staying, when that save fails.
bool closePrefabUi(State& st, editor::Document& doc) {
    if (!doc.inPrefabMode()) return true;
    const std::string file = doc.prefabFile();
    if (doc.dirty()) {
        if (auto err = doc.save()) {
            st.saveError = "Save failed: " + *err;
            notify(st, "Could not save " + file + ": " + *err, true);
            return false;
        }
        st.saveError.clear();
    }
    doc.closePrefab();
    st.renaming = false;
    scriptLine(nullptr, "prefab: back to " + doc.sceneStem());
    notify(st, "Back to " + doc.sceneStem() + (doc.prefabErrors().empty() ? "" : ": " + doc.prefabErrors().front()),
           !doc.prefabErrors().empty());
    return true;
}

// Every prefab level open, closed (each saved first), for leaving the scene.
bool leavePrefabMode(State& st, editor::Document& doc) {
    while (doc.inPrefabMode())
        if (!closePrefabUi(st, doc)) return false;
    return true;
}

}  // namespace mainscreen
