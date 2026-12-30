#include "main_screen/inspector/sections/sections.h"

namespace mainscreen {

void terrainSection(ObjectInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& path = cx.path;
    auto& lw = cx.lw;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& sectionEnd = cx.sectionEnd;
    auto& report = cx.report;
    auto& compSection = cx.compSection;
    auto& number = cx.number;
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
                const ImRect fr =
                    row("ltdata", "Data file", "Where the height grid and painted layers are saved, with the scene.");
                nameRect("obj.tdata", fr);
                text(dl, ImVec2(fr.Min.x, centerY(f.regular, type::body, fr.Min.y, fr.Max.y)), f.regular, type::body,
                     color::textDim, tc.data.c_str());
            }
            number("tsizex", "Size X", "Width of the terrain along X, centred on the object.", tc.sizeX, "m", "tsizex",
                   0.5f, 4000.f, [](splash::Object& ob, float v) {
                       if (ob.terrain) ob.terrain->sizeX = v;
                   });
            number("tsizez", "Size Z", "Depth of the terrain along Z, centred on the object.", tc.sizeZ, "m", "tsizez",
                   0.5f, 4000.f, [](splash::Object& ob, float v) {
                       if (ob.terrain) ob.terrain->sizeZ = v;
                   });
            {
                // Resolution: changing it resamples the heights and layers (one undo step).
                const ImRect fr = row(
                    "ltres", "Resolution",
                    tc.asMesh ? "Cells per side, 1 to 64. Two triangles a cell; changing it resamples the heights."
                              : "Cells per side: 16, or 32 to 256 in steps of 32. Changing it resamples the heights.");
                nameRect("obj.tres", fr);
                float nv = float(tc.resolution);
                const std::string shown = std::to_string(tc.resolution);
                const FieldEdit fe = numberField("tres", fr, shown.c_str(), "cells", 0, nullptr, &nv, true);
                if (fe.changed && editableHere) editor::setTerrainResolution(doc, path, int(std::lround(nv)));
                if (fe.done) doc.endMerge();
            }
            number(
                "ttile", "Texture repeat",
                tc.asMesh ? "The layer textures repeat every this many cells."
                          : "The layer textures repeat every this many cells: 1, 2, 4, 8 or 16.",
                float(tc.tileCells), "cells", "ttile", 1, tc.asMesh ? 256.f : 16.f,
                [](splash::Object& ob, float v) {
                    if (ob.terrain) ob.terrain->tileCells = editor::terrainTileCells(*ob.terrain, int(std::lround(v)));
                },
                0);
            if (!tc.asMesh)
                number(
                    "tdetail", "Detail distance",
                    "Ground this many cells around the camera is drawn at full detail, 12 to 64; farther out the cells "
                    "double in size, "
                    "again and again. More costs triangles.",
                    float(tc.detailCells), "cells", "tdetail", 12, 64,
                    [](splash::Object& ob, float v) {
                        if (ob.terrain) ob.terrain->detailCells = int(std::lround(v));
                    },
                    0);
            cx.toggleRow("ttasmesh", "Export as a mesh",
                         "Off, the console keeps the height grid and builds the ground around the camera every frame. "
                         "On, every triangle is "
                         "exported and drawn: far more RAM, 64 cells a side at most. For a small terrain that is "
                         "rotated, shiny or lit by "
                         "lights that change in the game.",
                         tc.asMesh, [](splash::Object& ob) {
                             if (ob.terrain) ob.terrain->asMesh = !ob.terrain->asMesh;
                         });
            const std::optional<splash::ExportResult>& res = st.live.result();
            // How the last export wrote it: from its grid, or as a mesh and why.
            const splash::ExportStats::TerrainInfo* grid = nullptr;
            std::string asMeshWhy;
            if (res && res->ok()) {
                const std::vector<splash::FlatObject> flat = splash::flatten(doc.scene());
                int at = 0;
                while (at < int(flat.size()) && flat[size_t(at)].object != doc.object(path)) at++;
                for (const splash::ExportStats::TerrainInfo& t : res->stats.terrains)
                    if (t.object == at) grid = &t;
                for (const splash::ExportStats::TerrainMesh& t : res->stats.terrainMeshes)
                    if (t.object == at)
                        asMeshWhy = "Exported as a mesh, which costs far more RAM and time to draw: " + t.why;
            }
            const bool mesh = tc.asMesh || !asMeshWhy.empty();
            // What it costs: triangles, stream regions, and the measured frame rate.
            const int tris = splash::terrainTriangles(tc);
            int regions = -1;
            if (mesh && res && res->ok() && doc.scene().settings.streamWorld) {
                // Regions whose ground box meets this terrain's footprint.
                regions = 0;
                const float gte = doc.scene().settings.gteScaling > 0 ? doc.scene().settings.gteScaling : 100.f;
                for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
                    if (fo.object == doc.object(path)) {
                        float mnx = 1e30f, mnz = 1e30f, mxx = -1e30f, mxz = -1e30f;
                        for (int k = 0; k < 4; k++) {
                            const splash::Vec3 c = fo.localToWorld.point(
                                {(k & 1 ? 0.5f : -0.5f) * tc.sizeX, 0, (k & 2 ? 0.5f : -0.5f) * tc.sizeZ});
                            mnx = std::min(mnx, c.x), mxx = std::max(mxx, c.x), mnz = std::min(mnz, c.z),
                            mxz = std::max(mxz, c.z);
                        }
                        for (const auto& b : res->stats.streamRegionBounds) {
                            const float x0r = b[0] * gte / 4096.f, z0r = b[1] * gte / 4096.f, x1r = b[2] * gte / 4096.f,
                                        z1r = b[3] * gte / 4096.f;
                            if (x1r > mnx && x0r < mxx && z1r > mnz && z0r < mxz) regions++;
                        }
                    }
            }
            std::string info = mesh ? editor::terrainInfoLine(tris, regions)
                                    : editor::terrainGridLine(grid ? int(grid->bytes) : -1, grid ? grid->quads : 0);
            if (mesh && regions < 0)
                info += doc.scene().settings.streamWorld ? "" : " (not streamed: World streaming is off)";
            if (!info.empty()) caption(info + ".", color::textDim, "obj.tinfo");
            if (mesh && tc.resolution >= 48)
                caption(
                    "Measured on a 100 m terrain in Redux with all of it in view: 64 x 64 cells ran at about 12 fps, "
                    "32 x 32 at about 24 fps.",
                    color::warn, "obj.tfps");
            const float cellX = tc.sizeX / float(tc.resolution), cellZ = tc.sizeZ / float(tc.resolution);
            std::vector<std::string> warns;
            if (!asMeshWhy.empty()) warns.push_back(asMeshWhy + ".");
            if (mesh && std::min(cellX, cellZ) < 0.5f)
                warns.push_back(
                    "Cells are " + fmtShort(cellX, 2) + " x " + fmtShort(cellZ, 2) +
                    " m, under 0.5 m: that spends triangles on detail the PS1 cannot show. Lower the resolution.");
            if (mesh && tris > int(splash::kVisibleTriangleGuide))
                warns.push_back(std::to_string(tris) + " triangles is over the " +
                                std::to_string(splash::kVisibleTriangleGuide) +
                                " a frame can draw at 30 fps when the whole terrain is in view.");
            if (mesh && res && res->ok()) {
                const splash::Budget ram = splash::ramBudget(res->stats);
                // Is this terrain the scene's biggest triangle source?
                int biggestOther = 0;
                std::function<void(const std::vector<splash::Object>&)> walk =
                    [&](const std::vector<splash::Object>& objs) {
                        for (const splash::Object& ob : objs) {
                            if (&ob != doc.object(path)) {
                                int t = 0;
                                if (ob.terrain)
                                    t = splash::terrainTriangles(*ob.terrain);
                                else if (ob.mesh)
                                    if (const editor::MeshInfo* mi = doc.mesh(ob.mesh->mesh);
                                        mi && mi->status == editor::AssetStatus::Ok)
                                        t = mi->triangles;
                                biggestOther = std::max(biggestOther, t);
                            }
                            walk(ob.children);
                        }
                    };
                walk(doc.scene().objects);
                if (ram.used > ram.capacity && tris >= biggestOther)
                    warns.push_back("The scene needs " + std::to_string(ram.used / 1024) + " of " +
                                    std::to_string(ram.capacity / 1024) +
                                    " KB of RAM and this terrain is its biggest triangle source: lower the resolution, "
                                    "or turn on fog "
                                    "(a shorter draw distance) with World streaming so far regions can unload.");
            }
            for (size_t i = 0; i < warns.size(); i++)
                caption(warns[i], color::warn, ("obj.twarn." + std::to_string(i)).c_str());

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
                                      "This layer's texture (the Mesh section's material). Click to pick an image; "
                                      "click the dot to paint with it.");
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
                if (slotField(st, doc, static_cast<int>(AssetSlot::Texture), path, ("tlayer." + is).c_str(),
                              ("obj.tlayer." + is).c_str(), slot, icon::grid, color::textDim,
                              tp.empty() ? "None" : fileName(tp).c_str(), meta.c_str(), int(i)))
                    pickAsset(AssetSlot::Texture, path, int(i));
                (void)mt;
            }
            if (mats.size() < size_t(splash::kTerrainMaxLayers) && editableHere) {
                float bw = 0;
                if (button("taddlayer", ImVec2(x0 + space::sm + lw, y + space::xxs), icon::plus, "Add layer",
                           ButtonKind::Secondary, &bw,
                           "A new texture layer to paint with (a new material on the Mesh)."))
                    doc.edit(path, [](splash::Object& ob) {
                        if (ob.mesh && ob.mesh->materials.size() < size_t(splash::kTerrainMaxLayers))
                            ob.mesh->materials.emplace_back();
                    });
                nameRect("obj.taddlayer", ImRect(ImVec2(x0 + space::sm + lw, y + space::xxs),
                                                 ImVec2(x0 + space::sm + lw + bw, y + size::field)));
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
            const ImRect sr =
                row("ltstrength", "Brush strength",
                    "Raise and Lower: metres a second at the centre. Smooth and Flatten: how fast they pull.");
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
            std::snprintf(buf, sizeof buf,
                          "terrain: %s res %d size %g %g tris %d hmin %.3f hmax %.3f hsum %.2f layers %s brush %d",
                          name.c_str(), tc.resolution, double(tc.sizeX), double(tc.sizeZ), tris, double(hmin),
                          double(hmax), hsum, layerCounts.c_str(), st.terrainBrush.layer);
            report("terrain", buf);
            report("terrainas", mesh ? "terrain: as a mesh"
                                     : "terrain: as a grid, detail " + std::to_string(tc.detailCells) +
                                           (grid ? ", " + std::to_string(grid->quads) + " quads a frame" : ""));
            report("terrainwarn", warns.empty() ? std::string() : "terrain: warnings " + std::to_string(warns.size()));
        }
        sectionEnd(top);
    }
}

