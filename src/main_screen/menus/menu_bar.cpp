#include "main_screen/main_screen_internal.h"

namespace mainscreen {

MenuEntry item(std::string label, std::string shortcut, bool enabled, std::function<void()> run, bool checked) {
    MenuEntry e;
    e.label = std::move(label);
    e.shortcut = std::move(shortcut);
    e.enabled = enabled;
    e.checked = checked;
    e.run = std::move(run);
    return e;
}

// One option of a group (tool, look, console count): the picked one shows a dot.
MenuEntry choice(std::string label, std::string shortcut, std::function<void()> run, bool picked) {
    MenuEntry e = item(std::move(label), std::move(shortcut), true, std::move(run), picked);
    e.choice = true;
    return e;
}

MenuEntry separator() {
    MenuEntry e;
    e.kind = MenuEntry::Separator;
    return e;
}

MenuEntry heading(std::string label) {
    MenuEntry e;
    e.kind = MenuEntry::Heading;
    e.label = std::move(label);
    return e;
}

// A row that opens `entries` beside the menu (View > Panels, #378).
static MenuEntry submenu(std::string label, std::vector<MenuEntry> entries) {
    MenuEntry e;
    e.kind = MenuEntry::Submenu;
    e.label = std::move(label);
    e.enabled = !entries.empty();
    e.sub = std::move(entries);
    return e;
}

// The Players list (the toolbar button, Build > Players): how many consoles
// the next Play boots, and whether 2 go through the relay. Saved with the tools.
void setPlayers(State& st, int players) {
    State::Play& p = st.play;
    p.tools.players = std::clamp(players, 1, editor::kMaxPlayers);
    if (!p.settingsFile.empty()) editor::savePlayTools(p.settingsFile, p.tools);
    scriptLine(nullptr,
               "play: players " + std::to_string(p.tools.players) + (editor::usesRelay(p.tools) ? " relay" : ""));
}

// The Scene panel's Controllers: what Play plugs in. Saved with the tools.
void setPlayInput(State& st, const editor::PlayInput& in) {
    State::Play& p = st.play;
    p.tools.input = in;
    if (!p.settingsFile.empty()) editor::savePlayTools(p.settingsFile, p.tools);
}

void setRelay(State& st, bool on) {
    State::Play& p = st.play;
    p.tools.relay = on;
    if (!p.settingsFile.empty()) editor::savePlayTools(p.settingsFile, p.tools);
    scriptLine(nullptr,
               "play: players " + std::to_string(p.tools.players) + (editor::usesRelay(p.tools) ? " relay" : ""));
}

// Build > Performance / Room Debug Overlay: which psxsplash build Play and
// Run on hardware boot. Saved with the tools.
static void setOverlays(State& st, bool perf, bool rooms) {
    State::Play& p = st.play;
    p.tools.overlayPerf = perf;
    p.tools.overlayRooms = rooms;
    if (!p.settingsFile.empty()) editor::savePlayTools(p.settingsFile, p.tools);
}

// Build > Boot Logo in Test Runs: off, Play and Run on hardware boot the
// psxsplash build without the boot logo. Saved with the tools.
static void setBootLogo(State& st, bool on) {
    State::Play& p = st.play;
    p.tools.bootLogo = on;
    if (!p.settingsFile.empty()) editor::savePlayTools(p.settingsFile, p.tools);
}

static std::vector<MenuEntry> menuEntries(int which, State& st, editor::Document& doc, viewport::Ps1View& view) {
    const std::optional<editor::ObjectPath> sel = doc.selection();
    const bool hasSel = sel.has_value();
    std::vector<MenuEntry> m;
    switch (which) {
        case 0:  // File
            // A project is a folder of scenes sharing disc, VRAM, strings and
            // the build list; a scene is one level in the open project.
            m.push_back(
                item("New Project (New Folder)...", "Ctrl+N", true, [&] { request(st, doc, State::Pending::New); }));
            {
                MenuEntry e = item("New Scene in Project...", "", !doc.projectRoot().empty(),
                                   [&] { request(st, doc, State::Pending::NewScene); });
                e.tip = doc.projectRoot().empty() ? "Open or create a project first"
                                                  : "An empty scene in " + utf8(doc.projectRoot().filename());
                m.push_back(std::move(e));
            }
            m.push_back(
                item("Open Project...", "Ctrl+Shift+O", true, [&] { request(st, doc, State::Pending::OpenProject); }));
            m.push_back(item("Open Scene...", "Ctrl+O", true, [&] { request(st, doc, State::Pending::Open); }));
            m.push_back(
                item("Import Unity Project...", "", true, [&] { request(st, doc, State::Pending::ImportUnity); }));
            m.push_back(separator());
            m.push_back(heading("Recent projects"));
            if (st.recentProjects.items().empty()) m.push_back(item("No recent projects", "", false, nullptr));
            for (const std::filesystem::path& p : st.recentProjects.items()) {
                std::filesystem::path dir = p;
                // The folder it is in, faint on the right, tells two of one name apart.
                m.push_back(item(utf8(p.filename()), "in " + utf8(p.parent_path().filename()), true,
                                 [&st, &doc, dir] { request(st, doc, State::Pending::RecentProject, dir); }));
            }
            m.push_back(heading("Recent scenes"));
            if (st.recent.items().empty()) m.push_back(item("No recent scenes", "", false, nullptr));
            for (const std::filesystem::path& p : st.recent.items()) {
                std::filesystem::path scene = p;
                m.push_back(item(utf8(p.parent_path().filename()) + " / " + utf8(p.filename()), "", true,
                                 [&st, &doc, scene] { request(st, doc, State::Pending::Recent, scene); }));
            }
            m.push_back(separator());
            m.push_back(item("Save", "Ctrl+S", !doc.projectRoot().empty(), [&] { saveDoc(st, doc); }));
            m.push_back(item("Save As...", "Ctrl+Shift+S", !doc.projectRoot().empty(), [&] { saveDocAs(doc); }));
            m.push_back(separator());
            m.push_back(item("Quit", "Ctrl+Q", true, [&] { request(st, doc, State::Pending::Quit); }));
            break;
        case 1:  // Edit
            m.push_back(item("Undo", "Ctrl+Z", doc.canUndo(), [&] { doc.undo(); }));
            m.push_back(item("Redo", "Ctrl+Y", doc.canRedo(), [&] { doc.redo(); }));
            m.push_back(separator());
            if (st.scripts.uiShown()) {
                // The UI tab renames its element, not the scene object that happens to be selected.
                m.push_back(
                    item("Rename", "F2", st.canvasView.canRename(doc), [&st, &doc] { st.canvasView.rename(doc); }));
            } else {
                m.push_back(item("Rename", "F2", hasSel, [&st, sel] {
                    st.renaming = true;
                    st.renameStart = true;
                    st.renamePath = *sel;
                }));
            }
            if (st.scripts.uiShown()) {
                // The UI tab: these act on the selected UI element.
                const bool hasEl = st.canvasView.hasElement(doc);
                m.push_back(item("Duplicate", "Ctrl+D", hasEl, [&st, &doc] { st.canvasView.duplicate(doc); }));
                m.push_back(item("Cut", "Ctrl+X", hasEl, [&st, &doc] { st.canvasView.cut(doc); }));
                m.push_back(item("Copy", "Ctrl+C", hasEl, [&st, &doc] { st.canvasView.copy(doc); }));
                m.push_back(item("Paste", "Ctrl+V", true, [&st, &doc] { st.canvasView.paste(doc, false); }));
                m.push_back(item("Delete", "Del", hasEl, [&st, &doc] { st.canvasView.remove(doc); }));
            } else {
                m.push_back(item("Duplicate", "Ctrl+D", hasSel, [&doc, sel] { duplicateObjects(doc, *sel); }));
                m.push_back(item("Cut", "Ctrl+X", hasSel, [&st, &doc, sel] { cutSelection(st, doc, *sel); }));
                m.push_back(item("Copy", "Ctrl+C", hasSel, [&st, &doc, sel] { copySelection(st, doc, *sel); }));
                m.push_back(item("Paste", "Ctrl+V", true, [&st, &doc, sel] { pasteClipboard(st, doc, sel); }));
                m.push_back(item("Delete", "Del", hasSel, [&doc, sel] { deleteObjects(doc, *sel); }));
            }
            m.push_back(separator());
            m.push_back(item("Select None", "", hasSel, [&] { doc.select(std::nullopt); }));
            break;
        case 2:  // Object
            m.push_back(item("Add Object...", "Ctrl+A", true, [&] { st.openAddObject = true; }));
            m.push_back(item("Add Component...", "", hasSel, [&] { st.openAddComponent = true; }));
            m.push_back(separator());
            m.push_back(item("Frame Selection", "F", hasSel, [&] { st.frameRequest = true; }));
            m.push_back(item("Align with View", "Ctrl+Shift+F", hasSel, [&] { st.alignRequest = true; }));
            break;
        case 3:  // Build
            m.push_back(item(st.play.cons[0].emu.running() ? "Stop" : "Play", "F5", !st.play.build.valid(),
                             [&] { togglePlay(st, doc); }));
            m.push_back(item("Restart", "Ctrl+Shift+F5", st.play.cons[0].emu.running(), [&] { restartPlay(st, doc); }));
            m.push_back(item("Capture Frame", "", canCaptureFrame(st), [&] { captureFrame(st); }));
            m.push_back(item(st.play.hw.active() ? "Stop Hardware Run" : "Run on Hardware", "Ctrl+F5",
                             !st.play.hwBuild.valid(), [&] { toggleRun(st, doc); }));
            m.push_back(item("Export Disc Image...", "Ctrl+B", !st.play.disc.valid(), [&] { startExport(st, doc); }));
            {
                const std::string off = playerExportOff(st);
                m.push_back(item("Export Standalone Player...", "", off.empty() && !st.play.player.valid(),
                                 [&] { startPlayerExport(st, doc); }));
                m.back().tip = off.empty()
                                   ? "A folder to zip and hand out: the disc, a copy of pcsx-redux and a launcher. "
                                     "It runs on this system only (the pcsx-redux Play uses)."
                                   : off;
                const std::string webOff = webExportOff(st);
                m.push_back(item("Export for the Web...", "", webOff.empty() && !st.play.player.valid(),
                                 [&] { startPlayerExport(st, doc, true); }));
                m.back().tip = webOff.empty()
                                   ? "A folder to put on a web host: the disc, the pcsx-redux web build and a page "
                                     "that plays the game in the browser."
                                   : webOff;
                m.push_back(item("Export Web Link...", "", !st.play.player.valid(),
                                 [&] { startPlayerExport(st, doc, true, true); }));
                m.back().tip =
                    "A folder to put on a web host: the disc and a page that opens it in the latest pcsx-redux "
                    "at tools.psx.dev. The host has to send Access-Control-Allow-Origin (GitHub Pages does).";
            }
            {
                std::error_code ec;
                const bool written =
                    !st.play.discWritten.empty() && std::filesystem::is_regular_file(st.play.discWritten, ec);
                m.push_back(
                    item("Show Disc Image in Folder", "", written, [&] { revealInFolder(st.play.discWritten); }));
            }
            m.push_back(separator());
            m.push_back(item(
                "Performance Overlay", "", true,
                [&] { setOverlays(st, !st.play.tools.overlayPerf, st.play.tools.overlayRooms); },
                st.play.tools.overlayPerf));
            m.push_back(item(
                "Room Debug Overlay", "", true,
                [&] { setOverlays(st, st.play.tools.overlayPerf, !st.play.tools.overlayRooms); },
                st.play.tools.overlayRooms));
            m.push_back(item(
                "Boot Logo in Test Runs", "", true, [&] { setBootLogo(st, !st.play.tools.bootLogo); },
                st.play.tools.bootLogo));
            m.push_back(separator());
            // Build > Performance Map (play/perf_map.cpp): Play with the
            // profiler engine walking the nav mesh; the Scene view paints it.
            m.push_back(item("Performance Map", "", !st.play.build.valid() && st.play.tools.players < 2,
                             [&] { startPerfMap(st, doc); }));
            m.back().tip =
                st.play.tools.players < 2
                    ? "Plays the scene with psxsplash-profiler, which stands the player at points over the nav "
                      "mesh and measures render time facing four ways; the Scene view paints the result."
                    : "Runs on one console: set Players to 1 Console first";
            m.push_back(item(
                "Show Performance Map", "", !st.perfMap.result.empty(), [&] { st.perfMap.show = !st.perfMap.show; },
                st.perfMap.show && !st.perfMap.result.empty()));
            m.push_back(separator());
            m.push_back(item("Tools...", "", true, [&] {
                st.play.setupFor = 3;
                st.play.openSetup = true;
            }));
            m.push_back(item("Players: " + playersLabel(st.play.tools) + "...", "", true, [&] { st.menuOpen = 6; }));
            break;
        case 6:  // the Players button's list
            m.push_back(heading("Consoles Play boots"));
            for (int n = 1; n <= editor::kMaxPlayers; ++n)
                m.push_back(choice(
                    n == 1   ? std::string("1 Console")
                    : n == 2 ? std::string("2 Linked Consoles")
                             : std::to_string(n) + " Consoles",
                    "", [&st, n] { setPlayers(st, n); }, st.play.tools.players == n));
            m.push_back(separator());
            m.push_back(item(
                "Use the Relay for 2 Consoles", "", true, [&] { setRelay(st, !st.play.tools.relay); },
                st.play.tools.relay));
            break;
        case 4:  // View
            m.push_back(choice("Hand", "Q", [&] { st.tool = 0; }, st.tool == 0));
            m.push_back(choice("Move", "W", [&] { st.tool = 1; }, st.tool == 1));
            m.push_back(choice("Rotate", "E", [&] { st.tool = 2; }, st.tool == 2));
            m.push_back(choice("Scale", "R", [&] { st.tool = 3; }, st.tool == 3));
            m.push_back(choice("Paint", "B", [&] { st.tool = 4; }, st.tool == 4));
            m.push_back(separator());
            m.push_back(choice("PS1 Look", "", [&] { st.viewMode = 0; }, st.viewMode == 0));
            m.push_back(choice("Clean Look", "", [&] { st.viewMode = 1; }, st.viewMode == 1));
            m.push_back(separator());
            m.push_back(item("Snap", "", true, [&] { st.snap = !st.snap; }, st.snap));
            m.push_back(item("Orthographic", "", true, [&] { view.setOrtho(!view.ortho()); }, view.ortho()));
            m.push_back(item("Cull Back Faces", "", true, [&] { st.cullBack = !st.cullBack; }, st.cullBack));
            m.push_back(item("Particles", "", true, [&] { st.particles = !st.particles; }, st.particles));
            m.push_back(item("Wireframe", "", true, [&] { st.wireframe = !st.wireframe; }, st.wireframe));
            {
                // Every Lua file the scene uses, to open in the script editor.
                std::vector<std::string> luas;
                auto addLua = [&](const std::string& p) {
                    if (!p.empty() && std::find(luas.begin(), luas.end(), p) == luas.end()) luas.push_back(p);
                };
                addLua(doc.scene().settings.script);
                for (const splash::FlatObject& fo : splash::flatten(doc.scene())) {
                    if (fo.object->script) addLua(fo.object->script->lua);
                    if (fo.object->trigger) addLua(fo.object->trigger->lua);
                }
                m.push_back(separator());
                m.push_back(heading("Scripts"));
                if (luas.empty()) m.push_back(item("No scripts in this scene", "", false, nullptr));
                for (const std::string& p : luas)
                    m.push_back(item(p, "", true, [&st, &doc, p] { openScript(st, doc, p); }));
                m.push_back(separator());  // an action, not one more script
                m.push_back(item("Set up external editor (VS Code)", "", !doc.projectRoot().empty(),
                                 [&st, &doc] { setUpExternalEditor(st, doc); }));
            }
            m.push_back(separator());
            {
                std::vector<MenuEntry> panels;
                panels.push_back(item(
                    "Project", "", true,
                    [&] {
                        if (projectOut(st))
                            st.raisePanel[size_t(editor::DetachPanel::Project)] = true;
                        else
                            toggleProjectTab(st);
                    },
                    st.assets.open && projectInFront(st)));
                panels.push_back(item(
                    "Console", "", true,
                    [&] {
                        if (consoleInFront(st))
                            setConsoleDocked(st, false);
                        else {
                            if (st.play.tools.consoleWindow.detached)
                                setPanelDetached(st, editor::DetachPanel::Console, false);
                            setConsoleDocked(st, true);
                        }
                    },
                    consoleInFront(st)));
                panels.push_back(item(
                    "Console in Own Window", "", true,
                    [&] { setPanelDetached(st, editor::DetachPanel::Console, !st.play.tools.consoleWindow.detached); },
                    st.play.tools.consoleWindow.detached));
                panels.push_back(item(
                    "Game View in Own Window", "", true,
                    [&] { setPanelDetached(st, editor::DetachPanel::Game, !st.play.tools.gameWindow.detached); },
                    st.play.tools.gameWindow.detached));
                for (const editor::DetachPanel panel :
                     {editor::DetachPanel::View, editor::DetachPanel::Scene, editor::DetachPanel::Inspector,
                      editor::DetachPanel::Project, editor::DetachPanel::Timeline}) {
                    const bool out = st.play.tools.window(panel).detached;
                    panels.push_back(item(
                        std::string(editor::detachPanelTitle(panel)) + " in Own Window", "", true,
                        [&st, panel, out] { setPanelDetached(st, panel, !out); }, out));
                }
                panels.push_back(item(
                    "Game View on Every Tab", "", true,
                    [&] {
                        st.play.tools.gameEveryTab = !st.play.tools.gameEveryTab;
                        if (!st.play.settingsFile.empty()) editor::savePlayTools(st.play.settingsFile, st.play.tools);
                    },
                    st.play.tools.gameEveryTab));
                panels.push_back(item("Strings", "", !doc.projectRoot().empty(), [&] { st.strings.open = true; }));
                panels.push_back(item(
                    "Frame Debugger", "", true,
                    [&] {
                        if (frameInFront(st)) {
                            st.frame.open = false;
                        } else {
                            st.frame.open = true;
                            st.bottomTab = State::BottomTab::Frame;
                        }
                    },
                    frameInFront(st)));
                m.push_back(submenu("Panels", std::move(panels)));
            }
            {
                std::vector<MenuEntry> timeline;
                timeline.push_back(
                    item("Timeline", "", true, [&] { st.timeline.open = !st.timeline.open; }, st.timeline.open));
                const std::vector<editor::SeqRef> seqs = editor::allSequences(doc);
                if (!seqs.empty()) timeline.push_back(separator());
                for (const editor::SeqRef ref : seqs) {
                    const char* kindName = ref.kind == editor::SeqKind::Cutscene ? "Cutscene: " : "Animation: ";
                    timeline.push_back(item(kindName + *editor::seqName(doc, ref), "", true,
                                            [&st, &doc, ref] { st.timeline.show(doc, ref); }));
                }
                m.push_back(submenu("Timeline", std::move(timeline)));
            }
            break;
        case 5:  // Help
            m.push_back(item("Documentation", "", true,
                             [] { SDL_OpenURL("https://github.com/psxsplash/splashedit-ng#readme"); }));
            m.push_back(item("Report a Problem", "", true,
                             [] { SDL_OpenURL("https://github.com/psxsplash/splashedit-ng/issues/new"); }));
            m.push_back(separator());
            m.push_back(item("About SplashEdit", "", true, [&] { st.about.open = true; }));
            m.push_back(item("Third-Party Licences", "", true, [&] { st.about.licencesOpen = true; }));
            break;
    }
    return m;
}

// Size of a menu popup holding `entries`.
void menuSize(const std::vector<MenuEntry>& entries, float* outW, float* outH) {
    Fonts& f = fonts();
    const float pad = space::xs, rowH = size::field + 4, sepH = 9, headH = 24;
    float w = 220, h = pad * 2;
    for (const MenuEntry& e : entries) {
        if (e.kind == MenuEntry::Separator)
            h += sepH;
        else if (e.kind == MenuEntry::Heading)
            h += headH;
        else {
            h += rowH;
            const char* right = e.kind == MenuEntry::Submenu ? icon::chevronRight : e.shortcut.c_str();
            w = std::max(w, 36 + (e.icon ? 22 : 0) + measure(f.regular, type::body, e.label.c_str()).x + space::xl +
                                measure(e.kind == MenuEntry::Submenu ? f.medium : f.regular, type::label, right).x +
                                space::md);
        }
    }
    *outW = w;
    *outH = h;
}

// Draws `entries` in the popup that is open (sized by menuSize, `h` at most
// that) and returns the action of the item clicked this frame, if any. With a
// `menu` name each item in view is named "<menu>/<label>" for scripted clicks
// (menu.build/Room Debug Overlay), a submenu's "<menu>/<submenu>/<label>".
// Entries taller than `h` scroll, with the wheel and a thumb (#378); a
// submenu opens beside its row while that is hovered or clicked.
std::function<void()> menuRows(const std::vector<MenuEntry>& entries, float w, float h, const std::string& menu) {
    Fonts& f = fonts();
    const float pad = space::xs, rowH = size::field + 4, sepH = 9, headH = 24;
    float fullW, full;  // the width is the caller's `w`
    menuSize(entries, &fullW, &full);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImRect box(ImGui::GetWindowPos(), ImGui::GetWindowPos() + ImVec2(w, h));
    if (!menu.empty()) nameRect(menu + "#popup", box);
    dl->AddRectFilled(box.Min + ImVec2(0, 2), box.Max + ImVec2(0, 6), rgb(0x000000, 80), radius::card);
    dl->AddRectFilled(box.Min, box.Max, color::raised, radius::card);
    dl->AddRect(box.Min, box.Max, color::borderStrong, radius::card);
    // The rows scroll inside the padding (menuScroll).
    const ImRect track(box.Min + ImVec2(0, pad), box.Max - ImVec2(0, pad));
    const float content = full - pad * 2;
    const MenuScroll ms = menuScroll(track, content, menu.empty() ? std::string() : menu + "/thumb");
    const float scroll = ms.scroll;
    ImGuiStorage* store = ImGui::GetStateStorage();
    const bool appearing = ImGui::IsWindowAppearing();
    // Which submenu is open, kept with the popup; none when it opens.
    const ImGuiID subKey = ImGui::GetID("##subopen");
    int openSub = appearing ? -1 : store->GetInt(subKey, -1);
    const int wasOpen = openSub;
    // An open submenu has the focus, and ImGui keeps a popup's rows from
    // hovering while another popup has it, so this menu's rows skip that
    // check: another row still takes over from the submenu (#464). A move
    // towards the submenu (inside the triangle from last frame's mouse to its
    // near edge) keeps it open across the rows on the way.
    const ImGuiID subRectKey[4] = {ImGui::GetID("##subx0"), ImGui::GetID("##suby0"), ImGui::GetID("##subx1"),
                                   ImGui::GetID("##suby1")};
    const int rowFlags = openSub >= 0 ? ImGuiItemFlags_NoWindowHoverableCheck : 0;
    bool towardSub = false;
    if (openSub >= 0) {
        const ImGuiIO& io = ImGui::GetIO();
        const ImRect sr(store->GetFloat(subRectKey[0]), store->GetFloat(subRectKey[1]), store->GetFloat(subRectKey[2]),
                        store->GetFloat(subRectKey[3]));
        const ImVec2 from = io.MousePos - io.MouseDelta;
        const float edge = sr.GetCenter().x >= from.x ? sr.Min.x : sr.Max.x;
        towardSub = (io.MouseDelta.x != 0 || io.MouseDelta.y != 0) &&
                    ImTriangleContainsPoint(from, ImVec2(edge, sr.Min.y), ImVec2(edge, sr.Max.y), io.MousePos);
    }
    ImRect subRow;
    float y = box.Min.y + pad - scroll;
    std::function<void()> run;
    int i = 0;
    for (const MenuEntry& e : entries) {
        const int index = i;
        ImGui::PushID(i++);
        if (e.kind == MenuEntry::Separator) {
            dl->AddLine(ImVec2(box.Min.x + space::sm, y + sepH * 0.5f), ImVec2(box.Max.x - space::sm, y + sepH * 0.5f),
                        color::border);
            y += sepH;
        } else if (e.kind == MenuEntry::Heading) {
            text(dl, ImVec2(box.Min.x + space::md, centerY(f.medium, type::label, y, y + headH)), f.medium, type::label,
                 color::textFaint, e.label.c_str());
            y += headH;
        } else {
            ImRect ir(ImVec2(box.Min.x + pad, y), ImVec2(box.Max.x - pad, y + rowH));
            Hit hit = interact("item", ir, rowFlags);
            const bool named = !menu.empty() && box.Contains(ir.GetCenter());  // scrolled out of view: not clickable
            if (named) nameRect(menu + "/" + e.label, ir);
            const bool isSub = e.kind == MenuEntry::Submenu;
            const bool takes = hit.hovered && !(towardSub && openSub != index);
            if (isSub && e.enabled && (takes || hit.clicked))
                openSub = index;
            else if (!isSub && takes)
                openSub = -1;  // another row takes over from an open submenu
            if (isSub && openSub == index) subRow = ir;
            const float hover = isSub && openSub == index ? 1.0f : hit.hover;
            const bool on = e.enabled && hover > 0;
            if (on) dl->AddRectFilled(ir.Min, ir.Max, lerpColor(rgb(0x2a2f39, 0), color::hover, hover), radius::field);
            if (e.checked) {
                // Scripted checks find the mark as <menu>/<label>/dot or /check.
                const ImVec2 c(ir.Min.x + space::md, ir.GetCenter().y);
                if (e.choice) {
                    dl->AddCircleFilled(c, 3.5f, color::accent, 12);
                    if (named) nameRect(menu + "/" + e.label + "/dot", ImRect(c - ImVec2(4, 4), c + ImVec2(4, 4)));
                } else {
                    const ImVec2 cs = measure(f.medium, type::label, icon::check);
                    const ImVec2 at(c.x - cs.x * 0.5f, centerY(f.medium, type::label, ir.Min.y, ir.Max.y));
                    text(dl, at, f.medium, type::label, color::accent, icon::check);
                    if (named) nameRect(menu + "/" + e.label + "/check", ImRect(at, at + cs));
                }
            }
            const ImU32 tc = !e.enabled ? color::textFaint : on && hover > 0.5f ? color::text : color::textDim;
            float lx = ir.Min.x + 28;
            if (e.icon) {
                text(dl, ImVec2(lx, centerY(f.medium, type::icon, ir.Min.y, ir.Max.y)), f.medium, type::icon - 1,
                     e.iconColor, e.icon);
                lx += 22;
            }
            text(dl, ImVec2(lx, centerY(f.regular, type::body, ir.Min.y, ir.Max.y)), f.regular, type::body, tc,
                 e.label.c_str());
            if (isSub) {
                const ImVec2 cs = measure(f.medium, type::label, icon::chevronRight);
                text(dl, ImVec2(ir.Max.x - space::sm - cs.x, centerY(f.medium, type::label, ir.Min.y, ir.Max.y)),
                     f.medium, type::label, e.enabled ? color::textDim : color::textFaint, icon::chevronRight);
            } else if (!e.shortcut.empty()) {
                ImVec2 ss = measure(f.regular, type::label, e.shortcut.c_str());
                text(dl, ImVec2(ir.Max.x - space::sm - ss.x, centerY(f.regular, type::label, ir.Min.y, ir.Max.y)),
                     f.regular, type::label, color::textFaint, e.shortcut.c_str());
            }
            if (!e.tip.empty() && hit.hover > 0.5f) tooltip(e.tip.c_str());
            if (hit.clicked && e.enabled && e.run) run = e.run;
            y += rowH;
        }
        ImGui::PopID();
    }
    drawScrollThumb(dl, track, scroll, content, ms.hot);
    if (openSub >= 0 && !box.Contains(subRow.GetCenter())) openSub = -1;  // its row scrolled out of view, or gone
    store->SetInt(subKey, openSub);
    if (wasOpen >= 0 && openSub < 0) {
        // Close the submenu's popup too, so the focus comes back to this one.
        ImGuiContext& g = *ImGui::GetCurrentContext();
        if (g.OpenPopupStack.Size > g.BeginPopupStack.Size) ImGui::ClosePopupToLevel(g.BeginPopupStack.Size, true);
    }
    if (openSub >= 0) {
        // Beside the menu, its first row level with the submenu's row, and
        // no taller than the window (it scrolls as this one does).
        const MenuEntry& se = entries[size_t(openSub)];
        float sw, sh;
        menuSize(se.sub, &sw, &sh);
        const ImVec2 d = ImGui::GetIO().DisplaySize;
        sh = std::min(sh, std::max(rowH, d.y - space::xs * 2));
        const ui::PopupPos at = ui::popupBeside({box.Min.x, subRow.Min.y - pad, box.Max.x, subRow.Max.y}, sw, sh,
                                                {0, 0, d.x, d.y}, 2, space::xs);
        store->SetFloat(subRectKey[0], at.x);
        store->SetFloat(subRectKey[1], at.y);
        store->SetFloat(subRectKey[2], at.x + sw);
        store->SetFloat(subRectKey[3], at.y + sh);
        // One popup id per submenu: another one opening replaces it, from its top.
        ImGui::PushID(openSub);
        const char* subId = "##sub";
        if (!ImGui::IsPopupOpen(subId)) ImGui::OpenPopup(subId);
        ImGui::SetNextWindowPos(ImVec2(at.x, at.y));
        ImGui::SetNextWindowSize(ImVec2(sw, sh));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
        const bool open = ImGui::BeginPopup(subId, kMenuPopupFlags);
        ImGui::PopStyleVar(2);
        if (open) {
            if (std::function<void()> r =
                    menuRows(se.sub, sw, sh, menu.empty() ? std::string() : menu + "/" + se.label))
                run = r;
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    return run;
}

void menus(State& st, editor::Document& doc, viewport::Ps1View& view) {
    static const char* ids[7] = {"##m_file", "##m_edit", "##m_object", "##m_build",
                                 "##m_view", "##m_help", "##m_players"};
    static int shown = -1;  // the menu whose popup was open last frame
    if (shown >= 0 && !ImGui::IsPopupOpen(ids[shown])) {
        // Closed by a press elsewhere: that press must not reopen it from its own label.
        if (st.menuOpen == shown && ImGui::IsMouseDown(ImGuiMouseButton_Left)) g_menuIgnoreClick = shown;
        if (st.menuOpen == shown) st.menuOpen = -1;
        shown = -1;
    }
    // The open popup takes the hover from the title bar, so moving to another
    // label is checked against the label rects directly.
    if (shown >= 0 && st.menuOpen == shown)
        for (int j = 0; j < 6; ++j)
            if (j != shown && g_menuRects[j].Contains(ImGui::GetIO().MousePos)) st.menuOpen = j;
    if (st.menuOpen != shown) {
        // Opening a popup at the same level replaces the one that was open.
        if (st.menuOpen >= 0) ImGui::OpenPopup(ids[st.menuOpen]);
        shown = st.menuOpen;
    }
    if (shown < 0) return;

    std::vector<MenuEntry> entries = menuEntries(shown, st, doc, view);
    float w, h;
    menuSize(entries, &w, &h);
    const ImRect anchor = g_menuRects[shown];
    // No further down than the window's bottom; what does not fit scrolls (#378).
    h = ui::popupHeight(h, anchor.Max.y + space::xs, ImGui::GetIO().DisplaySize.y, space::xs);
    ImGui::SetNextWindowPos(ImVec2(anchor.Min.x, anchor.Max.y + space::xs));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
    const bool open = ImGui::BeginPopup(ids[shown], kMenuPopupFlags);
    ImGui::PopStyleVar(2);
    if (!open) return;
    static const char* names[7] = {"menu.file", "menu.edit", "menu.object", "menu.build",
                                   "menu.view", "menu.help", "menu.players"};
    std::function<void()> run = menuRows(entries, w, h, names[shown]);
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) st.menuOpen = -1;
    if (run) st.menuOpen = -1;
    if (st.menuOpen < 0) {
        ImGui::CloseCurrentPopup();
        shown = -1;
    }
    ImGui::EndPopup();
    if (run) run();
}

}  // namespace mainscreen
