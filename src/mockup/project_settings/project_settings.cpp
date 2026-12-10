#include "mockup/main_screen_internal.h"

namespace mockup {

// The Project settings tab of the inspector (#343): what the whole project
// shares, kept in files at its root, not in any scene: the build list
// (scenes.list), the VRAM layout (vram.json) and the disc (disc.json). The
// string table (strings.json) has its own window, opened from here or View >
// Strings. Shown whatever is selected; every change is saved at once and is
// not part of undo.
void projectSettings(State& st, ImDrawList* dl, ImRect r, float y, editor::Document& doc) {
    Fonts& f = fonts();
    ImGui::PushClipRect(ImVec2(r.Min.x, y), ImVec2(r.Max.x, r.Max.y - 1), true);
    // The tab's visible body: --scroll-to wheels it until a control is inside.
    nameRect("project.panel", ImRect(ImVec2(r.Min.x, y), ImVec2(r.Max.x, r.Max.y - 1)));
    const float x0 = r.Min.x + space::md, x1 = r.Max.x - space::md;
    static float scroll = 0;
    const float top0 = y;
    y -= scroll;

    ImRect ic(ImVec2(x0, y), ImVec2(x0 + 40, y + 40));
    dl->AddRectFilled(ic.Min, ic.Max, (color::accentHover & 0x00ffffffu) | (34u << IM_COL32_A_SHIFT), radius::card);
    textCentered(dl, ic, f.medium, type::icon + 3, color::accentHover, icon::folderOpen);
    const std::string projName = doc.projectRoot().empty() ? std::string("No project") : utf8(doc.projectRoot().filename());
    text(dl, ImVec2(ic.Max.x + space::md, y + 2), f.semibold, type::title, color::text, projName.c_str());
    text(dl, ImVec2(ic.Max.x + space::md, y + 22), f.regular, type::caption, color::textFaint,
         "Project settings, shared by every scene");
    y += 40 + space::lg;

    const std::optional<splash::ExportResult>& res = st.live.result();
    const splash::ExportStats* stats = res && res->ok() ? &res->stats : nullptr;
    const float lw = 112, rowH = 32;
    auto row = [&](const char* id, const char* label, const char* tip) {
        ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + rowH));
        y += rowH;
        return property(id, rr, lw, label, tip);
    };
    auto caption = [&](const std::string& s, ImU32 col) {
        float tx = x0 + space::sm + lw;
        dl->AddText(f.regular, type::caption, ImVec2(tx, y - 2), col, s.c_str(), nullptr, x1 - space::sm - tx);
        y += f.regular->CalcTextSizeA(type::caption, FLT_MAX, x1 - space::sm - tx, s.c_str()).y + space::xs;
    };
    (void)stats;
    (void)caption;

    // The build list (scenes.list): the scenes Play and Export write, in order.
    // A project setting, saved as soon as it changes and not part of undo.
    {
        namespace fs = std::filesystem;
        const fs::path root = doc.projectRoot();
        static fs::path cachedRoot;
        static std::vector<fs::path> list;
        static double readAt = -1;
        const double now = ImGui::GetTime();
        // Read again now and then, so files added or a list edited outside show up.
        if (root != cachedRoot || now - readAt > 1.0) {
            cachedRoot = root;
            readAt = now;
            list = editor::loadBuildList(root);
        }
        const std::vector<fs::path>& scenes = projectFileLists(root, now).scenes;
        auto save = [&](std::vector<fs::path> next) {
            if (editor::saveBuildList(root, next)) list = std::move(next);
            else notify(st, "Cannot write " + utf8(root / "scenes.list"), true);
            readAt = now;
        };
        const fs::path open = openSceneFile(doc);
        auto note = [&](const char* t) {
            const float tx = x0 + space::sm, w = x1 - space::sm - tx;
            dl->AddText(f.regular, type::caption, ImVec2(tx, y), color::textFaint, t, nullptr, w);
            y += f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t).y + space::xs;
        };
        auto listed = [&](const fs::path& p) {
            for (const fs::path& e : list)
                if (e.lexically_normal() == p.lexically_normal()) return true;
            return false;
        };

        const float stop = y;
        const bool sOpen = section("s_build", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::layers, color::textDim, "Build scenes",
                                   true, true, false);
        if (!sOpen) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        int move = -1, moveBy = 0, remove = -1, shown = 0, openPick = -1;
        std::error_code ec;
        RowDrag drag("build.drag", int(list.size()));
        for (size_t i = 0; i < list.size(); ++i) {
            const ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + 28));
            const bool there = fs::is_regular_file(root / list[i], ec);
            const bool isOpen = list[i].lexically_normal() == open.lexically_normal();
            // Missing files are left out of the build, so they get no number.
            const std::string num = there ? std::to_string(shown++) : "-";
            const float ty = centerY(f.regular, type::body, rr.Min.y, rr.Max.y);
            text(dl, ImVec2(rr.Min.x + space::xs, ty), f.medium, type::body, color::textFaint, num.c_str());
            // The scene's name; its project-relative path is the tooltip.
            const std::string rel = utf8(list[i].generic_u8string());
            const std::string shownName = list[i].extension() == ".scene" ? utf8(list[i].stem()) : utf8(list[i].filename());
            const std::string label = shownName + (there ? (isOpen ? "  (open)" : "") : "  (missing)");
            dl->AddText(f.regular, type::body, ImVec2(rr.Min.x + 28, ty), there ? (isOpen ? color::text : color::textDim) : color::warn,
                        label.c_str(), nullptr);
            ImGui::PushID(int(i));
            const float bw = 22;
            const ImRect up(ImVec2(rr.Max.x - 3 * bw - 4, rr.Min.y + 3), ImVec2(rr.Max.x - 2 * bw - 4, rr.Max.y - 3));
            const ImRect down(ImVec2(rr.Max.x - 2 * bw - 2, rr.Min.y + 3), ImVec2(rr.Max.x - bw - 2, rr.Max.y - 3));
            const ImRect del(ImVec2(rr.Max.x - bw, rr.Min.y + 3), ImVec2(rr.Max.x, rr.Max.y - 3));
            const ImRect grip(rr.Min, ImVec2(up.Min.x - 2, rr.Max.y));
            nameRect("build.row." + std::to_string(i), grip);
            // Double-click opens the scene (asking first when there are
            // unsaved changes); the open one and a missing file stay put.
            const Hit rh = interact("brow", grip);
            tooltip(rel.c_str());
            if (rh.hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && there && !isOpen && !rowDragging())
                openPick = int(i);
            drag.row(int(i), rr, grip, rel);
            nameRect("build.up." + std::to_string(i), up);
            nameRect("build.down." + std::to_string(i), down);
            nameRect("build.remove." + std::to_string(i), del);
            if (iconButton("bup", up, icon::arrowUp, false, "Move up", color::textDim, i > 0)) {
                move = int(i);
                moveBy = -1;
            }
            if (iconButton("bdown", down, icon::arrowDown, false, "Move down", color::textDim, i + 1 < list.size())) {
                move = int(i);
                moveBy = 1;
            }
            if (iconButton("bremove", del, icon::x, false, "Take out of the build")) remove = int(i);
            ImGui::PopID();
            y += 28;
        }
        const auto dropped = drag.end(dl);
        if (openPick >= 0) {
            request(st, doc, State::Pending::Recent, root / list[size_t(openPick)]);
        } else if (move >= 0) {
            std::vector<fs::path> next = list;
            std::swap(next[size_t(move)], next[size_t(move + moveBy)]);
            save(std::move(next));
        } else if (dropped) {
            std::vector<fs::path> next = list;
            ui::moveItem(next, dropped->first, dropped->second);
            save(std::move(next));
        } else if (remove >= 0) {
            std::vector<fs::path> next = list;
            next.erase(next.begin() + remove);
            save(std::move(next));
        }
        if (list.empty())
            note("Empty: Play and Export write the open scene alone.");
        std::vector<std::string> names;
        for (const fs::path& p : scenes)
            if (!listed(p)) names.push_back(utf8(p.generic_u8string()));
        std::vector<const char*> items;
        for (const std::string& n : names) items.push_back(n.c_str());
        const ImRect addRow(ImVec2(x0 + space::sm, y + space::xs), ImVec2(x0 + space::sm + 220, y + space::xs + size::field));
        nameRect("build.add", addRow);
        const int pick = dropdownMenu("build.add", addRow, icon::plus, names.empty() ? "Every scene is listed" : "Add scene", items, -1);
        if (pick >= 0) {
            std::vector<fs::path> next = list;
            const fs::path picked = fromUtf8(names[size_t(pick)]);
            // The first scene added to an empty list goes after the open one,
            // which stays scene 0 as it was before there was a list.
            if (next.empty() && !open.empty() && picked.lexically_normal() != open.lexically_normal() &&
                fs::is_regular_file(root / open, ec))
                next.push_back(open.generic_u8string());
            next.push_back(picked);
            save(std::move(next));
        }
        y += size::field + space::xs + space::sm;
        note("Play and Export start at scene 0. Scene.Load(i) opens scene i.");
        if (namedRectsOn()) {
            // Scripted tests: the list after every change.
            std::string now = "build:";
            for (size_t i = 0; i < list.size(); ++i)
                now += (i ? " | " : " ") + std::to_string(i) + " " + utf8(list[i].generic_u8string());
            if (list.empty()) now += " (empty)";
            static std::string reported;
            if (reported != now) {
                reported = now;
                std::printf("%s\n", now.c_str());
                std::fflush(stdout);
            }
        }
        if (!sOpen) {
            ImGui::PopClipRect();
            y = stop + 34 + space::md;
        } else {
            dl->AddRect(ImVec2(x0, stop), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
            y += space::sm + space::md;
        }
    }

    // The project's VRAM layout (vram.json): a map of where export packs the
    // framebuffers, atlases, CLUTs and fonts, and the prohibited areas the
    // packer keeps textures and CLUTs out of. A project setting, saved as soon
    // as it changes and not part of undo.
    {
        namespace fs = std::filesystem;
        using K = splash::ExportStats::VramKind;
        const fs::path root = doc.projectRoot();
        static fs::path cachedRoot;
        static splash::VramSettings vs;
        static double readAt = -1;
        const double now = ImGui::GetTime();
        auto same = [](const splash::VramSettings& a, const splash::VramSettings& b) {
            if (a.prohibited.size() != b.prohibited.size()) return false;
            for (size_t i = 0; i < a.prohibited.size(); ++i) {
                const auto &p = a.prohibited[i], &q = b.prohibited[i];
                if (p.x != q.x || p.y != q.y || p.w != q.w || p.h != q.h) return false;
            }
            return true;
        };
        // Read again now and then, so an edit made outside shows up (and re-exports).
        if (root != cachedRoot || now - readAt > 1.0) {
            const bool moved = root != cachedRoot;
            cachedRoot = root;
            readAt = now;
            splash::VramSettings disk = editor::loadVramSettings(root);
            if (!same(disk, vs)) {
                vs = std::move(disk);
                if (!moved) st.live.settingsChanged();
            }
        }
        auto save = [&](splash::VramSettings next) {
            for (auto& a : next.prohibited) a = splash::clampVramArea(a);
            if (editor::saveVramSettings(root, next)) {
                vs = std::move(next);
                st.live.settingsChanged();
            } else {
                notify(st, "Cannot write " + utf8(root / "vram.json"), true);
            }
            readAt = now;
        };
        auto note = [&](const std::string& t, ImU32 col) {
            const float tx = x0 + space::sm, w = x1 - space::sm - tx;
            dl->AddText(f.regular, type::caption, ImVec2(tx, y), col, t.c_str(), nullptr, w);
            y += f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t.c_str()).y + space::xs;
        };

        const float stop = y;
        const bool sOpen = section("s_vram", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::grid, color::textDim, "VRAM layout",
                                   true, true, false);
        if (!sOpen) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;

        // What occupies VRAM: the live export's map; before there is one, the
        // fixed reservations and the areas as they are set.
        std::vector<splash::ExportStats::VramRect> map;
        if (res && !res->stats.vramMap.empty()) {
            map = res->stats.vramMap;
        } else {
            if (doc.scene().settings.videoMode == splash::VideoMode::W640x480i) {
                map.push_back({K::Framebuffer, 0, 0, 640, 480, "Framebuffer (640x480), interlaced"});
            } else {
                map.push_back({K::Framebuffer, 0, 0, 320, 240, "Framebuffer 0 (320x240)"});
                map.push_back({K::Framebuffer, 0, 256, 320, 240, "Framebuffer 1 (320x240)"});
            }
            map.push_back({K::Reserved, 960, 0, 64, 512, "Font column (x 960, reserved)"});
            for (size_t i = 0; i < vs.prohibited.size(); ++i) {
                const auto& a = vs.prohibited[i];
                map.push_back({K::Prohibited, a.x, a.y, a.w, a.h, "Prohibited area " + std::to_string(i + 1)});
            }
        }
        auto kindColor = [](K k) -> ImU32 {
            switch (k) {
                case K::Framebuffer: return rgb(0x4f9bef);
                case K::Reserved: return rgb(0x7d8496);
                case K::Prohibited: return color::bad;
                case K::Atlas4: return rgb(0x5ccfe0);
                case K::Atlas8: return color::good;
                case K::Atlas16: return color::accent;
                case K::Clut: return color::warn;
                case K::Font: return rgb(0xe8d36a);
            }
            return color::textDim;
        };
        auto withAlpha = [](ImU32 c, unsigned a) { return (c & 0x00ffffffu) | (a << IM_COL32_A_SHIFT); };

        const float mx0 = x0 + space::sm, mx1 = x1 - space::sm;
        const float scale = (mx1 - mx0) / float(splash::kVramWidth);
        const ImRect mapR(ImVec2(mx0, y), ImVec2(mx1, y + std::floor(scale * splash::kVramHeight)));
        nameRect("vram.map", mapR);
        auto toScreen = [&](int x, int yy, int w, int h) {
            ImVec2 a(mapR.Min.x + std::floor(x * scale), mapR.Min.y + std::floor(yy * scale));
            ImVec2 b(mapR.Min.x + std::floor((x + w) * scale), mapR.Min.y + std::floor((yy + h) * scale));
            // A CLUT is one line: keep it visible.
            if (b.y - a.y < 2) b.y = a.y + 2;
            if (b.x - a.x < 2) b.x = a.x + 2;
            return ImRect(a, b);
        };
        auto snap8 = [&](float px, float py) {
            int vx = int(std::lround((px - mapR.Min.x) / scale / 8.f)) * 8;
            int vy = int(std::lround((py - mapR.Min.y) / scale / 8.f)) * 8;
            return std::array<int, 2>{std::clamp(vx, 0, splash::kVramWidth), std::clamp(vy, 0, splash::kVramHeight)};
        };

        dl->AddRectFilled(mapR.Min, mapR.Max, color::field, radius::field);
        // Texture pages are 64 words by 256 lines.
        for (int gx = 64; gx < splash::kVramWidth; gx += 64)
            dl->AddLine(ImVec2(mapR.Min.x + std::floor(gx * scale), mapR.Min.y),
                        ImVec2(mapR.Min.x + std::floor(gx * scale), mapR.Max.y), rgb(0xffffff, 10));
        dl->AddLine(ImVec2(mapR.Min.x, mapR.Min.y + std::floor(256 * scale)), ImVec2(mapR.Max.x, mapR.Min.y + std::floor(256 * scale)),
                    rgb(0xffffff, 22));

        const Hit mh = interact("vram.map", mapR);
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        int hovered = -1;
        // Drawn back to front: prohibited areas last, over what they cover.
        const K order[] = {K::Framebuffer, K::Reserved, K::Atlas16, K::Atlas8, K::Atlas4, K::Font, K::Clut, K::Prohibited};
        for (K k : order)
            for (size_t i = 0; i < map.size(); ++i) {
                const auto& m = map[i];
                if (m.kind != k) continue;
                const ImRect rr = toScreen(m.x, m.y, m.w, m.h);
                const ImU32 c = kindColor(k);
                const bool prohibited = k == K::Prohibited;
                dl->AddRectFilled(rr.Min, rr.Max, withAlpha(c, prohibited ? 120u : k == K::Clut ? 230u : 80u));
                if (k != K::Clut) dl->AddRect(rr.Min, rr.Max, withAlpha(c, prohibited ? 255u : 200u));
                if (k == K::Framebuffer && rr.GetWidth() > 90) {
                    // A buffer taller than 256 lines is a 640x480 scene's one interlaced buffer.
                    const std::string t = m.h > 256 ? std::string("Framebuffer, interlaced")
                                                    : "Framebuffer " + std::to_string(m.y >= 256 ? 1 : 0);
                    textCentered(dl, rr, f.regular, type::caption, withAlpha(c, 220u), t.c_str());
                }
                if (mh.hovered && rr.Contains(mouse)) hovered = int(i);  // last drawn wins
            }
        // A drag on the map draws a new prohibited area, snapped to 8 words and lines.
        static bool dragging = false;
        static std::array<int, 2> dragFrom{}, dragTo{};
        if (mh.held && ImGui::IsMouseDragPastThreshold(0, 3.f)) {
            dragging = true;
            dragFrom = snap8(ImGui::GetIO().MouseClickedPos[0].x, ImGui::GetIO().MouseClickedPos[0].y);
            dragTo = snap8(mouse.x, mouse.y);
        }
        if (dragging) {
            const int ax = std::min(dragFrom[0], dragTo[0]), ay = std::min(dragFrom[1], dragTo[1]);
            const int aw = std::abs(dragTo[0] - dragFrom[0]), ah = std::abs(dragTo[1] - dragFrom[1]);
            if (mh.held) {
                const ImRect rr = toScreen(ax, ay, std::max(aw, 1), std::max(ah, 1));
                dl->AddRectFilled(rr.Min, rr.Max, withAlpha(color::bad, 90u));
                dl->AddRect(rr.Min, rr.Max, color::text);
                const std::string t = std::to_string(ax) + "," + std::to_string(ay) + "  " + std::to_string(aw) + "x" + std::to_string(ah);
                text(dl, ImVec2(rr.Max.x + 4, rr.Max.y + 2), f.regular, type::caption, color::text, t.c_str());
            } else {
                dragging = false;
                if (aw >= 8 && ah >= 8) {
                    splash::VramSettings next = vs;
                    next.prohibited.push_back({ax, ay, aw, ah});
                    save(std::move(next));
                }
            }
        }
        if (hovered >= 0 && !dragging) {
            const auto& m = map[size_t(hovered)];
            const ImRect rr = toScreen(m.x, m.y, m.w, m.h);
            dl->AddRect(rr.Min - ImVec2(1, 1), rr.Max + ImVec2(1, 1), color::text);
            const std::string t = m.label + "\n" + std::to_string(m.x) + ", " + std::to_string(m.y) + "   " + std::to_string(m.w) + " x " +
                                  std::to_string(m.h);
            tooltip(t.c_str());
        } else if (mh.hovered && !dragging) {
            tooltip("Drag to mark an area textures and CLUTs must stay out of.");
        }
        dl->AddRect(mapR.Min, mapR.Max, color::borderStrong, radius::field);
        y = mapR.Max.y + space::sm;

        // Legend: the kinds on the map, wrapping.
        {
            const std::pair<K, const char*> kinds[] = {{K::Framebuffer, "Framebuffer"}, {K::Reserved, "Reserved"}, {K::Atlas16, "16 bpp"},
                                                       {K::Atlas8, "8 bpp"},           {K::Atlas4, "4 bpp"},     {K::Clut, "CLUT"},
                                                       {K::Font, "Font"},              {K::Prohibited, "Prohibited"}};
            float lx = mx0;
            const float lh = 16;
            for (const auto& [k, name] : kinds) {
                const float w = 10 + space::xs + measure(f.regular, type::caption, name).x;
                if (lx + w > mx1 && lx > mx0) {
                    lx = mx0;
                    y += lh;
                }
                const float cy = y + lh * 0.5f;
                dl->AddRectFilled(ImVec2(lx, cy - 5), ImVec2(lx + 10, cy + 5), withAlpha(kindColor(k), k == K::Prohibited ? 160u : 140u), 2);
                text(dl, ImVec2(lx + 10 + space::xs, centerY(f.regular, type::caption, y, y + lh)), f.regular, type::caption, color::textDim,
                     name);
                lx += w + space::md;
            }
            y += lh + space::sm;
        }

        // The line is there before the first export lands too, so the rows
        // and Add area below it do not move when it does.
        {
            const std::string used =
                stats ? "VRAM used: " + kb(stats->vramBytes()) + " KB of 1024 KB"
                      : std::string(res ? "VRAM used: unknown, the export failed" : "VRAM used: measuring...");
            text(dl, ImVec2(mx0, centerY(f.regular, type::body, y, y + 20)), f.regular, type::body,
                 stats ? color::text : color::textFaint, used.c_str());
            y += 20 + space::xs;
        }
        if (res)
            for (const std::string& e : res->errors)
                if (e.find("does not fit") != std::string::npos || e.find("runs at 640x480") != std::string::npos)
                    note(e, color::bad);

        // One row per area: x, y, w, h and a remove button.
        text(dl, ImVec2(mx0, centerY(f.medium, type::label, y, y + 22)), f.medium, type::label, color::textDim, "Prohibited areas");
        y += 22;
        int remove = -1;
        for (size_t i = 0; i < vs.prohibited.size(); ++i) {
            const auto& a = vs.prohibited[i];
            const ImRect rr(ImVec2(mx0, y), ImVec2(mx1, y + 28));
            ImGui::PushID(int(i) + 7000);
            const float numW = 22, bw = 22, gap = space::xs;
            const float fx0 = rr.Min.x + numW, fx1 = rr.Max.x - bw - gap;
            const float fw = (fx1 - fx0 - 3 * gap) / 4;
            const std::string num = std::to_string(i + 1);
            text(dl, ImVec2(rr.Min.x + 2, centerY(f.medium, type::body, rr.Min.y, rr.Max.y)), f.medium, type::body, color::textFaint,
                 num.c_str());
            const char* ids[4] = {"x", "y", "w", "h"};
            const char* labels[4] = {"X", "Y", "W", "H"};
            const ImU32 axes[4] = {color::axisX, color::axisY, color::axisZ, color::accent};
            const int vals[4] = {a.x, a.y, a.w, a.h};
            for (int k = 0; k < 4; ++k) {
                const ImRect fr(ImVec2(fx0 + k * (fw + gap), rr.Min.y + 2), ImVec2(fx0 + k * (fw + gap) + fw, rr.Max.y - 2));
                nameRect("vram." + std::string(ids[k]) + "." + std::to_string(i), fr);
                float v = float(vals[k]);
                const std::string shown = std::to_string(vals[k]);
                FieldEdit fe = numberField(ids[k], fr, shown.c_str(), nullptr, axes[k], labels[k], &v);
                if (fe.changed) {
                    splash::VramSettings next = vs;
                    auto& n = next.prohibited[i];
                    int* fld[4] = {&n.x, &n.y, &n.w, &n.h};
                    *fld[k] = int(std::lround(v));
                    save(std::move(next));
                }
            }
            const ImRect del(ImVec2(rr.Max.x - bw, rr.Min.y + 3), ImVec2(rr.Max.x, rr.Max.y - 3));
            nameRect("vram.remove." + std::to_string(i), del);
            if (iconButton("vremove", del, icon::x, false, "Remove this area")) remove = int(i);
            ImGui::PopID();
            y += 28 + space::xxs;
        }
        if (remove >= 0) {
            splash::VramSettings next = vs;
            next.prohibited.erase(next.prohibited.begin() + remove);
            save(std::move(next));
        }
        if (vs.prohibited.empty()) note("None: the packer may use all of VRAM but the framebuffers and x 960.", color::textFaint);

        // Add area: 64 x 64 at the first spot clear of the framebuffers, the
        // font column and the other areas.
        float addW = 0;
        const ImVec2 addAt(mx0, y + space::xs);
        if (button("vram.add", addAt, icon::plus, "Add area", ButtonKind::Secondary, &addW,
                   "A 64 x 64 area at the first free spot; drag on the map for any size")) {
            auto clear = [&](int ax, int ay) {
                auto hit = [&](int bx, int by, int bw2, int bh) { return ax < bx + bw2 && bx < ax + 64 && ay < by + bh && by < ay + 64; };
                if (hit(0, 0, 320, 240) || hit(0, 256, 320, 240) || hit(960, 0, 64, 512)) return false;
                for (const auto& p : vs.prohibited)
                    if (hit(p.x, p.y, p.w, p.h)) return false;
                return true;
            };
            splash::VramSettings next = vs;
            bool found = false;
            for (int ay = 0; ay + 64 <= splash::kVramHeight && !found; ay += 8)
                for (int ax = 0; ax + 64 <= splash::kVramWidth && !found; ax += 8)
                    if (clear(ax, ay)) {
                        next.prohibited.push_back({ax, ay, 64, 64});
                        found = true;
                    }
            if (found) save(std::move(next));
            else notify(st, "No free 64 x 64 spot left in VRAM", true);
        }
        nameRect("vram.add", ImRect(addAt, addAt + ImVec2(addW, size::field + 6)));
        y += size::field + 6 + space::xs + space::sm;
        note("Areas are in 16-bit words and lines (VRAM is 1024 x 512). Textures and CLUTs stay out of them; saved in vram.json "
             "for every scene.",
             color::textFaint);
        if (namedRectsOn()) {
            // Scripted tests: the areas after every change.
            std::string now2 = "vram:";
            for (size_t i = 0; i < vs.prohibited.size(); ++i) {
                const auto& a = vs.prohibited[i];
                now2 += std::string(i ? " | " : " ") + std::to_string(a.x) + "," + std::to_string(a.y) + "," + std::to_string(a.w) + "," +
                        std::to_string(a.h);
            }
            if (vs.prohibited.empty()) now2 += " none";
            static std::string reported;
            if (reported != now2) {
                reported = now2;
                std::printf("%s\n", now2.c_str());
                std::fflush(stdout);
            }
        }
        if (!sOpen) {
            ImGui::PopClipRect();
            y = stop + 34 + space::md;
        } else {
            dl->AddRect(ImVec2(x0, stop), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
            y += space::sm + space::md;
        }
    }

    // The project's disc settings (disc.json): the volume name and the
    // licence data Export writes into sectors 0-15. A project setting like
    // vram.json, saved as soon as it changes and not part of undo.
    {
        namespace fs = std::filesystem;
        const fs::path root = doc.projectRoot();
        static fs::path cachedRoot;
        static splash::DiscSettings ds;
        static std::string licenceError;
        static double readAt = -1;
        const double now = ImGui::GetTime();
        auto resolve = [&] {
            licenceError.clear();
            if (!root.empty()) splash::resolveLicence(ds.licence, root, licenceError);
        };
        // Read again now and then, so an edit made outside (or a licence
        // file that appears or changes) shows up.
        if (root != cachedRoot || now - readAt > 1.0) {
            cachedRoot = root;
            readAt = now;
            ds = editor::loadDiscSettings(root);
            resolve();
        }
        auto save = [&](splash::DiscSettings next) {
            if (editor::saveDiscSettings(root, next)) {
                ds = std::move(next);
                resolve();
            } else {
                notify(st, "Cannot write " + utf8(root / "disc.json"), true);
            }
            readAt = now;
        };
        {
            std::optional<std::string> picked;
            {
                std::lock_guard<std::mutex> lock(g_licenceMutex);
                picked.swap(g_licencePicked);
            }
            if (picked && !root.empty()) {
                // Inside the project it is kept relative, so the project can move.
                std::error_code ec;
                const fs::path abs = fs::weakly_canonical(fs::path(std::u8string(picked->begin(), picked->end())), ec);
                const fs::path base = fs::weakly_canonical(root, ec);
                const fs::path rel = abs.lexically_relative(base);
                const std::u8string u = (!rel.empty() && *rel.begin() != "..") ? rel.generic_u8string() : abs.generic_u8string();
                splash::DiscSettings next = ds;
                next.licence = std::string(u.begin(), u.end());
                save(std::move(next));
            }
        }
        const std::string licenceFile = [&] {
            const fs::path p(std::u8string(ds.licence.begin(), ds.licence.end()));
            return utf8(p.filename());
        }();

        const float stop = y;
        const bool sOpen = section("s_disc", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::hardDrive, color::textDim, "Disc", true,
                                   true, false);
        if (!sOpen) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;

        // Volume label: empty = what Export takes from the scene name.
        const std::string fallback = splash::discVolume("", doc.sceneStem());
        const ImRect vr = row("ldiscvolume", "Volume label",
                              "The disc's volume name: A-Z, 0-9 and _, at most 31. Empty, Export uses the scene name.");
        nameRect("disc.volume", vr);
        std::string typed;
        if (textField("discvolume", vr, ds.volume, &typed, fallback.c_str(), 31, volumeChar)) {
            splash::DiscSettings next = ds;
            next.volume = typed;  // volumeChar kept it to the volume name's characters
            save(std::move(next));
        }

        // Boot logo: off, Export writes the psxsplash build without it.
        {
            const ImRect br = row("ldisclogo", "Boot logo",
                                  "On: the disc plays the psxsplash logo and jingle before your first scene. Off: Export puts the "
                                  "psxsplash build without them on the disc, so the game starts straight in scene 0.");
            const ImRect sw(ImVec2(br.Min.x, br.GetCenter().y - 8), ImVec2(br.Min.x + 30, br.GetCenter().y + 8));
            nameRect("disc.bootlogo", sw);
            const char* state = ds.bootLogo ? "Logo and jingle before scene 0" : "Off: starts straight in scene 0";
            text(dl, ImVec2(sw.Max.x + space::sm, centerY(f.regular, type::caption, br.Min.y, br.Max.y)), f.regular, type::caption,
                 color::textFaint, state);
            if (toggle("disclogo", sw, ds.bootLogo) && !root.empty()) {
                splash::DiscSettings next = ds;
                next.bootLogo = !ds.bootLogo;
                save(std::move(next));
            }
            if (namedRectsOn() && ImGui::GetFrameCount() > 1 && !root.empty())
                scriptLine("disclogo", std::string("disc logo: ") + (ds.bootLogo ? "on" : "off"));
        }

        // Read speed: single for burned discs.
        {
            const ImRect br = row("ldiscspeed", "Single speed",
                                  "For burned discs. A console's laser can read a CD-R perfectly at single speed and "
                                  "badly at double, where movies skip and scenes can fail to load. On: the whole disc "
                                  "reads at single speed. Scenes load half as fast, and movies want psxavenc -x 1 and "
                                  "Movie.Play(name, {speed = 1}).");
            const ImRect sw(ImVec2(br.Min.x, br.GetCenter().y - 8), ImVec2(br.Min.x + 30, br.GetCenter().y + 8));
            nameRect("disc.singlespeed", sw);
            const char* state = ds.singleSpeed ? "Reads at single speed" : "Off: reads at double speed";
            text(dl, ImVec2(sw.Max.x + space::sm, centerY(f.regular, type::caption, br.Min.y, br.Max.y)), f.regular,
                 type::caption, color::textFaint, state);
            if (toggle("discspeed", sw, ds.singleSpeed) && !root.empty()) {
                splash::DiscSettings next = ds;
                next.singleSpeed = !ds.singleSpeed;
                save(std::move(next));
            }
            if (namedRectsOn() && ImGui::GetFrameCount() > 1 && !root.empty())
                scriptLine("discspeed", std::string("disc speed: ") + (ds.singleSpeed ? "single" : "double"));
        }

        // Licence: none, the built-in psxsplash one, or a file.
        const int cur = ds.licence == "none" ? 0 : ds.licence.empty() || ds.licence == "psxsplash" ? 1 : 2;
        const std::string shown = cur == 0 ? "None" : cur == 1 ? "psxsplash" : licenceFile;
        const ImRect lr = row("ldisclicence", "Licence",
                              "The licence data in the disc's first 16 sectors. A retail console's BIOS checks it before booting; "
                              "emulators and modded consoles do not need it.");
        nameRect("disc.licence", lr);
        const int pick =
            dropdownMenu("disc.licence", lr, nullptr, shown.c_str(), {"None", "psxsplash", "Choose file...", "Build..."}, cur);
        // The builder: rows under the licence's lines, drawn only while open.
        static bool buildOpen = false;
        static std::string buildTop, buildBottom, buildTmdName, buildTmdError;
        static std::vector<uint8_t> buildTmd;  // the picked file, or the current licence's logo
        static splash::LicenceRegion buildRegion = splash::LicenceRegion::Japan;
        // A picked model: converted (splash::modelToLicenceTmd) at buildLogoSize percent.
        static fs::path buildModel;
        static int buildLogoSize = 100, buildConvertedSize = 100;
        static std::string buildConverted;  // "<name> converted: ..." for the status line
        auto convertModel = [&] {
            buildConvertedSize = buildLogoSize;
            splash::LicenceTmdOptions opt;
            opt.size = float(buildLogoSize) / 100;
            splash::LicenceTmdReport rep;
            std::string err;
            buildTmd.clear();
            buildConverted.clear();
            buildTmdError.clear();
            if (!splash::modelToLicenceTmd(buildModel, opt, buildTmd, rep, err)) {
                buildTmdError = buildTmdName + ": " + err;
                return;
            }
            buildConverted = buildTmdName + " converted: " + std::to_string(rep.trianglesOut) + " triangles, " +
                             std::to_string(rep.bytes) + " bytes";
            if (rep.simplified) buildConverted += ", simplified from " + std::to_string(rep.trianglesIn);
        };
        if (pick == 3) {
            buildModel.clear();
            buildConverted.clear();
            buildLogoSize = 100;
            // The current licence's logo and text, or psxsplash's when it has none.
            std::string why;
            std::vector<splash::LicenceSector> from = splash::resolveLicence(ds.licence, root, why);
            if (from.size() < 12) from = splash::parseLicence(splash::psxsplashLicence(), why);
            buildTmd = splash::licenceTmd(from);
            std::tie(buildTop, buildBottom) = splash::licenceText(from);
            buildRegion = splash::licenceRegionOf(from);
            buildTmdName.clear();
            buildTmdError.clear();
            buildOpen = true;
        }
        if (pick == 0 || pick == 1) {
            if (pick != cur) {
                splash::DiscSettings next = ds;
                next.licence = pick == 0 ? "none" : "psxsplash";
                save(std::move(next));
            }
        } else if (pick == 2) {
            const std::string loc = utf8(root);
            ui::showOpenFileDialog("licence", onLicencePicked, nullptr, kLicenceFilter, 2, root.empty() ? nullptr : loc.c_str(), false);
        }
        // One dim line, then room for the error, there from the first frame
        // so nothing below moves when one shows.
        const std::string about = cur == 0   ? "No licence data: with a Sony BIOS some emulators then glitch"
                                  : cur == 1 ? "psxsplash licence: the boot logo reads Created with psxsplash"
                                             : licenceFile;
        {
            // Fixed heights (two lines, then three), whatever the text wraps to.
            const float tx = x0 + space::sm, tw = x1 - space::sm - tx;
            const float lineH = f.regular->CalcTextSizeA(type::caption, FLT_MAX, 0, "A").y;
            const ImRect ar(ImVec2(tx, y - 2), ImVec2(tx + tw, y - 2 + 2 * lineH));
            const ImVec4 aclip(ar.Min.x, ar.Min.y, ar.Max.x, ar.Max.y);
            dl->AddText(f.regular, type::caption, ar.Min, color::textFaint, about.c_str(), nullptr, tw, &aclip);
            y += 2 * lineH + space::xs;
            const float errH = 3 * lineH;
            const ImRect er(ImVec2(tx, y - 2), ImVec2(tx + tw, y - 2 + errH));
            if (!licenceError.empty()) {
                // The full path is long and the line above names the file.
                std::string msg = licenceError;
                const fs::path p(std::u8string(ds.licence.begin(), ds.licence.end()));
                const std::string full = utf8(p.is_relative() ? root / p : p);
                if (!full.empty() && msg.rfind(full + ": ", 0) == 0) msg.erase(0, full.size() + 2);
                for (size_t at; !full.empty() && (at = msg.find(full)) != std::string::npos;) msg.replace(at, full.size(), licenceFile);
                const ImVec4 clip(er.Min.x, er.Min.y, er.Max.x, er.Max.y);
                dl->AddText(f.regular, type::caption, er.Min, color::warn, msg.c_str(), nullptr, tw, &clip);
                nameRect("disc.error", er);
                interact("discerror", er);
                tooltip(licenceError.c_str());
            }
            y += errH + space::xs;
        }
        if (pick >= 0 && pick <= 2) buildOpen = false;

        // Licence builder: a TMD logo and two text lines into
        // <project>/custom-licence.dat (splash::buildLicence), which then is
        // the licence.
        if (buildOpen) {
            {
                std::optional<std::string> picked;
                {
                    std::lock_guard<std::mutex> lock(g_licenceTmdMutex);
                    picked.swap(g_licenceTmdPicked);
                }
                if (picked) {
                    const fs::path p(std::u8string(picked->begin(), picked->end()));
                    buildTmdName = utf8(p.filename());
                    buildTmdError.clear();
                    buildModel.clear();
                    buildConverted.clear();
                    if (splash::canImportModel(p)) {
                        buildModel = p;
                        convertModel();
                    } else if (std::ifstream in(p, std::ios::binary); in) {
                        buildTmd.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
                    } else {
                        buildTmdError = "Cannot read " + buildTmdName;
                    }
                }
            }
            const float tx = x0 + space::sm, tw = x1 - space::sm - tx;
            const float lineH = f.regular->CalcTextSizeA(type::caption, FLT_MAX, 0, "A").y;
            dl->AddText(f.regular, type::caption, ImVec2(tx, y - 2), color::textFaint,
                        "Build a licence from a logo (a TMD or a model) and two lines of text.", nullptr, tw);
            y += lineH + space::xs;

            const ImRect mr = row("ldisclictmd", "Logo (.tmd or model)",
                                  "The logo the BIOS shows: a TMD model of flat triangles, at most 14336 bytes. A model "
                                  "(glTF, FBX, OBJ, .blend) is converted to flat triangles, as seen from the front, and "
                                  "simplified when it does not fit.");
            const float bh = size::field + 6;
            const ImVec2 bp(mr.Min.x, mr.GetCenter().y - bh / 2);
            if (button("disc.licence.tmd", bp, nullptr, "Choose file...", ButtonKind::Secondary)) {
                const std::string loc = utf8(root);
                ui::showOpenFileDialog("licencetmd", onLicenceTmdPicked, nullptr, kTmdFilter, 2,
                                       root.empty() ? nullptr : loc.c_str(), false);
            }
            const float nameX = bp.x + buttonWidth(nullptr, "Choose file...") + space::xs;
            const std::string tmdShown = buildTmdName.empty() ? "from current licence" : buildTmdName;
            const ImVec4 nclip(nameX, mr.Min.y, x1 - space::xs, mr.Max.y);
            dl->AddText(f.regular, type::caption, ImVec2(nameX, centerY(f.regular, type::caption, mr.Min.y, mr.Max.y)),
                        buildTmdName.empty() ? color::textFaint : color::text, tmdShown.c_str(), nullptr, 0.0f, &nclip);
            if (!buildModel.empty()) {
                const ImRect sr = row("ldisclicsize", "Logo size",
                                      "How large the converted model is drawn: 100% fills the stock logo's box (10 to 200%).");
                nameRect("disc.licence.logosize", sr);
                float v = float(buildLogoSize);
                const FieldEdit fe = numberField("disclicsize", sr, std::to_string(buildLogoSize).c_str(), "%", 0, nullptr, &v, true);
                if (fe.changed) buildLogoSize = std::clamp(int(std::lround(v)), 10, 200);
                // A conversion takes up to a second: a drag converts once, when released.
                if ((fe.done || (fe.changed && !fe.scrubbed)) && buildLogoSize != buildConvertedSize) convertModel();
            }

            static const char* const regionItems[3] = {"Japan", "America", "Europe"};
            const int curRegion = int(buildRegion);
            const ImRect rr = row("ldisclicregion", "Region",
                                  "The console region whose sector layout the licence takes. America and Europe allow a "
                                  "38-byte bottom line.");
            nameRect("disc.licence.region", rr);
            const int rp = dropdownMenu("disc.licence.region", rr, nullptr, regionItems[curRegion],
                                        {regionItems[0], regionItems[1], regionItems[2]}, curRegion);
            if (rp >= 0) buildRegion = splash::LicenceRegion(rp);
            {
                const char* note = "The Japanese BIOS (SCPH-5500) shows its menu for a licence whose text is not Sony's, "
                                   "and stops at the intro for a logo that is not Sony's (measured in pcsx-redux).";
                const float nh = f.regular->CalcTextSizeA(type::caption, FLT_MAX, tw, note).y;
                dl->AddText(f.regular, type::caption, ImVec2(tx, y - 2), color::textFaint, note, nullptr, tw);
                y += nh + space::xs;
            }
            const size_t bottomMax = buildRegion == splash::LicenceRegion::Japan ? 32 : 38;
            const std::string bottomTip = "The second line of text under the logo: printable ASCII, at most " +
                                          std::to_string(bottomMax) + " bytes.";

            const ImRect topR = row("ldisclictop", "Top line", "The first line of text under the logo: printable ASCII, at most 32 bytes.");
            nameRect("disc.licence.top", topR);
            std::string typed;
            if (textField("disclictop", topR, buildTop, &typed, nullptr, 32)) buildTop = typed;
            const ImRect botR =
                row("ldisclicbottom", "Bottom line", bottomTip.c_str());
            nameRect("disc.licence.bottom", botR);
            if (textField("disclicbottom", botR, buildBottom, &typed, nullptr, bottomMax)) buildBottom = typed;

            // What a Build now would do: the first check that fails, or the logo's size.
            std::string status;
            bool good = false;
            if (!buildTmdError.empty()) {
                status = buildTmdError;
            } else if (const splash::TmdCheck c = splash::checkLicenceTmd(buildTmd); !c.ok) {
                status = c.error;
            } else if (std::string e = splash::licenceLineError(buildTop); !e.empty()) {
                status = "Top line: " + e;
            } else if (std::string e2 = splash::licenceLineError(buildBottom, bottomMax); !e2.empty()) {
                status = "Bottom line: " + e2;
            } else {
                good = true;
                status = !buildConverted.empty()
                             ? buildConverted
                             : "TMD ok, " + std::to_string(c.triangles) + (c.triangles == 1 ? " triangle" : " triangles");
            }
            {
                // Two lines, whatever the message wraps to, so the buttons stay put.
                const ImRect sr(ImVec2(tx, y + space::xs - 2), ImVec2(tx + tw, y + space::xs - 2 + 2 * lineH));
                const ImVec4 sclip(sr.Min.x, sr.Min.y, sr.Max.x, sr.Max.y);
                dl->AddText(f.regular, type::caption, sr.Min, good ? color::textDim : color::warn, status.c_str(), nullptr, tw,
                            &sclip);
                nameRect("disc.licence.status", sr);
                y += space::xs + 2 * lineH + space::xs;
            }

            const bool canBuild = good && !root.empty();
            ImGui::BeginDisabled(!canBuild);
            const bool doBuild = button("disc.licence.build", ImVec2(tx, y), nullptr, "Build", ButtonKind::Primary, nullptr,
                                        root.empty() ? "Open a project first" : "Writes custom-licence.dat in the project and uses it");
            ImGui::EndDisabled();
            const bool doCancel = button("disc.licence.cancel", ImVec2(tx + buttonWidth(nullptr, "Build") + space::sm, y), nullptr,
                                         "Cancel", ButtonKind::Ghost);
            y += bh + space::sm;
            scriptLine("disclicbuild", std::string("disc: licence build ") + splash::licenceRegionName(buildRegion) + " \"" +
                                           buildTop + "\" \"" + buildBottom + "\" " + status);
            if (doBuild && canBuild) {
                std::vector<uint8_t> bytes;
                std::string err;
                const fs::path out = root / "custom-licence.dat";
                bool wrote = false;
                if (splash::buildLicence(buildTmd, buildTop, buildBottom, bytes, err, buildRegion)) {
                    std::ofstream o(out, std::ios::binary | std::ios::trunc);
                    o.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
                    o.close();
                    wrote = !o.fail();
                    if (!wrote) err = "Cannot write " + utf8(out);
                }
                if (wrote) {
                    splash::DiscSettings next = ds;
                    next.licence = "custom-licence.dat";
                    save(std::move(next));
                    buildOpen = false;
                } else {
                    notify(st, err, true);
                }
            } else if (doCancel) {
                buildOpen = false;
            }
        }

        // Preview boot screen: the real BIOS (Play settings' BIOS) showing
        // this licence in pcsx-redux, run in the background, its frame under
        // the button (startLicencePreview, pollLicencePreview). With no BIOS,
        // or the Simulated toggle on, a software re-render instead, redrawn
        // when the licence changes (simulateLicencePreview).
        if (cur != 0) {
            State::Play::LicencePreview& lp = st.play.licencePreview;
            const bool busy = lp.emu.running();
            const float tx = x0 + space::sm, tw = x1 - space::sm - tx;
            const float lineH = f.regular->CalcTextSizeA(type::caption, FLT_MAX, 0, "A").y;
            const float bh = size::field + 6;
            ImGui::BeginDisabled(busy || root.empty());
            const char* label = busy ? "Booting..." : "Preview boot screen";
            const bool doPreview =
                button("disc.licence.preview", ImVec2(tx, y), nullptr, label, ButtonKind::Secondary, nullptr,
                       root.empty() ? "Open a project first"
                                    : "Boots this licence on the BIOS set in Play settings, in pcsx-redux, and shows its boot screen "
                                      "(with no BIOS, or Simulated on, a software re-render of it)");
            ImGui::EndDisabled();
            const float swX = tx + buttonWidth(nullptr, label) + space::md, swY = y + bh / 2;
            const ImRect simSw(ImVec2(swX, swY - 8), ImVec2(swX + 30, swY + 8));
            nameRect("disc.licence.previewsim", simSw);
            if (toggle("previewsim", simSw, lp.simulated)) lp.simulated = !lp.simulated;
            dl->AddText(f.regular, type::caption, ImVec2(simSw.Max.x + space::xs, swY - lineH / 2), color::textFaint, "Simulated");
            y += bh + space::xs;
            if (doPreview && !busy && !root.empty()) startLicencePreview(st, root, ds.licence);
            if (lp.status == "simulated" && !busy && !root.empty() && (lp.licence != ds.licence || now - lp.simAt > 1.0)) {
                lp.simAt = now;
                simulateLicencePreview(lp, root, ds.licence, lp.message.rfind("No BIOS", 0) == 0);
            }
            // What it shows is for the licence it ran on; another one hides it.
            const bool current = lp.licence == ds.licence;
            if (current && !lp.message.empty()) {
                const ImRect sr(ImVec2(tx, y - 2), ImVec2(tx + tw, y - 2 + 2 * lineH));
                const ImVec4 sclip(sr.Min.x, sr.Min.y, sr.Max.x, sr.Max.y);
                const bool bad = lp.status == "no-bios" || lp.status.rfind("failed", 0) == 0;
                dl->AddText(f.regular, type::caption, sr.Min, bad ? color::warn : color::textFaint, lp.message.c_str(), nullptr, tw,
                            &sclip);
                nameRect("disc.licence.previewstatus", sr);
                y += 2 * lineH + space::xs;
            }
            if (current && !busy && lp.tex && lp.width > 0 && lp.height > 0) {
                // The whole frame across the section, at its own proportions.
                const float ih = tw * float(lp.height) / float(lp.width);
                const ImRect ir(ImVec2(tx, y), ImVec2(tx + tw, y + ih));
                ui::addTextureImage(dl, (ImTextureID)(intptr_t)lp.tex, ir.Min, ir.Max);
                dl->AddRect(ir.Min, ir.Max, color::border);
                nameRect("disc.licence.previewimage", ir);
                y += ih + space::sm;
            }
        }

        // Music (CD-DA): the audio tracks Export writes as disc tracks 2 and
        // up. Drawn from a copy of the list so a button that edits mid-frame
        // leaves the rest of this frame on the old list (no held pointers).
        const std::vector<std::string> tracks = ds.tracks;
        {
            std::optional<std::string> picked;
            {
                std::lock_guard<std::mutex> lock(g_trackMutex);
                picked.swap(g_trackPicked);
            }
            if (picked && !root.empty()) {
                std::error_code ec;
                const fs::path abs = fs::weakly_canonical(fs::path(std::u8string(picked->begin(), picked->end())), ec);
                const fs::path base = fs::weakly_canonical(root, ec);
                const fs::path rel = abs.lexically_relative(base);
                const std::u8string u = (!rel.empty() && *rel.begin() != "..") ? rel.generic_u8string() : abs.generic_u8string();
                splash::DiscSettings next = ds;
                next.tracks.push_back(std::string(u.begin(), u.end()));
                save(std::move(next));
            }
        }
        // Each track's duration, looked at when the list changes or now and
        // then (a file that appears or changes) but read again only when the
        // file has changed (#369). "missing"/"unreadable" else.
        static std::vector<std::string> durFor, durList;
        static double durAt = -1;
        static editor::FileCache<std::string> durCache;
        if (durFor != tracks || now - durAt > 1.0) {
            durFor = tracks;
            durAt = now;
            durList.clear();
            for (const std::string& rel : tracks) {
                const fs::path p = root.empty() ? fs::path(std::u8string(rel.begin(), rel.end()))
                                                : root / fs::path(std::u8string(rel.begin(), rel.end()));
                durList.push_back(durCache.get(p, [](const fs::path& file) {
                    std::error_code fe;
                    if (!fs::is_regular_file(file, fe)) return std::string("missing");
                    try {
                        const splash::AudioFileInfo info = splash::audioFileInfo(file);
                        const long secs = info.rate > 0 ? long(info.frames / uint64_t(info.rate)) : 0;
                        char b[32];
                        std::snprintf(b, sizeof b, "%ld:%02ld", secs / 60, secs % 60);
                        return std::string(b);
                    } catch (const std::exception&) {
                        return std::string("unreadable");
                    }
                }));
            }
        }

        caption("Music (CD-DA)", color::textDim);
        int tMove = -1, tMoveBy = 0, tRemove = -1;
        RowDrag tDrag("disc.trackdrag", int(tracks.size()));
        for (size_t i = 0; i < tracks.size(); ++i) {
            const ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + 28));
            nameRect("disc.track" + std::to_string(i), rr);
            const float ty = centerY(f.regular, type::body, rr.Min.y, rr.Max.y);
            const std::string num = "Track " + std::to_string(i + 2);
            text(dl, ImVec2(rr.Min.x + space::xs, ty), f.medium, type::body, color::textFaint, num.c_str());
            const fs::path rp(std::u8string(tracks[i].begin(), tracks[i].end()));
            const std::string file = utf8(rp.filename());
            dl->AddText(f.regular, type::body, ImVec2(rr.Min.x + 62, ty), color::text, file.c_str(), nullptr);
            const std::string& d = i < durList.size() ? durList[i] : std::string();
            const bool bad = d == "missing" || d == "unreadable";
            const float dw = f.regular->CalcTextSizeA(type::body, FLT_MAX, 0, d.c_str()).x;
            dl->AddText(f.regular, type::body, ImVec2(rr.Max.x - 3 * 22 - 8 - dw, ty), bad ? color::warn : color::textDim,
                        d.c_str(), nullptr);
            ImGui::PushID(int(1000 + i));
            const float bw = 22;
            const ImRect up(ImVec2(rr.Max.x - 3 * bw - 4, rr.Min.y + 3), ImVec2(rr.Max.x - 2 * bw - 4, rr.Max.y - 3));
            const ImRect down(ImVec2(rr.Max.x - 2 * bw - 2, rr.Min.y + 3), ImVec2(rr.Max.x - bw - 2, rr.Max.y - 3));
            const ImRect del(ImVec2(rr.Max.x - bw, rr.Min.y + 3), ImVec2(rr.Max.x, rr.Max.y - 3));
            tDrag.row(int(i), rr, ImRect(rr.Min, ImVec2(up.Min.x - 2, rr.Max.y)), file);
            nameRect("disc.track" + std::to_string(i) + ".up", up);
            nameRect("disc.track" + std::to_string(i) + ".down", down);
            nameRect("disc.track" + std::to_string(i) + ".remove", del);
            if (iconButton("tup", up, icon::arrowUp, false, "Move up", color::textDim, i > 0)) {
                tMove = int(i);
                tMoveBy = -1;
            }
            if (iconButton("tdown", down, icon::arrowDown, false, "Move down", color::textDim, i + 1 < tracks.size())) {
                tMove = int(i);
                tMoveBy = 1;
            }
            if (iconButton("tremove", del, icon::x, false, "Remove track")) tRemove = int(i);
            ImGui::PopID();
            y += 28;
        }
        const auto tDropped = tDrag.end(dl);
        if (tMove >= 0) {
            splash::DiscSettings next = ds;
            std::swap(next.tracks[size_t(tMove)], next.tracks[size_t(tMove + tMoveBy)]);
            save(std::move(next));
        } else if (tDropped) {
            splash::DiscSettings next = ds;
            ui::moveItem(next.tracks, tDropped->first, tDropped->second);
            save(std::move(next));
        } else if (tRemove >= 0) {
            splash::DiscSettings next = ds;
            next.tracks.erase(next.tracks.begin() + tRemove);
            save(std::move(next));
        }
        // Add: the project's audio files, then "Choose file...".
        const std::vector<std::string>& audioFiles = projectFileLists(root, now).audio;
        std::vector<const char*> addItems;
        for (const std::string& a : audioFiles) addItems.push_back(a.c_str());
        addItems.push_back("Choose file...");
        const ImRect addRow(ImVec2(x0 + space::sm, y + space::xs), ImVec2(x0 + space::sm + 220, y + space::xs + size::field));
        nameRect("disc.addtrack", addRow);
        const int addPick = dropdownMenu("disc.addtrack", addRow, icon::plus, "Add track", addItems, -1);
        if (addPick >= 0 && addPick < int(audioFiles.size())) {
            splash::DiscSettings next = ds;
            next.tracks.push_back(audioFiles[size_t(addPick)]);
            save(std::move(next));
        } else if (addPick == int(audioFiles.size())) {
            const std::string loc = utf8(root);
            ui::showOpenFileDialog("track", onTrackPicked, nullptr, kAudioFilter, 1, root.empty() ? nullptr : loc.c_str(), false);
        }
        y += size::field + space::xs + space::sm;
        caption("Music plays from a disc image only (Build > Disc image), as tracks 2 and up: Audio.PlayCDDA(2) is the first.",
                color::textFaint);
        if (namedRectsOn() && ImGui::GetFrameCount() > 1 && !root.empty()) {
            // Scripted tests: the whole list after every change, one block.
            std::string block = "disc music: " + std::to_string(tracks.size()) + " tracks";
            for (size_t i = 0; i < tracks.size(); ++i)
                block += "\ndisc music: track " + std::to_string(i + 2) + " " + tracks[i] + " " +
                         (i < durList.size() ? durList[i] : std::string("missing"));
            scriptLine("discmusic", block);
        }

        // Movies: what Movie.Play and Movie.PlayOn find under MOVIES/ on the
        // disc. The same shape as the music list, and from a copy of the list
        // for the same reason.
        const std::vector<std::string> movies = ds.movies;
        {
            std::optional<std::string> picked;
            {
                std::lock_guard<std::mutex> lock(g_movieMutex);
                picked.swap(g_moviePicked);
            }
            if (picked && !root.empty()) {
                std::error_code ec;
                const fs::path abs = fs::weakly_canonical(fs::path(std::u8string(picked->begin(), picked->end())), ec);
                const fs::path base = fs::weakly_canonical(root, ec);
                const fs::path rel = abs.lexically_relative(base);
                const std::u8string u = (!rel.empty() && *rel.begin() != "..") ? rel.generic_u8string() : abs.generic_u8string();
                splash::DiscSettings next = ds;
                next.movies.push_back(std::string(u.begin(), u.end()));
                save(std::move(next));
            }
        }
        // A row's words, recomputed when the list changes or, looked at now
        // and then, one of its files has (#369: not read again every second).
        static std::vector<std::string> mvFor, mvInfo;
        static std::vector<editor::FileStamp> mvStamps;
        static std::vector<char> mvBad;
        static double mvAt = -1;
        std::vector<editor::FileStamp> stampsNow;
        const bool mvLook = mvFor != movies || now - mvAt > 1.0;
        if (mvLook) {
            mvAt = now;
            for (const std::string& rel : movies)
                stampsNow.push_back(editor::fileStamp(root.empty() ? fs::path(std::u8string(rel.begin(), rel.end()))
                                                                   : root / fs::path(std::u8string(rel.begin(), rel.end()))));
        }
        if (mvLook && (mvFor != movies || stampsNow != mvStamps)) {
            mvFor = movies;
            mvStamps = std::move(stampsNow);
            mvInfo.clear();
            mvBad.clear();
            for (const std::string& rel : movies) {
                const fs::path p = root.empty() ? fs::path(std::u8string(rel.begin(), rel.end()))
                                                : root / fs::path(std::u8string(rel.begin(), rel.end()));
                std::error_code fe;
                std::string d;
                bool bad = true;
                if (!fs::is_regular_file(p, fe)) {
                    d = "missing";
                } else if (!splash::movieNameFits(p)) {
                    d = "name too long";
                } else {
                    const splash::MovieInfo info = splash::movieInfo(p);
                    if (!info.ok) {
                        d = "not a movie";
                    } else if (info.sbs) {
                        d = "for a mesh";
                        bad = false;
                    } else if (info.srt) {
                        // Subtitles show only over the movie of their name, and only what the player can read.
                        const std::string stem = utf8(p.stem());
                        bool movie = false;
                        for (const std::string& o : movies) {
                            const fs::path q(std::u8string(o.begin(), o.end()));
                            std::string a = utf8(q.stem()), b = stem;
                            for (char& ch : a) ch = char(std::toupper((unsigned char)ch));
                            for (char& ch : b) ch = char(std::toupper((unsigned char)ch));
                            std::string ext = utf8(q.extension());
                            for (char& ch : ext) ch = char(std::tolower((unsigned char)ch));
                            movie = movie || (a == b && ext == ".str");
                        }
                        char b[64];
                        if (!movie) {
                            d = "no movie of this name";
                        } else if (!info.leftOut.empty()) {
                            std::snprintf(b, sizeof b, "%u subtitle%s, %zu left out", info.subtitles, info.subtitles == 1 ? "" : "s",
                                          info.leftOut.size());
                            d = b;
                        } else if (!info.wide.empty()) {
                            std::snprintf(b, sizeof b, "%u subtitle%s, %zu too wide", info.subtitles, info.subtitles == 1 ? "" : "s",
                                          info.wide.size());
                            d = b;
                        } else {
                            std::snprintf(b, sizeof b, "%u subtitle%s", info.subtitles, info.subtitles == 1 ? "" : "s");
                            d = b;
                            bad = false;
                        }
                    } else {
                        const long secs = long(info.sectors / 150);
                        char b[48];
                        std::snprintf(b, sizeof b, "%ux%u  %ld:%02ld%s", info.width, info.height, secs / 60, secs % 60,
                                      info.audio ? "  sound" : "");
                        d = b;
                        bad = false;
                    }
                }
                mvInfo.push_back(d);
                mvBad.push_back(bad ? 1 : 0);
            }
        }

        caption("Movies", color::textDim);
        int mRemove = -1;
        for (size_t i = 0; i < movies.size(); ++i) {
            const ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + 28));
            nameRect("disc.movie" + std::to_string(i), rr);
            const float ty = centerY(f.regular, type::body, rr.Min.y, rr.Max.y);
            const fs::path rp(std::u8string(movies[i].begin(), movies[i].end()));
            const std::string file = utf8(rp.filename());
            dl->AddText(f.regular, type::body, ImVec2(rr.Min.x + space::xs, ty), color::text, file.c_str(), nullptr);
            const std::string& d = i < mvInfo.size() ? mvInfo[i] : std::string();
            const bool bad = i < mvBad.size() && mvBad[i];
            const float dw = f.regular->CalcTextSizeA(type::body, FLT_MAX, 0, d.c_str()).x;
            const float bw = 22;
            dl->AddText(f.regular, type::body, ImVec2(rr.Max.x - bw - 8 - dw, ty), bad ? color::warn : color::textDim,
                        d.c_str(), nullptr);
            ImGui::PushID(int(2000 + i));
            const ImRect del(ImVec2(rr.Max.x - bw, rr.Min.y + 3), ImVec2(rr.Max.x, rr.Max.y - 3));
            nameRect("disc.movie" + std::to_string(i) + ".remove", del);
            if (iconButton("mremove", del, icon::x, false, "Remove movie")) mRemove = int(i);
            ImGui::PopID();
            y += 28;
        }
        if (mRemove >= 0) {
            splash::DiscSettings next = ds;
            next.movies.erase(next.movies.begin() + mRemove);
            save(std::move(next));
        }
        // Add: the project's movie files, then "Choose file...".
        const std::vector<std::string>& movieFiles = projectFileLists(root, now).movies;
        std::vector<const char*> addMovies;
        for (const std::string& a : movieFiles) addMovies.push_back(a.c_str());
        addMovies.push_back("Choose file...");
        const ImRect addMovieRow(ImVec2(x0 + space::sm, y + space::xs), ImVec2(x0 + space::sm + 220, y + space::xs + size::field));
        nameRect("disc.addmovie", addMovieRow);
        const int moviePick = dropdownMenu("disc.addmovie", addMovieRow, icon::plus, "Add movie", addMovies, -1);
        if (moviePick >= 0 && moviePick < int(movieFiles.size())) {
            splash::DiscSettings next = ds;
            next.movies.push_back(movieFiles[size_t(moviePick)]);
            save(std::move(next));
        } else if (moviePick == int(movieFiles.size())) {
            const std::string loc = utf8(root);
            ui::showOpenFileDialog("movie", onMoviePicked, nullptr, kMovieFilter, 1, root.empty() ? nullptr : loc.c_str(), false);
        }
        y += size::field + space::xs + space::sm;
        caption("Movies play from a disc image only: Movie.Play(\"INTRO\") plays intro.str, with intro.srt's subtitles when it is listed too; Movie.PlayOn a .sbs on a mesh.",
                color::textFaint);
        caption("Make them with psxavenc: -t str for a movie with sound, -t sbs -a 1024 for a mesh.", color::textFaint);
        if (namedRectsOn() && ImGui::GetFrameCount() > 1 && !root.empty()) {
            // Scripted tests: the whole list after every change, one block.
            std::string block = "disc movies: " + std::to_string(movies.size()) + " movies";
            for (size_t i = 0; i < movies.size(); ++i)
                block += "\ndisc movies: " + movies[i] + " " + (i < mvInfo.size() ? mvInfo[i] : std::string("missing"));
            scriptLine("discmovies", block);
        }

        if (namedRectsOn() && ImGui::GetFrameCount() > 1 && !root.empty()) {
            // Scripted tests: the settings after every change.
            static std::string reportedVolume, reportedLicence, reportedError;
            auto report = [](std::string& last, const std::string& now2) {
                if (last == now2) return;
                last = now2;
                if (now2.empty()) return;
                std::printf("%s\n", now2.c_str());
                std::fflush(stdout);
            };
            report(reportedVolume, "disc: volume " + (ds.volume.empty() ? std::string("default") : ds.volume));
            report(reportedLicence, "disc: licence " + (cur == 0 ? std::string("none") : cur == 1 ? std::string("psxsplash") : licenceFile));
            report(reportedError, licenceError.empty() ? std::string() : "disc: licence error " + licenceError);
        }
        if (!sOpen) {
            ImGui::PopClipRect();
            y = stop + 34 + space::md;
        } else {
            dl->AddRect(ImVec2(x0, stop), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
            y += space::sm + space::md;
        }
    }

    // The project's standalone player (player.json): what Export Standalone
    // Player names the game and its launcher, the launcher's icon and Windows
    // details, and how pcsx-redux starts it. Saved as soon as it changes, not
    // part of undo, as disc.json.
    {
        namespace fs = std::filesystem;
        const fs::path root = doc.projectRoot();
        static fs::path cachedRoot;
        static splash::PlayerSettings ps;
        static double readAt = -1;
        const double now = ImGui::GetTime();
        if (root != cachedRoot || now - readAt > 1.0) {
            cachedRoot = root;
            readAt = now;
            ps = editor::loadPlayerSettings(root);
        }
        auto save = [&](splash::PlayerSettings next) {
            if (editor::savePlayerSettings(root, next)) ps = std::move(next);
            else notify(st, "Cannot write " + utf8(root / "player.json"), true);
            readAt = now;
        };
        // Inside the project a picked file is kept relative, so the project can move.
        auto projectPath = [&](const std::string& picked) {
            std::error_code ec;
            const fs::path abs = fs::weakly_canonical(fs::path(std::u8string(picked.begin(), picked.end())), ec);
            const fs::path base = fs::weakly_canonical(root, ec);
            const fs::path rel = abs.lexically_relative(base);
            const std::u8string u = (!rel.empty() && *rel.begin() != "..") ? rel.generic_u8string() : abs.generic_u8string();
            return std::string(u.begin(), u.end());
        };
        {
            std::optional<std::pair<int, std::string>> picked;
            {
                std::lock_guard<std::mutex> lock(g_playerPickMutex);
                picked.swap(g_playerPicked);
            }
            if (picked && !root.empty()) {
                splash::PlayerSettings next = ps;
                (picked->first == 0 ? next.icon : next.pcsxJson) = projectPath(picked->second);
                save(std::move(next));
            }
        }
        auto pnote = [&](const char* t) {
            const float tx = x0 + space::sm, w = x1 - space::sm - tx;
            dl->AddText(f.regular, type::caption, ImVec2(tx, y), color::textFaint, t, nullptr, w);
            y += f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t).y + space::xs;
        };
        // A text row of player.json: `field` is the setting it edits.
        auto textRow = [&](const char* id, const char* label, const char* tip, std::string splash::PlayerSettings::*field,
                           const std::string& placeholder, size_t maxLen = 64) {
            const ImRect rr = row((std::string("l") + id).c_str(), label, tip);
            nameRect((std::string("player.") + id).c_str(), rr);
            std::string typed;
            if (textField(id, rr, ps.*field, &typed, placeholder.c_str(), maxLen) && !root.empty()) {
                splash::PlayerSettings next = ps;
                next.*field = typed;
                save(std::move(next));
            }
        };
        // A file row: the path typed or picked (`which` for onPlayerFilePicked).
        auto fileRow = [&](const char* id, const char* label, const char* tip, std::string splash::PlayerSettings::*field,
                           const char* placeholder, int which) {
            const ImRect rr = row((std::string("l") + id).c_str(), label, tip);
            const float bs = rr.GetHeight() - 4;
            const ImRect fr(rr.Min, ImVec2(rr.Max.x - bs - space::xs, rr.Max.y));
            const ImRect br(ImVec2(rr.Max.x - bs, rr.Min.y + 2), ImVec2(rr.Max.x, rr.Max.y - 2));
            nameRect((std::string("player.") + id).c_str(), fr);
            nameRect((std::string("player.") + id + ".pick").c_str(), br);
            std::string typed;
            if (textField(id, fr, ps.*field, &typed, placeholder) && !root.empty()) {
                splash::PlayerSettings next = ps;
                next.*field = typed;
                save(std::move(next));
            }
            if (iconButton((std::string(id) + ".pick").c_str(), br, icon::folderOpen, false, "Choose a file") && !root.empty()) {
                const std::string loc = utf8(root);
                if (which == 0)
                    ui::showOpenFileDialog("playericon", onPlayerFilePicked, reinterpret_cast<void*>(intptr_t(0)), kPlayerIconFilter, 1,
                                           loc.c_str(), false);
                else
                    ui::showOpenFileDialog("playerconfig", onPlayerFilePicked, reinterpret_cast<void*>(intptr_t(1)),
                                           kPlayerConfigFilter, 2, loc.c_str(), false);
            }
        };
        auto toggleRow = [&](const char* id, const char* label, const char* tip, bool splash::PlayerSettings::*field, const char* on,
                             const char* off) {
            const ImRect br = row((std::string("l") + id).c_str(), label, tip);
            const ImRect sw(ImVec2(br.Min.x, br.GetCenter().y - 8), ImVec2(br.Min.x + 30, br.GetCenter().y + 8));
            nameRect((std::string("player.") + id).c_str(), sw);
            text(dl, ImVec2(sw.Max.x + space::sm, centerY(f.regular, type::caption, br.Min.y, br.Max.y)), f.regular, type::caption,
                 color::textFaint, ps.*field ? on : off);
            if (toggle(id, sw, ps.*field) && !root.empty()) {
                splash::PlayerSettings next = ps;
                next.*field = !(ps.*field);
                save(std::move(next));
            }
        };

        const float stop = y;
        const bool sOpen = section("s_player", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::cpu, color::textDim, "Standalone player",
                                   true, true, false);
        if (!sOpen) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;

        const std::string folderName = root.empty() ? std::string("Game") : utf8(root.filename());
        const std::string gameName = ps.name.empty() ? folderName : ps.name;
        textRow("playername", "Game name",
                "What Export Standalone Player calls the game: the launcher, the disc image, and the Windows launcher's "
                "description and product name. Empty, the project folder's name.",
                &splash::PlayerSettings::name, folderName);
        textRow("playerexe", "Executable",
                "The launcher's file name, without .exe, .bat or .sh. Empty, the game name.", &splash::PlayerSettings::exe,
                splash::playerFileName(gameName));
        fileRow("playericon", "Icon",
                "An image (PNG, JPG, BMP or TGA) for the Windows launcher's icon, ideally 256 x 256: Explorer shows it at 16 to "
                "256 pixels. Empty, the memory card icon (16 x 16).",
                &splash::PlayerSettings::icon, "Memory card icon", 0);
        textRow("playercompany", "Company", "The Windows launcher's CompanyName (Properties > Details).",
                &splash::PlayerSettings::company, "");
        textRow("playerversion", "Version", "The Windows launcher's file and product version: up to four numbers, 1.0 or 1.2.3.4.",
                &splash::PlayerSettings::version, "", 23);
        textRow("playercopyright", "Copyright", "The Windows launcher's LegalCopyright (Properties > Details).",
                &splash::PlayerSettings::copyright, "");
        toggleRow("playerlinear", "Linear filter",
                  "pcsx-redux's Linear filtering: on smooths the picture, off keeps the PS1's pixels sharp, as the editor draws "
                  "them.",
                  &splash::PlayerSettings::linearFiltering, "Smoothed", "Off: sharp pixels");
        toggleRow("playerfastboot", "Fast boot",
                  "On: the game starts straight away. Off: the BIOS's boot screens play first.", &splash::PlayerSettings::fastBoot,
                  "Straight into the game", "Off: the BIOS boot screens first");
        {
            const ImRect wr = row("lplayerscale", "Window", "The player's window when it first opens: 320 x 240 times this. 2x fits "
                                                            "every desktop; the size is fixed at export, as the screen it runs on is "
                                                            "not known then.");
            nameRect("player.scale", wr);
            static const char* const scales[] = {"1x  320 x 240", "2x  640 x 480", "3x  960 x 720", "4x  1280 x 960"};
            const int cur = std::clamp(ps.windowScale, 1, 4) - 1;
            const int pick = dropdownMenu("player.scale", wr, nullptr, scales[cur], {scales[0], scales[1], scales[2], scales[3]}, cur);
            if (pick >= 0 && pick != cur && !root.empty()) {
                splash::PlayerSettings next = ps;
                next.windowScale = pick + 1;
                save(std::move(next));
            }
        }
        fileRow("playerconfig", "pcsx.json",
                "The project's own pcsx-redux settings for the player: its keys go over the ones above (a JSON merge "
                "patch). Copy one from a pcsx-redux set up as you want it.",
                &splash::PlayerSettings::pcsxJson, "None", 1);
        pnote("Saved in player.json. The window title and the icon pcsx-redux shows while it runs are pcsx-redux's own for now.");
        if (namedRectsOn() && ImGui::GetFrameCount() > 1 && !root.empty()) {
            const std::string now2 = "player settings: name " + (ps.name.empty() ? std::string("default") : ps.name) + " exe " +
                                     (ps.exe.empty() ? std::string("default") : ps.exe) + " linear " + (ps.linearFiltering ? "on" : "off") +
                                     " fastboot " + (ps.fastBoot ? "on" : "off") + " scale " + std::to_string(ps.windowScale);
            static std::string reported;
            if (reported != now2) {
                reported = now2;
                std::printf("%s\n", now2.c_str());
                std::fflush(stdout);
            }
        }
        if (!sOpen) {
            ImGui::PopClipRect();
            y = stop + 34 + space::md;
        } else {
            dl->AddRect(ImVec2(x0, stop), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
            y += space::sm + space::md;
        }
    }

    // The string table: a project file too, edited in its own window.
    {
        const float bw = buttonWidth(icon::globe, "Edit strings...");
        if (button("project.strings", ImVec2(x0 + space::sm, y), icon::globe, "Edit strings...", ButtonKind::Secondary))
            st.strings.open = true;
        text(dl, ImVec2(x0 + space::sm + bw + space::md, centerY(f.regular, type::caption, y, y + size::field + 6)), f.regular,
             type::caption, color::textFaint, "strings.json: the project's text in every language");
        y += size::field + 6 + space::md;
    }
    ImGui::PopClipRect();

    const float content = y + space::xl - (top0 - scroll), view = r.Max.y - top0;
    const float maxScroll = std::max(0.0f, content - view);
    if (maxScroll > 0 && ImGui::IsMouseHoveringRect(r.Min, r.Max) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
        scroll -= ImGui::GetIO().MouseWheel * 48.0f;
    scroll = std::clamp(scroll, 0.0f, maxScroll);
    if (maxScroll > 0) {
        const float h = view * view / content, t = top0 + (view - h) * (scroll / maxScroll);
        dl->AddRectFilled(ImVec2(r.Max.x - 5, t + 2), ImVec2(r.Max.x - 2, t + h - 2), rgb(0xffffff, 40), 2);
    }
}

}  // namespace mockup
