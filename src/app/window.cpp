#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <stb_image_write.h>

#include <cfloat>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "app/internal.hh"
#include "editor/project.hh"
#include "gl.h"
#include "ui/ui_scale.hh"

namespace app::detail {

HitTestState g_hit;

float g_uiScale = 1;
ImU32 g_mouseUnscaledFrom = 0;

// Brings the mouse positions queued since the last call (SDL events, the
// backend's global mouse and scripted input alike) from window to UI
// coordinates, in the current ImGui context. Called just before ImGui::NewFrame.
void scaleQueuedMouse(float c, ImU32& unscaledFrom) {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    for (ImGuiInputEvent& e : g.InputEventsQueue) {
        if (e.EventId < unscaledFrom || e.Type != ImGuiInputEventType_MousePos) continue;
        if (e.MousePos.PosX > -FLT_MAX) e.MousePos.PosX = ui::toUi(e.MousePos.PosX, c);
        if (e.MousePos.PosY > -FLT_MAX) e.MousePos.PosY = ui::toUi(e.MousePos.PosY, c);
    }
    unscaledFrom = g.InputEventsNextEventId;
}

bool isRealMouseEvent(const SDL_Event& e) {
    switch (e.type) {
        case SDL_EVENT_MOUSE_MOTION:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
        case SDL_EVENT_MOUSE_WHEEL:
        case SDL_EVENT_WINDOW_MOUSE_ENTER:
        case SDL_EVENT_WINDOW_MOUSE_LEAVE:
            return true;
        default:
            return false;
    }
}

// Removes the mouse positions queued in io's context from queue
// index `from` on (those ImGui_ImplSDL3_NewFrame added from the global mouse state).
void dropQueuedMousePos(ImGuiIO& io, int from) {
    ImGuiContext& g = *io.Ctx;
    for (int i = g.InputEventsQueue.Size - 1; i >= from; --i)
        if (g.InputEventsQueue[i].Type == ImGuiInputEventType_MousePos)
            g.InputEventsQueue.erase(g.InputEventsQueue.Data + i);
}

std::array<PanelOs, editor::kDetachPanels> g_panels;
SDL_Window* g_scriptFocus = nullptr;

// Every panel's scripted name, "game, console, ... or timeline".
std::string panelNames() {
    std::string s;
    for (int k = 0; k < editor::kDetachPanels; ++k)
        s += std::string(k == 0                           ? ""
                         : k + 1 == editor::kDetachPanels ? " or "
                                                          : ", ") +
             editor::detachPanelName(editor::DetachPanel(k));
    return s;
}

// The panel `name` names ("game", "console", "scene", ...), or -1.
int panelByName(const std::string& name) {
    for (int k = 0; k < editor::kDetachPanels; ++k)
        if (name == editor::detachPanelName(editor::DetachPanel(k))) return k;
    return -1;
}
int panelOfWindow(SDL_WindowID id) {
    for (int k = 0; k < editor::kDetachPanels; ++k)
        if (g_panels[size_t(k)].win && SDL_GetWindowID(g_panels[size_t(k)].win) == id) return k;
    return -1;
}

// Every display's usable bounds, the primary first.
std::vector<editor::WindowRect> displayRects() {
    std::vector<editor::WindowRect> out;
    const SDL_DisplayID primary = SDL_GetPrimaryDisplay();
    int n = 0;
    SDL_DisplayID* ids = SDL_GetDisplays(&n);
    for (int i = 0; i < n; ++i) {
        SDL_Rect r{};
        if (!SDL_GetDisplayUsableBounds(ids[i], &r) && !SDL_GetDisplayBounds(ids[i], &r)) continue;
        const editor::WindowRect w{r.x, r.y, r.w, r.h};
        if (ids[i] == primary)
            out.insert(out.begin(), w);
        else
            out.push_back(w);
    }
    SDL_free(ids);
    return out;
}

// Where a panel's window is now, in screen coordinates.
editor::WindowRect windowRectOf(SDL_Window* win) {
    editor::WindowRect r;
    SDL_GetWindowPosition(win, &r.x, &r.y);
    SDL_GetWindowSize(win, &r.w, &r.h);
    return r;
}

// A point in one window's UI coordinates (scaled by `fromScale`) in another's,
// through where both are on the desktop (#345).
ImVec2 uiPointIn(SDL_Window* from, float fromScale, ImVec2 p, SDL_Window* to, float toScale) {
    int fx = 0, fy = 0, tx = 0, ty = 0;
    SDL_GetWindowPosition(from, &fx, &fy);
    SDL_GetWindowPosition(to, &tx, &ty);
    return ImVec2(ui::toUi(float(fx) + ui::toWindow(p.x, fromScale) - float(tx), toScale),
                  ui::toUi(float(fy) + ui::toWindow(p.y, fromScale) - float(ty), toScale));
}

// The backend's IME hook, handed the text cursor in window coordinates.
void (*g_backendSetImeData)(ImGuiContext*, ImGuiViewport*, ImGuiPlatformImeData*) = nullptr;
void setImeDataScaled(ImGuiContext* ctx, ImGuiViewport* vp, ImGuiPlatformImeData* data) {
    ImGuiPlatformImeData d = *data;
    d.InputPos = ImVec2(ui::toWindow(d.InputPos.x, g_uiScale), ui::toWindow(d.InputPos.y, g_uiScale));
    d.InputLineHeight = ui::toWindow(d.InputLineHeight, g_uiScale);
    if (g_backendSetImeData) g_backendSetImeData(ctx, vp, &d);
}

ui::ChromeRect chromeRect(const ImRect& r) { return {r.Min.x, r.Min.y, r.Max.x, r.Max.y}; }

SDL_HitTestResult hitTest(SDL_Window* win, const SDL_Point* p, void*) {
    int w, h;
    SDL_GetWindowSize(win, &w, &h);
    const bool maximized = (SDL_GetWindowFlags(win) & SDL_WINDOW_MAXIMIZED) != 0;
    switch (ui::scaledChromeHitTest(w, h, maximized, p->x, p->y, g_hit.scale, g_hit.titleBar, g_hit.controls)) {
        case ui::ChromeHit::Normal:
            return SDL_HITTEST_NORMAL;
        case ui::ChromeHit::Draggable:
            return SDL_HITTEST_DRAGGABLE;
        case ui::ChromeHit::ResizeTopLeft:
            return SDL_HITTEST_RESIZE_TOPLEFT;
        case ui::ChromeHit::ResizeTop:
            return SDL_HITTEST_RESIZE_TOP;
        case ui::ChromeHit::ResizeTopRight:
            return SDL_HITTEST_RESIZE_TOPRIGHT;
        case ui::ChromeHit::ResizeRight:
            return SDL_HITTEST_RESIZE_RIGHT;
        case ui::ChromeHit::ResizeBottomRight:
            return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
        case ui::ChromeHit::ResizeBottom:
            return SDL_HITTEST_RESIZE_BOTTOM;
        case ui::ChromeHit::ResizeBottomLeft:
            return SDL_HITTEST_RESIZE_BOTTOMLEFT;
        case ui::ChromeHit::ResizeLeft:
            return SDL_HITTEST_RESIZE_LEFT;
    }
    return SDL_HITTEST_NORMAL;
}

// Writes what was just rendered to `path` as a PNG.
bool writeShot(SDL_Window* window, const char* path) {
    int fw, fh;
    SDL_GetWindowSizeInPixels(window, &fw, &fh);
    std::vector<unsigned char> px((size_t)fw * fh * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, fw, fh, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    stbi_flip_vertically_on_write(1);
    for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
    if (!stbi_write_png(path, fw, fh, 4, px.data(), fw * 4)) {
        std::fprintf(stderr, "failed to write %s\n", path);
        return false;
    }
    std::printf("wrote %s (%dx%d)\n", path, fw, fh);
    return true;
}

// First *.scene directly inside `project`, by name, or empty if none.
// The directory holding the executable. A packaged editor ships assets/,
// examples/, redux/ and engine/ next to itself.
std::filesystem::path baseDir() {
    const char* b = SDL_GetBasePath();  // owned by SDL
    if (!b) return {};
    return std::filesystem::path(reinterpret_cast<const char8_t*>(b));
}

// `rel` under the executable's directory when the package carries it, else
// the source-tree path compiled in for development builds.
std::string resourceDir(const char* rel, const char* compiled) {
    std::error_code ec;
    std::filesystem::path p = baseDir() / rel;
    if (std::filesystem::is_directory(p, ec)) {
        std::u8string u = p.u8string();
        return std::string(u.begin(), u.end());
    }
    return compiled;
}

// Loads the scene named on the command line, or the bundled example. Errors
// are reported and leave an empty scene open.
void openDocument(editor::Document& doc, const Args& args) {
    bool bundled = !args.project;
    std::filesystem::path project =
        bundled ? std::filesystem::path(reinterpret_cast<const char8_t*>(
                      resourceDir("examples/courtyard", SPLASHEDIT_EXAMPLE_DIR).c_str()))
                : std::filesystem::path(std::u8string(args.project, args.project + std::strlen(args.project)));
    std::filesystem::path scene =
        args.scene ? std::filesystem::path(std::u8string(args.scene, args.scene + std::strlen(args.scene)))
                   : editor::projectStartScene(project);
    if (scene.empty()) {
        std::fprintf(stderr, "no .scene file in %s; opening an empty scene\n",
                     reinterpret_cast<const char*>(project.u8string().c_str()));
        doc.load(project, "untitled.scene");
        return;
    }
    if (auto err = doc.load(project, scene)) {
        std::fprintf(stderr, "could not load %s: %s; opening an empty scene\n",
                     reinterpret_cast<const char*>((project / scene).u8string().c_str()), err->c_str());
        return;
    }
    const char* select = args.select ? args.select : bundled && !args.scene ? "Crate" : nullptr;
    if (select && !doc.selectByName(select)) std::fprintf(stderr, "no object named '%s' in the scene\n", select);
}

}  // namespace app::detail
