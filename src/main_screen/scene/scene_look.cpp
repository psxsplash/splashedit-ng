#include "main_screen/main_screen_internal.h"

namespace mainscreen {

ObjectLook lookOf(editor::ComponentKind k) {
    using K = editor::ComponentKind;
    switch (k) {
        case K::Mesh:
            return {icon::box, kind::mesh};
        case K::Collider:
            return {icon::square, kind::collider};
        case K::Script:
            return {icon::script, kind::script};
        case K::Light:
            return {icon::lightbulb, kind::light};
        case K::Player:
            return {icon::user, kind::player};
        case K::Navigation:
            return {icon::grid, kind::nav};
        case K::Trigger:
            return {icon::maximize, kind::trigger};
        case K::HitBox:
            return {icon::squareDashed, kind::hitBox};
        case K::Interactable:
            return {icon::pointer, kind::interact};
        case K::Audio:
            return {icon::volume, kind::audio};
        case K::Skin:
            return {icon::play, kind::camera};
        case K::Room:
            return {icon::layoutTemplate, kind::room};
        case K::Portal:
            return {icon::link, kind::portal};
        case K::Walkoff:
            return {icon::maximize, kind::walkoff};
        case K::Agent:
            return {icon::eye, kind::agent};
        case K::Terrain:
            return {icon::layers, kind::terrain};
        case K::Path:
            return {icon::move, kind::path};
        case K::FollowPath:
            return {icon::magnet, kind::path};
        case K::FixedCamera:
            return {icon::camera, kind::camera};
        case K::Particles:
            return {icon::zap, kind::particles};
        case K::Decal:
            return {icon::image, kind::decal};
    }
    return {icon::box, color::textDim};
}

ObjectLook lookOf(const splash::Object& o, bool expanded) {
    using K = editor::ComponentKind;
    if (o.light) return lookOf(K::Light);
    if (o.agent) return lookOf(K::Agent);
    if (o.terrain) return lookOf(K::Terrain);
    if (o.path && !o.mesh) return lookOf(K::Path);
    if (o.particles && !o.mesh) return lookOf(K::Particles);
    if (o.mesh) return o.mesh->hidden ? ObjectLook{icon::eyeOff, kind::mesh} : lookOf(K::Mesh);
    if (o.script && !o.collider) return {icon::script, kind::script};
    if (o.player) return lookOf(K::Player);
    if (o.trigger) return lookOf(K::Trigger);
    if (o.interactable) return lookOf(K::Interactable);
    if (o.hitBox) return lookOf(K::HitBox);
    if (o.audio) return lookOf(K::Audio);
    if (o.portal) return lookOf(K::Portal);
    if (o.room) return lookOf(K::Room);
    if (o.walkoff) return lookOf(K::Walkoff);
    if (o.fixedCamera) return lookOf(K::FixedCamera);
    if (o.decal) return lookOf(K::Decal);
    if (!o.children.empty() && !o.collider) return {expanded ? icon::folderOpen : icon::folder, kind::folder};
    return {icon::box, color::textDim};
}

bool sceneHasFixedCamera(const std::vector<splash::Object>& objs) {
    for (const splash::Object& o : objs)
        if (o.fixedCamera || sceneHasFixedCamera(o.children)) return true;
    return false;
}

BakeThumbView bakeThumb(State& st, const editor::Document& doc, const std::string& file) {
    State::BakeThumb& t = st.bakeThumb;
    std::error_code ec;
    const auto when = std::filesystem::last_write_time(doc.resolve(file), ec);
    const long long stamp = ec ? -2 : (long long)when.time_since_epoch().count();
    if (t.file != file || t.stamp != stamp) {
        t.file = file;
        t.stamp = stamp;
        t.w = t.h = 0;
        try {
            const splash::Image img = splash::loadImage(doc.resolve(file));
            std::vector<uint8_t> px(size_t(img.width) * img.height * 4);
            for (int y = 0; y < img.height; y++)
                for (int x = 0; x < img.width; x++) {
                    const splash::Image::Px& p = img.pixels[size_t(img.height - 1 - y) * img.width + x];
                    uint8_t* o = &px[(size_t(y) * img.width + x) * 4];
                    o[0] = uint8_t(std::lround(std::clamp(p.r, 0.f, 1.f) * 255)),
                    o[1] = uint8_t(std::lround(std::clamp(p.g, 0.f, 1.f) * 255));
                    o[2] = uint8_t(std::lround(std::clamp(p.b, 0.f, 1.f) * 255)), o[3] = 255;
                }
            if (!t.tex) glGenTextures(1, &t.tex);
            glBindTexture(GL_TEXTURE_2D, t.tex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, img.width, img.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            t.w = img.width, t.h = img.height;
        } catch (const std::exception&) {
        }
    }
    return t.w ? BakeThumbView{t.tex, t.w, t.h} : BakeThumbView{};
}

// Bake pressed: renders the Fixed camera at `path` and writes its bake files
// (bakes/<scene>-<object>.bgbake, .png, .depth, .tops), then points the
// component at them (one undo step, only when the path changes).
void runBake(State& st, editor::Document& doc, viewport::Ps1View& view, const editor::ObjectPath& path) {
    const splash::Object* o = doc.object(path);
    if (!o || !o->fixedCamera) return;
    const splash::Scene& scene = doc.scene();
    const std::vector<splash::FlatObject> flats = splash::flatten(scene);
    const splash::FlatObject* cam = nullptr;
    for (const splash::FlatObject& fo : flats)
        if (fo.object == o) cam = &fo;
    if (!cam) return;
    const splash::FixedCameraComponent fc = *o->fixedCamera;
    const std::string name = o->name;
    const std::string rel = fc.bake.empty() ? splash::bakePathFor(doc.sceneStem(), name) : fc.bake;
    try {
        const splash::BgCamera bc =
            splash::bgCameraAsEngine(splash::bgCamera(*cam, scene.settings.gteScaling), cam->worldRotation);
        viewport::Ps1View::BakeShot shot;
        // As the export decides it: a mesh a script names stays 3D.
        const splash::ScriptNames named =
            splash::scriptNamedObjects(scene, flats, [&](const std::string& p) -> std::string {
                std::ifstream in(doc.resolve(p), std::ios::binary);
                if (!in) return {};
                std::string src((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                try {
                    return std::filesystem::path(p).extension() == ".blocks" ? splash::blocksFileToLua(src, p) : src;
                } catch (const std::exception&) {
                    return {};
                }
            });
        if (!view.bake(bc, splash::bakedObjects(scene, flats, named), &shot, fc.quality))
            throw std::runtime_error("no scene");
        const std::vector<uint8_t> up = splash::groundPixels(shot.sz, bc);
        std::vector<uint8_t> notUp(up.size());
        std::transform(up.begin(), up.end(), notUp.begin(), [](uint8_t u) { return uint8_t(!u); });
        const std::vector<uint16_t> depth = splash::occluderDepth(shot.sz, up),
                                    tops = splash::occluderDepth(shot.sz, notUp);
        auto fileHash = [&](const std::string& p) -> uint32_t {
            std::ifstream in(doc.resolve(p), std::ios::binary);
            if (!in) return 0;
            uint32_t h = 2166136261u;
            for (std::istreambuf_iterator<char> it(in), end; it != end; ++it) h = (h ^ uint8_t(*it)) * 16777619u;
            return h;
        };
        splash::BgBake b;
        const std::string stem = std::filesystem::path(rel).stem().string();
        b.image = stem + ".png";
        b.depth = stem + ".depth";
        b.tops = stem + ".tops";
        b.hash = splash::hashHex(splash::bakeHash(scene, flats, *cam, named, fileHash));
        b.h = fc.h;
        b.occluders = int(std::count_if(depth.begin(), depth.end(), [](uint16_t d) { return d != 0; }));
        splash::writeBake(doc.resolve(rel), b, shot.rgba, depth, tops);
        const std::vector<splash::BgLayerTile> tiles =
            splash::cutLayerTiles(depth, fc.layers, splash::layerSpanSZ(scene.settings.gteScaling));
        st.bakeStatus = "baked " + rel + " occluders " + std::to_string(b.occluders) + " layer tiles " +
                        std::to_string(tiles.size());
    } catch (const std::exception& ex) {
        st.bakeStatus = std::string("bake failed: ") + ex.what();
        scriptLine(nullptr, "fixedcam: " + st.bakeStatus);
        return;
    }
    scriptLine(nullptr, "fixedcam: " + st.bakeStatus);
    // The files changed under the same names: views and the live export reload.
    doc.refreshAssets(
        {(std::filesystem::path(rel).parent_path() / (std::filesystem::path(rel).stem().string() + ".png"))
             .generic_string()});
    if (fc.bake != rel) doc.edit(path, [rel](splash::Object& ob) { ob.fixedCamera->bake = rel; });
}

// Look through pressed: the viewport camera at the Fixed camera, looking along its +Z.
void lookThroughCamera(editor::Document& doc, viewport::Ps1View& view, const editor::ObjectPath& path) {
    const splash::Object* o = doc.object(path);
    if (!o) return;
    for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
        if (fo.object == o) {
            const splash::Vec3 f = splash::rotate(fo.worldRotation, {0, 0, 1});
            const viewport::Vec3 eye{fo.worldPosition.x, fo.worldPosition.y, -fo.worldPosition.z};
            const float d = std::max(1.0f, view.distance());
            view.setPose({eye, {eye.x + f.x * d, eye.y + f.y * d, eye.z - f.z * d}, false});
            // The camera's own lens, so the viewport frames what the bake shows.
            const int h = o->fixedCamera ? o->fixedCamera->h : 120;
            view.setFovY(2.0f * std::atan(splash::kBgCenterY / float(std::max(1, h))));
            scriptLine(nullptr,
                       "fixedcam: look through " + o->name + " fov " + std::to_string(std::lround(splash::fovForH(h))));
        }
}

std::string fileName(const std::string& projectPath) { return std::filesystem::path(projectPath).filename().string(); }

std::string lower(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

// The object or something under it has `filter` (lower case) in its name.
static bool treeMatches(const splash::Object& o, const std::string& filter) {
    if (lower(o.name).find(filter) != std::string::npos) return true;
    for (const splash::Object& c : o.children)
        if (treeMatches(c, filter)) return true;
    return false;
}

static bool isUnder(const editor::ObjectPath& p, const editor::ObjectPath& ancestor) {
    return p.size() >= ancestor.size() && std::equal(ancestor.begin(), ancestor.end(), p.begin());
}

// While a row is dragged: the drop the mouse points at over row `rr`, which
// shows the object at `path` (its top quarter drops before it, the bottom
// quarter after it or, when it is open, as its first child, and the middle into it).
static void treeDropTarget(TreeCtx& c, ImRect rr, const editor::ObjectPath& path, const splash::Object& o, bool open) {
    const ImVec2 m = ImGui::GetIO().MousePos;
    if (!c.st.treeDragging || m.y < rr.Min.y || m.y >= rr.Max.y || m.x < c.panel.Min.x || m.x >= c.panel.Max.x) return;
    if (!c.list.Contains(m)) return;  // the row is scrolled out from under the pointer
    for (const editor::ObjectPath& d : c.st.treeDragPaths)
        if (isUnder(path, d)) return;    // onto one of the dragged or inside it
    if (c.doc.inInstance(path)) return;  // an instance's content comes from its prefab
    const float t = (m.y - rr.Min.y) / rr.GetHeight();
    const float indent = rr.Min.x + space::xs + static_cast<float>(path.size()) * 16.0f + 16;
    const editor::ObjectPath parent(path.begin(), path.end() - 1);
    c.hasDrop = true;
    c.dropInto = false;
    if (t < 0.25f) {
        c.dropParent = parent;
        c.dropIndex = path.back();
        c.dropMark = ImRect(ImVec2(indent, rr.Min.y - 1), ImVec2(rr.Max.x, rr.Min.y + 1));
    } else if (t >= 0.75f && open && !o.children.empty()) {
        c.dropParent = path;
        c.dropIndex = 0;
        c.dropMark = ImRect(ImVec2(indent + 16, rr.Max.y - 1), ImVec2(rr.Max.x, rr.Max.y + 1));
    } else if (t >= 0.75f) {
        c.dropParent = parent;
        c.dropIndex = path.back() + 1;
        c.dropMark = ImRect(ImVec2(indent, rr.Max.y - 1), ImVec2(rr.Max.x, rr.Max.y + 1));
    } else {
        c.dropParent = path;
        c.dropIndex = static_cast<int>(o.children.size());
        c.dropInto = true;
        c.dropMark = rr;
    }
    // Nothing goes into an instance (or beside the prefab's root in prefab mode).
    const splash::Object* into = c.doc.object(c.dropParent);
    if ((into && !into->prefab.empty()) || (c.doc.inPrefabMode() && c.dropParent.empty())) c.hasDrop = false;
}

// Clicks left of the chevron's right edge toggle; anywhere else selects.
bool chevronClicked(ImRect rr, int depth) {
    return ImGui::GetIO().MousePos.x < rr.Min.x + space::xs + depth * 16.0f + 16;
}

// `ancestorOff`: an object above these is switched off, so they are off in
// the hierarchy whatever their own flag says.
void treeObjects(TreeCtx& c, const std::vector<splash::Object>& objs, editor::ObjectPath& path, bool ancestorOff) {
    for (size_t i = 0; i < objs.size(); ++i) {
        const splash::Object& o = objs[i];
        if (!c.filter.empty() && !treeMatches(o, c.filter)) continue;
        const bool childrenOff = ancestorOff || !o.active;  // read before any edit below
        path.push_back(static_cast<int>(i));
        // A filter shows every match with the rows above it, opened.
        bool open = !c.filter.empty() || c.doc.expanded(path);
        ObjectLook look = lookOf(o, open);
        // A prefab instance shows in the prefab colour; what it holds is greyed: it is edited in the prefab.
        const bool readOnly = c.doc.inInstance(path);
        if (!o.prefab.empty()) look = {icon::package, kind::prefab};
        std::string meta;
        if (o.mesh)
            if (const editor::MeshInfo* mi = c.doc.mesh(o.mesh->mesh); mi && mi->status == editor::AssetStatus::Ok)
                meta = std::to_string(editor::exportedTriangles(*mi, *o.mesh)) + " tris";
        TreeRow row;
        row.depth = static_cast<int>(path.size());
        row.icon = look.icon;
        row.iconColor = look.color;
        row.label = o.name.c_str();
        row.meta = meta.empty() ? nullptr : meta.c_str();
        row.hasChildren = !o.children.empty();
        row.expanded = open;
        row.selected = c.doc.isSelected(path);
        c.order.push_back(path);
        row.warning = c.doc.hasWarning(o);
        row.hidden = !o.active;
        row.inheritedOff = ancestorOff;
        row.labelColor = o.prefab.empty() ? 0 : kind::prefab;
        row.readOnly = readOnly;
        ImRect rr(ImVec2(c.panel.Min.x + space::xs + 2, c.y), ImVec2(c.panel.Max.x - space::xs - 2, c.y + size::row));
        ImGui::PushID(static_cast<int>(i));
        bool flipActive = false;
        Hit h = treeRow("row", rr, row, readOnly ? nullptr : &flipActive);
        if (readOnly)
            tooltip(("Part of the prefab " + c.doc.object(*c.doc.instanceRoot(path))->prefab +
                     ". Open the prefab to change it (Inspector > Prefab > Open).")
                        .c_str());
        nameRect("tree." + o.name, rr);
        ++c.shown;
        if (c.doc.selection() && *c.doc.selection() == path) c.selTop = rr.Min.y - c.contentTop;
        if (rr.Overlaps(c.list)) {
            // Only its visible part takes a dropped file.
            ImRect shown = rr;
            shown.ClipWith(c.list);
            c.st.treeRows.push_back({shown, path});
        }
        if (c.st.treeDragging) {
            treeDropTarget(c, rr, path, o, open);
        } else if (flipActive) {
            c.doc.edit(path, [](splash::Object& ob) { ob.active = !ob.active; });
        } else if (h.clicked) {
            if (row.hasChildren && chevronClicked(rr, row.depth)) {
                if (c.filter.empty()) c.doc.toggleExpanded(path);
            } else {
                // Ctrl+click adds or takes away one row, Shift+click selects
                // the rows from the anchor (the last plain or Ctrl click) to
                // this one; a plain click selects this one alone (#263).
                const ImGuiIO& io = ImGui::GetIO();
                if (io.KeyShift && !io.KeyCtrl) {
                    c.rangeTo = path;
                } else if (io.KeyCtrl) {
                    c.doc.toggleSelected(path);
                    c.st.treeAnchor = path;
                } else {
                    c.doc.select(path);
                    c.st.treeAnchor = path;
                }
                c.selectedHere = true;
            }
        }
        const bool modifiers = ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift;
        if (!c.st.treeDragging && !modifiers && h.hovered && ImGui::IsMouseDoubleClicked(0) &&
            !(row.hasChildren && chevronClicked(rr, row.depth))) {
            c.doc.select(path);
            c.selectedHere = true;
            c.st.frameRequest = true;
        }
        // Right-click: select it and open its menu. A right-click on a row of
        // a multi-selection keeps the selection and makes that row primary.
        if (!c.st.treeDragging && h.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            if (c.doc.selectionCount() > 1 && c.doc.isSelected(path)) {
                std::vector<editor::ObjectPath> rest = c.doc.selectedPaths();
                c.doc.selectMany(path, rest);
            } else {
                c.doc.select(path);
            }
            c.selectedHere = true;
            c.st.treeMenu = 1;
            c.st.treeMenuPath = path;
            c.st.treeMenuPos = ImGui::GetIO().MousePos;
            c.st.treeMenuRight = false;
        }
        // Pressing a row and moving starts dragging it.
        if (h.held && !readOnly && !c.st.treeDragging && !c.st.renaming &&
            ImGui::IsMouseDragging(ImGuiMouseButton_Left, 6)) {
            c.st.treeDragging = true;
            c.st.treeDragPath = path;
            // A row of a multi-selection takes the whole selection along.
            c.st.treeDragPaths = {path};
            if (c.doc.isSelected(path)) {
                std::vector<editor::ObjectPath> all = c.doc.topLevel(c.doc.selectedPaths());
                if (all.size() > 1) c.st.treeDragPaths = std::move(all);
            }
        }
        // F2: the label becomes a text field.
        if (c.st.renaming && c.st.renamePath == path) {
            c.renameShown = true;
            if (c.st.renameStart) {
                beginTextEdit("rename", o.name);
                c.st.renameStart = false;
            }
            float lx = rr.Min.x + space::xs + row.depth * 16.0f + 16 + 22;
            ImRect field(ImVec2(lx - space::xs - 2, rr.Min.y + 2), ImVec2(rr.Max.x - 2, rr.Max.y - 2));
            std::string typed;
            TextEdit res = textEdit("rename", field, fonts().medium, type::body, lx, field.Max.x - space::xs, &typed);
            if (res == TextEdit::Commit && !typed.empty() && typed != o.name) renameFromUi(c.doc, path, typed);
            if (res != TextEdit::Editing) c.st.renaming = false;
        }
        c.y += size::row;
        if (row.hasChildren && open) treeObjects(c, o.children, path, childrenOff);
        ImGui::PopID();
        path.pop_back();
    }
}

}  // namespace mainscreen
