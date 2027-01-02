#pragma once

#include "main_screen/main_screen_internal.h"

namespace mainscreen {

template <typename Row, typename Caption>
static void spriteSheetsSection(State& st, ImDrawList* dl, editor::Document& doc, float x0, float x1, float& y,
                                float lw, Row& row, Caption& caption) {
    namespace fs = std::filesystem;
    Fonts& f = fonts();
    const std::vector<splash::SpriteSheet>& sheets = doc.scene().spriteSheets;
    const float stop = y;
    const bool open = section("s_sprites", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::image, color::textDim,
                              "Sprite sheets", true, true, false);
    if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
    y += 34 + space::xs;

    // What is selected: UI state, not part of the scene or its undo.
    static int sel = 0, selAnim = 0;
    static unsigned seenLoad = ~0u;
    // The Add direction set form: open or not, its fields, why Create refused.
    static bool dirForm = false;
    static editor::DirectionSetSpec dirSpec;
    static std::string dirMsg;
    static int dirFormSheet = -1;
    if (seenLoad != doc.loadId()) {
        seenLoad = doc.loadId();
        sel = selAnim = 0;
        dirForm = false;
    }
    if (dirFormSheet != sel) {
        dirFormSheet = sel;
        dirForm = false;
        dirMsg.clear();
    }
    sel = sheets.empty() ? -1 : std::clamp(sel, 0, int(sheets.size()) - 1);

    // Texture sizes, read once per file (again after an asset refresh).
    static std::map<std::string, splash::SpriteTextureSize> sizes;
    static unsigned sizesAssets = ~0u;
    static fs::path sizesRoot;
    if (sizesAssets != doc.assetsId() || sizesRoot != doc.projectRoot()) {
        sizes.clear();
        sizesAssets = doc.assetsId();
        sizesRoot = doc.projectRoot();
    }
    auto sizeOf = [&](const splash::SpriteSheet& s) -> splash::SpriteTextureSize {
        if (s.texture.empty()) return {0, 0, "no texture"};
        auto it = sizes.find(s.texture);
        if (it == sizes.end()) {
            splash::SpriteTextureSize sz;
            try {
                const splash::Image img = splash::loadImage(doc.projectRoot() / fromUtf8(s.texture));
                sz.width = img.width;
                sz.height = img.height;
            } catch (const std::exception&) {
                sz.error = editor::textureSettings(doc, s.texture).error;
                if (sz.error.empty()) sz.error = "cannot load " + s.texture + ": pick an image that exists";
            }
            it = sizes.emplace(s.texture, sz).first;
        }
        return it->second;
    };
    auto cellsOf = [&](const splash::SpriteSheet& s) {
        const splash::SpriteTextureSize sz = sizeOf(s);
        return sz.error.empty() ? editor::spriteGrid(s, sz.width, sz.height) : editor::SpriteGrid{};
    };

    // The sheet list: a row each, click to select, trash to delete.
    const float rowH2 = 30;
    int removeSheet = -1;
    for (int i = 0; i < int(sheets.size()); i++) {
        const splash::SpriteSheet& s = sheets[size_t(i)];
        ImGui::PushID(i);
        const ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + rowH2));
        const ImRect del(ImVec2(rr.Max.x - 26, rr.Min.y + 4), ImVec2(rr.Max.x - 4, rr.Max.y - 4));
        const ImRect body(rr.Min, ImVec2(del.Min.x - 2, rr.Max.y));
        Hit h = interact("spriterow", body);
        nameRect("scene.sprite." + std::to_string(i), body);
        if (i == sel) {
            dl->AddRectFilled(rr.Min, rr.Max, color::accentSoft, radius::field);
            dl->AddRectFilled(rr.Min + ImVec2(0, 6), ImVec2(rr.Min.x + 2, rr.Max.y - 6), color::accent, 1);
        } else if (h.hover > 0) {
            dl->AddRectFilled(rr.Min, rr.Max, lerpColor(rgb(0x2a2f39, 0), color::hover, h.hover), radius::field);
        }
        const editor::SpriteGrid g = cellsOf(s);
        char meta[96];
        if (g.whole)
            std::snprintf(meta, sizeof meta, "%d x %d cells, %zu %s", g.cols, g.rows, s.anims.size(),
                          s.anims.size() == 1 ? "anim" : "anims");
        else
            std::snprintf(meta, sizeof meta, "%zu %s", s.anims.size(), s.anims.size() == 1 ? "anim" : "anims");
        const ImVec2 ms = measure(f.regular, type::caption, meta);
        const float ty = centerY(f.medium, type::body, rr.Min.y, rr.Max.y);
        ImGui::PushClipRect(rr.Min, ImVec2(del.Min.x - ms.x - space::md, rr.Max.y), true);
        text(dl, ImVec2(rr.Min.x + space::sm + 4, ty), f.medium, type::body, i == sel ? color::text : color::textDim,
             s.name.empty() ? "(no name)" : s.name.c_str());
        ImGui::PopClipRect();
        text(dl, ImVec2(del.Min.x - ms.x - space::sm, centerY(f.regular, type::caption, rr.Min.y, rr.Max.y)), f.regular,
             type::caption, g.whole || s.texture.empty() ? color::textFaint : color::warn, meta);
        nameRect("scene.sprite." + std::to_string(i) + ".delete", del);
        if (iconButton("spritedel", del, icon::trash, false, "Delete this sheet and its animations"))
            removeSheet = i;
        else if (h.clicked && sel != i) {
            sel = i;
            selAnim = 0;
        }
        ImGui::PopID();
        y += rowH2 + 2;
    }
    if (removeSheet >= 0) {
        editor::deleteSpriteSheet(doc, removeSheet);
        if (sel >= removeSheet && sel > 0) sel--;
    }

    // Add: a sheet from one of the project's images.
    {
        const std::vector<std::string>& images = projectImages(doc.projectRoot());
        std::vector<const char*> items;
        for (const std::string& p : images) items.push_back(p.c_str());
        const bool full = int(sheets.size()) >= splash::kMaxSpriteSheets;
        const ImRect addRow(ImVec2(x0 + space::sm, y + space::xs),
                            ImVec2(x0 + space::sm + 220, y + space::xs + size::field));
        nameRect("scene.spriteadd", addRow);
        const char* label = full             ? "16 sheets: psxsplash's most"
                            : images.empty() ? "No images in the project"
                                             : "Add sheet";
        const int pick =
            dropdownMenu("scene.spriteadd", addRow, icon::plus, label, full ? std::vector<const char*>{} : items, -1);
        tooltip(
            "Pick a project image to cut into cells. It is named after the file; Lua finds it with Sprite.SheetIndex.");
        if (pick >= 0 && size_t(pick) < images.size()) {
            const int at = editor::addSpriteSheet(doc, images[size_t(pick)]);
            if (at >= 0) {
                sel = at;
                selAnim = 0;
            }
        }
        y += size::field + space::xs + space::sm;
    }
    if (sheets.empty())
        caption(
            "A texture cut into equal cells. Lua makes sprites from it (Sprite.Create) and plays its animations by "
            "name.",
            color::textFaint);

    // The selected sheet.
    std::string previewLine = "none";
    if (sel >= 0 && sel < int(sheets.size())) {
        const splash::SpriteSheet& s = sheets[size_t(sel)];
        const editor::SpriteGrid g = cellsOf(s);
        const splash::SpriteTextureSize sz = sizeOf(s);
        auto edit = [&](const std::function<void(splash::SpriteSheet&)>& fn, const std::string& key = {}) {
            editor::editSpriteSheet(doc, sel, fn, key);
        };
        y += space::xs;
        dl->AddLine(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y), rgb(0xffffff, 14));
        y += space::sm;

        std::string typed;
        const ImRect nameRow =
            row("lspritename", "Name",
                "Lua finds the sheet by this name: Sprite.SheetIndex(\"name\") or Sprite.Create(\"name\").");
        nameRect("scene.spritename", nameRow);
        if (textField("spritename", nameRow, s.name, &typed, "Sheet name", 24))
            edit([&](splash::SpriteSheet& e) { e.name = typed; });

        const std::vector<std::string>& images = projectImages(doc.projectRoot());
        std::vector<const char*> items;
        int curTex = -1;
        for (size_t k = 0; k < images.size(); k++) {
            if (images[k] == s.texture) curTex = int(k);
            items.push_back(images[k].c_str());
        }
        const ImRect texRow =
            row("lspritetex", "Texture",
                "The image cut into cells, row by row from the top left. Transparent below half alpha.");
        nameRect("scene.spritetex", texRow);
        const int tp = dropdownMenu("scene.spritetex", texRow, icon::image,
                                    s.texture.empty() ? "None" : s.texture.c_str(), items, curTex);
        // An image dragged from the Project panel lands on it, as on a UI image's Texture (#160).
        ImRect shownTex = texRow;
        shownTex.ClipWith(ImRect(dl->GetClipRectMin(), dl->GetClipRectMax()));
        slotTarget(st, static_cast<int>(AssetSlot::SpriteTexture), {}, texRow, shownTex, sel);
        if (tp >= 0 && size_t(tp) < images.size()) {
            const std::string picked = images[size_t(tp)];
            edit([&](splash::SpriteSheet& e) { e.texture = picked; });
        }
        if (!s.texture.empty())
            y += textureKeyRow(dl, x0 + space::sm, x1 - space::sm, y, doc, s.texture, "scene.spritetexkey");

        static const char* const depthNames[3] = {"4 bpp, 16 colours", "8 bpp, 256 colours", "16 bpp, direct colour"};
        const int curDepth = s.bitDepth == splash::BitDepth::Bpp4 ? 0 : s.bitDepth == splash::BitDepth::Bpp8 ? 1 : 2;
        const ImRect bppRow =
            row("lspritebpp", "Bit depth",
                "Colours the sheet keeps in VRAM. 4 bpp costs a quarter of 16 bpp; one of its colours is transparent.");
        nameRect("scene.spritebpp", bppRow);
        const int bp = dropdownMenu("scene.spritebpp", bppRow, nullptr, depthNames[curDepth],
                                    {depthNames[0], depthNames[1], depthNames[2]}, curDepth);
        if (bp >= 0 && bp != curDepth) {
            const splash::BitDepth d = bp == 0   ? splash::BitDepth::Bpp4
                                       : bp == 1 ? splash::BitDepth::Bpp8
                                                 : splash::BitDepth::Bpp16;
            edit([d](splash::SpriteSheet& e) { e.bitDepth = d; });
        }

        const ImRect cellRow =
            row("lspritecell", "Cell",
                "Width and height of one cell in pixels, 1 to 255. The texture must be a whole number of cells.");
        const float half = (cellRow.GetWidth() - space::sm) * 0.5f;
        const ImRect cw(cellRow.Min, ImVec2(cellRow.Min.x + half, cellRow.Max.y));
        const ImRect ch(ImVec2(cw.Max.x + space::sm, cellRow.Min.y), cellRow.Max);
        nameRect("scene.spritecellw", cw);
        nameRect("scene.spritecellh", ch);
        float wv = float(s.cellW), hv = float(s.cellH);
        FieldEdit fw =
            numberField("spritecellw", cw, std::to_string(s.cellW).c_str(), "px", color::textFaint, "W", &wv, true);
        if (fw.changed) {
            const int v = std::clamp(int(std::lround(wv)), 1, 255);
            edit([v](splash::SpriteSheet& e) { e.cellW = v; }, "spritecellw");
        }
        if (fw.done) doc.endMerge();
        FieldEdit fh =
            numberField("spritecellh", ch, std::to_string(s.cellH).c_str(), "px", color::textFaint, "H", &hv, true);
        if (fh.changed) {
            const int v = std::clamp(int(std::lround(hv)), 1, 255);
            edit([v](splash::SpriteSheet& e) { e.cellH = v; }, "spritecellh");
        }
        if (fh.done) doc.endMerge();
        {
            const float top = y;
            if (s.texture.empty())
                caption("No texture: pick an image above.", color::warn);
            else if (!sz.error.empty())
                caption(sz.error, color::bad);
            else if (!g.whole)
                caption(std::to_string(sz.width) + " x " + std::to_string(sz.height) + " px is not a whole number of " +
                            std::to_string(s.cellW) + " x " + std::to_string(s.cellH) + " cells.",
                        color::warn);
            else
                caption(std::to_string(g.cols) + " x " + std::to_string(g.rows) + " cells, " +
                            std::to_string(sz.width) + " x " + std::to_string(sz.height) + " px" +
                            (g.cells() > 255 ? ": more than 255 cells, use bigger ones." : ""),
                        g.cells() > 255 ? color::warn : color::textFaint);
            nameRect("scene.spritegrid", ImRect(ImVec2(x0 + space::sm + lw, top - 2), ImVec2(x1 - space::sm, y)));
        }
        {
            const ImRect sr =
                row("lspritesemi", "Semi-transparent",
                    "On: UI.DrawTexturedTriangle with a blend (\"half\", \"add\", \"subtract\", \"addQuarter\") "
                    "blends this sheet's texels. The PS1 blends a texel only when its STP bit is set, so with "
                    "this off a blended textured triangle draws opaque. Opaque drawing (sprites, tiles, "
                    "unblended triangles) looks the same either way; transparent texels stay transparent.");
            const ImRect sw(ImVec2(sr.Min.x, sr.GetCenter().y - 8), ImVec2(sr.Min.x + 30, sr.GetCenter().y + 8));
            nameRect("scene.spritesemi", sw);
            if (toggle("spritesemi", sw, s.semiTransparent)) {
                const bool v = !s.semiTransparent;
                edit([v](splash::SpriteSheet& e) { e.semiTransparent = v; });
            }
        }

        // Animations: a row each, then the selected one's fields.
        y += space::xs;
        text(dl, ImVec2(x0 + space::sm, y), f.medium, type::label, color::textDim, "Animations");
        y += 22;
        selAnim = s.anims.empty() ? -1 : std::clamp(selAnim, 0, int(s.anims.size()) - 1);
        int removeAnim = -1;
        for (int k = 0; k < int(s.anims.size()); k++) {
            const splash::SpriteAnim& a = s.anims[size_t(k)];
            ImGui::PushID(1000 + k);
            const ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + 26));
            const ImRect del(ImVec2(rr.Max.x - 24, rr.Min.y + 3), ImVec2(rr.Max.x - 4, rr.Max.y - 3));
            const ImRect body(rr.Min, ImVec2(del.Min.x - 2, rr.Max.y));
            Hit h = interact("animrow", body);
            nameRect("scene.spriteanim." + std::to_string(k), body);
            if (k == selAnim)
                dl->AddRectFilled(rr.Min, rr.Max, rgb(0xffffff, 14), radius::field);
            else if (h.hover > 0)
                dl->AddRectFilled(rr.Min, rr.Max, lerpColor(rgb(0x2a2f39, 0), color::hover, h.hover), radius::field);
            char meta[96];
            if (a.frameCount > 1)
                std::snprintf(meta, sizeof meta, "cells %d-%d, %d vsyncs%s", a.firstFrame,
                              a.firstFrame + a.frameCount - 1, a.frameDuration, a.loop ? ", loop" : "");
            else
                std::snprintf(meta, sizeof meta, "cell %d, %d vsyncs%s", a.firstFrame, a.frameDuration,
                              a.loop ? ", loop" : "");
            const ImVec2 ms = measure(f.regular, type::caption, meta);
            ImGui::PushClipRect(rr.Min, ImVec2(del.Min.x - ms.x - space::md, rr.Max.y), true);
            text(dl, ImVec2(rr.Min.x + space::sm + 4, centerY(f.regular, type::body, rr.Min.y, rr.Max.y)), f.regular,
                 type::body, k == selAnim ? color::text : color::textDim,
                 a.name.empty() ? "(no name)" : a.name.c_str());
            ImGui::PopClipRect();
            text(dl, ImVec2(del.Min.x - ms.x - space::sm, centerY(f.regular, type::caption, rr.Min.y, rr.Max.y)),
                 f.regular, type::caption, color::textFaint, meta);
            nameRect("scene.spriteanim." + std::to_string(k) + ".delete", del);
            if (iconButton("animdel", del, icon::trash, false, "Delete this animation"))
                removeAnim = k;
            else if (h.clicked)
                selAnim = k;
            ImGui::PopID();
            y += 28;
        }
        if (removeAnim >= 0) {
            editor::deleteSpriteAnim(doc, sel, removeAnim);
            if (selAnim >= removeAnim && selAnim > 0) selAnim--;
        }
        {
            float bw = 0;
            if (button("scene.spriteanimadd", ImVec2(x0 + space::sm, y + 2), icon::plus, "Add animation",
                       ButtonKind::Secondary, &bw,
                       "A run of cells Lua plays with Sprite.PlayAnim(sprite, \"name\"). Names are shared by every "
                       "sheet.")) {
                const int at = editor::addSpriteAnim(doc, sel, g.cells());
                if (at >= 0) selAnim = at;
            }
            float dw = 0;
            if (button("scene.spritedirset", ImVec2(x0 + space::sm + bw + space::sm, y + 2), icon::plus,
                       "Add direction set", dirForm ? ButtonKind::Primary : ButtonKind::Secondary, &dw,
                       "4 or 8 animations, one per direction, for Sprite.SetFacingFromYaw to pick from by yaw.")) {
                dirForm = !dirForm;
                dirMsg.clear();
                if (dirForm) dirSpec = editor::defaultDirectionSet(s, 8, g.whole ? g.cols : 0, g.whole ? g.rows : 0);
            }
            y += size::field + 6 + space::sm;
        }
        if (dirForm) {
            // The set's fields, then Create: nothing changes until then.
            const float top = y;
            y += space::xs;
            const ImRect bRow =
                row("ldirbase", "Base name", "The animations are named base_n, base_e and so on (Sprite.PlayAnim).");
            nameRect("scene.dirsetbase", bRow);
            std::string typedBase;
            if (textField("dirsetbase", bRow, dirSpec.base, &typedBase, "walk", 21)) dirSpec.base = typedBase;
            const ImRect cRow = row("ldircount", "Directions",
                                    "4: n e s w. 8: n ne e se s sw w nw. In the order yaw increases from 0. n: back to "
                                    "the camera, s: facing it.");
            nameRect("scene.dirsetcount", cRow);
            static const char* const counts[2] = {"4 directions", "8 directions"};
            const int cp = dropdownMenu("scene.dirsetcount", cRow, nullptr, counts[dirSpec.directions == 4 ? 0 : 1],
                                        {counts[0], counts[1]}, dirSpec.directions == 4 ? 0 : 1);
            if (cp >= 0) dirSpec.directions = cp == 0 ? 4 : 8;
            auto formInt = [&](const char* lid, const char* label, const char* tip, const char* id, int& value,
                               const char* unit, int lo, int hi) {
                const ImRect rr = row(lid, label, tip);
                nameRect(std::string("scene.") + id, rr);
                float v = float(value);
                if (numberField(id, rr, std::to_string(value).c_str(), unit, 0, nullptr, &v, true).changed)
                    value = std::clamp(int(std::lround(v)), lo, hi);
            };
            formInt("ldirframes", "Frames", "Cells each direction plays, one after another.", "dirsetframes",
                    dirSpec.framesPerDirection, "each", 1, 255);
            formInt("ldirfirst", "First cell",
                    "Where the first direction (n) starts; each next one starts where the last ended.", "dirsetfirst",
                    dirSpec.firstCell, nullptr, 0, 254);
            formInt("ldirdur", "Frame time", "How long each cell shows, in vsyncs (60 a second).", "dirsetdur",
                    dirSpec.frameDuration, "vsyncs", 1, 255);
            const ImRect lr = row("ldirloop", "Loop", "On: each direction starts again after its last cell.");
            const ImRect sw(ImVec2(lr.Min.x, lr.GetCenter().y - 8), ImVec2(lr.Min.x + 30, lr.GetCenter().y + 8));
            nameRect("scene.dirsetloop", sw);
            if (toggle("dirsetloop", sw, dirSpec.loop)) dirSpec.loop = !dirSpec.loop;
            {
                const std::vector<std::string>& suf = splash::spriteDirectionSuffixes(dirSpec.directions);
                const int last = dirSpec.firstCell + dirSpec.directions * dirSpec.framesPerDirection - 1;
                caption(dirSpec.base + "_" + suf.front() + " .. " + dirSpec.base + "_" + suf.back() + " on cells " +
                            std::to_string(dirSpec.firstCell) + ".." + std::to_string(last) +
                            (g.whole ? " of " + std::to_string(g.cells()) : ""),
                        g.whole && last >= g.cells() ? color::warn : color::textFaint);
            }
            float cw = 0;
            if (button("scene.dirsetcreate", ImVec2(x0 + space::sm + lw, y + 2), icon::plus, "Create",
                       ButtonKind::Primary, &cw)) {
                const int at = editor::addDirectionSet(doc, sel, dirSpec, g.whole ? g.cells() : 0, &dirMsg);
                if (at >= 0) {
                    selAnim = at;
                    dirForm = false;
                }
            }
            if (button("scene.dirsetcancel", ImVec2(x0 + space::sm + lw + cw + space::sm, y + 2), nullptr, "Cancel",
                       ButtonKind::Ghost)) {
                dirForm = false;
                dirMsg.clear();
            }
            y += size::field + 6 + space::sm;
            if (!dirMsg.empty()) {
                const float my = y;
                caption(dirMsg, color::bad);
                nameRect("scene.dirsetmsg", ImRect(ImVec2(x0 + space::sm + lw, my - 2), ImVec2(x1 - space::sm, y)));
            }
            dl->AddRect(ImVec2(x0 + space::sm - 4, top), ImVec2(x1 - space::sm + 4, y), rgb(0xffffff, 18),
                        radius::field);
            y += space::sm;
        }

        const splash::SpriteSheet& cur = doc.scene().spriteSheets[size_t(sel)];
        if (selAnim >= 0 && selAnim < int(cur.anims.size())) {
            const splash::SpriteAnim& a = cur.anims[size_t(selAnim)];
            auto editAnim = [&](const std::function<void(splash::SpriteAnim&)>& fn, const std::string& key = {}) {
                const int k = selAnim;
                edit([&](splash::SpriteSheet& e) { fn(e.anims[size_t(k)]); }, key);
            };
            const ImRect anRow = row(
                "lanimname", "Name",
                "Sprite.AnimIndex and Sprite.PlayAnim look it up in every sheet, so it must be unique in the scene.");
            nameRect("scene.animname", anRow);
            if (textField("animname", anRow, a.name, &typed, "Animation name", 24))
                editAnim([&](splash::SpriteAnim& e) { e.name = typed; });
            auto intRow = [&](const char* lid, const char* label, const char* tip, const char* id, int value,
                              const char* unit, int lo, int hi,
                              const std::function<void(splash::SpriteAnim&, int)>& set) {
                const ImRect rr = row(lid, label, tip);
                nameRect(std::string("scene.") + id, rr);
                float v = float(value);
                FieldEdit fe = numberField(id, rr, std::to_string(value).c_str(), unit, 0, nullptr, &v, true);
                if (fe.changed) {
                    const int n = std::clamp(int(std::lround(v)), lo, hi);
                    editAnim([&](splash::SpriteAnim& e) { set(e, n); }, id);
                }
                if (fe.done) doc.endMerge();
            };
            const int maxCell = std::max(0, std::min(g.whole ? g.cells() : 255, 255) - 1);
            intRow("lanimfirst", "First cell", "The cell it starts on, counted row by row from 0 at the top left.",
                   "animfirst", a.firstFrame, nullptr, 0, maxCell,
                   [](splash::SpriteAnim& e, int n) { e.firstFrame = n; });
            intRow("lanimcount", "Frames", "How many cells it plays, one after another.", "animcount", a.frameCount,
                   nullptr, 1, 255, [](splash::SpriteAnim& e, int n) { e.frameCount = n; });
            intRow("lanimdur", "Frame time",
                   "How long each cell shows, in vsyncs: psxsplash counts 60 a second from real time, whatever frame "
                   "rate the "
                   "scene runs at.",
                   "animdur", a.frameDuration, "vsyncs", 1, 255,
                   [](splash::SpriteAnim& e, int n) { e.frameDuration = n; });
            {
                char t[160];
                const double ms = a.frameDuration * 1000.0 / 60.0;
                if (a.frameCount <= 1)
                    std::snprintf(t, sizeof t, "%.0f ms a cell. One cell: it holds still.", ms);
                else
                    std::snprintf(t, sizeof t, "%.0f ms a cell; the %d cells take %.0f ms, then %s.", ms, a.frameCount,
                                  ms * a.frameCount, a.loop ? "start again" : "stop on the last");
                caption(t, color::textFaint);
            }
            const ImRect lr =
                row("lanimloop", "Loop", "On: back to the first cell after the last. Off: it stops on the last cell.");
            const ImRect sw(ImVec2(lr.Min.x, lr.GetCenter().y - 8), ImVec2(lr.Min.x + 30, lr.GetCenter().y + 8));
            nameRect("scene.animloop", sw);
            if (toggle("animloop", sw, a.loop)) editAnim([](splash::SpriteAnim& e) { e.loop = !e.loop; });

            // In a direction set: which yaws play it, on a dial, and the Lua that turns the sprite.
            const std::vector<editor::DirectionSet> dirSets = editor::directionSets(cur);
            if (const editor::DirectionSet* ds = editor::directionSetOf(dirSets, selAnim)) {
                const int n = ds->count, d = selAnim - ds->first;
                const std::vector<std::string>& suf = splash::spriteDirectionSuffixes(n);
                const std::string facingTip =
                    std::string("Sprite.SetFacingFromYaw plays this animation while yaw is in its sector. ") +
                    kFacingHint +
                    ". Yaw is in pi-units like Entity.SetRotationY: 0.5 is a quarter turn. "
                    "Click a sector to select its animation.";
                const ImRect fr = row("lanimfacing", "Facing", facingTip.c_str());
                const float dial = 112, R = dial * 0.5f - 2, r0 = 16;
                const ImVec2 c(fr.Min.x + dial * 0.5f, fr.Min.y + dial * 0.5f);
                const ImRect dialRect(ImVec2(c.x - R, c.y - R), ImVec2(c.x + R, c.y + R));
                nameRect("scene.dirdial", dialRect);
                // Sector k is centred on yaw 2k/n; it is drawn with n at the top and the
                // directions going round clockwise (e right), like a compass seen from above.
                const float pi = 3.14159265f, span = 2 * pi / n;
                auto angleOf = [&](int k) { return -pi * 0.5f + k * span; };
                int clickedDir = -1;
                for (int k = 0; k < n; k++) {
                    const float a0 = angleOf(k) - span * 0.5f, a1 = angleOf(k) + span * 0.5f;
                    const int steps = std::max(4, int(std::ceil((a1 - a0) / 0.08f)));
                    const ImVec2 mid = c + ImVec2(std::cos(angleOf(k)), std::sin(angleOf(k))) * ((R + r0) * 0.5f);
                    const ImRect hitR(mid - ImVec2(14, 12), mid + ImVec2(14, 12));
                    ImGui::PushID(2000 + k);
                    Hit h = interact("dirsector", hitR);
                    ImGui::PopID();
                    nameRect("scene.dirdial." + suf[size_t(k)], hitR);
                    if (h.clicked) clickedDir = k;
                    const ImU32 fill = k == d ? color::accent : h.hover > 0 ? color::hover : color::field;
                    // Not anti-aliased: the quads share edges, and fringes there show as seams.
                    const ImDrawListFlags aaFlags = dl->Flags;
                    dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
                    for (int st = 0; st < steps; st++) {
                        const float t0 = a0 + (a1 - a0) * st / steps, t1 = a0 + (a1 - a0) * (st + 1) / steps;
                        const ImVec2 u0(std::cos(t0), std::sin(t0)), u1(std::cos(t1), std::sin(t1));
                        dl->AddQuadFilled(c + u0 * r0, c + u0 * R, c + u1 * R, c + u1 * r0, fill);
                    }
                    dl->Flags = aaFlags;
                    const ImVec2 e0(std::cos(a0), std::sin(a0));
                    dl->AddLine(c + e0 * r0, c + e0 * R, color::panel, 2.0f);
                    const ImVec2 ts = measure(f.medium, type::caption, suf[size_t(k)].c_str());
                    text(dl, mid - ts * 0.5f, f.medium, type::caption, k == d ? color::text : color::textDim,
                         suf[size_t(k)].c_str());
                }
                dl->AddCircle(c, R, color::border, 48, 1.0f);
                dl->AddCircle(c, r0, color::border, 24, 1.0f);
                if (clickedDir >= 0 && clickedDir != d) selAnim = ds->first + clickedDir;
                y = fr.Min.y + dial + space::xs;

                // Under the dial: the yaws that play this direction, then the Lua line.
                auto yawStr = [](double v) {
                    char b[24];
                    std::snprintf(b, sizeof b, "%g", std::round(v * 1000) / 1000);
                    return std::string(b);
                };
                const double centre = 2.0 * d / n, half = 1.0 / n;
                char t[200];
                std::snprintf(t, sizeof t, "Direction %d of %d: yaw %s (%d\xc2\xb0), from %s to %s.", d + 1, n,
                              yawStr(centre).c_str(), int(std::lround(centre * 180)), yawStr(centre - half).c_str(),
                              yawStr(centre + half).c_str());
                caption(t, color::textDim);
                caption("Yaw 0 plays " + ds->base + "_n; as yaw grows it goes round the dial clockwise.",
                        color::textFaint);
                // kFacingHint in two lines, the getter kept whole on its own.
                caption("n: back to the camera, s: facing it.", color::textFaint);
                caption("Pass the object's yaw minus\nCamera.GetRotation().y.", color::textFaint);

                // The Lua line in a well (wrapped when narrow), Copy beside it.
                const std::string lua = editor::facingLuaLine(*ds);
                ImFont* mono = f.mono ? f.mono : f.regular;
                const float wellX0 = x0 + space::sm, wellX1 = x1 - space::sm - 32;
                const float wrap = wellX1 - wellX0 - 2 * space::sm;
                // Too wide for the well: broken after the sprite argument, the rest indented (Copy keeps one line).
                std::string shown = lua;
                if (mono->CalcTextSizeA(type::caption, FLT_MAX, 0, lua.c_str()).x > wrap) {
                    const size_t comma = lua.find(", ");
                    if (comma != std::string::npos) shown = lua.substr(0, comma + 1) + "\n    " + lua.substr(comma + 2);
                }
                const float textH = mono->CalcTextSizeA(type::caption, FLT_MAX, wrap, shown.c_str()).y;
                const ImRect well(ImVec2(wellX0, y), ImVec2(wellX1, y + std::max(size::field, textH + 12)));
                const ImRect copyR(ImVec2(well.Max.x + 4, y), ImVec2(x1 - space::sm, y + size::field));
                dl->AddRectFilled(well.Min, well.Max, color::field, radius::field);
                nameRect("scene.dirsetlua", well);
                dl->AddText(mono, type::caption,
                            ImVec2(well.Min.x + space::sm, well.Min.y + (well.GetHeight() - textH) * 0.5f),
                            theme::code::api, shown.c_str(), nullptr, wrap);
                nameRect("scene.dirsetcopy", copyR);
                if (iconButton("dirsetcopy", copyR, icon::copy, false, "Copy this line")) {
                    ImGui::SetClipboardText(lua.c_str());
                    if (namedRectsOn()) {
                        const char* back = ImGui::GetClipboardText();
                        scriptLine("dirsetcopy", std::string("scene: sprite copied ") + (back ? back : "(nothing)"));
                    }
                }
                y = well.Max.y + space::sm;
            }

            // Preview: the sheet with its grid and this animation's cells, and
            // the cell psxsplash would show now, from the converted texture.
            // Never destroyed: its worker thread is left to the process exit.
            static editor::TexturePreviewer& previewer = *new editor::TexturePreviewer;
            static unsigned tex = 0, texGen = ~0u;
            static std::string timingKey;
            static double startAt = 0;
            const editor::TexturePreviewKey key{doc.projectRoot() / fromUtf8(cur.texture), cur.bitDepth, true, {}, {},
                                                editor::textureSettings(doc, cur.texture).text};
            std::shared_ptr<const editor::TexturePreview> pv;
            if (!cur.texture.empty() && sz.error.empty()) {
                previewer.request(key);
                pv = previewer.latest();
                if (pv && (pv->key != key || !pv->error.empty())) pv.reset();
            }
            if (pv && previewer.generation() != texGen) {
                texGen = previewer.generation();
                if (!tex) glGenTextures(1, &tex);
                glBindTexture(GL_TEXTURE_2D, tex);
                glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, pv->width, pv->height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                             pv->ps1.data());
                glBindTexture(GL_TEXTURE_2D, 0);
            }
            // The clock restarts whenever what plays changes, as PlayAnim does.
            const std::string nowKey = std::to_string(sel) + "/" + std::to_string(selAnim) + "/" +
                                       std::to_string(a.firstFrame) + "/" + std::to_string(a.frameCount) + "/" +
                                       std::to_string(a.frameDuration) + "/" + (a.loop ? "1" : "0");
            if (nowKey != timingKey) {
                timingKey = nowKey;
                startAt = ImGui::GetTime();
            }
            const long long vsyncs = (long long)((ImGui::GetTime() - startAt) * 60.0);
            const int frame = editor::spriteAnimFrameAt(a, vsyncs);
            const int cell = a.firstFrame + frame;
            const bool drawable = pv && g.whole && cell >= 0 && cell < g.cells();
            y += space::xs;
            const float boxH = 136;
            const ImRect box(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + boxH));
            nameRect("scene.spritepreview", box);
            dl->AddRectFilled(box.Min, box.Max, rgb(0x14171c), radius::field);
            dl->AddRect(box.Min, box.Max, color::border, radius::field);
            auto checker = [&](ImRect rr, float sq) {
                dl->PushClipRect(rr.Min, rr.Max, true);
                for (float cy = rr.Min.y; cy < rr.Max.y; cy += sq)
                    for (float cx = rr.Min.x; cx < rr.Max.x; cx += sq)
                        dl->AddRectFilled(ImVec2(cx, cy), ImVec2(cx + sq, cy + sq),
                                          (int((cx - rr.Min.x) / sq) + int((cy - rr.Min.y) / sq)) % 2 ? rgb(0x2a2f39)
                                                                                                      : rgb(0x1f232b));
                dl->PopClipRect();
            };
            if (drawable) {
                // Left: the whole sheet, integer zoom, grid and the animation's cells.
                const float pad = space::sm, cellArea = boxH - 2 * pad;
                const float sheetW = (box.GetWidth() - 3 * pad) * 0.55f;
                // Whole texels when it fits at 1:1 or more, else shrunk to fit.
                const float fit = std::min(sheetW / pv->width, cellArea / pv->height);
                const float z = fit >= 1 ? std::floor(fit) : fit;
                const ImVec2 so(box.Min.x + pad, box.Min.y + pad + (cellArea - pv->height * z) * 0.5f);
                const ImRect sr(so, so + ImVec2(pv->width * z, pv->height * z));
                checker(sr, 6);
                ui::addTextureImage(dl, (ImTextureID)(intptr_t)tex, sr.Min, sr.Max);
                for (int c = 1; c < g.cols; c++)
                    dl->AddLine(ImVec2(sr.Min.x + c * cur.cellW * z, sr.Min.y),
                                ImVec2(sr.Min.x + c * cur.cellW * z, sr.Max.y), rgb(0xffffff, 40));
                for (int rI = 1; rI < g.rows; rI++)
                    dl->AddLine(ImVec2(sr.Min.x, sr.Min.y + rI * cur.cellH * z),
                                ImVec2(sr.Max.x, sr.Min.y + rI * cur.cellH * z), rgb(0xffffff, 40));
                auto cellRect = [&](int c) {
                    const ImVec2 m(sr.Min.x + (c % g.cols) * cur.cellW * z, sr.Min.y + (c / g.cols) * cur.cellH * z);
                    return ImRect(m, m + ImVec2(cur.cellW * z, cur.cellH * z));
                };
                for (int k = 0; k < a.frameCount; k++) {
                    const int c = a.firstFrame + k;
                    if (c < 0 || c >= g.cells()) continue;
                    const ImRect cr = cellRect(c);
                    dl->AddRect(cr.Min, cr.Max, (color::accent & 0x00ffffffu) | (110u << IM_COL32_A_SHIFT));
                }
                const ImRect now = cellRect(cell);
                dl->AddRect(now.Min - ImVec2(1, 1), now.Max + ImVec2(1, 1), color::accentHover, 0.0f, 0, 2.0f);
                // Right: the current cell, as large as fits.
                const float rx0 = sr.Max.x + 2 * pad, rw = box.Max.x - pad - rx0;
                const float cz = std::max(1.0f, std::floor(std::min(rw / cur.cellW, (cellArea - 18) / cur.cellH)));
                const ImVec2 co(rx0 + (rw - cur.cellW * cz) * 0.5f, box.Min.y + pad);
                const ImRect cr(co, co + ImVec2(cur.cellW * cz, cur.cellH * cz));
                checker(cr, 8);
                const ImVec2 uv0(float(now.Min.x - sr.Min.x) / (pv->width * z),
                                 float(now.Min.y - sr.Min.y) / (pv->height * z));
                const ImVec2 uv1(uv0.x + float(cur.cellW) / pv->width, uv0.y + float(cur.cellH) / pv->height);
                ui::addTextureImage(dl, (ImTextureID)(intptr_t)tex, cr.Min, cr.Max, uv0, uv1);
                char t[64];
                std::snprintf(t, sizeof t, "cell %d  (%d/%d)", cell, frame + 1, a.frameCount);
                const ImVec2 ts = measure(f.regular, type::caption, t);
                text(dl, ImVec2(rx0 + (rw - ts.x) * 0.5f, box.Max.y - pad - ts.y), f.regular, type::caption,
                     color::textDim, t);
                previewLine = (cur.name + "/" + a.name + " cell " + std::to_string(cell));
            } else {
                const char* why = cur.texture.empty() || !sz.error.empty() ? "No texture to show"
                                  : !g.whole ? "The texture is not a whole number of cells"
                                  : !pv      ? "Converting..."
                                             : "The animation runs past the sheet's cells";
                textCentered(dl, box, f.regular, type::caption, color::textFaint, why);
                previewLine = std::string("off ") + (pv ? "cells" : "texture");
            }
            y += boxH + space::xs;
            caption("PS1 colours at the sheet's bit depth, at psxsplash's timing.", color::textFaint);
        }
    }

    // What export would refuse, as it is typed.
    std::vector<std::string> errors, warnings;
    splash::checkSpriteSheets(sheets, sizeOf, errors, warnings);
    for (size_t i = 0; i < errors.size() && i < 8; i++) caption(errors[i], color::bad);
    for (size_t i = 0; i < warnings.size() && i < 4; i++) caption(warnings[i], color::warn);

    if (namedRectsOn()) {
        // Scripted tests: the sheets, the selection, the problems and the preview's cell when they change.
        scriptLine("sprites", "scene: sprites " + std::to_string(sheets.size()) + " selected " + std::to_string(sel) +
                                  " anim " + std::to_string(selAnim));
        for (size_t i = 0; i < sheets.size(); i++) {
            const splash::SpriteSheet& s = sheets[i];
            const editor::SpriteGrid g = cellsOf(s);
            std::string line = "scene: sprite " + std::to_string(i) + " " + s.name + " texture " +
                               (s.texture.empty() ? "-" : s.texture) + " bpp " + std::to_string(int(s.bitDepth)) +
                               " cell " + std::to_string(s.cellW) + "x" + std::to_string(s.cellH) + " grid " +
                               (g.whole ? std::to_string(g.cols) + "x" + std::to_string(g.rows) : "-") + " anims";
            for (const splash::SpriteAnim& a : s.anims)
                line += " " + a.name + ":" + std::to_string(a.firstFrame) + "+" + std::to_string(a.frameCount) + "@" +
                        std::to_string(a.frameDuration) + (a.loop ? "L" : "");
            if (s.anims.empty()) line += " none";
            scriptLine(("sprite" + std::to_string(i)).c_str(), line);
        }
        std::string probs;
        for (const std::string& e : errors) probs += (probs.empty() ? "" : " | ") + e;
        scriptLine("spriteproblems", "scene: sprite problems " + (probs.empty() ? std::string("none") : probs));
        std::string warns;
        for (const std::string& e : warnings) warns += (warns.empty() ? "" : " | ") + e;
        scriptLine("spritewarnings", "scene: sprite warnings " + (warns.empty() ? std::string("none") : warns));
        // Direction sets the selected sheet's dial would show for, and the facing on it.
        std::string sets = "scene: sprite dirsets";
        std::string facing = "scene: sprite facing none";
        if (sel >= 0 && sel < int(sheets.size())) {
            const std::vector<editor::DirectionSet> ds = editor::directionSets(sheets[size_t(sel)]);
            for (const editor::DirectionSet& d : ds)
                sets += " " + d.base + ":" + std::to_string(d.count) + "@" + std::to_string(d.first);
            if (const editor::DirectionSet* d = editor::directionSetOf(ds, selAnim))
                facing = "scene: sprite facing " + sheets[size_t(sel)].anims[size_t(selAnim)].name + " " +
                         std::to_string(selAnim - d->first + 1) + "/" + std::to_string(d->count);
            if (ds.empty()) sets += " none";
        } else {
            sets += " none";
        }
        scriptLine("spritedirsets", sets);
        scriptLine("spritefacing", facing);
        scriptLine("spritedirmsg", "scene: sprite dirset message " + (dirMsg.empty() ? std::string("none") : dirMsg));
        scriptLine("spritepreview", "scene: sprite preview " + previewLine);
    }

    endSectionCard(dl, open, x0, x1, stop, y);
}

