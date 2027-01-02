#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

// The implementation comes from splashcore (core/stb_impl.cpp).
#include <stb_image_write.h>

#include "app/internal.hh"
#include "editor/document.hh"
#include "editor/jumplist.hh"
#include "editor/panel_window.hh"
#include "editor/texture_preview.hh"
#include "emulator.h"
#include "gl.h"
#include "main_screen/main_screen.h"
#include "ui/brand.h"
#include "ui/file_dialog.h"
#include "ui/sound_preview.hh"
#include "ui/splash.h"
#include "ui/theme.h"
#include "ui/ui_scale.hh"
#include "ui/widgets.h"
#include "ui/window_chrome.hh"
#include "viewport/ps1view.h"

using namespace app::detail;

int main(int argc, char** argv) {
    // Play's player, on its way to pcsx-redux (Emulator::start): nothing else first.
    if (int code = 0; Emulator::childTrampoline(argc, argv, &code)) return code;
#ifdef _WIN32
    attachParentConsole();
#endif
    if (argc >= 2 && !std::strcmp(argv[1], "--version")) {
        std::printf("SplashEdit %s\nassets %s\n", SPLASHEDIT_VERSION,
                    resourceDir("assets", SPLASHEDIT_ASSET_DIR).c_str());
        return 0;
    }
    if (argc >= 2 && !std::strcmp(argv[1], "--dump-texture-preview")) return dumpTexturePreview(argc, argv);
    Args args = parse(argc, argv);
    applyOpen(args);
    // SPLASHEDIT_UI_SCALE when --ui-scale is not given.
    if (args.uiScale <= 0) {
        const char* env = std::getenv("SPLASHEDIT_UI_SCALE");
        if (env && *env && !ui::parseUiScale(env, args.uiScale))
            std::fprintf(stderr, "SPLASHEDIT_UI_SCALE=%s: want a number from 0.5 to 4; using the display's scale\n",
                         env);
    }
    // Before any window, so the taskbar button and its Jump List match.
    if (!args.screenshot) editor::setTaskbarAppId();
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    // A controller drives port 1 in the Game view; the editor works without one.
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) std::fprintf(stderr, "SDL gamepad: %s\n", SDL_GetError());
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

    SDL_WindowFlags flags =
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_BORDERLESS | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    SDL_Window* window = SDL_CreateWindow("SplashEdit", args.width, args.height, flags);
    if (!window) {
        std::fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        return 1;
    }
    // Without --size the window grows with the UI scale of the display it
    // opened on (asked of the window: only it knows its pixel density).
    const auto uiScaleOf = [&](SDL_Window* w) {
        return ui::contentScale(SDL_GetWindowDisplayScale(w), SDL_GetWindowPixelDensity(w), args.uiScale);
    };
    if (!args.sized) {
        const float c = uiScaleOf(window);
        if (c != 1) {
            const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
            SDL_Rect usable{};
            if (!display || !SDL_GetDisplayUsableBounds(display, &usable)) usable = SDL_Rect{};
            const ui::WindowSize size = ui::initialWindowSize(args.width, args.height, c, usable.w, usable.h);
            SDL_SetWindowSize(window, size.w, size.h);
            if (display)
                SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED_DISPLAY(display),
                                      SDL_WINDOWPOS_CENTERED_DISPLAY(display));
        }
    }
    SDL_SetWindowHitTest(window, hitTest, nullptr);
    ui::setFileDialogWindow(window);  // file dialogs are modal to it
    const std::string assetDir = resourceDir("assets", SPLASHEDIT_ASSET_DIR);
    brand::setWindowIcon(window, assetDir.c_str());
    SDL_GLContext ctx = SDL_GL_CreateContext(window);
    SDL_GL_MakeCurrent(window, ctx);
    SDL_GL_SetSwapInterval(1);
    if (!gl::load()) return 1;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    theme::load(assetDir.c_str());
    brand::load(assetDir.c_str());
    if (!args.screenshot || args.splash) splash::load(assetDir.c_str(), !args.screenshot);
    ImGui_ImplSDL3_InitForOpenGL(window, ctx);
    // The SDL3 backend turns SDL_BORDERLESS_WINDOWED_STYLE off for its own
    // viewport windows. SDL reads that hint whenever it rebuilds this window's
    // style (restore does). On Windows a maximized window without WS_CAPTION
    // covers the taskbar. The editor opens no viewport windows.
    SDL_SetHint("SDL_BORDERLESS_WINDOWED_STYLE", "1");
    {
        // The backend places the IME box in window coordinates.
        ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
        g_backendSetImeData = pio.Platform_SetImeDataFn;
        pio.Platform_SetImeDataFn = setImeDataScaled;
    }
    if (args.padButton >= 0) {
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.name = "splashedit virtual pad";
        SDL_Joystick* j = SDL_OpenJoystick(SDL_AttachVirtualJoystick(&desc));
        if (!j || !SDL_SetJoystickVirtualButton(j, args.padButton, true))
            std::fprintf(stderr, "virtual gamepad: %s\n", SDL_GetError());
    }
    ImGui_ImplOpenGL3_Init("#version 330 core");

    viewport::Ps1View view;
    if (!view.init()) {
        std::fprintf(stderr, "viewport init failed\n");
        return 1;
    }
    mainscreen::State state;
    state.viewMode = args.viewMode;
    state.gizmos = args.overlays;
    state.cullBack = args.cullBack;
    state.wireframe = args.wireframe;
    state.play.bundleDir = baseDir();
    state.play.scripted = args.screenshot != nullptr;
    {
        // Capture frame: redux runs this beside the game (editor::reduxCommand).
        std::error_code ec;
        const std::filesystem::path script =
            std::filesystem::path(std::u8string(assetDir.begin(), assetDir.end())) / "framecapture.lua";
        if (std::filesystem::is_regular_file(script, ec)) state.play.captureScript = script;
        // Preview boot screen: the screenshot redux takes of the BIOS (editor::licencePreviewCommand).
        const std::filesystem::path preview = script.parent_path() / "licencepreview.lua";
        if (std::filesystem::is_regular_file(preview, ec)) state.play.licencePreview.script = preview;
        state.play.licencePreview.fontDir = script.parent_path() / "fonts";  // the simulated preview's text
    }
    {
        const std::string templates = resourceDir("templates", SPLASHEDIT_TEMPLATE_DIR);
        state.newProject.templatesDir = std::filesystem::path(std::u8string(templates.begin(), templates.end()));
    }
    state.play.exportTo = std::filesystem::path(std::u8string(args.exportTo.begin(), args.exportTo.end()));
    state.play.playerTo = std::filesystem::path(std::u8string(args.playerTo.begin(), args.playerTo.end()));
    state.play.webTo = std::filesystem::path(std::u8string(args.webTo.begin(), args.webTo.end()));
    state.play.webLinkTo = std::filesystem::path(std::u8string(args.webLinkTo.begin(), args.webLinkTo.end()));
    // Play's tool paths persist per user; screenshot runs read only the environment.
    if (!args.screenshot) {
        if (char* pref = SDL_GetPrefPath("psxsplash", "splashedit")) {
            const std::filesystem::path prefDir(reinterpret_cast<const char8_t*>(pref));
            SDL_free(pref);
            state.play.prefDir = prefDir;
            state.play.settingsFile = prefDir / "play.cfg";
            state.play.tools = editor::loadPlayTools(state.play.settingsFile);
            state.recent = editor::RecentScenes(prefDir / "recent.cfg");
            state.recent.load();
            state.recentProjects = editor::RecentScenes(prefDir / "recent-projects.cfg");
            state.recentProjects.load();
            // The taskbar's Jump List (Windows) follows File > Recent projects.
            state.recentProjects.onChange(editor::updateJumpList);
            editor::updateJumpList(state.recentProjects.items());
        }
    } else if (!args.recentProjects.empty()) {
        // Screenshot runs keep recents in memory, unless a file is named for them.
        state.recentProjects = editor::RecentScenes(
            std::filesystem::path(std::u8string(args.recentProjects.begin(), args.recentProjects.end())));
        state.recentProjects.load();
    }
    if (args.screenshot && !args.prefsDir.empty())
        state.play.prefDir = std::filesystem::path(std::u8string(args.prefsDir.begin(), args.prefsDir.end()));
    if (args.screenshot && !args.playSettings.empty()) {
        state.play.settingsFile =
            std::filesystem::path(std::u8string(args.playSettings.begin(), args.playSettings.end()));
        state.play.tools = editor::loadPlayTools(state.play.settingsFile);
    }
    editor::Document doc;
    openDocument(doc, args);
    if (args.timeline) {
        for (const editor::SeqRef ref : editor::allSequences(doc))
            if (!state.timeline.open && *editor::seqName(doc, ref) == args.timeline) state.timeline.show(doc, ref);
        if (!state.timeline.open)
            std::fprintf(stderr, "no cutscene or animation named '%s' in the scene\n", args.timeline);
    }
    if (args.frame) {
        ui::namedRectsOn() = args.screenshot != nullptr;  // its scripted lines print from the load
        std::string err;
        const std::string f = args.frame;
        if (!state.frame.load(std::filesystem::path(std::u8string(f.begin(), f.end())), &err))
            std::fprintf(stderr, "--frame %s: %s\n", args.frame, err.c_str());
    }
    if (args.ui) {
        state.scripts.showUi();
        ui::CanvasView::reportLayout = true;
    }
    // A project named on the command line joins File > Recent like one opened from the menu.
    if (args.project && !args.screenshot && std::filesystem::is_regular_file(doc.scenePath()))
        state.recent.add(std::filesystem::absolute(doc.scenePath()));
    if (args.project && !args.screenshot && std::filesystem::is_regular_file(doc.scenePath()))
        state.recentProjects.add(std::filesystem::absolute(doc.projectRoot()).lexically_normal());
    view.setDocument(doc);

    // Scripted input timeline (screenshot mode).
    int firstFrame = 5, timelineEnd = firstFrame;
    std::vector<int> actionStart;
    for (const Action& a : args.actions) {
        actionStart.push_back(timelineEnd);
        timelineEnd += actionFrames(a);
    }
    ui::namedRectsOn() = args.screenshot != nullptr;  // for --click @name, and printed with the end screenshot
    if (args.screenshot && !args.actions.empty()) args.frames = std::max(args.frames, timelineEnd + 30);
    // --shot-at: the exact frame, even mid-script (actions start at frame 5).
    if (args.shotAt >= 0) args.frames = args.shotAt + 1;

    int frame = 0;
    bool running = true;
    ImGuiContext* mainCtx = ImGui::GetCurrentContext();
    // Where a drag out of the Project panel was let go, over the Scene view's own window.
    state.toViewWindow = [&](ImVec2 p) -> std::optional<ImVec2> {
        SDL_Window* vw = g_panels[size_t(editor::DetachPanel::View)].win;
        if (!vw) return std::nullopt;
        return uiPointIn(window, g_uiScale, p, vw, uiScaleOf(vw));
    };
    // Opens, draws and closes the panels' own windows (#345), after the main
    // window has rendered and before it swaps; `shot` (when not empty) also
    // writes each open one beside it, as <shot>-<panel>.png.
    const auto panelWindows = [&](const std::string& shot) {
        for (int k = 0; k < editor::kDetachPanels; ++k) {
            PanelOs& po = g_panels[size_t(k)];
            const editor::DetachPanel panel = editor::DetachPanel(k);
            const char* name = editor::detachPanelName(panel);
            const bool want = mainscreen::panelWindowWanted(state, panel);
            if (!want && po.win) {
                mainscreen::panelWindow(state, panel).rect = windowRectOf(po.win);
                ImGui::SetCurrentContext(po.ctx);
                ImGui_ImplSDL3_Shutdown();
                ImGui::DestroyContext(po.ctx);
                ImGui::SetCurrentContext(mainCtx);
                SDL_GL_MakeCurrent(window, ctx);
                SDL_GL_DestroyContext(po.gl);
                SDL_DestroyWindow(po.win);
                if (g_scriptFocus == po.win) g_scriptFocus = nullptr;
                po = PanelOs{};
                SDL_RaiseWindow(window);  // the keyboard back to the editor
                if (args.screenshot) std::printf("panel window %s: closed\n", name);
            }
            if (want && !po.win) {
                const editor::WindowRect r =
                    editor::placePanelWindow(panel, mainscreen::panelWindow(state, panel).rect, displayRects());
                const std::string title = std::string(editor::detachPanelTitle(panel)) + " - SplashEdit";
                po.win = SDL_CreateWindow(
                    title.c_str(), r.w, r.h,
                    SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
                if (po.win) {
                    SDL_SetWindowPosition(po.win, r.x, r.y);
                    SDL_SetWindowMinimumSize(po.win, 240, 160);
                    brand::setWindowIcon(po.win, assetDir.c_str());
                    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
                    po.gl = SDL_GL_CreateContext(po.win);
                    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
                }
                if (!po.win || !po.gl) {
                    // Without its window the panel goes back where it was.
                    std::fprintf(stderr, "panel window %s: %s\n", name, SDL_GetError());
                    if (po.win) SDL_DestroyWindow(po.win);
                    po = PanelOs{};
                    SDL_GL_MakeCurrent(window, ctx);
                    mainscreen::setPanelDetached(state, panel, false);
                    continue;
                }
                SDL_GL_SetSwapInterval(0);  // the main window's swap paces the loop
                SDL_GL_MakeCurrent(window, ctx);
                const ImGuiStyle style = ImGui::GetStyle();
                ImFont* font = io.FontDefault;
                po.ctx = ImGui::CreateContext(io.Fonts);
                ImGui::SetCurrentContext(po.ctx);
                ImGuiIO& pio = ImGui::GetIO();
                ImGui::GetStyle() = style;
                pio.FontDefault = font;
                pio.IniFilename = nullptr;
                pio.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
                // Drawn through the main context's renderer, which takes new font textures.
                pio.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
                ImGui_ImplSDL3_InitForOpenGL(po.win, po.gl);
                SDL_SetHint("SDL_BORDERLESS_WINDOWED_STYLE", "1");  // as after the main backend's init
                ImGui::GetPlatformIO().Platform_SetImeDataFn = setImeDataScaled;
                ImGui::SetCurrentContext(mainCtx);
                // Sent out just now it comes up in front with the keyboard;
                // saved out (opened as the editor starts) it leaves the main
                // window the focus.
                const bool raise = state.raisePanel[size_t(k)];
                state.raisePanel[size_t(k)] = false;
                if (!raise) SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");
                SDL_ShowWindow(po.win);
                if (raise)
                    SDL_RaiseWindow(po.win);
                else
                    SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "1");
                mainscreen::panelWindow(state, panel).rect = windowRectOf(po.win);
                if (args.screenshot) {
                    int pw, ph;
                    SDL_GetWindowSizeInPixels(po.win, &pw, &ph);
                    std::printf("panel window %s: opened %dx%d%s\n", name, pw, ph, raise ? " raised" : "");
                }
            }
            if (!po.win) continue;
            if (state.raisePanel[size_t(k)]) SDL_RaiseWindow(po.win);
            state.raisePanel[size_t(k)] = false;
            ImGui::SetCurrentContext(po.ctx);
            ImGuiIO& pio = ImGui::GetIO();
            const int queued = pio.Ctx->InputEventsQueue.Size;
            ImGui_ImplSDL3_NewFrame();
            if (args.screenshot) dropQueuedMousePos(pio, queued);
            const float c = uiScaleOf(po.win);
            pio.DisplaySize = ImVec2(pio.DisplaySize.x / c, pio.DisplaySize.y / c);
            pio.DisplayFramebufferScale = ImVec2(pio.DisplayFramebufferScale.x * c, pio.DisplayFramebufferScale.y * c);
            if (args.screenshot) pio.DeltaTime = 1.0f / 60.0f;
            if (state.play.gameFocus && panel == editor::DetachPanel::Game)
                pio.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
            else
                pio.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
            if (ui::fileDialogOpen()) {
                pio.ClearEventsQueue();
                pio.ClearInputMouse();
                pio.ClearInputKeys();
            }
            scaleQueuedMouse(c, po.unscaledFrom);
            ImGui::NewFrame();
            // Its controls apart from the main window's (scripted @names, the title bar's hit test).
            std::map<std::string, ImRect> mainNamed = std::move(ui::namedRects());
            std::vector<ImRect> mainInteractive = std::move(ui::interactiveRects());
            ui::namedRects().clear();
            ui::interactiveRects().clear();
            mainscreen::drawPanelWindow(state, doc, view, panel, pio.DisplaySize);
            po.named = std::move(ui::namedRects());
            ui::namedRects() = std::move(mainNamed);
            ui::interactiveRects() = std::move(mainInteractive);
            ImGui::Render();
            ImDrawData* dd = ImGui::GetDrawData();
            ImGui::SetCurrentContext(mainCtx);
            SDL_GL_MakeCurrent(po.win, po.gl);
            int fw, fh;
            SDL_GetWindowSizeInPixels(po.win, &fw, &fh);
            glViewport(0, 0, fw, fh);
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(dd);
            if (!shot.empty()) {
                const std::string base =
                    shot.size() > 4 && shot.ends_with(".png") ? shot.substr(0, shot.size() - 4) : shot;
                writeShot(po.win, (base + "-" + name + ".png").c_str());
            }
            SDL_GL_SwapWindow(po.win);
            SDL_GL_MakeCurrent(window, ctx);
        }
    };
    float printedScale = 0;  // the UI scale a screenshot run last reported
    // --wait-import holding the script, since when; and a --shot due after this frame renders.
    bool held = false;
    Action::Kind heldKind = Action::WaitImport;
    std::chrono::steady_clock::time_point heldSince;
    // --scroll-to holding the script: its control, the step it is on (aim,
    // wheel, look), where the control was before the last wheel, and done.
    std::string scrollTarget;
    int scrollStep = 0;
    ImRect scrollSeen;
    bool scrollDone = false;
    // The live export is running, or its last result is for an older revision of the scene.
    const auto playBuilding = [&] {
        return state.play.build.valid() || state.play.hwBuild.valid() || state.play.disc.valid() ||
               state.play.player.valid() || state.play.licencePreview.emu.running();
    };
    // A Play is building or running and its game is not stopped at a breakpoint.
    const auto notStopped = [&] {
        return (state.play.build.valid() || state.play.cons[0].emu.running()) && !state.play.debug.stopped();
    };
    // An open meter fixes list (#194) also holds it until its fixes are
    // measured for this revision and the before/after thumbnails converted.
    const auto fixesBehind = [&] {
        const mainscreen::State::MeterFixes& mf = state.meterFixes;
        if (mf.open < 0) return false;
        const editor::MeterFixFinder::State fs = mf.finder.state();
        return !fs.done || fs.revision != doc.revision() || mf.before.busy() || mf.after.busy();
    };
    const auto exportBehind = [&] {
        return state.live.busy() || state.live.resultRevision() != doc.revision() || !state.live.result() ||
               fixesBehind();
    };
    std::string shotDue;
    // The end screenshot waits (up to 90 s, since when) for a model import still
    // running, so a --drop has landed in it; --shot-at keeps its exact frame.
    std::optional<std::chrono::steady_clock::time_point> endHeldSince;
    // --click-import-cancel holding for the status bar to settle, since when;
    // and where the frame before last drew the Cancel.
    std::optional<std::chrono::steady_clock::time_point> aimSince;
    ImRect cancelSeen;
    // An action's @name (or --drag-into end) not drawn yet on its first frame
    // holds the script, from when and on which frame, before it misses.
    std::chrono::steady_clock::time_point targetSince;
    int targetFrame = -1;
    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            const bool toImGui = !args.screenshot || !isRealMouseEvent(e);
            if (toImGui) ImGui_ImplSDL3_ProcessEvent(&e);
            if (e.type == SDL_EVENT_CLIPBOARD_UPDATE) state.clipStale = true;
            // Each panel window's context takes its own window's input (the backend
            // drops other windows'); the Game view's keyboard follows the focus.
            for (PanelOs& po : g_panels)
                if (po.ctx && toImGui) {
                    ImGui::SetCurrentContext(po.ctx);
                    ImGui_ImplSDL3_ProcessEvent(&e);
                    ImGui::SetCurrentContext(mainCtx);
                }
            if (const int k = e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST
                                  ? panelOfWindow(e.window.windowID)
                                  : -1;
                k >= 0) {
                const editor::DetachPanel panel = editor::DetachPanel(k);
                editor::PanelWindow& pw = mainscreen::panelWindow(state, panel);
                if (e.type == SDL_EVENT_WINDOW_MOVED || e.type == SDL_EVENT_WINDOW_RESIZED)
                    pw.rect = windowRectOf(g_panels[size_t(k)].win);
                // Out, the game has the keyboard only while its window has the focus.
                if (panel == editor::DetachPanel::Game && e.type == SDL_EVENT_WINDOW_FOCUS_GAINED)
                    state.play.gameWindowFocused = true;
                if (panel == editor::DetachPanel::Game && e.type == SDL_EVENT_WINDOW_FOCUS_LOST)
                    state.play.gameWindowFocused = false;
                if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED && panel == editor::DetachPanel::Game)
                    state.play.gameFocus = true;
                else if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED && state.play.tools.gameWindow.detached)
                    state.play.gameFocus = false;
                // Its close button puts the panel back in the main window.
                if (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                    pw.rect = windowRectOf(g_panels[size_t(k)].win);
                    mainscreen::setPanelDetached(state, panel, false);
                }
                continue;
            }
            if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED && e.window.windowID == SDL_GetWindowID(window) &&
                state.play.tools.gameWindow.detached)
                state.play.gameFocus = false;  // as above: the game's own window lost the focus
            // Closing the window asks about unsaved changes first; screenshot runs just stop.
            if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                if (args.screenshot)
                    running = false;
                else
                    state.quitRequested = true;
            }
            // Files dragged in from the desktop: hover feedback, then import where released.
            // Onto a panel's own window (#345) they land nowhere: its
            // coordinates are not the main window's. But on the Scene view's
            // they land where the pointer meets the scene there.
            if (const int k = e.type >= SDL_EVENT_DROP_FILE && e.type <= SDL_EVENT_DROP_POSITION
                                  ? panelOfWindow(e.drop.windowID)
                                  : -1;
                k >= 0) {
                if (k == int(editor::DetachPanel::View) && e.type == SDL_EVENT_DROP_FILE && e.drop.data &&
                    !ui::fileDialogOpen()) {
                    const float c = uiScaleOf(g_panels[size_t(k)].win);
                    state.drop.viewFiles.push_back({e.drop.data, ImVec2(ui::toUi(e.drop.x, c), ui::toUi(e.drop.y, c))});
                }
                continue;
            }
            if (e.type == SDL_EVENT_DROP_BEGIN) state.drop.hovering = true;
            // (SDL reports where in window coordinates.)
            const ImVec2 dropAt(ui::toUi(e.drop.x, g_uiScale), ui::toUi(e.drop.y, g_uiScale));
            if (e.type == SDL_EVENT_DROP_POSITION) state.drop.pos = dropAt;
            if (e.type == SDL_EVENT_DROP_FILE && e.drop.data && !ui::fileDialogOpen())
                state.drop.files.push_back({e.drop.data, dropAt});
            if (e.type == SDL_EVENT_DROP_COMPLETE) state.drop.hovering = false;
        }
        ImGui_ImplOpenGL3_NewFrame();
        const int queued = io.Ctx->InputEventsQueue.Size;
        ImGui_ImplSDL3_NewFrame();
        if (args.screenshot) dropQueuedMousePos(io, queued);
        // The UI lays out in UI coordinates: a smaller display, rendered at
        // a higher density, so fonts rasterize sharp at the larger size. Read
        // every frame, so a move to another monitor rescales.
        {
            const float c = uiScaleOf(window);
            if (args.screenshot && c != printedScale) {
                std::printf("ui: scale %g\n", c);
                std::fflush(stdout);
                printedScale = c;
            }
            g_uiScale = c;
            io.DisplaySize = ImVec2(io.DisplaySize.x / c, io.DisplaySize.y / c);
            io.DisplayFramebufferScale = ImVec2(io.DisplayFramebufferScale.x * c, io.DisplayFramebufferScale.y * c);
        }
        bool aimHeld = false, targetHeld = false;
        if (args.screenshot) {
            io.DeltaTime = 1.0f / 60.0f;
            // The import Cancel where the last two frames drew it: settled once
            // they agree and the budget measurement beside it is in. Under load
            // that measurement can land mid-click and move the button away.
            const ImRect cancelNow = state.importCancel;
            const bool cancelSettled = cancelNow.GetWidth() > 0 && cancelNow.Min.x == cancelSeen.Min.x &&
                                       cancelNow.Max.x == cancelSeen.Max.x && cancelNow.Min.y == cancelSeen.Min.y &&
                                       state.live.result() && !state.live.busy();
            cancelSeen = cancelNow;
            // --ctrl-held: Ctrl down in every context each frame (a repeat is
            // no event), so a panel window opened later has it too and a
            // focus change, which lets the keys go, does not end it.
            if (args.ctrlHeld) {
                io.AddKeyEvent(ImGuiMod_Ctrl, true);
                for (PanelOs& po : g_panels)
                    if (po.ctx) po.ctx->IO.AddKeyEvent(ImGuiMod_Ctrl, true);
            }
            // A control drawn by async work (an import, an export, a build) can
            // be missing on its action's first frame only because that work is
            // late under load. The script then holds, the frame counter frozen as
            // for --click-import-cancel, up to kTargetWait of wall clock, looking
            // again each frame; nothing timed by the frame counter moves meanwhile
            // (ImGui's own clock ticks on, as in the other holds), so the hold
            // only lets async work catch up. None of the actions
            // starting on this frame plays until it ends; after it, a control still
            // missing is reported and the action aims off-screen as without it.
            constexpr auto kTargetWait = std::chrono::seconds(10);
            if (!held) {
                bool missing = false;
                for (size_t i = 0; i < args.actions.size(); ++i) {
                    const Action& a = args.actions[i];
                    if (frame != actionStart[i]) continue;
                    const bool inPanel = a.panel >= 0 && a.kind != Action::CloseWindow && a.kind != Action::FocusWindow;
                    if (inPanel && !g_panels[size_t(a.panel)].ctx) continue;
                    const std::map<std::string, ImRect>& targets =
                        inPanel ? g_panels[size_t(a.panel)].named : ui::namedRects();
                    if (!a.target.empty() && !targets.contains(a.target)) missing = true;
                    if (a.endPanel >= 0) {
                        const PanelOs& po = g_panels[size_t(a.endPanel)];
                        if (!po.win || !po.named.contains(a.endTarget)) missing = true;
                    }
                }
                if (missing) {
                    const auto now = std::chrono::steady_clock::now();
                    if (targetFrame != frame) targetSince = now, targetFrame = frame;
                    targetHeld = now - targetSince < kTargetWait;
                }
            }
            for (size_t i = 0; i < args.actions.size(); ++i) {
                Action& a = args.actions[i];
                if (targetHeld && frame == actionStart[i]) continue;
                if (a.importCancel && frame == actionStart[i] && !held) {
                    // Holds the script (up to 90 s) while an import runs and the bar settles.
                    const auto now = std::chrono::steady_clock::now();
                    if (!cancelSettled && state.importBusy()) {
                        if (!aimSince) aimSince = now;
                        aimHeld = now - *aimSince < std::chrono::seconds(90);
                        if (!aimHeld)
                            std::fprintf(stderr, "--click-import-cancel: the status bar still moving after 90 s\n");
                    }
                    if (!aimHeld) aimSince.reset();
                    if (cancelNow.GetWidth() > 0) a.x0 = cancelNow.GetCenter().x, a.y0 = cancelNow.GetCenter().y;
                }
                // --in: a panel's own window takes the input, its controls the @names.
                const bool inPanel = a.panel >= 0 && a.kind != Action::CloseWindow && a.kind != Action::FocusWindow;
                if (inPanel && !g_panels[size_t(a.panel)].ctx) {
                    if (frame == actionStart[i] && !held)
                        std::fprintf(stderr, "--in %s: no such window open\n",
                                     editor::detachPanelName(editor::DetachPanel(a.panel)));
                    continue;
                }
                ImGuiIO& aio = inPanel ? g_panels[size_t(a.panel)].ctx->IO : io;
                const std::map<std::string, ImRect>& targets =
                    inPanel ? g_panels[size_t(a.panel)].named : ui::namedRects();
                if (!a.target.empty() && frame == actionStart[i] && !held) {
                    // Aims at the named control where the last frame drew it.
                    const auto it = targets.find(a.target);
                    if (it == targets.end()) std::fprintf(stderr, "@%s: no such control drawn\n", a.target.c_str());
                    const ImVec2 c = it == targets.end()
                                         ? ImVec2(-100, -100)
                                         : ImVec2(it->second.GetCenter().x + a.dx, it->second.GetCenter().y + a.dy);
                    if (a.kind == Action::Move)
                        a.x1 = c.x, a.y1 = c.y;
                    else
                        a.x0 = c.x, a.y0 = c.y;
                    if (a.kind == Action::Drag) a.x1 = c.x - a.dx + a.dx1, a.y1 = c.y - a.dy + a.dy1;
                }
                if (a.endPanel >= 0 && frame == actionStart[i] && !held) {
                    // --drag-into: the end on that panel's window, in this window's coordinates.
                    const PanelOs& po = g_panels[size_t(a.endPanel)];
                    const auto it = po.win ? po.named.find(a.endTarget) : po.named.end();
                    if (it == po.named.end())
                        std::fprintf(stderr, "@%s: no such control drawn in %s\n", a.endTarget.c_str(),
                                     editor::detachPanelName(editor::DetachPanel(a.endPanel)));
                    const ImVec2 e = it == po.named.end()
                                         ? ImVec2(-100, -100)
                                         : uiPointIn(po.win, uiScaleOf(po.win),
                                                     it->second.GetCenter() + ImVec2(a.ex, a.ey), window, g_uiScale);
                    a.x1 = e.x, a.y1 = e.y;
                }
                if (frame >= actionStart[i] && frame < actionStart[i] + actionFrames(a))
                    playAction(aio, a, frame - actionStart[i]);
                if (frame != actionStart[i] || held) continue;
                // --in view: released on the Scene view's own window, as a desktop drop there.
                if (a.kind == Action::Drop)
                    (inPanel && a.panel == int(editor::DetachPanel::View) ? state.drop.viewFiles : state.drop.files)
                        .push_back({a.text, ImVec2(a.x0, a.y0)});
                if (a.kind == Action::Shot) shotDue = a.text;
                if (a.kind == Action::WaitImport && state.importBusy())
                    held = true, heldKind = a.kind, heldSince = std::chrono::steady_clock::now();
                if (a.kind == Action::WaitExport && exportBehind())
                    held = true, heldKind = a.kind, heldSince = std::chrono::steady_clock::now();
                if (a.kind == Action::WaitPlay && playBuilding())
                    held = true, heldKind = a.kind, heldSince = std::chrono::steady_clock::now();
                if (a.kind == Action::WaitStop && notStopped())
                    held = true, heldKind = a.kind, heldSince = std::chrono::steady_clock::now();
                if (a.kind == Action::ScrollTo) {
                    held = true, heldKind = a.kind, heldSince = std::chrono::steady_clock::now();
                    scrollTarget = a.target, scrollStep = 0, scrollSeen = ImRect(), scrollDone = false;
                }
            }
            if (held && heldKind == Action::ScrollTo) {
                // Where the last frame drew the control and the panel across it; the
                // wheel (48 px a notch) that would bring it 8 px inside, 0 when it is in.
                const std::map<std::string, ImRect>& rects = ui::namedRects();
                const auto it = rects.find(scrollTarget);
                const ImRect* panel = nullptr;
                if (it != rects.end())
                    for (const auto& [name, r] : rects)
                        if (name.ends_with(".panel") && it->second.GetCenter().x >= r.Min.x &&
                            it->second.GetCenter().x <= r.Max.x) {
                            panel = &r;
                            break;
                        }
                float notches = 0;
                if (panel) {
                    const ImRect& c = it->second;
                    const float m = 8;
                    if (c.Min.y < panel->Min.y + m)
                        notches = (panel->Min.y + m - c.Min.y) / 48.0f;
                    else if (c.Max.y > panel->Max.y - m && c.GetHeight() < panel->GetHeight() - 2 * m)
                        notches = -(c.Max.y - (panel->Max.y - m)) / 48.0f;
                }
                if (it == rects.end() || !panel) {
                    std::fprintf(stderr, "--scroll-to @%s: %s\n", scrollTarget.c_str(),
                                 it == rects.end() ? "no such control drawn" : "not in a panel");
                    scrollDone = true;
                } else if (notches == 0) {
                    scrollDone = true;
                } else if (scrollStep % 3 == 0) {
                    if (scrollStep > 0 && it->second.Min.y == scrollSeen.Min.y) {
                        std::fprintf(stderr, "--scroll-to @%s: the panel scrolls no further\n", scrollTarget.c_str());
                        scrollDone = true;
                    }
                    scrollSeen = it->second;
                    postMousePos(io, panel->GetCenter().x, panel->GetCenter().y);
                } else if (scrollStep % 3 == 1) {
                    io.AddMouseWheelEvent(0, notches);
                }
                scrollStep++;
            }
            const bool holding = heldKind == Action::WaitExport ? exportBehind()
                                 : heldKind == Action::WaitPlay ? playBuilding()
                                 : heldKind == Action::WaitStop ? notStopped()
                                 : heldKind == Action::ScrollTo ? !scrollDone
                                                                : state.importBusy();
            if (held && (!holding || std::chrono::steady_clock::now() - heldSince > std::chrono::seconds(90))) {
                if (holding)
                    std::fprintf(stderr,
                                 heldKind == Action::WaitExport ? "--wait-export: export still behind after 90 s\n"
                                 : heldKind == Action::WaitPlay ? "--wait-play: build still running after 90 s\n"
                                 : heldKind == Action::WaitStop ? "--wait-stop: the game did not stop within 90 s\n"
                                 : heldKind == Action::ScrollTo ? "--scroll-to: still scrolling after 90 s\n"
                                                                : "--wait-import: still importing after 90 s\n");
                held = false;
                ++frame;  // past the --wait-import frame
            }
            if (args.mouseX >= 0 && frame >= timelineEnd) postMousePos(io, args.mouseX, args.mouseY);
            if (args.dragX >= 0) {
                state.drop.hovering = true;
                state.drop.pos = ImVec2(args.dragX, args.dragY);
            }
            if (!args.dropFile.empty() && frame == timelineEnd)
                state.drop.files.push_back({args.dropFile, ImVec2(args.dropX, args.dropY)});
        }
        // While the Game view has the keyboard, arrows and Enter are the controller:
        // they must not move ImGui's keyboard focus or press the button it lands on.
        // The script editor's arrows, Tab and Enter edit text.
        if ((state.play.gameFocus && state.play.cons[size_t(state.play.focus)].game.attached()) ||
            state.scripts.hasKeyboard())
            io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
        else
            io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        // A file dialog is open: it is modal, so the editor takes none of its
        // own input (real or scripted) until it answers (#159).
        if (ui::fileDialogOpen()) {
            io.ClearEventsQueue();
            io.ClearInputMouse();
            io.ClearInputKeys();
            state.drop.files.clear();
            state.drop.hovering = false;
        }
        scaleQueuedMouse(g_uiScale);
        ImGui::NewFrame();
        ui::textEditNewFrame();
        ui::interactiveRects().clear();
        ui::namedRects().clear();
        ui::sound::update();
        // The splash hides the editor until it starts fading out.
        state.maximized =
            args.assumeMaximized || (SDL_GetWindowFlags(SDL_GL_GetCurrentWindow()) & SDL_WINDOW_MAXIMIZED) != 0;
        const ImRect titleBar =
            splash::covering() ? ImRect() : mainscreen::drawMainScreen(state, doc, view, io.DisplaySize);
        g_hit.titleBar = chromeRect(titleBar);
        g_hit.scale = g_uiScale;
        splash::draw(io.DisplaySize, args.screenshot ? frame * 1000.0 / 60.0 : double(SDL_GetTicks()));
        ui::drawFileDialogShade();
        g_hit.controls.clear();
        for (const ImRect& r : ui::interactiveRects())
            if (r.Overlaps(titleBar)) g_hit.controls.push_back(chromeRect(r));
        ImGui::Render();
        if (state.quit) running = false;

        int fw, fh;
        SDL_GetWindowSizeInPixels(window, &fw, &fh);
        glViewport(0, 0, fw, fh);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        const std::string midShot = shotDue;
        if (!shotDue.empty()) {
            writeShot(window, shotDue.c_str());
            std::printf("model import: %s, %d frames drawn while it ran, %zu queued\n",
                        state.importBusy() ? "running" : "idle", state.importFrames(), state.imports.size());
            if (state.importCancel.GetWidth() > 0)
                std::printf("cancel button at %d,%d\n", (int)state.importCancel.GetCenter().x,
                            (int)state.importCancel.GetCenter().y);
            if (state.importProgress >= 0) std::printf("import progress: %d%%\n", (int)(state.importProgress * 100));
            shotDue.clear();
        }
        bool endHeld = false;
        if (args.screenshot && !held && args.shotAt < 0 && frame + 1 >= args.frames && state.importBusy()) {
            const auto now = std::chrono::steady_clock::now();
            if (!endHeldSince) endHeldSince = now;
            endHeld = now - *endHeldSince < std::chrono::seconds(90);
            if (!endHeld) std::fprintf(stderr, "--screenshot: still importing after 90 s\n");
        }
        if (args.screenshot && !held && !aimHeld && !targetHeld && !endHeld && ++frame >= args.frames) {
            if (!writeShot(window, args.screenshot)) return 1;
            // For scripted checks: menus and pickers left open by the input.
            std::printf("popups open: %s\n", ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) ? "yes" : "no");
            std::printf("game attached: %s\n", state.play.cons[0].game.attached() ? "yes" : "no");
            std::printf("status: %s\n", state.notice.c_str());
            std::printf("sound: %s\n", ui::sound::state().c_str());
            std::printf("unsaved changes: %s\n", doc.dirty() ? "yes" : "no");
            {
                const splash::Object* sel = doc.selection() ? doc.object(*doc.selection()) : nullptr;
                std::printf("selected: %s\n", sel ? sel->name.c_str() : "(none)");
            }
            std::printf("inspector import warnings: %zu\n", state.importPanel.shown.size());
            for (const std::string& w : state.importPanel.shown) std::printf("  import warning: %s\n", w.c_str());
            std::printf("project panel open: %s\n", state.assets.open ? "yes" : "no");
            std::printf("project panel: %s\n", state.assets.shownList().c_str());
            std::printf("project panel selected: %s\n",
                        state.assets.selected().empty() ? "(none)" : state.assets.selected().c_str());
            for (const auto& [name, r] : ui::namedRects())
                std::printf("control %s at %d,%d %d,%d\n", name.c_str(), int(r.Min.x), int(r.Min.y), int(r.Max.x),
                            int(r.Max.y));
            // The panels' own windows (#345): open or not, their size and focus, and their controls.
            for (int k = 0; k < editor::kDetachPanels; ++k) {
                const PanelOs& po = g_panels[size_t(k)];
                const char* name = editor::detachPanelName(editor::DetachPanel(k));
                const editor::PanelWindow& pw = mainscreen::panelWindow(state, editor::DetachPanel(k));
                if (!po.win) {
                    std::printf("panel window %s: %s\n", name, pw.detached ? "detached, not open" : "attached");
                    continue;
                }
                int pw_, ph_;
                SDL_GetWindowSizeInPixels(po.win, &pw_, &ph_);
                std::printf("panel window %s: open %dx%d focus %s\n", name, pw_, ph_,
                            SDL_GetKeyboardFocus() == po.win ? "yes" : "no");
                for (const auto& [cname, r] : po.named)
                    std::printf("control %s:%s at %d,%d %d,%d\n", name, cname.c_str(), int(r.Min.x), int(r.Min.y),
                                int(r.Max.x), int(r.Max.y));
            }
            std::printf("keyboard focus: %s\n",
                        SDL_GetKeyboardFocus() == window ? "main"
                        : panelOfWindow(SDL_GetKeyboardFocus() ? SDL_GetWindowID(SDL_GetKeyboardFocus()) : 0) >= 0
                            ? editor::detachPanelName(
                                  editor::DetachPanel(panelOfWindow(SDL_GetWindowID(SDL_GetKeyboardFocus()))))
                            : "none");
            running = false;
        }
        panelWindows(!running && args.screenshot ? std::string(args.screenshot) : midShot);
        SDL_GL_SwapWindow(window);
    }
    // The panels' windows close with the editor; where they were is kept.
    bool panelsOpen = false;
    for (int k = 0; k < editor::kDetachPanels; ++k) {
        PanelOs& po = g_panels[size_t(k)];
        if (!po.win) continue;
        panelsOpen = true;
        mainscreen::panelWindow(state, editor::DetachPanel(k)).rect = windowRectOf(po.win);
        ImGui::SetCurrentContext(po.ctx);
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext(po.ctx);
        ImGui::SetCurrentContext(mainCtx);
        SDL_GL_MakeCurrent(window, ctx);
        SDL_GL_DestroyContext(po.gl);
        SDL_DestroyWindow(po.win);
        po = PanelOs{};
    }
    if (panelsOpen && !state.play.settingsFile.empty())
        editor::savePlayTools(state.play.settingsFile, state.play.tools);

    for (auto& c : state.play.cons) c.emu.stop();
    if (state.play.relay) state.play.relay->stop();
    ui::sound::stop();
    splash::shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_GL_DestroyContext(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
