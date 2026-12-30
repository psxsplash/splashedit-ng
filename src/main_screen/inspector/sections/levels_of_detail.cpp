#include "editor/lod_edit.hh"
#include "lod.hh"
#include "main_screen/inspector/sections/sections.h"

namespace mainscreen {

// Under everything else, as Shine is: the simpler meshes an object is drawn with
// from farther away. Rows are named obj.lod.<level>.<field> for scripted checks.
void lodSection(ObjectInspector& cx, float& bottom) {
    auto& st = cx.st;
    auto& doc = cx.doc;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& path = cx.path;
    auto& row = cx.row;
    if (!o->mesh || (o->mesh->mesh.empty() && o->mesh->lods.empty()) || o->terrain) return;
    // Copies: an edit below replaces the object's.
    const std::vector<splash::LodLevel> lods = o->mesh->lods;
    const std::string model = o->mesh->mesh;
    y = bottom + space::md;
    cx.top = y;
    cx.fold(section("s_lod", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::layers, kind::mesh, "Levels of detail",
                    true, true, false));
    y += 34 + space::xs;

    const auto editLevel = [&](size_t i, const std::function<void(splash::LodLevel&)>& fn) {
        doc.edit(path, [&](splash::Object& ob) {
            if (ob.mesh && i < ob.mesh->lods.size()) fn(ob.mesh->lods[i]);
        });
    };
    const float farthest = std::floor(splash::lodFarthest(doc.scene().settings.gteScaling));
    std::string line = "lods: " + o->name;
    std::optional<size_t> remove;
    for (size_t i = 0; i < lods.size(); i++) {
        const splash::LodLevel& l = lods[i];
        const std::string n = "lod." + std::to_string(i + 1);
        const editor::MeshInfo* mi = doc.mesh(l.mesh);
        const bool ok = mi && mi->status == editor::AssetStatus::Ok;
        const std::string tris = ok ? std::to_string(mi->triangles) + " tris" : std::string("missing");
        ImRect mr = row(
            ("l" + n).c_str(), ("Level " + std::to_string(i + 1)).c_str(),
            "The mesh drawn in place of the model from this distance on: any mesh of the project, with the object's "
            "materials in the same order. Import a simpler model of your own to have it in the list.");
        const ImRect bin(ImVec2(mr.Max.x - size::field, mr.Min.y), mr.Max);
        mr.Max.x -= size::field + space::xs;
        nameRect("obj." + n + ".mesh", mr);
        std::vector<std::string> meshes;
        for (const editor::AssetEntry& e : st.assets.index().entries())
            if (e.type == editor::AssetType::Mesh && e.path != model) meshes.push_back(e.path);
        std::vector<const char*> items;
        int cur = -1;
        for (size_t k = 0; k < meshes.size(); k++) {
            if (meshes[k] == l.mesh) cur = int(k);
            items.push_back(meshes[k].c_str());
        }
        const std::string shown = (l.mesh.empty() ? std::string("None") : fileName(l.mesh)) + "  \xc2\xb7  " + tris;
        const int pick =
            dropdownMenu(("obj." + n + ".mesh").c_str(), mr, ok ? nullptr : icon::warning, shown.c_str(), items, cur);
        if (pick >= 0 && pick != cur) {
            editLevel(i, [&](splash::LodLevel& e) { e.mesh = meshes[size_t(pick)]; });
            doc.refreshAssets({meshes[size_t(pick)]});
            break;
        }
        nameRect("obj." + n + ".remove", bin);
        if (iconButton((n + ".remove").c_str(), bin, icon::trash, false, "Remove this level")) remove = i;
        cx.number(
            (n + ".from").c_str(), "From",
            "How far the camera has to be from the object for this level, in metres to the nearest side of its bounds.",
            l.from, "m", ("lodfrom" + std::to_string(i)).c_str(), 0.1f, farthest, [i](splash::Object& ob, float v) {
                if (ob.mesh && i < ob.mesh->lods.size()) ob.mesh->lods[i].from = v;
            });
        const ImRect tr = row(
            ("l" + n + ".flat").c_str(), "No texture",
            "Draws each material in the average colour of its texture. An untextured triangle is quicker to draw and "
            "takes less of the primitive buffer.");
        const ImRect sw(ImVec2(tr.Min.x, tr.GetCenter().y - 8), ImVec2(tr.Min.x + 30, tr.GetCenter().y + 8));
        nameRect("obj." + n + ".flat", sw);
        if (toggle((n + ".flat").c_str(), sw, l.untextured)) {
            editLevel(i, [](splash::LodLevel& e) { e.untextured = !e.untextured; });
            break;
        }
        line += " | " + l.mesh + " from " + fmtShort(l.from) + " " + tris + (l.untextured ? " untextured" : "");
        const float before = i == 0 ? 0.f : lods[i - 1].from;
        if (!(l.from > before))
            namedCaption(cx.dl, cx.f, x0, x1, y, "obj." + n + ".order",
                         "Has to start farther away than the level before it.", color::bad);
    }
    if (remove) {
        const size_t i = *remove;
        doc.edit(path, [i](splash::Object& ob) {
            if (ob.mesh && i < ob.mesh->lods.size()) ob.mesh->lods.erase(ob.mesh->lods.begin() + ptrdiff_t(i));
        });
    }
    if (o->mesh) {
        const splash::MeshComponent& now = *o->mesh;
        cx.number(
            "lodhide", "Hide from",
            "From this distance on the object is not drawn at all. 0 always draws it. The Scene view keeps showing it.",
            now.lodHideFrom, "m", "lodhide", 0, farthest, [](splash::Object& ob, float v) {
                if (ob.mesh) ob.mesh->lodHideFrom = v;
            });
        if (now.lodHideFrom > 0 && !now.lods.empty() && !(now.lodHideFrom > now.lods.back().from))
            namedCaption(cx.dl, cx.f, x0, x1, y, "obj.lodhide.order",
                         "It would be hidden before its last level starts.", color::bad);
        line += " | hide " + fmtShort(now.lodHideFrom);
        const std::string blocked = editor::lodBlocker(doc, path);
        if (blocked.empty()) {
            const ImVec2 at(x0 + space::sm, y + space::xs);
            const float bw = buttonWidth(icon::wand, "Make a simpler one");
            nameRect("obj.lodmake", ImRect(at, at + ImVec2(bw, size::field)));
            if (button("obj.lodmake", at, icon::wand, "Make a simpler one", ButtonKind::Secondary, nullptr,
                       "Adds a level with half the triangles of the last one, made from the model and saved in the "
                       "project's lods folder. "
                       "Make it again after changing the model.")) {
                const std::string why = editor::addSimplerLevel(doc, path);
                if (!why.empty()) notify(st, why, true);
            }
            y += size::field + space::md;
        } else {
            namedCaption(cx.dl, cx.f, x0, x1, y, "obj.lodblocked", blocked, color::textDim);
        }
        const auto fixedCamera = [&] {
            const std::vector<splash::FlatObject> flat = splash::flatten(doc.scene());
            return std::any_of(flat.begin(), flat.end(), [](const splash::FlatObject& fo) {
                return fo.activeInHierarchy && fo.object->fixedCamera;
            });
        };
        if ((!now.lods.empty() || now.lodHideFrom > 0) && fixedCamera())
            namedCaption(cx.dl, cx.f, x0, x1, y, "obj.lodfixed", "Left out of the export: the scene has Fixed cameras.",
                         color::warn);
    }
    cx.report("lods", line);
    cx.sectionEnd(cx.top);
    bottom = y - space::md;
}

}  // namespace mainscreen
