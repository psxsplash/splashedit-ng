#include "main_screen/main_screen.h"

#include "main_screen/main_screen_internal.h"

namespace mainscreen {

// Updates the scene for `model` imported again on the worker thread (see editor::applyReimport).
static void reimportNow(State& st, editor::Document& doc, const std::filesystem::path& model,
                        std::optional<bool> wasMerged, editor::StagedModel& staged) {
    editor::Reimported re = editor::applyReimport(doc, staged, wasMerged);
    if (!re.error.empty()) {
        notify(st, "Reimport failed: " + re.error, true);
        return;
    }
    std::string msg = "Reimported " + utf8(model.filename());
    msg += importNote(re.model.warnings);
    notify(st, msg, false);
    st.importPanel.checked = -1;
}

// Imports models again: the ones the inspector's Import settings changed last
// frame, and, about once a second, the ones whose file changed on disk. They
// join the import queue (see updateImports); one already waiting there is
// not queued twice.
static void updateModels(State& st, editor::Document& doc) {
    // A pivot the inspector's Import settings asked for last frame.
    if (std::optional<State::ImportPanel::PivotRequest> pr = std::exchange(st.importPanel.pivotRequest, std::nullopt)) {
        const splash::Object* o = doc.object(pr->path);
        const std::string mesh = o && o->mesh ? o->mesh->mesh : std::string();
        std::string err;
        if (editor::setPivot(doc, pr->path, editor::PivotMode(pr->mode), pr->at, &err)) {
            notify(st, "Pivot set on " + mesh, false);
            for (float& v : st.importPanel.pivotAt) v = 0;
            scriptLine(nullptr, "pivot: set " + mesh);
        } else {
            notify(st, "Pivot not set: " + err, true);
            scriptLine(nullptr, "pivot: refused " + err);
        }
        st.importPanel.checked = -1;
    }
    std::vector<State::Reimport> todo;
    todo.swap(st.reimports);
    const double now = ImGui::GetTime();
    if (st.watchedAt < 0 || now - st.watchedAt >= 1.0) {
        st.watchedAt = now;
        for (const std::filesystem::path& m : st.watcher.poll(doc.projectRoot())) todo.push_back({m, std::nullopt});
    }
    for (const State::Reimport& r : todo) {
        // A file a skin takes clips from: those clips imported again, here (they
        // are quick). It is imported as a model too only when it was one.
        if (editor::isClipSource(doc, r.model)) {
            std::vector<std::string> problems;
            const int n = editor::refreshClipSources(doc, r.model, &problems);
            scriptLine(nullptr, "skinclips: refreshed " + utf8(r.model.filename()) + " objects " + std::to_string(n) +
                                    " problems " + std::to_string(problems.size()));
            for (const std::string& p : problems) notify(st, "Clips not imported again: " + p, true);
            if (problems.empty()) notify(st, "Imported the clips from " + utf8(r.model.filename()) + " again", false);
            std::error_code ec;
            const std::filesystem::path abs = r.model.is_absolute() ? r.model : doc.projectRoot() / r.model;
            if (!std::filesystem::exists(doc.projectRoot() / fromUtf8(editor::outputsOfModel(abs).mesh), ec)) continue;
        }
        editor::ModelImports::Request q;
        q.reimport = r.model;
        q.wasMerged = r.wasMerged;
        q.loadId = doc.loadId();
        st.imports.add(std::move(q));
    }
}

// Runs the import queue (editor::ModelImports): Blender for a .blend, then
// the file read and baked on a worker thread, and, once it is built, the
// model placed or the scene updated here, on the UI thread. Imports asked
// for in a scene that is no longer open are dropped.
void updateImports(State& st, editor::Document& doc, const viewport::Ps1View& view) {
    for (editor::ModelImports::Outcome& o : st.imports.update(doc)) {
        const editor::ModelImports::Request& rq = o.request;
        const bool re = !rq.reimport.empty();
        const std::string name = utf8((re ? rq.reimport : rq.file).filename());
        switch (o.kind) {
            case editor::ModelImports::Outcome::Dropped:
                notify(st, "Import of " + name + " dropped: another scene was opened", false);
                break;
            case editor::ModelImports::Outcome::Cancelled:
                notify(st, (re ? "Reimport of " : "Import of ") + name + " cancelled", false);
                break;
            case editor::ModelImports::Outcome::Failed:
                notify(st, (re ? "Reimport failed: " : "Import failed: ") + o.error, true);
                break;
            case editor::ModelImports::Outcome::Ready:
                if (re)
                    reimportNow(st, doc, rq.reimport, rq.wasMerged, o.staged);
                else
                    placeModelFile(st, doc, view, rq.file, rq.to, o.staged);
                break;
        }
    }
}

editor::PanelWindow& panelWindow(State& st, editor::DetachPanel panel) { return st.play.tools.window(panel); }

bool panelWindowWanted(const State& st, editor::DetachPanel panel) {
    return editor::panelWindowOpen(panel, st.play.tools.window(panel), st.timeline.open);
}

// Out to a window of its own or back where it was (the Game view beside the
// tab, the output docked or in its popup, as Play's tools say; the Scene and
// the Inspector in their columns, the Project panel and the Timeline in front
// in the bottom dock); saved. Sent out, its window comes up in front.
void setPanelDetached(State& st, editor::DetachPanel panel, bool detached) {
    State::Play& p = st.play;
    editor::PanelWindow& w = panelWindow(st, panel);
    if (w.detached == detached) return;
    w.detached = detached;
    if (detached) st.raisePanel[size_t(panel)] = true;
    // The game's window takes the keyboard as it opens; back beside the tab
    // it keeps it until a click elsewhere.
    if (panel == editor::DetachPanel::Game && detached && p.cons[0].game.attached()) p.gameFocus = true;
    if (panel == editor::DetachPanel::Console && !detached && consoleTabShown(st))
        st.bottomTab = State::BottomTab::Console;
    if (panel == editor::DetachPanel::Project && !detached) {
        st.bottomTab = State::BottomTab::Project;
        st.assets.open = true;
    }
    if (panel == editor::DetachPanel::Timeline && !detached && st.timeline.open)
        st.bottomTab = State::BottomTab::Timeline;
    if (panel == editor::DetachPanel::Timeline) st.timeline.refit();
    // The Scene view back: its tab in front, so it shows where it was.
    if (panel == editor::DetachPanel::View && !detached) st.scripts.showScene();
    if (!p.settingsFile.empty()) editor::savePlayTools(p.settingsFile, p.tools);
    scriptLine(nullptr, std::string("detach: ") + editor::detachPanelName(panel) + (detached ? " out" : " back"));
}

// Any button pressed in `r` this frame, over the current window.
static bool clickedIn(ImRect r) {
    return ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && r.Contains(ImGui::GetMousePos()) &&
           (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right) ||
            ImGui::IsMouseClicked(ImGuiMouseButton_Middle));
}