// The scene inspector's Tilemap section: the scene's one tilemap (psxsplash's
// TileSystem), its tileset and size, the brushes it is painted with and the
// object kind labels. The Tilemap tab paints it. Every edit is one undo step
// (editor/tilemap.hh).
template <typename Row, typename Caption>
static void tilemapSection(State& st, ImDrawList* dl, editor::Document& doc, float x0, float x1, float& y, float lw,
                           Row& row, Caption& caption) {
    Fonts& f = fonts();
    const std::optional<splash::Tilemap>& tm = doc.scene().tilemap;
    const std::vector<splash::SpriteSheet>& sheets = doc.scene().spriteSheets;
    const float stop = y;
    const bool open = section("s_tilemap", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::grid, rgb(0x7fcb55),
                              "Tilemap", true, true, false);
    if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
    y += 34 + space::xs;

    // The selected brush: UI state, not part of the scene or its undo.
    static int selBrush = 0;
    static unsigned seenLoad = ~0u;
    if (seenLoad != doc.loadId()) {
        seenLoad = doc.loadId();
        selBrush = 0;
    }
    const ui::TilesetImage& img = ui::tilesetImage(doc);
    std::vector<std::string> errors;

    if (!tm) {
        caption(
            "A grid of tiles drawn from a sprite sheet's cells, behind the sprites. Lua asks it what is walkable "
            "(Tile.Walkable, Tile.MoveActor) and where its objects are (Tile.ObjectAt).",
            color::textFaint);
        float bw = 0;
        const bool can = !sheets.empty();
        if (button("scene.tileadd", ImVec2(x0 + space::sm, y + 2), icon::plus, "Add tilemap",
                   can ? ButtonKind::Secondary : ButtonKind::Ghost, &bw,
                   "A 20 x 15 map (a 320 x 240 screen of 16 px tiles) drawn from the first sprite sheet, with a floor "
                   "and a wall brush.") &&
            can) {
            editor::addTilemap(doc, sheets[0].name, 0);
            selBrush = 0;
        }
        y += size::field + 6 + space::sm;
        if (!can) caption("Add a sprite sheet first: the tiles are drawn from its cells.", color::warn);
    } else {
        const splash::Tilemap& t = *tm;
        auto edit = [&](const std::function<void(splash::Tilemap&)>& fn, const std::string& key = {}) {
            editor::editTilemap(doc, fn, key);
        };
        const int si = splash::tilesetIndex(t, sheets);

        std::vector<const char*> items;
        for (const splash::SpriteSheet& s : sheets) items.push_back(s.name.c_str());
        const ImRect setRow =
            row("ltileset", "Tileset", "The sprite sheet the tiles are drawn from. Its cell size is the tile size.");
        nameRect("scene.tileset", setRow);
        const int sp = dropdownMenu("scene.tileset", setRow, icon::image,
                                    t.tileset.empty() ? "None" : t.tileset.c_str(), items, si);
        if (sp >= 0 && size_t(sp) < sheets.size()) {
            const std::string picked = sheets[size_t(sp)].name;
            edit([&](splash::Tilemap& e) { e.tileset = picked; });
        }

        const ImRect sizeRow =
            row("ltilesize", "Size",
                "Width and height in tiles, 1 to 256 each. A smaller size cuts the map at the right and bottom.");
        const float half = (sizeRow.GetWidth() - space::sm) * 0.5f;
        const ImRect wr(sizeRow.Min, ImVec2(sizeRow.Min.x + half, sizeRow.Max.y));
        const ImRect hr(ImVec2(wr.Max.x + space::sm, sizeRow.Min.y), sizeRow.Max);
        nameRect("scene.tilewidth", wr);
        nameRect("scene.tileheight", hr);
        float wv = float(t.width), hv = float(t.height);
        FieldEdit fw =
            numberField("tilewidth", wr, std::to_string(t.width).c_str(), "tiles", color::textFaint, "W", &wv, true);
        if (fw.changed) editor::resizeTilemap(doc, std::clamp(int(std::lround(wv)), 1, 256), t.height, "tilewidth");
        if (fw.done) doc.endMerge();
        const splash::Tilemap& t2 = *doc.scene().tilemap;
        FieldEdit fh =
            numberField("tileheight", hr, std::to_string(t2.height).c_str(), "tiles", color::textFaint, "H", &hv, true);
        if (fh.changed) editor::resizeTilemap(doc, t2.width, std::clamp(int(std::lround(hv)), 1, 256), "tileheight");
        if (fh.done) doc.endMerge();
        {
            const splash::Tilemap& tn = *doc.scene().tilemap;
            const splash::FlatTilemap ft = splash::flattenTilemap(tn);
            if (si >= 0) {
                const splash::SpriteSheet& s = sheets[size_t(si)];
                caption(std::to_string(s.cellW) + " x " + std::to_string(s.cellH) + " px tiles, " +
                            std::to_string(tn.width * s.cellW) + " x " + std::to_string(tn.height * s.cellH) + " px",
                        color::textFaint);
            }
            caption(std::to_string(ft.objects.size()) + (ft.objects.size() == 1 ? " object, " : " objects, ") +
                        std::to_string(20 + ft.cells.size() + ft.objects.size() * 6) + " bytes in the splashpack",
                    color::textFaint);
        }
        {
            float bw = 0;
            if (button("scene.tileopen", ImVec2(x0 + space::sm + lw, y + 2), icon::grid, "Paint", ButtonKind::Primary,
                       &bw, "Open the Tilemap tab to paint the cells"))
                st.scripts.showTiles();
            float rw = 0;
            if (button("scene.tileremove", ImVec2(x0 + space::sm + lw + bw + space::sm, y + 2), icon::trash, "Remove",
                       ButtonKind::Ghost, &rw, "Remove the tilemap, its brushes and cells (Ctrl+Z brings it back)")) {
                editor::removeTilemap(doc);
            }
            y += size::field + 6 + space::sm;
        }
    }

    // The brushes and kinds (the tilemap may have just been removed).
    if (doc.scene().tilemap) {
        const splash::Tilemap& t = *doc.scene().tilemap;
        auto edit = [&](const std::function<void(splash::Tilemap&)>& fn, const std::string& key = {}) {
            editor::editTilemap(doc, fn, key);
        };
        auto kindLabel = [&](int k) {
            if (k >= 0 && k < int(t.kindNames.size()) && !t.kindNames[size_t(k)].empty()) return t.kindNames[size_t(k)];
            return k == 0 ? std::string("(none)") : "kind " + std::to_string(k);
        };
        y += space::xs;
        dl->AddLine(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y), rgb(0xffffff, 14));
        y += space::sm;
        text(dl, ImVec2(x0 + space::sm, y), f.medium, type::label, color::textDim, "Brushes");
        y += 22;
        selBrush = t.brushes.empty() ? -1 : std::clamp(selBrush, 0, int(t.brushes.size()) - 1);
        int removeBrush = -1;
        for (int i = 0; i < int(t.brushes.size()); i++) {
            const splash::TileBrush& b = t.brushes[size_t(i)];
            ImGui::PushID(2000 + i);
            const ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + 30));
            const ImRect del(ImVec2(rr.Max.x - 26, rr.Min.y + 4), ImVec2(rr.Max.x - 4, rr.Max.y - 4));
            const ImRect body(rr.Min, ImVec2(del.Min.x - 2, rr.Max.y));
            Hit h = interact("tilebrushrow", body);
            nameRect("scene.tilebrush." + std::to_string(i), body);
            if (i == selBrush) {
                dl->AddRectFilled(rr.Min, rr.Max, color::accentSoft, radius::field);
                dl->AddRectFilled(rr.Min + ImVec2(0, 6), ImVec2(rr.Min.x + 2, rr.Max.y - 6), color::accent, 1);
            } else if (h.hover > 0) {
                dl->AddRectFilled(rr.Min, rr.Max, lerpColor(rgb(0x2a2f39, 0), color::hover, h.hover), radius::field);
            }
            const ImRect th(ImVec2(rr.Min.x + space::sm, rr.Min.y + 4),
                            ImVec2(rr.Min.x + space::sm + 22, rr.Min.y + 26));
            ui::drawTileCell(dl, img, b.cell, th);
            std::string meta = (b.cell < 0 ? std::string("hole") : "cell " + std::to_string(b.cell)) +
                               (b.walkable ? ", walkable" : ", solid");
            if (b.kind != 0) meta += ", " + kindLabel(b.kind);
            const ImVec2 ms = measure(f.regular, type::caption, meta.c_str());
            ImGui::PushClipRect(rr.Min, ImVec2(del.Min.x - ms.x - space::md, rr.Max.y), true);
            text(dl, ImVec2(th.Max.x + space::sm, centerY(f.medium, type::body, rr.Min.y, rr.Max.y)), f.medium,
                 type::body, i == selBrush ? color::text : color::textDim,
                 b.name.empty() ? "(no name)" : b.name.c_str());
            ImGui::PopClipRect();
            text(dl, ImVec2(del.Min.x - ms.x - space::sm, centerY(f.regular, type::caption, rr.Min.y, rr.Max.y)),
                 f.regular, type::caption, color::textFaint, meta.c_str());
            nameRect("scene.tilebrush." + std::to_string(i) + ".delete", del);
            if (iconButton("tilebrushdel", del, icon::trash, false,
                           "Delete this brush: the cells painted with it become empty"))
                removeBrush = i;
            else if (h.clicked)
                selBrush = i;
            ImGui::PopID();
            y += 32;
        }
        if (removeBrush >= 0) {
            editor::deleteTileBrush(doc, removeBrush);
            if (selBrush >= removeBrush && selBrush > 0) selBrush--;
        }
        {
            float bw = 0;
            if (button("scene.tilebrushadd", ImVec2(x0 + space::sm, y + 2), icon::plus, "Add brush",
                       ButtonKind::Secondary, &bw,
                       "A new kind of tile to paint: what it draws, whether it can be walked on, whether it is an "
                       "object")) {
                const int at = editor::addTileBrush(doc, img.ready() ? img.cells() : 0);
                if (at >= 0) selBrush = at;
            }
            y += size::field + 6 + space::sm;
        }

        const splash::Tilemap& tb = *doc.scene().tilemap;
        if (selBrush >= 0 && selBrush < int(tb.brushes.size())) {
            const splash::TileBrush& b = tb.brushes[size_t(selBrush)];
            auto editBrush = [&](const std::function<void(splash::TileBrush&)>& fn, const std::string& key = {}) {
                const int k = selBrush;
                edit([&](splash::Tilemap& e) { fn(e.brushes[size_t(k)]); }, key);
            };
            std::string typed;
            const ImRect nameRow = row("ltilebrushname", "Name", "Shown in the palette; only for you.");
            nameRect("scene.tilebrushname", nameRow);
            if (textField("tilebrushname", nameRow, b.name, &typed, "Brush name", 32))
                editBrush([&](splash::TileBrush& e) { e.name = typed; });

            // The painter's tint: the palette swatch's frame and the object marker. One undo step an edit;
            // dragging in the picker merges into one.
            const ImRect colRow = row("ltilebrushcolor", "Colour", "Painter tint only; the game draws tiles untinted.");
            nameRect("scene.tilebrushcolor", colRow);
            const ColorFieldHit colHit = colorField("tilebrushcolor", colRow, b.color, "scene.tilebrushcolor");
            if (colHit.clicked) ImGui::OpenPopup("##tilebrushcolpick");
            if (colHit.pasted) editBrush([&](splash::TileBrush& e) { e.color = *colHit.pasted; });
            placePopupBelow("##tilebrushcolpick", colRow, ImVec2(1, 0));
            pushPopupStyle();
            if (ImGui::BeginPopup("##tilebrushcolpick")) {
                float c[3] = {b.color[0], b.color[1], b.color[2]};
                ImGui::SetNextItemWidth(220);
                if (ImGui::ColorPicker3("##tilebrushcolwheel", c,
                                        ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex |
                                            ImGuiColorEditFlags_NoAlpha))
                    editBrush([&](splash::TileBrush& e) { e.color = {c[0], c[1], c[2]}; }, "tilebrushcolor");
                if (ImGui::IsItemDeactivated()) doc.endMerge();
                ImGui::EndPopup();
            }
            ImGui::PopStyleVar(4);
            ImGui::PopStyleColor(2);
            if (namedRectsOn())  // the edit above may have replaced `b`'s tilemap
                scriptLine("tilebrushcolor", "scene: tilemap brush " + std::to_string(selBrush) + " color " +
                                                 colourHex(doc.scene().tilemap->brushes[size_t(selBrush)].color));

            // The cell: a thumbnail that opens the tileset to pick from, and its number.
            const ImRect cellRow =
                row("ltilebrushcell", "Tile",
                    "The tileset cell it draws, row by row from 0 at the top left; -1 draws nothing (a hole).");
            const ImRect thumb(cellRow.Min + ImVec2(0, 1),
                               ImVec2(cellRow.Min.x + cellRow.GetHeight() - 2, cellRow.Max.y - 1));
            nameRect("scene.tilebrushcell", thumb);
            Hit th = interact("tilebrushcellpick", thumb);
            ui::drawTileCell(dl, img, b.cell, thumb);
            dl->AddRect(thumb.Min, thumb.Max, th.hovered ? color::accent : color::borderStrong, 0, 0, 1.0f);
            tooltip("Pick the cell from the tileset");
            if (th.clicked) ImGui::OpenPopup("##tilecellpick");
            const ImRect num(ImVec2(thumb.Max.x + space::sm, cellRow.Min.y), cellRow.Max);
            nameRect("scene.tilebrushcellnum", num);
            float cv = float(b.cell);
            FieldEdit fc = numberField("tilebrushcellnum", num, std::to_string(b.cell).c_str(),
                                       b.cell < 0 ? "hole" : nullptr, 0, nullptr, &cv, true);
            if (fc.changed) {
                const int v = std::clamp(int(std::lround(cv)), -1, 254);
                editBrush([v](splash::TileBrush& e) { e.cell = v; }, "tilebrushcell");
            }
            if (fc.done) doc.endMerge();
            // Under the row, right edges lined up (it opens leftwards); above it when there is no room below.
            placePopupBelow("##tilecellpick", cellRow, ImVec2(1, 0));
            if (ImGui::BeginPopup("##tilecellpick")) {
                ImDrawList* pdl = ImGui::GetWindowDrawList();
                if (!img.ready()) {
                    ImGui::TextUnformatted("The tileset is not ready: pick a sprite sheet whose image loads.");
                } else {
                    // The whole tileset at a whole-texel zoom, a cell to click each, and Hole.
                    const float zoom = std::max(1.0f, std::floor(std::min(320.0f / img.width, 240.0f / img.height)));
                    const ImVec2 o = ImGui::GetCursorScreenPos();
                    const ImVec2 sz(img.width * zoom, img.height * zoom);
                    pdl->AddRectFilled(o, o + sz, rgb(0x1f232b));
                    ui::addTextureImage(pdl, (ImTextureID)(intptr_t)img.tex, o, o + sz);
                    for (int c = 0; c < img.cells(); c++) {
                        const ImVec2 m(o.x + (c % img.cols) * img.cellW * zoom,
                                       o.y + (c / img.cols) * img.cellH * zoom);
                        const ImRect cr(m, m + ImVec2(img.cellW * zoom, img.cellH * zoom));
                        ImGui::PushID(c);
                        Hit ch = interact("tilecell", cr);
                        nameRect("scene.tilecell." + std::to_string(c), cr);
                        pdl->AddRect(cr.Min, cr.Max,
                                     c == b.cell  ? color::accentHover
                                     : ch.hovered ? rgb(0xffffff, 160)
                                                  : rgb(0xffffff, 30),
                                     0, 0, c == b.cell ? 2.0f : 1.0f);
                        if (ch.clicked) {
                            editBrush([c](splash::TileBrush& e) { e.cell = c; });
                            ImGui::CloseCurrentPopup();
                        }
                        ImGui::PopID();
                    }
                    ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + sz.y + space::sm));
                    ImGui::Dummy(ImVec2(sz.x, 0));
                    float hw = 0;
                    if (button("scene.tilecell.hole", ImGui::GetCursorScreenPos(), nullptr, "Hole (draws nothing)",
                               ButtonKind::Ghost, &hw)) {
                        editBrush([](splash::TileBrush& e) { e.cell = -1; });
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::Dummy(ImVec2(hw, size::field + 2));
                }
                nameRect("scene.tilebrushcellpicker", ImGui::GetCurrentWindow()->Rect());
                ImGui::EndPopup();
            }

            const ImRect wl = row("ltilebrushwalk", "Walkable",
                                  "On: a player can stand here. Off: a wall; Tile.MoveActor stops at it.");
            const ImRect sw(ImVec2(wl.Min.x, wl.GetCenter().y - 8), ImVec2(wl.Min.x + 30, wl.GetCenter().y + 8));
            nameRect("scene.tilebrushwalk", sw);
            if (toggle("tilebrushwalk", sw, b.walkable))
                editBrush([](splash::TileBrush& e) { e.walkable = !e.walkable; });

            std::vector<std::string> kindItems;
            const int kinds = std::max(int(tb.kindNames.size()), b.kind + 1);
            for (int k = 0; k < kinds; k++) kindItems.push_back(std::to_string(k) + ": " + kindLabel(k));
            std::vector<const char*> kindPtrs;
            for (const std::string& k : kindItems) kindPtrs.push_back(k.c_str());
            const ImRect kr =
                row("ltilebrushkind", "Object kind",
                    "0: a plain tile. Anything else makes each cell painted with it an object Lua finds with "
                    "Tile.ObjectCount and Tile.ObjectAt (kind, id, x, z). The game decides what a kind means.");
            nameRect("scene.tilebrushkind", kr);
            const int kp = dropdownMenu("scene.tilebrushkind", kr, nullptr,
                                        kindItems[size_t(std::max(b.kind, 0))].c_str(), kindPtrs, b.kind);
            if (kp >= 0 && kp != b.kind) editBrush([kp](splash::TileBrush& e) { e.kind = kp; });
            if (b.kind != 0) {
                const ImRect ir = row("ltilebrushid", "Object id",
                                      "The id Tile.ObjectAt gives each of its cells; -1 numbers them 1, 2, 3 in "
                                      "reading order, per kind.");
                nameRect("scene.tilebrushid", ir);
                float iv = float(b.id);
                FieldEdit fi = numberField("tilebrushid", ir, std::to_string(b.id).c_str(), b.id < 0 ? "auto" : nullptr,
                                           0, nullptr, &iv, true);
                if (fi.changed) {
                    const int v = std::clamp(int(std::lround(iv)), -1, 255);
                    editBrush([v](splash::TileBrush& e) { e.id = v; }, "tilebrushid");
                }
                if (fi.done) doc.endMerge();
            }
        }

        // Kind labels: authoring only, the engine sees the numbers.
        y += space::md;
        text(dl, ImVec2(x0 + space::sm, y), f.medium, type::label, color::textDim, "Kind names");
        y += 22;
        const splash::Tilemap& tk = *doc.scene().tilemap;
        int removeKind = -1;
        for (int k = 1; k < int(tk.kindNames.size()); k++) {
            ImGui::PushID(3000 + k);
            const ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + size::field));
            const ImRect del(ImVec2(rr.Max.x - 26, rr.Min.y + 1), ImVec2(rr.Max.x - 4, rr.Max.y - 1));
            text(dl, ImVec2(rr.Min.x + space::sm, centerY(f.regular, type::body, rr.Min.y, rr.Max.y)), f.regular,
                 type::body, color::textDim, std::to_string(k).c_str());
            const ImRect field(ImVec2(rr.Min.x + 32, rr.Min.y), ImVec2(del.Min.x - space::sm, rr.Max.y));
            nameRect("scene.tilekind." + std::to_string(k), field);
            std::string typed;
            if (textField("tilekindname", field, tk.kindNames[size_t(k)], &typed, "Kind name", 32)) {
                const int kk = k;
                edit([&](splash::Tilemap& e) { e.kindNames[size_t(kk)] = typed; });
            }
            nameRect("scene.tilekind." + std::to_string(k) + ".delete", del);
            if (k == int(tk.kindNames.size()) - 1 &&
                iconButton("tilekinddel", del, icon::trash, false, "Remove the last kind's name"))
                removeKind = k;
            ImGui::PopID();
            y += size::field + space::xs;
        }
        if (removeKind >= 0) edit([](splash::Tilemap& e) { e.kindNames.pop_back(); });
        {
            float bw = 0;
            if (button("scene.tilekindadd", ImVec2(x0 + space::sm, y + 2), icon::plus, "Name a kind",
                       ButtonKind::Secondary, &bw, "A label for the next kind number, shown in the Object kind list"))
                edit([](splash::Tilemap& e) {
                    if (e.kindNames.empty()) e.kindNames.push_back("(none)");
                    e.kindNames.push_back("kind " + std::to_string(e.kindNames.size()));
                });
            y += size::field + 6 + space::sm;
        }

        // What export would refuse, as it is typed.
        const int si = splash::tilesetIndex(tk, sheets);
        splash::checkTilemap(
            tk, sheets, [&](size_t i) { return int(i) == si && img.ready() ? img.cells() : -1; }, errors);
        for (size_t i = 0; i < errors.size() && i < 6; i++) caption(errors[i], color::bad);
    }

    if (namedRectsOn()) {
        // Scripted tests: the map, its brushes, the problems, and what the last export wrote.
        const std::optional<splash::Tilemap>& t = doc.scene().tilemap;
        std::string line = "scene: tilemap ";
        if (!t) {
            line += "none";
        } else {
            line += "tileset " + (t->tileset.empty() ? std::string("-") : t->tileset) + " size " +
                    std::to_string(t->width) + "x" + std::to_string(t->height) + " brushes";
            for (const splash::TileBrush& b : t->brushes)
                line += " " + b.name + ":" + std::to_string(b.cell) + (b.walkable ? "W" : "S") + ":" +
                        std::to_string(b.kind) + ":" + std::to_string(b.id);
            if (t->brushes.empty()) line += " none";
            line += " kinds";
            for (size_t k = 1; k < t->kindNames.size(); k++) line += " " + t->kindNames[k];
            if (t->kindNames.size() <= 1) line += " none";
            line += " selected " + std::to_string(selBrush);
        }
        scriptLine("tilemap", line);
        std::string probs;
        for (const std::string& e : errors) probs += (probs.empty() ? "" : " | ") + e;
        scriptLine("tilemapproblems", "scene: tilemap problems " + (probs.empty() ? std::string("none") : probs));
        const std::optional<splash::ExportResult>& res = st.live.result();
        std::string ex = "none";
        if (res && res->ok() && res->stats.tilemap.bytes) {
            const auto& s = res->stats.tilemap;
            char b[128];
            std::snprintf(b, sizeof b, "tilemap %dx%d tile=%dx%d sheet=%d objects=%d bytes=%zu", s.width, s.height,
                          s.tileW, s.tileH, s.sheet, s.objects, s.bytes);
            ex = b;
        } else if (res && !res->ok()) {
            ex = "failed";
        }
        scriptLine("tilemapexport", "scene: tilemap export " + ex);
    }

    endSectionCard(dl, open, x0, x1, stop, y);
}

}  // namespace mainscreen