void walkoffSection(ObjectInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& path = cx.path;
    auto& offVia = cx.offVia;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& sectionEnd = cx.sectionEnd;
    auto& commit = cx.commit;
    auto& report = cx.report;
    auto& compSection = cx.compSection;
    auto& nameVec3 = cx.nameVec3;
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
        commit(vec3Field("wsize", szr, fmtFixed(wk.size.x).c_str(), fmtFixed(wk.size.y).c_str(),
                         fmtFixed(wk.size.z).c_str(), nullptr, sz),
               "wsize", [&](splash::Object& ob) {
                   ob.walkoff->size = {std::max(0.0f, sz[0]), std::max(0.0f, sz[1]), std::max(0.0f, sz[2])};
               });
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
            const ImRect sr =
                row("lwstats", "Exported", "From the last export: the nav edges this box lets the player walk off.");
            nameRect("obj.wstats", sr);
            text(dl, ImVec2(sr.Min.x, centerY(f.regular, type::body, sr.Min.y, sr.Max.y)), f.regular, type::body, tone,
                 line.c_str());
        }
        report("walkoff",
               "walkoff: " + name + (edges >= 0 ? " edges " + std::to_string(edges) : std::string(" no export")));
        sectionEnd(top);
    }
}

void portalSection(ObjectInspector& cx) {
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
    auto& compSection = cx.compSection;
    auto& number = cx.number;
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
            auto it = std::find_if(roomNames.begin(), roomNames.end(),
                                   [&](const auto& r) { return r.first == fo.object->name; });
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
            const std::string shown = cur.empty() ? std::string("None")
                                      : at < 0    ? cur + "  (no such Room)"
                                                  : labels[size_t(at)];
            const std::string lid = std::string("l") + id;
            const ImRect rr = row(lid.c_str(), label, tip);
            nameRect(std::string("obj.") + id, rr);
            const int pick = dropdownMenu(id, rr, icon::layoutTemplate, shown.c_str(), items, at);
            if (pick >= 0) {
                const std::string name = pick == 0 ? std::string() : roomNames[size_t(pick) - 1].first;
                doc.edit(path, [name, isA](splash::Object& ob) { (isA ? ob.portal->roomA : ob.portal->roomB) = name; });
            }
        };
        roomPicker("pa", "Room A", "One side of the opening. The camera in either room sees into the other through it.",
                   pc.roomA, true);
        roomPicker("pb", "Room B", "The other side. The viewport's arrow points from Room A into Room B.", pc.roomB,
                   false);
        number("pw", "Width", "The opening's width along the object's X axis, before scale.", pc.width, "m", "pw",
               0.01f, 1000, [](splash::Object& ob, float v) { ob.portal->width = v; });
        number("ph", "Height", "The opening's height along the object's Y axis, before scale.", pc.height, "m", "ph",
               0.01f, 1000, [](splash::Object& ob, float v) { ob.portal->height = v; });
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
        report("portal", "portal: " + o->name + " a=" + pc.roomA + (roomOff(pc.roomA) ? "(off)" : "") +
                             " b=" + pc.roomB + (roomOff(pc.roomB) ? "(off)" : "") + dims +
                             (problems ? " problems " + std::to_string(problems) : std::string()));
        sectionEnd(top);
    }
}

}  // namespace mainscreen