// The Game view alone in `r` (its own window, or the Scene tab's room with the
// Scene view out): a click in it gives the game the keyboard, and with linked
// consoles picks the one.
static void gameAlone(State& st, ImDrawList* dl, ImRect r) {
    State::Play& p = st.play;
    if (clickedIn(r)) {
        p.gameFocus = true;
        if (p.players >= 2) {
            const std::vector<ImRect> cr = consoleRects(r, p.players);
            for (int i = 0; i < p.players; ++i)
                if (cr[size_t(i)].Contains(ImGui::GetMousePos())) p.focus = i;
        }
    }
    gamePanel(st, dl, r);
}

// Where the Scene view was, with it out in its own window and nothing else
// to fill the room: a note saying so, and its Attach.
static void viewAway(State& st, ImDrawList* dl, ImRect r) {
    Fonts& f = fonts();
    dl->AddRectFilled(r.Min, r.Max, color::panel, radius::window);
    dl->AddRect(r.Min, r.Max, color::border, radius::window);
    nameRect("view.away", r);
    const char* note = "The Scene view is in its own window.";
    const ImVec2 ns = measure(f.medium, type::body, note);
    const ImVec2 c = r.GetCenter();
    text(dl, ImVec2(c.x - ns.x * 0.5f, c.y - ns.y - space::sm), f.medium, type::body, color::textDim, note);
    const float aw = buttonWidth(icon::panelTop, "Attach");
    const ImVec2 ap(c.x - aw * 0.5f, c.y + space::sm);
    if (button("view.away.attach", ap, icon::panelTop, "Attach", ButtonKind::Ghost, nullptr,
               "Put the Scene view back in the middle of the editor's window"))
        setPanelDetached(st, editor::DetachPanel::View, false);
    nameRect("view.away.attach", ImRect(ap, ap + ImVec2(aw, size::field + 6)));
}

