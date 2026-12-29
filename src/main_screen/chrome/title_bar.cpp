#include "main_screen/main_screen_internal.h"

namespace mainscreen {

void panel(ImDrawList* dl, ImRect r) {
    dl->AddRectFilled(r.Min, r.Max, color::panel, radius::window);
    dl->AddRect(r.Min, r.Max, rgb(0xffffff, 8), radius::window);
}

float panelHeader(ImDrawList* dl, ImRect r, const char* title, const char* count) {
    Fonts& f = fonts();
    ImRect h(r.Min, ImVec2(r.Max.x, r.Min.y + size::panelHeader));
    float y = h.Min.y + (h.GetHeight() - measure(f.semibold, type::body, "Ag").y) * 0.5f;
    text(dl, ImVec2(h.Min.x + space::md, y), f.semibold, type::body, color::text, title);
    if (count) {
        float x = h.Min.x + space::md + measure(f.semibold, type::body, title).x + space::sm;
        text(dl, ImVec2(x, y + 1), f.regular, type::label, color::textFaint, count);
    }
    return h.Max.y;
}

static void windowControls(State& st, ImDrawList* dl, ImRect bar) {
    float w = 46;
    const char* ids[3] = {"##min", "##max", "##close"};
    for (int i = 0; i < 3; ++i) {
        ImRect r(ImVec2(bar.Max.x - w * (3 - i), bar.Min.y), ImVec2(bar.Max.x - w * (2 - i), bar.Max.y));
        Hit h = interact(ids[i], r);
        const bool maximized = st.maximized;
        nameRect(i == 0   ? "chrome.minimize"
                 : i == 1 ? (maximized ? "chrome.restore" : "chrome.maximize")
                          : "chrome.close",
                 r);
        if (h.hover > 0.5f) tooltip(i == 0 ? "Minimize" : i == 1 ? (maximized ? "Restore Down" : "Maximize") : "Close");
        if (h.clicked) {
            SDL_Window* win = SDL_GL_GetCurrentWindow();
            if (i == 0) SDL_MinimizeWindow(win);
            if (i == 1) {
                if (maximized)
                    SDL_RestoreWindow(win);
                else
                    SDL_MaximizeWindow(win);
            }
            if (i == 2) st.quitRequested = true;
        }
        if (h.hover > 0)
            dl->AddRectFilled(r.Min, r.Max,
                              i == 2 ? rgb(0xe0475a, (int)(255 * h.hover)) : rgb(0x2a2f39, (int)(255 * h.hover)));
        ImVec2 c = r.GetCenter();
        ImU32 col = i == 2 && h.hover > 0.5f ? rgb(0xffffff) : color::textDim;
        if (i == 0) dl->AddLine(ImVec2(c.x - 5, c.y), ImVec2(c.x + 5, c.y), col, 1.2f);
        if (i == 1 && !maximized) dl->AddRect(ImVec2(c.x - 5, c.y - 5), ImVec2(c.x + 5, c.y + 5), col, 1.5f, 0, 1.2f);
        if (i == 1 && maximized) {
            // Restore: a square in front, the corner of a second one behind it.
            dl->AddRect(ImVec2(c.x - 6, c.y - 3), ImVec2(c.x + 3, c.y + 6), col, 1.5f, 0, 1.2f);
            dl->AddLine(ImVec2(c.x - 3, c.y - 6), ImVec2(c.x + 6, c.y - 6), col, 1.2f);
            dl->AddLine(ImVec2(c.x + 6, c.y - 6), ImVec2(c.x + 6, c.y + 3), col, 1.2f);
        }
        if (i == 2) {
            dl->AddLine(ImVec2(c.x - 5, c.y - 5), ImVec2(c.x + 5, c.y + 5), col, 1.2f);
            dl->AddLine(ImVec2(c.x - 5, c.y + 5), ImVec2(c.x + 5, c.y - 5), col, 1.2f);
        }
    }
}

bool projectInFront(const State& st) {
    return !projectOut(st) && !timelineInFront(st) && !frameInFront(st) && !consoleInFront(st) && !debuggerInFront(st);
}

// Docks Play's output as the Console tab (in front) or puts it back in the
// status bar's popup, and saves the choice with Play's tools.
void setConsoleDocked(State& st, bool on) {
    State::Play& p = st.play;
    p.tools.consoleDocked = on;
    if (on)
        st.bottomTab = State::BottomTab::Console;
    else if (st.bottomTab == State::BottomTab::Console)
        st.bottomTab = State::BottomTab::Project;
    if (!p.settingsFile.empty()) editor::savePlayTools(p.settingsFile, p.tools);
}

// Shows the Project tab in front, or folds it to its header when it already is and shows.
void toggleProjectTab(State& st) {
    if (st.bottomTab == State::BottomTab::Project) {
        st.assets.open = !st.assets.open;
    } else {
        st.bottomTab = State::BottomTab::Project;
        st.assets.open = true;
    }
}

// The bottom dock's tabs: Project, then Timeline while it is open. Each tab
// is its label and icon with padding; `r` is the strip at the left of the
// panel in front's header.
static float dockTabWidth(const char* label) {
    return measure(fonts().semibold, type::body, label).x + 30 + space::md * 2;
}

float dockTabsWidth(const State& st) {
    return (projectOut(st) ? 0 : dockTabWidth("Project")) + (timelineDocked(st) ? dockTabWidth("Timeline") : 0) +
           (st.frame.open ? dockTabWidth("Frame") : 0) + (consoleTabShown(st) ? dockTabWidth("Console") : 0) +
           (st.debugger.open ? dockTabWidth("Debugger") : 0);
}

void dockTabs(State& st, ImDrawList* dl, ImRect r) {
    Fonts& f = fonts();
    float x = r.Min.x;
    auto tab = [&](const char* id, const char* label, const char* ic, ImU32 iconColor, bool front, bool lit) {
        const ImRect tr(ImVec2(x, r.Min.y), ImVec2(x + dockTabWidth(label), r.Max.y));
        x = tr.Max.x;
        Hit h = interact(id, tr);
        nameRect(id, tr);  // --click @tab_frame
        if (h.hover > 0 && !front)
            dl->AddRectFilled(ImVec2(tr.Min.x + 2, tr.Min.y + 4), ImVec2(tr.Max.x - 2, tr.Max.y - 4), color::hover,
                              radius::field);
        const float ih = measure(f.medium, type::icon, "Ag").y, lh = measure(f.semibold, type::body, "Ag").y;
        text(dl, ImVec2(tr.Min.x + space::md, tr.Min.y + (tr.GetHeight() - ih) * 0.5f), f.medium, type::icon - 1,
             iconColor, ic);
        text(dl, ImVec2(tr.Min.x + space::md + 22, tr.Min.y + (tr.GetHeight() - lh) * 0.5f), f.semibold, type::body,
             front ? color::text : color::textDim, label);
        if (front && lit)
            dl->AddRectFilled(ImVec2(tr.Min.x + space::sm, tr.Max.y - 2), ImVec2(tr.Max.x - space::sm, tr.Max.y),
                              color::accent, 1);
        return h.clicked;
    };
    const bool projectFront = projectInFront(st);
    if (!projectOut(st) &&
        tab("tab_project", "Project", st.assets.open && projectFront ? icon::folderOpen : icon::folder, rgb(0xd8b46a),
            projectFront, st.assets.open))
        toggleProjectTab(st);
    if (timelineDocked(st) &&
        tab("tab_timeline", "Timeline", icon::layers, color::accentHover, timelineInFront(st), true))
        st.bottomTab = State::BottomTab::Timeline;
    if (st.frame.open && tab("tab_frame", "Frame", icon::image, rgb(0x5ccfe0), frameInFront(st), true))
        st.bottomTab = State::BottomTab::Frame;
    if (consoleTabShown(st) && tab("tab_console", "Console", icon::monitor, color::good, consoleInFront(st), true))
        st.bottomTab = State::BottomTab::Console;
    if (st.debugger.open && tab("tab_debugger", "Debugger", icon::script,
                                st.play.debug.stopped() ? color::warn : rgb(0xe5484d), debuggerInFront(st), true))
        st.bottomTab = State::BottomTab::Debugger;
}

// The Players button's words for `t`: "1 player", "2 linked", "2 via relay", "4 players".
std::string playersLabel(const editor::PlayTools& t) {
    if (t.players <= 1) return "1 player";
    if (t.players == 2) return t.relay ? "2 via relay" : "2 linked";
    return std::to_string(std::min(t.players, editor::kMaxPlayers)) + " players";
}

ImRect titleBar(State& st, ImDrawList* dl, ImVec2 size, editor::Document& doc) {
    Fonts& f = fonts();
    ImRect bar(ImVec2(0, 0), ImVec2(size.x, size::titleBar));
    dl->AddRectFilled(bar.Min, bar.Max, color::chrome);

    // App mark: the psxsplash wordmark.
    const float logoH = bar.GetHeight() - 12;
    float x = space::sm + brand::drawLogo(dl, ImVec2(space::sm, bar.Min.y + 6), logoH) + space::xs;
    const char* menus[] = {"File", "Edit", "Object", "Build", "View", "Help"};
    for (int i = 0; i < 6; ++i) {
        const char* m = menus[i];
        ImVec2 s = measure(f.medium, type::body, m);
        ImRect r(ImVec2(x, bar.Min.y + 7), ImVec2(x + s.x + space::md * 2 - 4, bar.Max.y - 7));
        g_menuRects[i] = r;
        Hit h = interact(m, r);
        nameRect(std::string("menu.") + (i == 0   ? "file"
                                         : i == 1 ? "edit"
                                         : i == 2 ? "object"
                                         : i == 3 ? "build"
                                         : i == 4 ? "view"
                                                  : "help"),
                 r);
        const bool open = st.menuOpen == i;
        if (h.clicked)
            st.menuOpen = open || g_menuIgnoreClick == i ? -1 : i;
        else if (st.menuOpen >= 0 && h.hovered)
            st.menuOpen = i;
        if (open)
            dl->AddRectFilled(r.Min, r.Max, color::hover, radius::button);
        else if (h.hover > 0)
            dl->AddRectFilled(r.Min, r.Max, rgb(0x2a2f39, (int)(255 * h.hover)), radius::button);
        textCentered(dl, r, f.medium, type::body, open || h.hover > 0.5f ? color::text : color::textDim, m);
        x = r.Max.x;
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseReleased(ImGuiMouseButton_Left))
        g_menuIgnoreClick = -1;

    // Project / scene breadcrumb.
    x += space::lg;
    dl->AddLine(ImVec2(x, bar.Min.y + 12), ImVec2(x, bar.Max.y - 12), color::borderStrong);
    x += space::lg;
    float ty = bar.Min.y + (bar.GetHeight() - measure(f.regular, type::body, "Ag").y) * 0.5f;
    const std::string project =
        doc.projectRoot().empty() ? std::string("No project") : utf8(doc.projectRoot().filename());
    text(dl, ImVec2(x, ty), f.regular, type::body, color::textDim, project.c_str());
    x += measure(f.regular, type::body, project.c_str()).x + space::sm;
    text(dl, ImVec2(x, ty), f.regular, type::body, color::textFaint, "/");
    x += 12;
    const char* stem = doc.sceneStem().c_str();
    text(dl, ImVec2(x, ty), f.medium, type::body, color::text, stem);
    x += measure(f.medium, type::body, stem).x + space::sm;
    if (doc.dirty()) dl->AddCircleFilled(ImVec2(x + 3, bar.GetCenter().y + 1), 3, color::textFaint, 12);

    // The three actions a user takes every minute, centred.
    float wPlay = 0, wRun = 0, wExport = 0;
    // Measure pass: draw off-screen is not possible, so compute widths from text.
    auto width = [&](const char* ic, const char* l) {
        return space::md * 2 + measure(f.medium, type::icon, ic).x + space::sm - 2 + measure(f.medium, type::body, l).x;
    };
    const bool playing = st.play.cons[0].emu.running(), building = st.play.build.valid();
    const char* playIcon = playing ? icon::square : icon::play;
    const char* playLabel = playing ? "Stop" : building ? "Building" : "Play";
    wPlay = width(playIcon, playLabel);
    // While the game runs, Restart sits right of Stop as a square icon button.
    const float sq = size::field + 6;
    const float wRestart = playing ? sq + space::sm : 0;
    const bool onHw = st.play.hw.active(), hwBuilding = st.play.hwBuild.valid();
    const char* runIcon = onHw ? icon::square : icon::cpu;
    const char* runLabel = onHw ? "Stop hardware" : hwBuilding ? "Building" : "Run on hardware";
    wRun = width(runIcon, runLabel);
    const bool exporting = st.play.disc.valid();
    const char* exportLabel = exporting ? "Exporting" : "Export";
    wExport = width(icon::package, exportLabel);
    // Players, right of Play: how many consoles the next Play boots; a click
    // opens the list (menu 6).
    const int players = st.play.tools.players;
    const char* playersIcon = players >= 2 ? icon::users : icon::user;
    const std::string playersText = playersLabel(st.play.tools);
    const char* playersLabelText = playersText.c_str();
    const float wPlayers = width(playersIcon, playersLabelText) + space::sm;
    float total = wPlay + wRestart + wPlayers + wRun + wExport + space::sm * 2;
    float ax = std::floor(size.x * 0.5f + 90 - total * 0.5f);
    float ay = bar.Min.y + (bar.GetHeight() - (size::field + 6)) * 0.5f;
    const editor::PlayTools& tools = st.play.tools;
    const std::string playTip =
        st.play.cons[0].emu.running() ? std::string("Stop pcsx-redux (F5)")
        : tools.overlayPerf && tools.overlayRooms
            ? std::string("Build and run in pcsx-redux with the performance and room debug overlays (F5)")
        : tools.overlayPerf  ? std::string("Build and run in pcsx-redux with the performance overlay (F5)")
        : tools.overlayRooms ? std::string("Build and run in pcsx-redux with the room debug overlay (F5)")
                             : std::string("Build and run in pcsx-redux (F5)");
    if (button("play", ImVec2(ax, ay), playIcon, playLabel, ButtonKind::Primary, nullptr, playTip.c_str()))
        togglePlay(st, doc);
    if (playing) {
        const ImRect rr(ImVec2(ax + wPlay + space::sm, ay), ImVec2(ax + wPlay + space::sm + sq, ay + sq));
        nameRect("restart", rr);
        if (iconButton("restart", rr, icon::restart, false, "Restart: stop, rebuild and run again (Ctrl+Shift+F5)",
                       color::text))
            restartPlay(st, doc);
    }
    if (namedRectsOn()) {
        // Scripted tests: the overlays and the build they boot, at the start and after every change.
        static std::string reported;
        const std::string ov = tools.overlayPerf && tools.overlayRooms ? "perf,rooms"
                               : tools.overlayPerf                     ? "perf"
                               : tools.overlayRooms                    ? "rooms"
                                                                       : "none";
        const std::string now = "play: overlays " + ov + " engine " +
                                utf8(editor::engineFor(editor::withDefaults(tools, st.play.bundleDir)).filename());
        if (now != reported) {
            reported = now;
            std::printf("%s\n", now.c_str());
            std::fflush(stdout);
        }
    }
    {
        const std::string tip =
            (players == 1 ? std::string("Play runs 1 console")
             : !editor::usesRelay(st.play.tools)
                 ? std::string("Play runs 2 consoles linked by cable (SIO1), side by side, for a two-player scene")
                 : "Play runs " + std::to_string(players) +
                       " consoles, each linked to the editor's relay, for a multiplayer scene; the Network view shows "
                       "what they send") +
            ". Click to choose" + (st.play.cons[0].emu.running() ? "; applies from the next Play" : "");
        const ImVec2 at(ax + wPlay + wRestart + space::sm, ay);
        float bw = 0;
        if (button("players", at, playersIcon, playersLabelText, ButtonKind::Ghost, &bw, tip.c_str()))
            st.menuOpen = st.menuOpen == 6 || g_menuIgnoreClick == 6 ? -1 : 6;
        g_menuRects[6] = ImRect(at, at + ImVec2(bw, size::field + 6));
    }
    if (button("run", ImVec2(ax + wPlay + wRestart + wPlayers + space::sm, ay), runIcon, runLabel,
               ButtonKind::Secondary, nullptr,
               onHw ? "Stop serving the console (Ctrl+F5)" : "Upload to a console over serial (Ctrl+F5)"))
        toggleRun(st, doc);
    if (button("export", ImVec2(ax + wPlay + wRestart + wPlayers + wRun + space::sm * 2, ay), icon::package,
               exportLabel, ButtonKind::Ghost, nullptr, "Build a disc image (Ctrl+B)"))
        startExport(st, doc);

    // Undo / redo just left of the window controls.
    float rx = size.x - 46 * 3 - space::sm;
    if (iconButton("redo", ImRect(ImVec2(rx - 30, bar.Min.y + 6), ImVec2(rx, bar.Max.y - 6)), icon::redo, false,
                   "Redo (Ctrl+Y)", color::textDim, doc.canRedo()))
        doc.redo();
    if (iconButton("undo", ImRect(ImVec2(rx - 62, bar.Min.y + 6), ImVec2(rx - 32, bar.Max.y - 6)), icon::undo, false,
                   "Undo (Ctrl+Z)", color::textDim, doc.canUndo()))
        doc.undo();
    windowControls(st, dl, bar);
    (void)st;
    return bar;
}

}  // namespace mainscreen
