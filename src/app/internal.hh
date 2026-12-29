#pragma once

// Helpers shared by the splashedit app entry and its files. Not part of the public API.

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <array>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "editor/document.hh"
#include "editor/panel_window.hh"
#include "ui/window_chrome.hh"

namespace app::detail {

struct HitTestState {
    ui::ChromeRect titleBar;
    std::vector<ui::ChromeRect> controls;  // title bar rectangles that take clicks
    float scale = 1;                       // the UI scale they were drawn at
};
extern HitTestState g_hit;

// UI coordinates per window coordinate, this frame (ui_scale.hh).
extern float g_uiScale;
// Mouse positions queued from this event id on are still in window coordinates.
extern ImU32 g_mouseUnscaledFrom;

void scaleQueuedMouse(float c, ImU32& unscaledFrom = g_mouseUnscaledFrom);

// A screenshot run's pointer is the script's alone. The real one (xvfb's sits
// mid-screen) must not reach ImGui: its motion, buttons, wheel and the
// window's enter/leave, nor the position the backend's NewFrame polls once
// the pointer has left the window (another window opening over it).
bool isRealMouseEvent(const SDL_Event& e);
void dropQueuedMousePos(ImGuiIO& io, int from);

// A panel out of the main window (#345, mainscreen::panelWindowWanted): its OS
// window with a GL context sharing the main one's objects (the game's
// texture, the Scene view's), and an ImGui context of its own sharing the main one's fonts. Its
// draw data goes through the main context's renderer, as ImGui's own
// multi-viewport windows do. `named`: its controls as last drawn, for
// scripted input (--in).
struct PanelOs {
    SDL_Window* win = nullptr;
    SDL_GLContext gl = nullptr;
    ImGuiContext* ctx = nullptr;
    ImU32 unscaledFrom = 0;
    std::map<std::string, ImRect> named;
};
extern std::array<PanelOs, editor::kDetachPanels> g_panels;
// The window --focus-window last focused (screenshot runs; null: none yet).
extern SDL_Window* g_scriptFocus;

std::string panelNames();
int panelByName(const std::string& name);
int panelOfWindow(SDL_WindowID id);
std::vector<editor::WindowRect> displayRects();
editor::WindowRect windowRectOf(SDL_Window* win);
ImVec2 uiPointIn(SDL_Window* from, float fromScale, ImVec2 p, SDL_Window* to, float toScale);
extern void (*g_backendSetImeData)(ImGuiContext*, ImGuiViewport*, ImGuiPlatformImeData*);
void setImeDataScaled(ImGuiContext* ctx, ImGuiViewport* vp, ImGuiPlatformImeData* data);
ui::ChromeRect chromeRect(const ImRect& r);
SDL_HitTestResult hitTest(SDL_Window* win, const SDL_Point* p, void*);

// Scripted input for screenshot mode, so interactions can be checked headless.
// Actions run one after another from frame 5, in command-line order.
struct Action {
    enum Kind {
        Click,
        DoubleClick,
        Drag,
        Key,
        Wheel,
        Text,
        Wait,
        KeyDown,
        KeyUp,
        MouseDown,
        MouseUp,
        Move,
        Drop,
        Shot,
        WaitImport,
        WaitExport,
        WaitPlay,
        WaitStop,
        ScrollTo,
        CopyFile,
        DeleteFile,
        Maximize,
        Restore,
        HitTest,
        CloseWindow,
        FocusWindow
    } kind;
    explicit Action(Kind k) : kind(k) {}
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    int button = 0;
    float wheel = 0;
    ImGuiKey key = ImGuiKey_None;
    bool ctrl = false, shift = false, alt = false;
    bool hold = false;          // a drag that never lets go (mid-drag screenshots)
    bool importCancel = false;  // a Click on the status bar's import Cancel, wherever it was drawn last frame
    // "@name[,dx,dy]" for x,y: the centre (plus dx, dy) of the control ui::nameRect() named, as the frame
    // before the action drew it (a Click, DoubleClick or Move). A Drag takes "@name,dx0,dy0,dx1,dy1":
    // from the centre plus dx0, dy0 to the centre plus dx1, dy1.
    std::string target;
    float dx = 0, dy = 0, dx1 = 0, dy1 = 0;
    std::string text, text2;  // Text: the characters; Drop: the file; Shot: the PNG to write; CopyFile: from, to
    int waitFrames = 0;
    // --in <panel>: the input goes to that panel's own window (#345) and an
    // @name is one of its controls; -1 the main window.
    int panel = -1;
    // --drag-into <panel>: a Drag in the main window let go over that panel's
    // own window, on its control `endTarget` (plus ex, ey).
    int endPanel = -1;
    std::string endTarget;
    float ex = 0, ey = 0;
};

struct Args {
    const char* screenshot = nullptr;
    int width = 1600, height = 960;
    bool sized = false;  // --size given: exact window coordinates, not grown by the UI scale
    float uiScale = 0;   // --ui-scale, or 0 for the display's own
    float mouseX = -1, mouseY = -1;
    int frames = 30;
    int shotAt = -1;  // screenshot frame, overriding the padding after actions
    int viewMode = 0;
    bool overlays = true;            // --no-overlays: the scene view hides trigger, interact and nav overlays
    bool cullBack = true;            // --no-cull: the scene view draws both sides of every triangle
    bool wireframe = false;          // --wireframe: the scene view draws meshes as edges
    const char* project = nullptr;   // project root; default: the bundled example
    const char* scene = nullptr;     // relative to the project; default: first *.scene in it
    std::string open, openScene;     // a project file, scene or folder given on its own (applyOpen)
    const char* select = nullptr;    // object name to select at startup
    const char* timeline = nullptr;  // cutscene or animation to open in the Timeline at startup
    const char* frame = nullptr;     // GPU dump (.gpd) to open in the Frame tab at startup
    bool ui = false;                 // --ui: start on the UI tab and print its layout (scripted tests)
    // --assume-maximized: draw the chrome as if maximized. Under xvfb there is
    // no window manager, so SDL_MaximizeWindow never sets the flag.
    bool assumeMaximized = false;
    std::vector<Action> actions;
    int padButton = -1;  // SDL_GamepadButton held on a virtual gamepad for the whole run
    // --ctrl-held: Ctrl down for the whole run, in the main window and in
    // every panel window (#345) alike. Not an action: one put first in the
    // list moved the next --in onto the action before the one it named.
    bool ctrlHeld = false;
    bool splash = false;
    // --drop <file>@x,y releases a file there after the scripted input;
    // --drag-over x,y holds a dragged file there for the whole run.
    std::string dropFile;
    // --export-to <file.bin>: Export writes there instead of asking.
    std::string exportTo;
    // --export-player-to <dir>: Export Standalone Player writes there instead of asking.
    std::string playerTo;
    // --export-web-to <dir>: the same for Export for the Web.
    std::string webTo;
    // --export-web-link-to <dir>: the same for Export Web Link.
    std::string webLinkTo;
    // --play-settings <file>: a screenshot run reads and saves Play's tools there.
    std::string playSettings;
    std::string recentProjects;  // --recent-projects: File > Recent projects' file in a screenshot run
    std::string prefsDir;        // --prefs-dir: Play's memory cards' preferences directory in a screenshot run
    float dropX = -1, dropY = -1;
    float dragX = -1, dragY = -1;
};

int actionFrames(const Action& a);
void postMousePos(ImGuiIO& io, float x, float y);
void playAction(ImGuiIO& io, const Action& a, int f);
Args parse(int argc, char** argv);
// Turns `a.open` into the project and scene it names. On the Args that stay:
// project and scene point into it.
void applyOpen(Args& a);
bool writeShot(SDL_Window* window, const char* path);
std::filesystem::path baseDir();
std::string resourceDir(const char* rel, const char* compiled);
void openDocument(editor::Document& doc, const Args& args);

// --dump-texture-preview (cli_tools.cpp): no window, returns the exit code.
int dumpTexturePreview(int argc, char** argv);
#ifdef _WIN32
void attachParentConsole();
#endif

}  // namespace app::detail
