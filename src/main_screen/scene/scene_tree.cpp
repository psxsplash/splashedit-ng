#include "main_screen/main_screen_internal.h"

namespace mainscreen {

// The menu a right-click on a row (kind 1) or the panel's ellipsis (kind 2) opens.
static std::vector<MenuEntry> treeMenuEntries(int kind, State& st, editor::Document& doc) {
    std::vector<MenuEntry> m;
    if (kind == 1) {
        const editor::ObjectPath p = st.treeMenuPath;
        if (!doc.object(p)) return m;
        // Content of a prefab instance is changed in the prefab; the prefab's own root stays where it is.
        const bool part = doc.inInstance(p);
        const bool root = doc.inPrefabMode() && p.size() == 1;
        const bool instance = !doc.object(p)->prefab.empty();
        m.push_back(item("Rename", "F2", !part, [&st, p] {
            st.renaming = true;
            st.renameStart = true;
            st.renamePath = p;
        }));
        m.push_back(item("Duplicate", "Ctrl+D", !part && !root, [&doc, p] { duplicateObjects(doc, p); }));
        m.push_back(item("Cut", "Ctrl+X", !part && !root, [&st, &doc, p] { cutSelection(st, doc, p); }));
        m.push_back(item("Copy", "Ctrl+C", true, [&st, &doc, p] { copySelection(st, doc, p); }));
        m.push_back(item("Paste", "Ctrl+V", true, [&st, &doc, p] { pasteClipboard(st, doc, p); }));
        m.push_back(item("Delete", "Del", !part && !root, [&doc, p] { deleteObjects(doc, p); }));
        m.push_back(separator());
        // A prefab: a file in prefabs/ that holds the object and its children, placed again from the Project panel.
        if (instance && !part) {
            m.push_back(
                item("Open Prefab", "", true, [&st, &doc, p] { openPrefabUi(st, doc, doc.object(p)->prefab); }));
            m.push_back(item("Unpack Prefab", "", true, [&st, &doc, p] { unpackPrefabUi(st, doc, p); }));
        } else {
            m.push_back(item("Create Prefab", "", !part && !root, [&st, &doc, p] { createPrefabUi(st, doc, p); }));
        }
        m.push_back(separator());
        // Out of its group, to the top level right after the group it was in.
        // A row of several selected (#263): every one of them not inside another,
        // side by side in tree order, after the last group any of them was in.
        const std::vector<editor::ObjectPath> tops = doc.topLevel(commandTargets(doc, p));
        if (tops.size() > 1) {
            const bool nested =
                std::any_of(tops.begin(), tops.end(), [](const editor::ObjectPath& t) { return t.size() > 1; });
            const bool parts = std::any_of(tops.begin(), tops.end(),
                                           [&doc](const editor::ObjectPath& t) { return doc.inInstance(t); });
            int after = 0;
            for (const editor::ObjectPath& t : tops)
                if (t.size() > 1) after = std::max(after, t.front() + 1);
            m.push_back(item("Move to Top Level", "", nested && !parts && !doc.inPrefabMode(),
                             [&doc, tops, after] { doc.moveObjects(tops, {}, after); }));
        } else {
            m.push_back(item("Move to Top Level", "", p.size() > 1 && !part && !doc.inPrefabMode(),
                             [&doc, p] { doc.moveObject(p, {}, p.front() + 1); }));
        }
        m.push_back(item("Frame in View", "F", true, [&st] { st.frameRequest = true; }));
        const bool pinned = doc.pinned() && *doc.pinned() == p;
        m.push_back(item(
            "Pin in Inspector", "", true, [&doc, p, pinned] { doc.pin(pinned ? std::nullopt : std::optional(p)); },
            pinned));
    } else {
        m.push_back(item("Add Object...", "Ctrl+A", true, [&st] { st.openAddObject = true; }));
        m.push_back(separator());
        m.push_back(item("Expand All", "", true, [&doc] { doc.setAllExpanded(true); }));
        m.push_back(item("Collapse All", "", true, [&doc] { doc.setAllExpanded(false); }));
        m.push_back(separator());
        m.push_back(item("Filter...", "Ctrl+F", true, [&st] { st.focusTreeFilter = true; }));
        m.push_back(item("Clear Filter", "", !st.treeFilter.empty(), [&st] { st.treeFilter.clear(); }));
    }
    return m;
}

void treeMenu(State& st, editor::Document& doc) {
    static const char* id = "##treemenu";
    if (st.treeMenu) {
        st.treeMenuShown = st.treeMenu;
        st.treeMenu = 0;
        ImGui::OpenPopup(id);
    }
    if (!ImGui::IsPopupOpen(id)) return;
    std::vector<MenuEntry> entries = treeMenuEntries(st.treeMenuShown, st, doc);
    float w, h;
    menuSize(entries, &w, &h);
    // Kept on screen, flipped up or left when it would run off; one taller
    // than the window scrolls.
    const ImVec2 at(st.treeMenuRight ? st.treeMenuPos.x - w : st.treeMenuPos.x, st.treeMenuPos.y);
    placeMenu(at, st.treeMenuPos, w, &h);
    const bool open = beginMenuPopup(id);
    if (!open) return;
    // Named treemenu/<label> for scripted tests (--click "@treemenu/Create Prefab").
    std::function<void()> run = menuRows(entries, w, h, "treemenu");
    if (run || ImGui::IsKeyPressed(ImGuiKey_Escape, false) || entries.empty()) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (run) run();
}

// The filter button's menu, beside the panel so the rows stay in sight. It
// stays open while types and states are ticked. Types no object has are left out.
static void filterPopup(State& st, const editor::Document& doc, ImVec2 at) {
    static const char* id = "##treefilter";
    if (!ImGui::IsPopupOpen(id)) return;
    editor::TreeFilter& filter = st.treeFilter;
    const editor::FilterCounts n = editor::filterCounts(doc.scene().objects);
    std::vector<MenuEntry> m;
    m.push_back(item("Clear Filter", "", !filter.empty(), [&filter] { filter.clear(); }));
    m.push_back(separator());
    m.push_back(heading("State"));
    static const struct {
        const char* label;
        const char* tip;
    } states[] = {{"Starts active", "In the game, shown when the scene loads."},
                  {"Starts inactive", "In the game, off until a script or cutscene switches it on."},
                  {"Left out of the game", "Switched off, or under an object that is."}};
    for (unsigned i = 0; i < std::size(states); ++i) {
        const uint32_t bit = 1u << i;
        MenuEntry e = item(
            states[i].label, std::to_string(n.states[i]), true, [&filter, bit] { filter.states ^= bit; },
            (filter.states & bit) != 0);
        e.tip = states[i].tip;
        m.push_back(std::move(e));
    }
    m.push_back(separator());
    m.push_back(heading("Type"));
    const std::vector<editor::FilterType>& types = editor::filterTypes();
    for (size_t i = 0; i < types.size(); ++i) {
        const uint32_t bit = 1u << i;
        if (!n.types[i] && !(filter.types & bit)) continue;
        MenuEntry e = item(
            types[i].label, std::to_string(n.types[i]), true, [&filter, bit] { filter.types ^= bit; },
            (filter.types & bit) != 0);
        const ObjectLook look = lookOf(types[i].kind);
        e.icon = look.icon;
        e.iconColor = look.color;
        m.push_back(std::move(e));
    }
    float w, h;
    menuSize(m, &w, &h);
    placeMenu(at, at, w, &h);
    if (!beginMenuPopup(id)) return;
    // Named treefilter/<label> for scripted tests.
    if (std::function<void()> run = menuRows(m, w, h, "treefilter")) run();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void sceneTree(State& st, ImDrawList* dl, ImRect r, editor::Document& doc, const viewport::Ps1View& view) {
    st.treeRows.clear();
    panel(dl, r);
    std::string count = std::to_string(doc.objectCount()) + (doc.objectCount() == 1 ? " object" : " objects");
    float y = panelHeader(dl, r, "Scene", count.c_str());
    ImRect addBtn(ImVec2(r.Max.x - 62, r.Min.y + 5), ImVec2(r.Max.x - 36, r.Min.y + 29));
    if (iconButton("addobj", addBtn, icon::plus, false, "Add object (Ctrl+A)")) st.openAddObject = true;
    addObjectPicker(st, doc, view, ImVec2(addBtn.Min.x, addBtn.Max.y + space::xs));
    ImRect menuBtn(ImVec2(r.Max.x - 32, r.Min.y + 5), ImVec2(r.Max.x - 6, r.Min.y + 29));
    if (iconButton("treemenu", menuBtn, icon::ellipsis, false, "More")) {
        st.treeMenu = 2;
        st.treeMenuPos = ImVec2(menuBtn.Max.x, menuBtn.Max.y + space::xs);
        st.treeMenuRight = true;
    }
    const ImRect searchRect(ImVec2(r.Min.x + space::sm, y), ImVec2(r.Max.x - space::sm - 28 - space::xs, y + 28));
    nameRect("treesearch", searchRect);
    searchField("treesearch", searchRect, "Filter objects", "Ctrl F", &st.treeFilter.text, st.focusTreeFilter);
    st.focusTreeFilter = false;
    const ImRect filterBtn(ImVec2(searchRect.Max.x + space::xs, y), ImVec2(r.Max.x - space::sm, y + 28));
    nameRect("treefilter", filterBtn);
    if (iconButton("treefilter", filterBtn, kFunnel, st.treeFilter.narrowed(), "Filter by type and state"))
        ImGui::OpenPopup("##treefilter");
    filterPopup(st, doc, ImVec2(r.Max.x + space::xs, y));
    y += 28 + space::sm;

    // Prefab mode: what is being edited, and the way back to the scene.
    if (doc.inPrefabMode()) {
        Fonts& f = fonts();
        const float bh = size::field + 6;
        ImRect bar(ImVec2(r.Min.x + space::sm, y), ImVec2(r.Max.x - space::sm, y + bh + space::sm * 2));
        nameRect("prefab.bar", bar);
        dl->AddRectFilled(bar.Min, bar.Max, (kind::prefab & 0x00ffffffu) | (28u << IM_COL32_A_SHIFT), radius::card);
        dl->AddRect(bar.Min, bar.Max, (kind::prefab & 0x00ffffffu) | (90u << IM_COL32_A_SHIFT), radius::card);
        const std::string tip =
            "Save the prefab and go back to " + doc.outerName() + ". Every instance of it there updates.";
        float bw = 0;
        if (button("prefab.back", ImVec2(bar.Min.x + space::sm, bar.Min.y + space::sm), kArrowLeft, "Back",
                   ButtonKind::Secondary, &bw, tip.c_str()))
            closePrefabUi(st, doc);
        const float tx = bar.Min.x + space::sm + bw + space::md;
        ImGui::PushClipRect(ImVec2(tx, bar.Min.y), ImVec2(bar.Max.x - space::sm, bar.Max.y), true);
        text(dl, ImVec2(tx, bar.Min.y + space::sm - 1), f.regular, type::caption, color::textDim, "Editing prefab");
        const std::string file =
            std::filesystem::path(doc.prefabFile()).filename().string() + (doc.dirty() ? " *" : "");
        text(dl, ImVec2(tx, bar.Min.y + space::sm + 15), f.medium, type::body, kind::prefab, file.c_str());
        ImGui::PopClipRect();
        y = bar.Max.y + space::sm;
    }

    ImRect foot(ImVec2(r.Min.x, r.Max.y - 40), r.Max);
    // The rows scroll between the filter (or the prefab bar) and the footer.
    // The wheel over them, the thumb, and a row dragged near an edge move them,
    // clamped to last frame's rows before they are drawn and to this frame's after.
    const ImRect list(ImVec2(r.Min.x, y), ImVec2(r.Max.x, foot.Min.y));
    nameRect("treelist.panel", list);  // for --scroll-to
    const float listH = list.GetHeight();
    const ImGuiIO& io = ImGui::GetIO();
    float& scroll = st.treeScroll;
    bool thumbHot = false;
    if (ui::maxScroll(st.treeContent, listH) > 0) {
        if (ImGui::IsMouseHoveringRect(list.Min, list.Max) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
            scroll -= io.MouseWheel * 48.0f;
        // Registered before the rows so it wins the press where they meet.
        const ui::Thumb th = ui::thumb(scroll, st.treeContent, listH);
        const ImRect thumbRect(ImVec2(r.Max.x - 7, list.Min.y + th.top),
                               ImVec2(r.Max.x - 1, list.Min.y + th.top + th.height));
        nameRect("treethumb", thumbRect);
        Hit t = interact("treethumb", thumbRect);
        st.treeThumbHeld = t.held;
        thumbHot = t.hovered || t.held;
        if (t.held) scroll += ui::thumbDragScroll(io.MouseDelta.y, st.treeContent, listH);
        if (st.treeDragging && r.Contains(io.MousePos))
            scroll += ui::edgeScrollSpeed(io.MousePos.y, list.Min.y, list.Max.y, size::row, 900.0f) * io.DeltaTime;
    } else {
        st.treeThumbHeld = false;
    }
    scroll = ui::clampScroll(scroll, st.treeContent, listH);
    ImGui::PushClipRect(list.Min, list.Max, true);
    y = list.Min.y - scroll;
    const editor::ObjectPath root;
    TreeCtx ctx{st, doc, r, y + size::row};
    ctx.list = list;
    ctx.contentTop = y;
    ctx.filter = st.treeFilter;
    bool rootOpen = !ctx.filter.empty() || doc.expanded(root);
    TreeRow top{
        0, icon::layers, color::accentHover, doc.sceneStem().c_str(), nullptr, !doc.scene().objects.empty(), rootOpen};
    ImRect rr(ImVec2(r.Min.x + space::xs + 2, y), ImVec2(r.Max.x - space::xs - 2, y + size::row));
    Hit h = treeRow("root", rr, top);
    if (h.clicked && !st.treeDragging) {
        if (top.hasChildren && chevronClicked(rr, 0)) {
            if (ctx.filter.empty()) doc.toggleExpanded(root);
        } else {
            doc.select(std::nullopt);
            if (st.scripts.uiShown()) st.scripts.showScene();
        }
    }
    if (!st.treeDragging && h.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        st.treeMenu = 2;
        st.treeMenuPos = ImGui::GetIO().MousePos;
        st.treeMenuRight = false;
    }
    editor::ObjectPath path;
    if (rootOpen) treeObjects(ctx, doc.scene().objects, path);
    if (ctx.rangeTo) {
        // Shift+click: the rows between the anchor and the clicked one, both
        // in, the clicked one primary. Without an anchor in view, the primary
        // anchors it; with neither, it selects the one row.
        const auto in = [&](const std::optional<editor::ObjectPath>& p) {
            return p ? std::find(ctx.order.begin(), ctx.order.end(), *p) : ctx.order.end();
        };
        auto to = in(ctx.rangeTo), from = in(st.treeAnchor);
        if (from == ctx.order.end()) from = in(doc.selection());
        if (from == ctx.order.end()) {
            doc.select(*ctx.rangeTo);
            st.treeAnchor = ctx.rangeTo;
        } else {
            std::vector<editor::ObjectPath> range(std::min(from, to), std::max(from, to) + 1);
            if (!st.treeAnchor || in(st.treeAnchor) == ctx.order.end()) st.treeAnchor = *from;
            doc.selectMany(*ctx.rangeTo, range);
        }
    }
    if (st.renaming && !ctx.renameShown) st.renaming = false;  // the row is collapsed away or gone
    if (!ctx.filter.empty() && ctx.shown == 0) {
        const char* none = "No objects match";
        text(dl, ImVec2(r.Min.x + space::md + 16, centerY(fonts().regular, type::body, ctx.y, ctx.y + size::row)),
             fonts().regular, type::body, color::textFaint, none);
    }

    // Dragging a row: the scene row or the empty space under the rows drops it at the top level, last.
    if (st.treeDragging) {
        const ImVec2 m = ImGui::GetIO().MousePos;
        const bool inTree = list.Contains(m);
        if (!ctx.hasDrop && inTree && (m.y < rr.Max.y || m.y >= ctx.y)) {
            ctx.hasDrop = true;
            ctx.dropParent.clear();
            ctx.dropIndex = static_cast<int>(doc.scene().objects.size());
            ctx.dropInto = m.y < rr.Max.y;
            ctx.dropMark =
                ctx.dropInto ? rr : ImRect(ImVec2(rr.Min.x + space::xs + 16, ctx.y - 1), ImVec2(rr.Max.x, ctx.y + 1));
        }
        // A drop that leaves the object where it is shows nothing.
        if (ctx.hasDrop && st.treeDragPaths.size() <= 1) {
            const editor::ObjectPath& from = st.treeDragPath;
            const editor::ObjectPath fromParent(from.begin(), from.end() - 1);
            if (ctx.dropParent == fromParent && (ctx.dropIndex == from.back() || ctx.dropIndex == from.back() + 1))
                ctx.hasDrop = false;
        }
        if (ctx.hasDrop) {
            if (ctx.dropInto)
                dl->AddRect(ctx.dropMark.Min, ctx.dropMark.Max, color::accent, radius::field, 0, 1.5f);
            else
                dl->AddRectFilled(ctx.dropMark.Min, ctx.dropMark.Max, color::accent, 1);
        }
    }
    ImGui::PopClipRect();

    // The rows' height, with half a row under the last to drop at the end.
    st.treeContent = ctx.y + size::row * 0.5f - ctx.contentTop;
    // A selection made since last frame, here or anywhere else, or a new
    // filter: its row is brought into view, once.
    // Selected elsewhere under closed groups, the groups open first and the
    // row is scrolled to when next drawn; a group closed afterwards stays closed.
    if (doc.selection() != st.treeSeenSelection || st.treeFilter != st.treeSeenFilter) {
        const std::optional<editor::ObjectPath>& sel = doc.selection();
        if (sel && !ctx.selTop && !ctx.selectedHere && !st.treeRevealPending && doc.object(*sel)) {
            for (size_t n = 0; n < sel->size(); ++n) {
                const editor::ObjectPath up(sel->begin(), sel->begin() + static_cast<std::ptrdiff_t>(n));
                if (!doc.expanded(up)) doc.toggleExpanded(up);
            }
            st.treeRevealPending = true;
        } else {
            if (ctx.selTop) scroll = ui::scrollToShow(scroll, *ctx.selTop, *ctx.selTop + size::row, listH);
            st.treeSeenSelection = sel;
            st.treeSeenFilter = st.treeFilter;
            st.treeRevealPending = false;
        }
    }
    scroll = ui::clampScroll(scroll, st.treeContent, listH);
    if (ui::maxScroll(st.treeContent, listH) > 0) {
        // A thin bar at the right edge, as in the inspector; it can be dragged.
        const ui::Thumb th = ui::thumb(scroll, st.treeContent, listH);
        dl->AddRectFilled(ImVec2(r.Max.x - 5, list.Min.y + th.top + 2),
                          ImVec2(r.Max.x - 2, list.Min.y + th.top + th.height - 2), rgb(0xffffff, thumbHot ? 90 : 40),
                          2);
    }

    if (st.treeDragging) {
        const splash::Object* dragged = doc.object(st.treeDragPath);
        if (dragged) {
            // The dragged object's name follows the pointer.
            ImDrawList* fg = ImGui::GetForegroundDrawList();
            const ImVec2 m = ImGui::GetIO().MousePos + ImVec2(14, 4);
            std::string label = dragged->name;
            if (st.treeDragPaths.size() > 1) label += " +" + std::to_string(st.treeDragPaths.size() - 1);
            ImVec2 ts = measure(fonts().regular, type::body, label.c_str());
            ImRect tag(m, m + ts + ImVec2(space::md * 2, space::xs * 2));
            fg->AddRectFilled(tag.Min, tag.Max, color::raised, radius::field);
            fg->AddRect(tag.Min, tag.Max, ctx.hasDrop ? color::accent : color::borderStrong, radius::field);
            text(fg, tag.Min + ImVec2(space::md, space::xs), fonts().regular, type::body, color::text, label.c_str());
        }
        if (!dragged || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            st.treeDragging = false;
        } else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            st.treeDragging = false;
            std::vector<editor::ObjectPath> landed;
            if (ctx.hasDrop && st.treeDragPaths.size() > 1) {
                if (auto to = doc.moveObjects(st.treeDragPaths, ctx.dropParent, ctx.dropIndex)) landed = std::move(*to);
            } else if (ctx.hasDrop) {
                if (auto to = doc.moveObject(st.treeDragPath, ctx.dropParent, ctx.dropIndex)) landed.push_back(*to);
            }
            // Open the rows above them so they stay in sight.
            for (const editor::ObjectPath& to : landed)
                for (size_t n = 0; n < to.size(); ++n) {
                    const editor::ObjectPath up(to.begin(), to.begin() + static_cast<std::ptrdiff_t>(n));
                    if (!doc.expanded(up)) doc.toggleExpanded(up);
                }
        }
    }
    treeMenu(st, doc);

    // Footer: the project's folder; a click shows or hides the Project panel.
    dl->AddLine(ImVec2(foot.Min.x + 1, foot.Min.y), ImVec2(foot.Max.x - 1, foot.Min.y), color::border);
    std::string files = std::to_string(doc.projectFileCount()) + (doc.projectFileCount() == 1 ? " file" : " files");
    TreeRow assets{0,
                   st.assets.open ? icon::folderOpen : icon::folder,
                   kind::folder,
                   "Assets",
                   files.c_str(),
                   true,
                   st.assets.open};
    assets.opensUp = true;  // the Project panel rises from the bottom of the window
    const ImRect assetsRow(ImVec2(foot.Min.x + 6, foot.Min.y + 7), ImVec2(foot.Max.x - 6, foot.Max.y - 7));
    nameRect("scene.assets", assetsRow);
    if (treeRow("assets", assetsRow, assets).clicked) toggleProjectTab(st);
}

void selectionOutline(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, viewport::Vec3 a, viewport::Vec3 b,
                      ImU32 col, float thick) {
    viewport::Vec3 p[8] = {{a.x, a.y, a.z}, {b.x, a.y, a.z}, {b.x, a.y, b.z}, {a.x, a.y, b.z},
                           {a.x, b.y, a.z}, {b.x, b.y, a.z}, {b.x, b.y, b.z}, {a.x, b.y, b.z}};
    ImVec2 s[8];
    for (int i = 0; i < 8; ++i)
        if (!view.project(p[i], mn, sz, &s[i])) return;
    const int e[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
                          {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (auto& ed : e) dl->AddLine(s[ed[0]], s[ed[1]], col, thick);
}

// A clickable marker for an object without geometry. Returns true when clicked.
// `picked`: one of several selected objects (#263), ringed in the selection colour.
bool sceneIcon(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, viewport::Vec3 p, const char* ic,
               ImU32 col, const std::string& name, bool picked) {
    ImVec2 c;
    if (!view.project(p, mn, sz, &c)) return false;
    if (!ImRect(mn, mn + sz).Contains(c)) return false;
    if (!name.empty()) nameRect("vp.marker." + name, ImRect(c - ImVec2(13, 13), c + ImVec2(13, 13)));
    Hit h = interact("marker", ImRect(c - ImVec2(13, 13), c + ImVec2(13, 13)));
    dl->AddCircleFilled(c, 13, rgb(0x0e1014, 200), 24);
    // The ring brightens on hover.
    ImU32 ringA = (ImU32)(0x90 + (0xff - 0x90) * h.hover);
    dl->AddCircle(c, 13, (col & 0x00ffffffu) | (ringA << IM_COL32_A_SHIFT), 24, 1.2f + 0.6f * h.hover);
    textCentered(dl, ImRect(c - ImVec2(13, 13), c + ImVec2(13, 13)), fonts().medium, type::icon - 1, col, ic);
    if (picked) dl->AddCircle(c, 16, rgb(0xb3a8ff, 230), 28, 2.0f);
    return h.clicked;
}

// Unity's scene gizmo. Clicking an axis tip (or the faint opposite end)
// looks down that axis from its side, orthographic; the centre toggles
// perspective and orthographic. The caption names the view.
void axisWidget(ImDrawList* dl, ImVec2 c, viewport::Ps1View& view) {
    Fonts& f = fonts();
    Hit h = interact("##axiswidget", ImRect(c - ImVec2(34, 34), c + ImVec2(34, 34)));
    ImVec2 m = ImGui::GetIO().MousePos;
    dl->AddCircleFilled(c, 34, rgb(0x0e1014, 140), 40);
    // Unity's axes (Z negated into GL) as the camera sees them.
    viewport::Vec3 s, u, fw;
    view.basis(&s, &u, &fw);
    struct A {
        ImVec2 d;
        ImU32 col;
        const char* l;
        float depth;
        int axis;
    } axes[3];
    const viewport::Vec3 w[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, -1}};
    const ImU32 cols[3] = {color::axisX, color::axisY, color::axisZ};
    const char* labels[3] = {"X", "Y", "Z"};
    auto d3 = [](viewport::Vec3 a, viewport::Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    for (int i = 0; i < 3; ++i)
        axes[i] = {ImVec2(d3(w[i], s), -d3(w[i], u)) * 0.82f, cols[i], labels[i], d3(w[i], fw), i};
    // What the mouse is over: an axis tip (sign +-1), the centre (axis 3), or nothing.
    int hotAxis = -1, hotSign = 0;
    // The centre wins over a tip pointing straight at the camera, which would only re-pick the current view.
    if ((h.hovered || h.held) && std::hypot(m.x - c.x, m.y - c.y) < 7)
        hotAxis = 3;
    else if (h.hovered || h.held) {
        float best = 1e9f;
        for (const A& a : axes)
            for (int sign : {1, -1}) {
                ImVec2 p = c + a.d * (24.0f * sign);
                float dist = std::hypot(m.x - p.x, m.y - p.y);
                if (dist < (sign > 0 ? 9.0f : 7.0f) && dist < best) best = dist, hotAxis = a.axis, hotSign = sign;
            }
    }
    if (h.clicked && hotAxis == 3) view.setOrtho(!view.ortho());
    if (h.clicked && hotAxis >= 0 && hotAxis < 3) {
        viewport::Vec3 a = w[hotAxis];
        view.lookAlong({-a.x * hotSign, -a.y * hotSign, -a.z * hotSign});
        view.setOrtho(true);
    }
    // Far axes first, so the nearer ones overlap them.
    std::sort(std::begin(axes), std::end(axes), [](const A& a, const A& b) { return a.depth > b.depth; });
    for (auto& a : axes) {
        ImVec2 tip = c + a.d * 24;
        bool hot = hotAxis == a.axis;
        dl->AddLine(c, tip, a.col, 2);
        dl->AddCircleFilled(tip, hot && hotSign > 0 ? 9.5f : 8, a.col, 20);
        textCentered(dl, ImRect(tip - ImVec2(8, 8), tip + ImVec2(8, 8)), f.semibold, type::caption - 1, rgb(0x111318),
                     a.l);
        dl->AddCircleFilled(c - a.d * 24, hot && hotSign < 0 ? 6.5f : 5,
                            hot && hotSign < 0 ? a.col : a.col & 0x70ffffff, 16);
    }
    dl->AddCircleFilled(c, 5, hotAxis == 3 ? rgb(0xffffff) : rgb(0xd8dbe2, 200), 16);
    // Caption: the named side when looking straight down an axis, else Persp / Iso.
    const char* name = view.ortho() ? "Iso" : "Persp";
    static const char* sides[3][2] = {{"Right", "Left"}, {"Top", "Bottom"}, {"Back", "Front"}};
    for (int i = 0; i < 3; ++i) {
        float k = d3(w[i], fw);
        if (view.ortho() && std::fabs(k) > 0.9999f) name = sides[i][k < 0 ? 0 : 1];
    }
    // A backing pill keeps the caption legible over a light fog colour.
    const float tw = f.medium->CalcTextSizeA(type::caption, FLT_MAX, 0, name).x;
    dl->AddRectFilled(c + ImVec2(-tw / 2 - 6, 38), c + ImVec2(tw / 2 + 6, 54), rgb(0x111318, 170), 8);
    textCentered(dl, ImRect(c + ImVec2(-34, 38), c + ImVec2(34, 54)), f.medium, type::caption, color::textDim, name);
}

// Scene data is Unity-space (Y-up, left-handed, +Z into the back wall); the
// renderer is right-handed GL, so world points cross over by negating Z.
viewport::Vec3 toGl(splash::Vec3 p) { return {p.x, p.y, -p.z}; }

// The BVH level the viewport shows down to: the State's depth clamped to the
// tree, -1 meaning the deepest.
int bvhShownDepth(const State& st, const splash::ExportStats& s) {
    return st.bvhDepth < 0 ? s.bvhDepth : std::min(st.bvhDepth, s.bvhDepth);
}

// The BVH's boxes down to `depth`, coloured by level; leaves are brighter.
// Returns how many boxes it drew (offscreen ones included).
int bvhOverlay(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, const splash::ExportStats& s, int depth) {
    static const ImU32 palette[] = {0x5ad1ff, 0xffb347, 0x7bed9f, 0xff6b9d, 0xc89bff, 0xf9f871};
    int drawn = 0;
    for (const splash::ExportStats::BvhBox& b : s.bvhBoxes) {
        if (b.depth > depth) continue;
        const ImU32 col = rgb(palette[size_t(b.depth) % (sizeof palette / sizeof palette[0])], b.leaf ? 230 : 120);
        selectionOutline(dl, view, mn, sz, toGl(b.lo), toGl(b.hi), col, b.leaf ? 1.4f : 1.0f);
        drawn++;
    }
    return drawn;
}

float distToSegment(ImVec2 p, ImVec2 a, ImVec2 b) {
    ImVec2 ab = b - a, ap = p - a;
    float len2 = ab.x * ab.x + ab.y * ab.y;
    float t = len2 > 0 ? std::clamp((ap.x * ab.x + ap.y * ab.y) / len2, 0.0f, 1.0f) : 0.0f;
    ImVec2 d = ap - ab * t;
    return std::sqrt(d.x * d.x + d.y * d.y);
}

// Inside a convex quad, either winding.
bool inQuad(ImVec2 p, const ImVec2 q[4]) {
    int pos = 0, neg = 0;
    for (int i = 0; i < 4; ++i) {
        ImVec2 a = q[i], b = q[(i + 1) % 4];
        float c = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
        (c >= 0 ? pos : neg)++;
    }
    return pos == 0 || neg == 0;
}

// Maps a world-space offset into the local space of an object whose parent
// has `parentToWorld` (the inverse of its 3x3 part). Identity when singular.
splash::Vec3 worldToParentDelta(const splash::Mat34* parentToWorld, splash::Vec3 d) {
    if (!parentToWorld) return d;
    const float(*m)[4] = parentToWorld->m;
    float a = m[0][0], b = m[0][1], c = m[0][2], e = m[1][0], f = m[1][1], g = m[1][2], h = m[2][0], i = m[2][1],
          k = m[2][2];
    float det = a * (f * k - g * i) - b * (e * k - g * h) + c * (e * i - f * h);
    if (std::fabs(det) < 1e-12f) return d;
    float inv = 1.0f / det;
    return {((f * k - g * i) * d.x + (c * i - b * k) * d.y + (b * g - c * f) * d.z) * inv,
            ((g * h - e * k) * d.x + (a * k - c * h) * d.y + (c * e - a * g) * d.z) * inv,
            ((e * i - f * h) * d.x + (b * h - a * i) * d.y + (a * f - b * e) * d.z) * inv};
}

// The viewport pivot in the local space of the object at `parentPath` (the
// scene root when the path is empty).
splash::Vec3 spawnPoint(const viewport::Ps1View& view, const editor::Document& doc,
                        const editor::ObjectPath& parentPath) {
    viewport::Vec3 p = view.pivot();
    splash::Vec3 w{p.x, p.y, -p.z};
    const splash::Object* parent = doc.object(parentPath);
    if (!parent) return w;
    for (const splash::FlatObject& pf : splash::flatten(doc.scene()))
        if (pf.object == parent) return worldToParentDelta(&pf.localToWorld, w - pf.localToWorld.position());
    return w;
}

float& component(splash::Vec3& v, int i) { return i == 0 ? v.x : i == 1 ? v.y : v.z; }

// Where the mouse ray meets the horizontal plane at height `y` (Unity space).
bool mouseOnPlaneY(const viewport::Ps1View& view, ImRect r, float y, splash::Vec3* hit) {
    viewport::Vec3 o, d;
    view.ray(ImGui::GetIO().MousePos, r.Min, r.GetSize(), &o, &d);
    if (std::fabs(d.y) < 1e-4f) return false;
    float t = (y - o.y) / d.y;
    if (t <= 0) return false;
    *hit = {o.x + d.x * t, o.y + d.y * t, -(o.z + d.z * t)};
    return true;
}

}  // namespace mainscreen
