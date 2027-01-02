#include "main_screen/inspector/sections/sections.h"

namespace mainscreen {

void meshSection(ObjectInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& r = cx.r;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& path = cx.path;
    auto& lw = cx.lw;
    auto& folded = cx.folded;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& fold = cx.fold;
    auto& sectionEnd = cx.sectionEnd;
    auto& card = cx.card;
    auto& fileCard = cx.fileCard;
    auto& commit = cx.commit;
    auto& menuOf = cx.menuOf;
    auto& report = cx.report;
    std::string& meshColLine = *cx.meshColLine;
    std::string& materialLines = *cx.materialLines;
    std::string& uvOffLine = *cx.uvOffLine;
    std::string& texHolesLine = *cx.texHolesLine;
    std::string& flatColLine = *cx.flatColLine;
    std::string& paintLine = *cx.paintLine;
    std::string& paletteLine = *cx.paletteLine;
    auto& toggleRow = cx.toggleRow;
    auto& dimFrom = cx.dimFrom;
    if (o->mesh) {
        const splash::MeshComponent& m = *o->mesh;
        const editor::MeshInfo* mi = doc.mesh(m.mesh);
        editor::AssetStatus meshSt = mi ? mi->status : editor::AssetStatus::Missing;
        std::string tris;
        if (meshSt == editor::AssetStatus::Ok) {
            // What the console draws: a texture repeating across a face is cut into one piece per copy.
            const int exported = editor::exportedTriangles(*mi, m);
            tris = std::to_string(exported) + " tris";
            if (exported != mi->triangles) tris += " (" + std::to_string(mi->triangles) + " modelled)";
        }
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
        fold(section("s_mesh", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::box, kind::mesh, "Mesh", true, true,
                     true, menuOf(editor::ComponentKind::Mesh)));
        y += 34 + space::xs;
        if (o->terrain) {
            // A terrain draws the mesh its grid builds; its materials are the layers.
            const ImRect modelRow =
                row("lmodel", "Model", "Built from the Terrain grid below: sculpt it in the Scene view.");
            const std::string tt = std::to_string(splash::terrainTriangles(*o->terrain)) + " tris";
            slotField(st, doc, -1, path, "model", nullptr, modelRow, icon::layers, kind::terrain, "Terrain grid",
                      tt.c_str());
            st.modelField = ImRect();
            st.modelFieldPath = path;
        } else {
            const ImRect modelRow = row("lmodel", "Model",
                                        "The 3D model to draw. Click to pick a .glb, .gltf, .fbx, .obj or .blend file "
                                        "(.blend needs Blender installed), or drop one here.");
            bool pickModel = slotField(st, doc, -1, path, "model", "obj.model", modelRow, icon::box,
                                       meshSt == editor::AssetStatus::Ok ? kind::mesh : color::warn, modelName.c_str(),
                                       tris.empty() ? nullptr : tris.c_str());
            st.modelField = folded ? ImRect() : modelRow;
            st.modelField.ClipWith(r);
            st.modelFieldPath = path;
            if (st.drop.hovering && st.modelField.Contains(st.drop.pos))
                dl->AddRect(modelRow.Min - ImVec2(1, 1), modelRow.Max + ImVec2(1, 1), color::accent, radius::field + 1,
                            0, 2.0f);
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
                if (ImGui::ColorPicker3("##matcolwheel", c,
                                        ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex |
                                            ImGuiColorEditFlags_NoAlpha))
                    doc.edit(
                        path,
                        [&](splash::Object& ob) {
                            if (!ob.mesh || i >= ob.mesh->materials.size()) return;
                            std::array<float, 4>& col = ob.mesh->materials[i].color;
                            col = {c[0], c[1], c[2], col[3]};
                        },
                        "matcol." + is);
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
                        (m.materials[i].texture.empty() ? std::string("none") : fileName(m.materials[i].texture)) +
                        " colour " + colourHex({c4[0], c4[1], c4[2]}) + " shine " +
                        (sh.texture.empty() ? std::string("none")
                                            : fileName(sh.texture) + " strength " + fmtShort(sh.strength * 100.f) +
                                                  " blend " + (sh.blend == splash::ShineBlend::Half ? "half" : "add"));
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
            const ImRect gRow =
                row(("lpalgroup." + is).c_str(), "Palette group",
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
            scriptLine(("palgroup." + o->name + "." + is).c_str(),
                       "palgroup: " + is + " " + mat.paletteGroup + " members " + std::to_string(others) + " colours " +
                           std::to_string(g.colours) + " crc " + crc);
        };
        // How material i is drawn over what is behind it (obj.blend.<i>).
        auto blendRow = [&](size_t i) {
            const std::string is = std::to_string(i);
            const int cur = int(m.materials[i].blend);
            const ImRect bRow =
                row(("lmatblend." + is).c_str(), "Blend",
                    "How this part of the model mixes with what is behind it, for water, glass or light. 50% (half) "
                    "averages the two. Add brightens what is behind it, Subtract darkens it, Add 25% adds a quarter "
                    "of the colour. A textured part blends everywhere it is drawn, or only in the colours with STP "
                    "on if its palette sets any. In a Full background bake it is drawn opaque.");
            nameRect("obj.blend." + is, bRow);
            const char* const labels[5] = {"Opaque", "50% (half)", "Add", "Subtract", "Add 25%"};
            const int pick = dropdownMenu(("obj.blend." + is).c_str(), bRow, nullptr, labels[cur],
                                          {labels[0], labels[1], labels[2], labels[3], labels[4]}, cur);
            if (pick >= 0 && pick != cur)
                doc.edit(path, [&](splash::Object& ob) {
                    if (ob.mesh && i < ob.mesh->materials.size()) ob.mesh->materials[i].blend = splash::Blend(pick);
                });
        };
        if (nMat <= 1) {
            const ImRect texRow =
                row("ltex", "Texture",
                    "Image painted on the model. Click to pick an image. Converted to PS1 colours on export.");
            nameRect("obj.texture", texRow);
            if (slotField(st, doc, static_cast<int>(AssetSlot::Texture), path, "texture", "obj.texture", texRow,
                          icon::grid, texSt != editor::AssetStatus::Ok || to4 ? color::warn : color::textDim,
                          texName.c_str(), texMeta.c_str(), 0) |
                fileCard("fixtex", texSt, texPath, ti ? ti->error : std::string()))
                pickAsset(AssetSlot::Texture, path, 0);
            if (nMat == 1 && texPath.empty()) matColour(0);
            if (nMat == 1 && !texPath.empty()) palGroup(0);
            if (nMat == 1) blendRow(0);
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
                const editor::AssetStatus mSt = mt           ? mt->status
                                                : tp.empty() ? editor::AssetStatus::Ok
                                                             : editor::AssetStatus::Missing;
                std::string meta = mt && mt->status == editor::AssetStatus::Ok
                                       ? std::to_string(mt->width) + " x " + std::to_string(mt->height)
                                       : std::string();
                const std::string label = "Material " + std::to_string(i + 1);
                const ImRect texRow = row(("ltex." + is).c_str(), label.c_str(),
                                          "Image painted on this part of the model. Click to pick an image, or drop "
                                          "one here. Converted to PS1 colours on export.");
                nameRect("obj.texture." + is, texRow);
                if (slotField(st, doc, static_cast<int>(AssetSlot::Texture), path, ("texture." + is).c_str(),
                              ("obj.texture." + is).c_str(), texRow, icon::grid,
                              mSt != editor::AssetStatus::Ok || to4 ? color::warn : color::textDim,
                              tp.empty() ? "None" : fileName(tp).c_str(), meta.empty() ? nullptr : meta.c_str(),
                              int(i)) |
                    fileCard(("fixtex." + is).c_str(), mSt, tp, mt ? mt->error : std::string()))
                    pickAsset(AssetSlot::Texture, path, int(i));
                if (tp.empty())
                    matColour(i);
                else {
                    // The depth this material's texture exports at: the object's unless set here.
                    const std::optional<splash::BitDepth> own = m.materials[i].bitDepth;
                    const std::string objLabel = std::string("Object (") + bppLabel(m.bitDepth) + ")";
                    const splash::BitDepth depths[3] = {splash::BitDepth::Bpp4, splash::BitDepth::Bpp8,
                                                        splash::BitDepth::Bpp16};
                    const int dCur =
                        own ? 1 + int(std::find(std::begin(depths), std::end(depths), *own) - std::begin(depths)) : 0;
                    const ImRect dRow =
                        row(("lmatdepth." + is).c_str(), "Depth",
                            "Bit depth of this material's texture. Object uses the object's; one image at two depths "
                            "takes VRAM twice.");
                    nameRect("obj.matdepth." + is, dRow);
                    const int dPick = dropdownMenu(("obj.matdepth." + is).c_str(), dRow, nullptr,
                                                   own ? bppLabel(*own) : objLabel.c_str(),
                                                   {objLabel.c_str(), "4 bpp", "8 bpp", "16 bpp"}, dCur);
                    if (dPick >= 0)
                        doc.edit(path, [&](splash::Object& ob) {
                            if (!ob.mesh || i >= ob.mesh->materials.size()) return;
                            ob.mesh->materials[i].bitDepth =
                                dPick == 0 ? std::nullopt : std::optional<splash::BitDepth>(depths[dPick - 1]);
                        });
                    palGroup(i);
                    if (mSt != editor::AssetStatus::Missing)
                        y += textureKeyRow(dl, x0 + space::sm, x1 - space::sm, y, doc, tp, "obj.texkey." + is);
                }
                blendRow(i);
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
            std::string body =
                n == 1 ? one + " has " + std::to_string(most) + (most == 1 ? " colour" : " colours") + " and takes " +
                             fmtKB(cur) + " of VRAM. At 4 bpp it keeps every colour and takes " + fmtKB(at4) + "."
                       : "The " + std::to_string(n) + " textures have at most " + std::to_string(most) +
                             (most == 1 ? " colour" : " colours") + " each and take " + fmtKB(cur) +
                             " of VRAM together. At 4 bpp they keep every colour and take " + fmtKB(at4) + ".";
            if (card("fix4bpp", n == 1 ? "Texture could be 4 bpp" : "Textures could be 4 bpp", body,
                     "Convert to 4 bpp"))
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
            y += texturePreview(st.texPreview, dl, x0 + space::sm, x1 - space::sm, y, doc, texPath, depth0, holes,
                                sharedPal0, sharedPal0.empty()) +
                 space::sm;
            if (holes) {
                // Word-wrapped to the inspector's width.
                const char* const msg =
                    "Texels under half alpha are see-through on the console. At 4 and 8 bpp this costs one palette "
                    "colour.";
                const float wrapW = x1 - space::sm - (x0 + space::sm);
                std::vector<std::string> rows(1);
                std::string rest = msg;
                while (!rest.empty()) {
                    const size_t sp = rest.find(' ');
                    const std::string word = rest.substr(0, sp);
                    rest = sp == std::string::npos ? std::string() : rest.substr(sp + 1);
                    const std::string tryRow = rows.back().empty() ? word : rows.back() + " " + word;
                    if (!rows.back().empty() && measure(f.regular, type::caption, tryRow.c_str()).x > wrapW)
                        rows.push_back(word);
                    else
                        rows.back() = tryRow;
                }
                const float top = y;
                float w = 0;
                for (const std::string& r : rows) {
                    text(dl, ImVec2(x0 + space::sm, y + space::xxs), f.regular, type::caption, color::textDim,
                         r.c_str());
                    w = std::max(w, measure(f.regular, type::caption, r.c_str()).x);
                    y += 16;
                }
                nameRect("obj.texholes", ImRect(ImVec2(x0 + space::sm, top), ImVec2(x0 + space::sm + w, y)));
                y += space::sm;
            }
        }
        if (nMat <= 1 && !folded && !texPath.empty() &&
            (texSt == editor::AssetStatus::Ok || !editor::textureSettings(doc, texPath).error.empty()))
            y += textureKeyRow(dl, x0 + space::sm, x1 - space::sm, y, doc, texPath, "obj.texkey", &st.texPreview);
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
                                         "The part of the model a cutscene's UV offset track scrolls, by its texture. "
                                         "Parts sharing an image scroll together.");
                nameRect("obj.uvoff", uvRow);
                const int pick = dropdownMenu("obj.uvoff", uvRow, icon::grid,
                                              valid ? labels[size_t(cur)].c_str() : "Nothing", items, valid ? cur : -1);
                if (pick >= 0 && pick != cur)
                    doc.edit(path, [pick](splash::Object& ob) { ob.mesh->uvOffsetMaterial = pick; });
                if (!valid) {
                    const std::string warn = "Texture " + std::to_string(cur) + " does not exist, so nothing scrolls.";
                    const ImVec2 at(x0 + space::sm, y + space::xxs);
                    text(dl, at, f.regular, type::caption, color::warn, warn.c_str());
                    nameRect("obj.uvoff.warn", ImRect(at, at + measure(f.regular, type::caption, warn.c_str())));
                    y += 16 + space::sm;
                }
                std::string ml;
                for (size_t i : splash::uvOffsetMaterials(m, cur)) ml += (ml.empty() ? "" : ",") + std::to_string(i);
                uvOffLine =
                    "uvoffset: " + std::to_string(cur) + " materials " + (ml.empty() ? std::string("none") : ml);
            }
        }
        // The object's texture depth; a material's own Depth row overrides it.
        {
            const splash::BitDepth depths[3] = {splash::BitDepth::Bpp4, splash::BitDepth::Bpp8,
                                                splash::BitDepth::Bpp16};
            const int dCur = (int)(std::find(std::begin(depths), std::end(depths), m.bitDepth) - std::begin(depths));
            const ImRect bppRow =
                row("lbpp", "Bit depth", "Colours the textures keep in VRAM. 4 bpp costs a quarter of 16 bpp.");
            nameRect("obj.bpp", bppRow);  // its items are obj.bpp/<label>
            const int dPick =
                dropdownMenu("obj.bpp", bppRow, nullptr, bppLabel(m.bitDepth), {"4 bpp", "8 bpp", "16 bpp"}, dCur);
            if (dPick >= 0 && depths[dPick] != m.bitDepth)
                doc.edit(path, [d = depths[dPick]](splash::Object& ob) { ob.mesh->bitDepth = d; });
        }
        // Menu order follows the labels' enum: Baked vertex, Flat, Mesh colours, Painted.
        const splash::VertexColorMode modes[4] = {splash::VertexColorMode::Baked, splash::VertexColorMode::Flat,
                                                  splash::VertexColorMode::Mesh, splash::VertexColorMode::Painted};
        int curMode = (int)(std::find(std::begin(modes), std::end(modes), m.vertexColors) - std::begin(modes));
        const ImRect lightRow = row("llight", "Lighting",
                                    "How light reaches this mesh. Baked vertex lighting costs nothing at runtime. "
                                    "Painted uses the colours painted with "
                                    "the Scene view's Paint tool (B).");
        nameRect("obj.lighting", lightRow);  // its items are lighting/<label>
        int pickMode = dropdownMenu("lighting", lightRow, icon::sun, lightingLabel(m.vertexColors),
                                    {"Baked vertex", "Flat", "Mesh colours", "Painted"}, curMode);
        if (pickMode >= 0 && modes[pickMode] != m.vertexColors) {
            // Painted starts from what the mesh shows now when it has no layer that fits.
            if (modes[pickMode] == splash::VertexColorMode::Painted)
                editor::setPaintedMode(doc, path);
            else
                doc.edit(path, [&](splash::Object& ob) { ob.mesh->vertexColors = modes[pickMode]; });
        }
        // Flat lighting's one colour, from a colour well and its picker (named
        // obj.flatcolor and obj.flatcolorpick, as the material Colour row); a drag is one undo step.
        if (m.vertexColors == splash::VertexColorMode::Flat) {
            const std::array<float, 3> fc{m.flatColor[0] / 255.f, m.flatColor[1] / 255.f, m.flatColor[2] / 255.f};
            const ImRect fcRow =
                row("lflatcol", "Flat colour", "The colour every vertex of this mesh gets on the console.");
            nameRect("obj.flatcolor", fcRow);
            auto setFlat = [&](const std::array<float, 3>& c) {
                return [c](splash::Object& ob) {
                    if (!ob.mesh) return;
                    for (int k = 0; k < 3; k++)
                        ob.mesh->flatColor[k] = uint8_t(std::lround(std::clamp(c[k], 0.f, 1.f) * 255));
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
                if (ImGui::ColorPicker3("##flatcolwheel", c,
                                        ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex |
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
            std::string body =
                modelName + " has no vertex colours, so it shows flat grey (127, 127, 127) on the console.";
            if (card("fixmeshcol", "No mesh colours", body, "Use baked lighting"))
                doc.edit(path, [](splash::Object& ob) { ob.mesh->vertexColors = splash::VertexColorMode::Baked; });
        }
        // The painted layer (#199): a warning when it does not fit the mesh,
        // and while there is one, a row to drop it. Only drawn for a painted
        // mesh, so the rows below stay where they were on any other.
        if (doc.paintMismatch(m)) {
            const std::string body = m.paint.empty()
                                         ? "Nothing is painted on this mesh yet, so it exports baked lighting."
                                         : modelName + " has a different number of vertices than were painted (" +
                                               std::to_string(m.paint.size()) + "), so it exports baked lighting.";
            if (card("fixpaint", "Painted colours do not fit", body, "Use baked lighting"))
                editor::clearPaint(doc, path);
        }
        if (!m.paint.empty()) {
            const ImRect pr =
                row("lpaint", "Painted colours",
                    "Vertex colours painted with the Scene view's Paint tool (B). Painted lighting exports them. "
                    "Clear paint removes them; a Painted mesh goes back to Baked vertex lighting.");
            const std::string n = std::to_string(m.paint.size()) + " vertices";
            text(dl, ImVec2(pr.Min.x, pr.Min.y + (pr.GetHeight() - type::caption) / 2 - 1), f.regular, type::caption,
                 color::textDim, n.c_str());
            const float bw = buttonWidth(icon::trash, "Clear paint");
            if (button("obj.clearpaint", ImVec2(pr.Max.x - bw, pr.Min.y + (pr.GetHeight() - size::field - 6) / 2),
                       icon::trash, "Clear paint", ButtonKind::Secondary))
                editor::clearPaint(doc, path);
        }
        paintLine = "paint: " + o->name + " " + lightingLabel(m.vertexColors) + " layer " +
                    std::to_string(m.paint.size()) + (doc.paintMismatch(m) ? " mismatch" : "");
        // What the runtime lights do to this mesh on the console; they leave skinned ones out.
        if (!o->skin) {
            const splash::DynamicLighting lights[4] = {splash::DynamicLighting::Auto, splash::DynamicLighting::On,
                                                       splash::DynamicLighting::Off, splash::DynamicLighting::Smooth};
            const char* const names[4] = {"Auto", "On", "Off", "Smooth"};
            const int cur =
                int(std::find(std::begin(lights), std::end(lights), m.dynamicLighting) - std::begin(lights));
            const ImRect rtRow =
                row("ldynlight", "Runtime lighting",
                    "Lighting by runtime lights on the console. Auto lights the mesh if one's range reaches it, each "
                    "triangle in one shade. Smooth lights every vertex, for big triangles and round shapes, and costs "
                    "more.");
            nameRect("obj.dynlight", rtRow);  // its items are obj.dynlight/<label>
            const int pick =
                dropdownMenu("obj.dynlight", rtRow, nullptr, names[cur], {"Auto", "On", "Off", "Smooth"}, cur);
            if (pick >= 0 && pick != cur)
                doc.edit(path, [d = lights[pick]](splash::Object& ob) { ob.mesh->dynamicLighting = d; });
        }
        // Smoothed normals feed baked vertex lighting and Smooth runtime lighting.
        const bool smoothUsed = m.vertexColors == splash::VertexColorMode::Baked ||
                                (m.dynamicLighting == splash::DynamicLighting::Smooth && !o->skin);
        const float smoothTop = y;
        toggleRow("smooth", "Smooth normals",
                  smoothUsed ? "Lights the surface as if it were smoothly curved, instead of shading each face flat. "
                               "Off keeps the model's own normals, for hard edges."
                             : "Not used: only Baked vertex lighting and Smooth runtime lighting use it.",
                  m.smoothNormals, [](splash::Object& ob) { ob.mesh->smoothNormals = !ob.mesh->smoothNormals; });
        if (!smoothUsed) dimFrom(smoothTop);
        // Drawn turned to the camera (core/facing.hh); the scene view turns it too.
        {
            const std::string why = splash::facingProblem(*o);
            const std::string tip = why.empty() ? "Draws the mesh turned to the camera, so a flat picture of a tree or "
                                                  "a coin does for a round one. Upright "
                                                  "turns it left and right only, for things that stand. Full also "
                                                  "follows the camera's tilt. The mesh's "
                                                  "front is its +Z side. Its tilt and roll stay; its Y rotation does "
                                                  "not show, but scripts still see it."
                                                : "Not used: " + why + " does not turn to the camera on the console.";
            const char* const names[3] = {"Off", "Upright", "Full"};
            const float faceTop = y;
            const ImRect faceRow = row("lfacing", "Face camera", tip.c_str());
            nameRect("obj.facing", faceRow);
            const int pick = dropdownMenu("obj.facing", faceRow, nullptr, names[int(m.facing)],
                                          {"Off", "Upright", "Full"}, int(m.facing));
            if (pick >= 0 && pick != int(m.facing))
                doc.edit(path, [pick](splash::Object& ob) { ob.mesh->facing = splash::Facing(pick); });
            if (!why.empty()) dimFrom(faceTop);
        }
        // A shadow on the floor under the object (core/shadow.hh), drawn
        // by the console and previewed in the scene view.
        {
            const bool blob = m.shadow == splash::ShadowMode::Blob, casts = m.shadow != splash::ShadowMode::Off;
            const ImRect shRow = row(
                "lshadow", "Shadow",
                "Drawn on the console, on the nav floor under this object, or under its bounds when there is none. It "
                "fades "
                "as the object rises and is gone 2.5 m up. Blob is a soft dark disc. Silhouette is the object's own "
                "shape, "
                "thrown away from the runtime point lights near it, else from the strongest directional light; it "
                "draws "
                "the object's triangles a second time, flat, and does not show on a shiny or semi-transparent floor. "
                "At most 32 per scene.");
            nameRect("obj.shadow", shRow);
            const int shPick = dropdownMenu("obj.shadow", shRow, nullptr, kShadowNames[int(m.shadow)],
                                            {"Off", "Blob", "Silhouette"}, int(m.shadow));
            if (shPick >= 0 && shPick != int(m.shadow)) {
                const float size = shPick == 1 ? blobShadowSize(doc, *o) : m.shadowSize;
                doc.edit(path, [shPick, size](splash::Object& ob) {
                    ob.mesh->shadow = splash::ShadowMode(shPick);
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
            }
            if (casts) {
                float dv = m.shadowDarkness;
                const ImRect darkRow =
                    row("lshdark", "Darkness",
                        blob ? "How much the blob darkens the floor at its centre: 0 leaves it as it is, 100 "
                               "turns it black. The console subtracts this from the floor's colour, fading "
                               "to nothing at the rim."
                             : "How much the shadow darkens the floor: 0 leaves it as it is, 100 turns it "
                               "black. The console subtracts this from the floor's colour.");
                nameRect("obj.shadowdark", darkRow);
                commit(numberField("shdark", darkRow, fmtShort(m.shadowDarkness).c_str(), "%", 0, nullptr, &dv),
                       "shdark", [&](splash::Object& ob) { ob.mesh->shadowDarkness = splash::clampv(dv, 0.f, 100.f); });
            }
            report("shadow", blob ? "shadow: blob size " + fmtShort(m.shadowSize) + " darkness " +
                                        fmtShort(m.shadowDarkness) + " " + o->name
                             : casts ? "shadow: silhouette darkness " + fmtShort(m.shadowDarkness) + " " + o->name
                                     : std::string());
        }
        // Only asked once the scene has a Fixed camera to bake it into.
        if (sceneHasFixedCamera(doc.scene().objects))
            toggleRow("keep3d", "Keep 3D in fixed cameras",
                      "Off, a static mesh is baked into each Fixed camera's background and not drawn while one shows. "
                      "On, it stays "
                      "3D there (it moves, or must sort with the characters around it).",
                      m.keep3dInFixedCameras,
                      [](splash::Object& ob) { ob.mesh->keep3dInFixedCameras = !ob.mesh->keep3dInFixedCameras; });
        toggleRow("hidden", "Hidden",
                  "On, the object is not drawn and has no shadow, but it still collides, triggers and runs its script: "
                  "an invisible "
                  "wall. Scripts can switch it with Entity.SetVisible. The Scene view shows its box.",
                  m.hidden, [](splash::Object& ob) { ob.mesh->hidden = !ob.mesh->hidden; });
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
                    if (d == depth0)
                        same = true;
                    else if (d == splash::BitDepth::Bpp16)
                        at16 = true;
                    else
                        other = true;
                }
                if (same)
                    users.sameDepth++;
                else if (at16)
                    users.at16++;
                else if (other)
                    users.otherDepth++;
            }
            y += texturePalette(st.texPreview, dl, x0 + space::sm, x1 - space::sm, y, doc, texPath, depth0,
                                ti && ti->holes, users) +
                 space::sm;
            paletteLine = st.texPreview.paletteShown;
        }
        sectionEnd(top);
    }
}

void shineSection(ObjectInspector& cx, const ImRect& add, float& bottom) {
    auto& st = cx.st;
    auto& doc = cx.doc;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& path = cx.path;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& fold = cx.fold;
    auto& sectionEnd = cx.sectionEnd;
    auto& fileCard = cx.fileCard;
    auto& commit = cx.commit;
    if (o->mesh && !o->mesh->materials.empty()) {
        const splash::MeshComponent& m = *o->mesh;
        const size_t nMat = m.materials.size();
        y = add.Max.y + space::md;
        top = y;
        fold(section("s_shine", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::sun, kind::mesh, "Shine", true, true,
                     false));
        y += 34 + space::xs;
        // A material's shine (splash::Shine): its reflection image, and once it
        // has one, strength and blend. `sfx` names the rows: "" with one
        // material (obj.shine, obj.shinestrength, obj.shineblend), else ".<i>";
        // `label` heads the image row.
        auto shineRows = [&](size_t i, const std::string& sfx, const char* label) {
            const splash::Shine& sh = m.materials[i].shine;
            const editor::TextureInfo* si = sh.texture.empty() ? nullptr : doc.texture(sh.texture);
            const editor::AssetStatus sSt = si                   ? si->status
                                            : sh.texture.empty() ? editor::AssetStatus::Ok
                                                                 : editor::AssetStatus::Missing;
            const std::string sMeta = si && si->status == editor::AssetStatus::Ok
                                          ? std::to_string(si->width) + " x " + std::to_string(si->height)
                                          : std::string();
            const ImRect shRow = row(
                ("lshine" + sfx).c_str(), label,
                "Reflection image for chrome, glass, wet floors or car paint. The console draws this part of the model "
                "again through it, mapped by which way each vertex faces the camera: the top of the image is what "
                "faces up, the middle what faces the camera, so the reflection slides over the surface as the camera "
                "moves. A sky or studio picture works best. Costs about one more triangle per shiny triangle.");
            nameRect("obj.shine" + sfx, shRow);
            if (slotField(st, doc, static_cast<int>(AssetSlot::ShineTexture), path, ("shine" + sfx).c_str(),
                          ("obj.shine" + sfx).c_str(), shRow, icon::grid,
                          sSt != editor::AssetStatus::Ok ? color::warn : color::textDim,
                          sh.texture.empty() ? "None" : fileName(sh.texture).c_str(),
                          sMeta.empty() ? nullptr : sMeta.c_str(), int(i)) |
                fileCard(("fixshine" + sfx).c_str(), sSt, sh.texture, si ? si->error : std::string()))
                pickAsset(AssetSlot::ShineTexture, path, int(i));
            if (sh.texture.empty()) return;
            float sv = sh.strength * 100.f;
            const ImRect strRow = row(("lshinestr" + sfx).c_str(), "Strength",
                                      "How strongly the reflection shows: 100 draws the image as it is, 0 not at all. "
                                      "With Add blending, high values wash a dark colour out to the reflection's.");
            nameRect("obj.shinestrength" + sfx, strRow);
            commit(numberField(("shinestr" + sfx).c_str(), strRow, fmtShort(sv).c_str(), "%", 0, nullptr, &sv),
                   "shinestr" + sfx, [&](splash::Object& ob) {
                       if (!ob.mesh || i >= ob.mesh->materials.size()) return;
                       ob.mesh->materials[i].shine.strength = splash::clampv(sv / 100.f, 0.f, 1.f);
                   });
            const ImRect blRow =
                row(("lshineblend" + sfx).c_str(), "Blend",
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
                        ob.mesh->materials[i].shine.blend =
                            pick == 2 ? splash::ShineBlend::Half : splash::ShineBlend::Add;
                });
        };
        for (size_t i = 0; i < nMat; i++) {
            const std::string label = nMat == 1 ? std::string("Image") : "Material " + std::to_string(i + 1);
            shineRows(i, nMat == 1 ? std::string() : "." + std::to_string(i), label.c_str());
        }
        sectionEnd(top);
        bottom = y - space::md;
    }
}

}  // namespace mainscreen