// A panel's own window: a header with its name and Attach, then the panel:
// the Game view (a click in it gives the game the keyboard, and with linked
// consoles picks the one), Play's output, the Scene, the Inspector, the
// Project panel, the Timeline or the Scene view (rendered in the main GL
// context, its texture drawn here). The last five take the editor's keyboard
// shortcuts while their window has the focus, as the main window does.
void drawPanelWindow(State& st, editor::Document& doc, viewport::Ps1View& view, editor::DetachPanel panel,
                     ImVec2 size) {
    using editor::DetachPanel;
    State::Play& p = st.play;
    Fonts& f = fonts();
    const bool game = panel == DetachPanel::Game;
    const std::string name = editor::detachPanelName(panel);
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(size);
    ImGui::Begin("##panelwindow", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(0, 0), size, color::base);
    const float g = size::gutter, headH = size::field + 12;
    const ImRect head(ImVec2(g, g), ImVec2(size.x - g, g + headH));
    const char* title = editor::detachPanelTitle(panel);
    text(dl, ImVec2(head.Min.x + space::sm, head.GetCenter().y - measure(f.semibold, type::body, title).y * 0.5f),
         f.semibold, type::body, color::text, title);
    const float aw = buttonWidth(icon::panelTop, "Attach");
    const ImVec2 ap(head.Max.x - aw, head.GetCenter().y - (size::field + 6) * 0.5f);
    static const char* const tips[editor::kDetachPanels] = {
        "Put the Game view back beside the tab in the editor's window",
        "Put the output back in the editor's window, docked or in its popup as before",
        "Put the Scene back at the left of the editor's window",
        "Put the Inspector back at the right of the editor's window",
        "Put the Project panel back in the editor's bottom dock",
        "Put the Timeline back in the editor's bottom dock",
        "Put the Scene view back in the middle of the editor's window"};
    const bool attach = button((name + ".attach").c_str(), ap, icon::panelTop, "Attach", ButtonKind::Ghost, nullptr,
                               tips[size_t(panel)]);
    nameRect(name + ".attach", ImRect(ap, ap + ImVec2(aw, size::field + 6)));
    const ImRect body(ImVec2(g, head.Max.y + g), ImVec2(size.x - g, size.y - g));
    std::string drawn;
    if (game) {
        gameAlone(st, dl, body);
        drawn = std::string(p.cons[0].game.texture() ? " frames" : " waiting") + (p.gameFocus ? " focused" : "");
    } else if (panel == DetachPanel::Console) {
        dl->AddRectFilled(body.Min, body.Max, color::panel, radius::window);
        dl->AddRect(body.Min, body.Max, color::border, radius::window);
        nameRect("console.window", body);
        const float pad = 10;
        ImGui::SetCursorScreenPos(body.Min + ImVec2(pad, pad));
        ImGui::BeginChild(
            "##consolewindow", body.GetSize() - ImVec2(pad * 2, pad * 2), ImGuiChildFlags_None,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
        consoleStack(st, doc, true);
        ImGui::EndChild();
        drawn = !p.cons[0].emu.output().empty() ? " output" : " empty";
    } else {
        // The editor's shortcuts first, as the main window takes them before
        // its panels; the Timeline's own keys before those.
        if (panel == DetachPanel::Timeline) st.timeline.takeKeys(doc);
        // A click in the Scene view takes the keyboard back from a game
        // beside the Scene tab, as a click on the scene beside it does.
        if (panel == DetachPanel::View && clickedIn(body)) p.gameFocus = false;
        shortcuts(st, doc, panel);
        nameRect(name + ".body", body);
        if (panel == DetachPanel::Scene) {
            sceneTree(st, dl, body, doc, view);
            drawn = " " + std::to_string(st.treeRows.size()) + " rows";
            // Its rows are where a drop in the main window would land: none there.
            st.treeRows.clear();
        } else if (panel == DetachPanel::Inspector) {
            st.modelField = ImRect();
            st.assetSlots.clear();
            inspector(st, dl, body, doc, view);
            drawn = std::string(" ") + (doc.selection() ? "object" : "scene");
            // As the tree's rows: no drop targets in the main window's coordinates.
            st.modelField = ImRect();
            st.assetSlots.clear();
        } else if (panel == DetachPanel::View) {
            viewportPanel(st, dl, body, doc, view);
            st.viewWindowRect = body;
            drawn = " scene";
        } else if (panel == DetachPanel::Project) {
            // Its own tab and no collapse: the window is the panel.
            const auto tabs = std::exchange(st.assets.tabs, nullptr);
            st.assets.open = true;
            st.assets.windowed = true;
            st.assets.fill(body);
            st.assets.draw(dl, doc);
            st.assets.windowed = false;
            st.assets.tabs = tabs;
            drawn = " files";
        } else {
            const auto tabs = std::exchange(st.timeline.tabs, nullptr);
            st.timeline.fill(body);
            st.timeline.draw(dl, doc);
            st.timeline.tabs = tabs;
            drawn = " timeline";
        }
    }
    scriptLine(("window." + name).c_str(),
               "window: " + name + " drawn " + std::to_string(int(size.x)) + "x" + std::to_string(int(size.y)) + drawn);
    ImGui::End();
    if (attach) setPanelDetached(st, panel, false);
}

// A gutter click set or cleared a breakpoint: saved with the project, and
// sent to a game that has the debugger on.
static void breakpointsChanged(State& st, const editor::Document& doc) {
    std::string err;
    if (!editor::saveBreakpoints(doc.projectRoot(), st.breakpoints, &err))
        notify(st, "Breakpoints not saved: " + err, true);
    State::Play& p = st.play;
    if (!p.debugOn || !p.cons[0].emu.running()) return;
    editor::writeBreakpointsFile(playDir(), st.breakpoints, ++p.bpGeneration);
    // The first breakpoint of a Play built without line numbers: the scene
    // reloads with them (a live edit), or the engine could not match a line.
    if (!p.debugBuilt && !st.breakpoints.empty() && p.reloadIndex >= 0) {
        p.reloadDebug = p.debugBuilt = true;
        notify(st, "Breakpoints on: the scene reloads with line numbers", false);
    }
}

// Continue or Step in the Debugger tab (or F8 / F10): resumes the stopped game.
void debuggerAction(State& st, const editor::Document& doc, ui::DebuggerPanel::Action a) {
    State::Play& p = st.play;
    if (a == ui::DebuggerPanel::Action::None || !p.debug.stopped()) return;
    const editor::DebugStop& s = p.debug.stop();
    if (a == ui::DebuggerPanel::Action::Show) {
        std::string err;
        const std::filesystem::path file =
            doc.projectRoot() / std::filesystem::path(std::u8string(s.chunk.begin(), s.chunk.end()));
        if (!st.scripts.showLine(file, s.line, &err)) notify(st, err, true);
        return;
    }
    const bool step = a == ui::DebuggerPanel::Action::Step;
    if (!editor::writeDebugCommand(playDir(), s.id, step)) {
        notify(st, "Could not resume the game: cannot write to " + utf8(playDir()), true);
        return;
    }
    scriptLine(nullptr, std::string("play: ") + (step ? "step " : "continue ") + std::to_string(s.id));
    p.debug.resumed();
}

namespace {

struct Columns {
    float tree, inspector;
};

// The widths of the Scene panel and the Inspector, each resized by dragging
// the gutter at its inner edge (#555). A wide saved column gives way so the
// middle keeps room for the Scene view's toolbars; at their first widths they
// stay as they are, whatever the window. A column out in its own window takes
// no room and has no edge.
Columns sideColumns(State& st, float width, float top, float bottom, bool treeOut, bool inspectorOut) {
    constexpr float kTreeMin = 220, kInspectorMin = 300, kMiddleMin = 680;
    const float g = size::gutter, room = width - 4 * g - kMiddleMin;
    editor::PlayTools& t = st.play.tools;
    const editor::PlayTools first;
    Columns c;
    c.inspector =
        std::clamp(t.inspectorWidth, kInspectorMin, std::max(first.inspectorWidth, room - (treeOut ? 0 : kTreeMin)));
    c.tree = std::clamp(t.treeWidth, kTreeMin, std::max(first.treeWidth, room - (inspectorOut ? 0 : c.inspector)));
    // `saved` is only written by a drag: a window made small for a moment gives it back.
    auto edge = [&](const char* id, const char* name, float x, float sign, float& now, float& saved, float lo,
                    float wide, float other) {
        const ImRect bar(ImVec2(x, top), ImVec2(x + g, bottom));
        ImGui::SetCursorScreenPos(bar.Min);
        ImGui::InvisibleButton(id, ImMax(bar.GetSize(), ImVec2(1, 1)));
        nameRect(name, bar);
        if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        const float dx = ImGui::GetIO().MouseDelta.x * sign;
        if (!ImGui::IsItemActive() || dx == 0) return;
        saved = now = std::clamp(now + dx, lo, std::max(wide, room - other));
        st.layoutDragged = true;
    };
    if (!treeOut)
        edge("##treesplit", "split.tree", g + c.tree, 1, c.tree, t.treeWidth, kTreeMin, first.treeWidth,
             inspectorOut ? 0 : c.inspector);
    if (!inspectorOut)
        edge("##inspectorsplit", "split.inspector", width - 2 * g - c.inspector, -1, c.inspector, t.inspectorWidth,
             kInspectorMin, first.inspectorWidth, treeOut ? 0 : c.tree);
    return c;
}

}  // namespace

ImRect drawMainScreen(State& st, editor::Document& doc, viewport::Ps1View& view, ImVec2 size) {
    st.importPanel.shown.clear();
    // A file dialog whose caller names no folder opens in the project, not Documents (#160).
    ui::setFileDialogFolder(utf8(doc.projectRoot()));
    filesPending(st, doc);
    // Whatever opened the timeline (the View menu, Edit in timeline) brings
    // its tab to the front; closing it shows the Project tab again.
    // Out in its own window, that window comes to the front instead.
    if (st.timeline.open && (!st.timelineWasOpen || st.timeline.shows != st.timelineShows)) {
        st.bottomTab = State::BottomTab::Timeline;
        if (timelineOut(st)) st.raisePanel[size_t(editor::DetachPanel::Timeline)] = true;
    }
    if (st.frame.open && (!st.frameWasOpen || st.frame.shows != st.frameShows)) st.bottomTab = State::BottomTab::Frame;
    if (!timelineDocked(st) && st.bottomTab == State::BottomTab::Timeline)
        st.bottomTab = st.frame.open ? State::BottomTab::Frame : State::BottomTab::Project;
    if (!st.frame.open && st.bottomTab == State::BottomTab::Frame)
        st.bottomTab = timelineDocked(st) ? State::BottomTab::Timeline : State::BottomTab::Project;
    st.timelineWasOpen = st.timeline.open;
    st.timelineShows = st.timeline.shows;
    st.frameWasOpen = st.frame.open;
    st.frameShows = st.frame.shows;
    // The Debugger tab lives as long as a Play whose engine has the debugger on.
    st.debugger.open = st.play.debugOn && st.play.cons[0].emu.running() && st.play.debug.on();
    if (st.debugger.open && st.debugger.shows != st.debuggerShows) st.bottomTab = State::BottomTab::Debugger;
    if (!st.debugger.open && st.bottomTab == State::BottomTab::Debugger)
        st.bottomTab = st.frame.open        ? State::BottomTab::Frame
                       : timelineDocked(st) ? State::BottomTab::Timeline
                                            : State::BottomTab::Project;
    st.debuggerWasOpen = st.debugger.open;
    st.debuggerShows = st.debugger.shows;
    // The project's breakpoints come with it.
    if (st.breakpointsProject != doc.projectRoot()) {
        st.breakpoints = editor::loadBreakpoints(doc.projectRoot());
        st.breakpointsProject = doc.projectRoot();
    }
    // A new Play brings the docked console to the front.
    if (!consoleTabShown(st) && st.bottomTab == State::BottomTab::Console) st.bottomTab = State::BottomTab::Project;
    if (consoleTabShown(st) && st.play.cons[0].emu.running() && !st.consoleWasRunning)
        st.bottomTab = State::BottomTab::Console;
    st.consoleWasRunning = st.play.cons[0].emu.running();
    // The Project panel out in its own window (#345): another tab in front,
    // or with none the dock goes and the middle panel takes its height.
    if (projectOut(st) && st.bottomTab == State::BottomTab::Project)
        st.bottomTab = timelineDocked(st)    ? State::BottomTab::Timeline
                       : st.frame.open       ? State::BottomTab::Frame
                       : consoleTabShown(st) ? State::BottomTab::Console
                       : st.debugger.open    ? State::BottomTab::Debugger
                                             : State::BottomTab::Project;
    // The timeline takes Delete and Space while it has focus, before the
    // scene's shortcuts see them; only while its tab is in front.
    if (timelineInFront(st)) st.timeline.takeKeys(doc);
    shortcuts(st, doc);
    // In prefab mode the last scene export stays in Problems: the prefab alone is no scene to export.
    if (ImGui::GetTime() - st.engineCheckedAt >= 1.0) {
        st.engineCheckedAt = ImGui::GetTime();
        st.live.setEngine(st.engineInfo.get(editor::engineFor(editor::withDefaults(st.play.tools, st.play.bundleDir))));
        if (st.songSizes.update(doc.projectRoot())) st.live.setSongs(st.songSizes.sizes());
        if (st.buildFeatures.update(doc.projectRoot(), openSceneFile(doc)))
            st.live.setOtherFeatures(st.buildFeatures.features());
    }
    if (!doc.inPrefabMode()) st.live.update(doc, ImGui::GetTime());
    if (namedRectsOn()) {
        // Scripted tests: where the document is, and every instance with how many objects it holds.
        std::string line = "prefabs: " + (doc.inPrefabMode() ? "editing " + doc.prefabFile()
                                                             : std::string("scene ") + doc.sceneStem());
        std::function<int(const splash::Object&)> count = [&](const splash::Object& o) {
            int n = 0;
            for (const splash::Object& c : o.children) n += 1 + count(c);
            return n;
        };
        for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
            if (!fo.object->prefab.empty())
                line += " | " + fo.object->name + "=" + fo.object->prefab + (fo.object->prefabResolved ? "" : "!") +
                        ":" + std::to_string(count(*fo.object));
        scriptLine("prefabs", line);
    }
    updatePlay(st, doc);
    updateExport(st);
    updatePlayerExport(st);
    updateModels(st, doc);
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(size);
    ImGui::Begin("##main", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(0, 0), size, color::base);

    ImRect bar = titleBar(st, dl, size, doc);
    float top = size::titleBar + size::gutter, bottom = size.y - size::statusBar - size::gutter;
    float g = size::gutter;
    // The Scene and the Inspector out in windows of their own (#345): the
    // middle panel takes their columns.
    const bool treeOut = st.play.tools.sceneWindow.detached, inspectorOut = st.play.tools.inspectorWindow.detached;
    const Columns columns = sideColumns(st, size.x, top, bottom, treeOut, inspectorOut);
    ImRect left(ImVec2(g, top), ImVec2(g + columns.tree, bottom));
    ImRect right(ImVec2(size.x - g - columns.inspector, top), ImVec2(size.x - g, bottom));
    ImRect mid(ImVec2(treeOut ? g : left.Max.x + g, top), ImVec2(inspectorOut ? size.x - g : right.Min.x - g, bottom));
    if (!treeOut) sceneTree(st, dl, left, doc, view);
    // Open scripts belong to the project; another project closes them.
    if (st.scriptsProject != doc.projectRoot()) {
        st.scripts.closeAll();
        st.scriptsProject = doc.projectRoot();
    }
    // A sequence or event rename rewrote the scripts that name it on disk; a
    // tab with unsaved changes gets the same rewrite, so saving it keeps it.
    if (auto r = st.timeline.takeRenamed()) {
        std::vector<std::filesystem::path> files;
        for (const std::string& p : editor::sceneScripts(doc)) files.push_back(doc.resolve(p));
        const int tabs = st.scripts.rewriteUnsaved(files, r->lua) + st.scripts.rewriteUnsavedBlocks(files, r->blocks);
        notify(st,
               r->summary +
                   (tabs ? "; also in " + std::to_string(tabs) + " unsaved script tab" + (tabs == 1 ? "" : "s") : ""),
               false);
    }
    // Rewritten on disk (the rename, its undo or redo): clean tabs reload.
    if (st.scriptsAssets != doc.assetsId()) {
        st.scripts.reloadFromDisk();
        st.scriptsAssets = doc.assetsId();
    }
    // The bottom dock: the tab in front takes its height from the bottom of
    // the middle panel; the other is not drawn until it is picked.
    const bool tl = timelineInFront(st), fr = frameInFront(st), co = consoleInFront(st), db = debuggerInFront(st);
    const float tabsW = dockTabsWidth(st);
    auto tabs = [&st](ImDrawList* d, ImRect r) { dockTabs(st, d, r); };
    st.timeline.tabs = tabs;
    st.timeline.tabsWidth = tabsW;
    st.frame.tabs = tabs;
    st.frame.tabsWidth = tabsW;
    st.debugger.tabs = tabs;
    st.debugger.tabsWidth = tabsW;
    st.assets.tabs = tabs;
    st.assets.tabsWidth = tabsW;
    st.scripts.setTilesTab(doc.scene().tilemap.has_value());
    // With the Project panel out and no other tab, no dock: all of it.
    const bool pr = projectInFront(st);
    float& dockH = st.play.tools.dockHeight;
    const float dockWas = dockH;
    ImRect body;
    // With the Scene view out in its own window (#345) the Scene tab's room
    // goes to the Game view while a game runs, else to the bottom dock's tab
    // in front; with neither, a note where it was (viewAway).
    bool roomTaken = false;
    if (!viewOut(st)) {
        body = st.scripts.tabStrip(dl, tl   ? st.timeline.dock(mid, dockH)
                                       : fr ? st.frame.dock(mid, dockH)
                                       : co ? consoleDock(st, mid)
                                       : db ? st.debugger.dock(mid, dockH)
                                       : pr ? st.assets.dock(mid, dockH)
                                            : mid);
        st.viewWindowRect = ImRect();
    } else {
        body = st.scripts.tabStrip(dl, mid);
        // The Scene tab picked again: the Scene view's window comes to the front.
        if (st.scripts.sceneShown() && !st.sceneTabWas) st.raisePanel[size_t(editor::DetachPanel::View)] = true;
        const bool gameThere = st.play.cons[0].game.attached() && !st.play.tools.gameWindow.detached;
        if (st.scripts.sceneShown() && !gameThere && (tl || fr || co || db || (pr && st.assets.open))) {
            if (tl)
                st.timeline.fill(body);
            else if (fr)
                st.frame.fill(body);
            else if (co)
                st.consoleRect = body;
            else if (db)
                st.debugger.fill(body);
            else
                st.assets.fill(body);
            roomTaken = true;
        } else {
            body = tl   ? st.timeline.dock(body, dockH)
                   : fr ? st.frame.dock(body, dockH)
                   : co ? consoleDock(st, body)
                   : db ? st.debugger.dock(body, dockH)
                   : pr ? st.assets.dock(body, dockH)
                        : body;
        }
    }
    // Saved once the drag ends.
    if (dockH != dockWas) st.layoutDragged = true;
    if (st.layoutDragged && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        st.layoutDragged = false;
        if (!st.play.settingsFile.empty()) editor::savePlayTools(st.play.settingsFile, st.play.tools);
    }
    st.sceneTabWas = st.scripts.sceneShown();
    if (co) consoleTab(st, dl, doc, tabsW);
    if (db) debuggerAction(st, doc, st.debugger.draw(dl, st.play.debug, st.breakpoints.count()));
    // While a game runs the Game view shares the tab's room: the Scene tab's
    // always, the UI, Tilemap and script tabs' too unless View > Game View on
    // Every Tab is off (#345).
    // Out in its own window (#345) it leaves the tab its whole room.
    const bool gameShown = st.play.cons[0].game.attached() && !st.play.tools.gameWindow.detached &&
                           (st.scripts.sceneShown() || st.play.tools.gameEveryTab);
    if (gameShown && viewOut(st) && st.scripts.sceneShown()) {
        gameAlone(st, dl, body);
        roomTaken = true;
    } else if (gameShown) {
        body = splitViewport(st, dl, body);
    }
    scriptLine("game.shown", std::string("game: shown ") + (gameShown ? "yes" : "no") + " every tab " +
                                 (st.play.tools.gameEveryTab ? "on" : "off") +
                                 (st.play.tools.gameWindow.detached ? " own window" : ""));
    // The timeline takes this frame's scrub first, so the Scene draws the
    // pose at the new scrub head now rather than a frame late (empty when
    // closed or behind the Project tab).
    if (tl) st.timeline.draw(dl, doc);
    if (fr) {
        st.frame.draw(dl);
        if (!st.frame.notice.empty()) {
            notify(st, st.frame.notice, st.frame.noticeBad);
            st.frame.notice.clear();
        }
    }
    {
        editor::Preview pv = tl || (timelineOut(st) && st.timeline.open) ? st.timeline.preview(doc) : editor::Preview{};
        // The Skinned animation section's pose, while the section is on screen.
        const State::SkinPreview& sp = st.skinPreview;
        if (sp.on && !sp.object.empty() && sp.drawnFrame >= ImGui::GetFrameCount() - 1)
            pv.objects[sp.object].skin = sp.pose;
        view.setPreview(pv);
    }
    {
        const std::optional<splash::ExportResult>& live = st.live.result();
        view.setDrawDistance(live && live->ok() ? live->stats.orderingTableSize : 0);
    }
    if (st.scripts.sceneShown() && viewOut(st)) {
        if (!roomTaken) viewAway(st, dl, body);
        st.viewportRect = ImRect();
    } else if (st.scripts.sceneShown()) {
        viewportPanel(st, dl, body, doc, view);
        st.viewportRect = body;
    } else if (st.scripts.uiShown()) {
        // Its safe-area and borders toggles are saved with Play's tools, like the Game view's.
        st.canvasView.safeArea = st.play.tools.uiSafeArea;
        st.canvasView.borders = st.play.tools.uiBorders;
        // The game beside it with the keyboard: its keys are the controller.
        st.canvasView.takeKeys = !(gameShown && st.play.gameFocus);
        st.canvasView.draw(dl, body, doc);
        if (st.canvasView.safeArea != st.play.tools.uiSafeArea || st.canvasView.borders != st.play.tools.uiBorders) {
            st.play.tools.uiSafeArea = st.canvasView.safeArea;
            st.play.tools.uiBorders = st.canvasView.borders;
            if (!st.play.settingsFile.empty()) editor::savePlayTools(st.play.settingsFile, st.play.tools);
        }
        scriptLine("ui.safearea", std::string("uicanvas: safe area ") + (st.play.tools.uiSafeArea ? "on" : "off"));
        if (!st.canvasView.status.empty()) {
            notify(st, st.canvasView.status, st.canvasView.statusBad);
            st.canvasView.status.clear();
        }
        st.viewportRect = ImRect();
    } else if (st.scripts.tilesShown()) {
        st.tilemapView.draw(dl, body, doc);
        st.viewportRect = ImRect();
    } else {
        st.scripts.setBlockContext(blockContext(doc));
        st.scripts.setBreakpoints(&st.breakpoints, doc.projectRoot());
        st.scripts.setStopLine(st.play.debug.stopped() ? st.play.debug.stop().chunk : std::string(),
                               st.play.debug.stop().line);
        scriptLine("debug.stopline", st.play.debug.stopped() ? "luaeditor: stop line " + st.play.debug.stop().chunk +
                                                                   ":" + std::to_string(st.play.debug.stop().line)
                                                             : std::string("luaeditor: stop line none"));
        st.scripts.draw(dl, body);
        if (st.scripts.takeBreakpointsChanged()) breakpointsChanged(st, doc);
        st.viewportRect = ImRect();
        if (st.scripts.hasKeyboard()) st.play.gameFocus = false;
    }
    if (!st.scripts.notice.empty()) {
        notify(st, st.scripts.notice, st.scripts.noticeBad);
        st.scripts.notice.clear();
    }
    // A saved script may be one the scene was missing; the live game reloads it.
    std::vector<std::string> savedScripts;
    for (const std::filesystem::path& p : st.scripts.takeSaved()) {
        std::error_code ec;
        std::filesystem::path rel = std::filesystem::relative(p, doc.projectRoot(), ec);
        if (!ec && !rel.empty()) savedScripts.push_back(utf8(rel.generic_u8string()));
    }
    if (!savedScripts.empty()) doc.refreshAssets(savedScripts);
    if (pr) {
        // Filling the Scene tab's room it has no collapse.
        st.assets.windowed = roomTaken && !gameShown;
        st.assets.draw(dl, doc);
        st.assets.windowed = false;
    }
    // Project files renamed, moved or deleted (or that undone): open script
    // tabs follow their file; a move an undo or redo could not make is said.
    // A blocks tab's menu asked for its script as Lua.
    if (std::optional<std::filesystem::path> conv = st.scripts.takeConvertRequest()) {
        std::error_code ec;
        const std::filesystem::path rel = std::filesystem::relative(*conv, doc.projectRoot(), ec);
        const std::string from = ec ? utf8(conv->generic_u8string()) : utf8(rel.generic_u8string());
        const editor::AssetOp op = st.assets.convertBlocks(doc, from);
        if (op.error.empty())
            scriptLine(nullptr, "blocks: converted " + from + " -> " + op.path);
        else
            scriptLine(nullptr, "blocks: convert refused: " + op.error);
    }
    for (const auto& [from, to] : editor::takeAssetMoves()) st.scripts.moved(from, to);
    if (std::string why = editor::takeAssetHistoryError(); !why.empty()) notify(st, why, true);
    st.modelField = ImRect();
    st.assetSlots.clear();
    if (!inspectorOut) inspector(st, dl, right, doc, view);
    // A drag out of the Project panel's own window lands nowhere here.
    if (!projectOut(st)) assetDragHint(st, dl, doc);
    if (st.drop.hovering && !st.modelField.Contains(st.drop.pos)) {
        // Anywhere but the Model field, a dropped model becomes a new object:
        // on a scene tree row, that object's child.
        std::string under;
        if (std::optional<editor::ObjectPath> rowPath = treeRowAt(st, st.drop.pos))
            for (const auto& [rect, path] : st.treeRows)
                if (path == *rowPath && doc.object(path)) {
                    dl->AddRect(rect.Min, rect.Max, color::accent, radius::card, 0, 2.0f);
                    under = doc.object(path)->name;
                }
        if (under.empty()) dl->AddRect(mid.Min, mid.Max, color::accent, radius::card, 0, 2.0f);
        Fonts& f = fonts();
        const std::string hintText =
            under.empty() ? std::string("Drop to add the model to the scene") : "Drop to add the model under " + under;
        const char* hint = hintText.c_str();
        ImVec2 hs = measure(f.medium, type::body, hint);
        ImRect pill(ImVec2((mid.Min.x + mid.Max.x - hs.x) * 0.5f - space::md, mid.Max.y - 56),
                    ImVec2((mid.Min.x + mid.Max.x + hs.x) * 0.5f + space::md, mid.Max.y - 24));
        dl->AddRectFilled(pill.Min, pill.Max, color::raised, radius::pill);
        dl->AddRect(pill.Min, pill.Max, color::accent, radius::pill);
        textCentered(dl, pill, f.medium, type::body, color::text, hint);
    }
    importPending(st, doc, view);
    updateImports(st, doc, view);
    assetRequests(st, doc, view);
    statusBar(dl, size, doc, st);
    meterFixPanel(st, doc);
    playSetup(st, doc, size);
    refreshLuaDefinitions(doc);
    menus(st, doc, view);
    if (st.quitRequested) {
        st.quitRequested = false;
        request(st, doc, State::Pending::Quit);
    }
    unsavedPrompt(st, doc, size);
    replaceComponentPrompt(st, doc);
    newProjectModal(st, doc, size);
    newSceneModal(st, doc, size);
    unityImportModal(st, doc, size);
    stringsWindow(st, doc, size);
    vramWindow(st, size);
    ui::aboutModal(st.about, size);
    ui::licencesModal(st.about, size);
    st.about.shown = st.about.shown || st.about.licencesShown;
    ImGui::End();
    return bar;
}

}  // namespace mainscreen
