#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "app/internal.hh"
#include "project_file.hh"
#include "ui/ui_scale.hh"

namespace app::detail {

namespace {

// "ctrl+shift+z", "delete", "f2", "w", "enter", "escape", "up", "down", "left", "right", "[", "]".
bool parseKey(const char* spec, Action& a) {
    std::string s = spec;
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    size_t plus;
    while ((plus = s.find('+')) != std::string::npos) {
        std::string mod = s.substr(0, plus);
        if (mod == "ctrl")
            a.ctrl = true;
        else if (mod == "shift")
            a.shift = true;
        else if (mod == "alt")
            a.alt = true;
        else
            return false;
        s = s.substr(plus + 1);
    }
    if (s.size() == 1 && s[0] >= 'a' && s[0] <= 'z')
        a.key = (ImGuiKey)(ImGuiKey_A + (s[0] - 'a'));
    else if (s.size() == 2 && s[0] == 'f' && s[1] >= '1' && s[1] <= '9')
        a.key = (ImGuiKey)(ImGuiKey_F1 + (s[1] - '1'));
    else if (s == "delete")
        a.key = ImGuiKey_Delete;
    else if (s == "enter")
        a.key = ImGuiKey_Enter;
    else if (s == "escape")
        a.key = ImGuiKey_Escape;
    else if (s == "backspace")
        a.key = ImGuiKey_Backspace;
    else if (s == "up")
        a.key = ImGuiKey_UpArrow;
    else if (s == "down")
        a.key = ImGuiKey_DownArrow;
    else if (s == "left")
        a.key = ImGuiKey_LeftArrow;
    else if (s == "right")
        a.key = ImGuiKey_RightArrow;
    else if (s == "home")
        a.key = ImGuiKey_Home;
    else if (s == "end")
        a.key = ImGuiKey_End;
    else if (s == "tab")
        a.key = ImGuiKey_Tab;
    else if (s == "[")
        a.key = ImGuiKey_LeftBracket;
    else if (s == "]")
        a.key = ImGuiKey_RightBracket;
    else if (s == "ctrl")
        a.key = ImGuiKey_LeftCtrl, a.ctrl = true;
    else if (s == "shift")
        a.key = ImGuiKey_LeftShift, a.shift = true;
    else if (s == "alt")
        a.key = ImGuiKey_LeftAlt, a.alt = true;
    else if (s.size() == 1 && s[0] >= '0' && s[0] <= '9')
        a.key = (ImGuiKey)(ImGuiKey_0 + (s[0] - '0'));
    else if (s == "=")
        a.key = ImGuiKey_Equal;
    else if (s == "-")
        a.key = ImGuiKey_Minus;
    else if (s == "space")
        a.key = ImGuiKey_Space;
    else
        return false;
    return true;
}

// "@name", "@name,dx,dy" or "@name,dx,dy,button": a control by name, an
// offset from its centre, and the mouse button (0 left, 1 right, 2 middle).
void parseTarget(const char* spec, Action& a) {
    std::string s = spec + 1;
    const size_t comma = s.find(',');
    if (comma != std::string::npos) std::sscanf(s.c_str() + comma + 1, "%f,%f,%d", &a.dx, &a.dy, &a.button);
    a.target = s.substr(0, comma);
}

}  // namespace

// Frames an action takes, including a short gap after it.
int actionFrames(const Action& a) {
    switch (a.kind) {
        case Action::Click:
            return 6;
        case Action::DoubleClick:
            return 8;
        case Action::Drag:
            return 20;
        case Action::Wait:
            return a.waitFrames;
        case Action::Move:
            return 14;
        case Action::Shot:
            return 1;
        case Action::WaitImport:
            return 2;
        case Action::WaitExport:
            return 2;
        case Action::WaitPlay:
            return 2;
        case Action::WaitStop:
            return 2;
        default:
            return 4;
    }
}

// A scripted pointer at x,y in UI coordinates, posted in window coordinates
// like a real one so it takes the same path through scaleQueuedMouse.
void postMousePos(ImGuiIO& io, float x, float y) {
    const float c = g_uiScale;
    const float wx = ui::scriptedWindowCoord(x, c), wy = ui::scriptedWindowCoord(y, c);
    if (c != 1) {
        // ImGui drops a position equal to the last one it has, comparing the
        // window coordinate with a UI one; step aside first so this one lands.
        ImVec2 last = io.MousePos;
        const ImGuiContext& g = *io.Ctx;
        for (int i = g.InputEventsQueue.Size - 1; i >= 0; --i)
            if (g.InputEventsQueue[i].Type == ImGuiInputEventType_MousePos) {
                last = ImVec2(g.InputEventsQueue[i].MousePos.PosX, g.InputEventsQueue[i].MousePos.PosY);
                break;
            }
        if (last.x == wx && last.y == wy) io.AddMousePosEvent(wx + 1, wy);
    }
    io.AddMousePosEvent(wx, wy);
}

// Feeds frame `f` (counted from the action's first frame) of `a` to ImGui.
void playAction(ImGuiIO& io, const Action& a, int f) {
    switch (a.kind) {
        case Action::Click:
            if (f == 0) postMousePos(io, a.x0, a.y0);
            if (f == 1) io.AddMouseButtonEvent(a.button, true);
            if (f == 2) io.AddMouseButtonEvent(a.button, false);
            break;
        case Action::DoubleClick:
            if (f == 0) postMousePos(io, a.x0, a.y0);
            if (f == 1 || f == 3) io.AddMouseButtonEvent(0, true);
            if (f == 2 || f == 4) io.AddMouseButtonEvent(0, false);
            break;
        case Action::Drag: {
            const int steps = 12;
            if (f == 0) postMousePos(io, a.x0, a.y0);
            if (f == 1) io.AddMouseButtonEvent(a.button, true);
            if (f >= 2 && f < 2 + steps) {
                float t = (float)(f - 1) / steps;
                postMousePos(io, a.x0 + (a.x1 - a.x0) * t, a.y0 + (a.y1 - a.y0) * t);
            }
            if (f == 2 + steps && !a.hold) io.AddMouseButtonEvent(a.button, false);
            break;
        }
        case Action::Key:
            if (f == 0) {
                if (a.ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, true);
                if (a.shift) io.AddKeyEvent(ImGuiMod_Shift, true);
                if (a.alt) io.AddKeyEvent(ImGuiMod_Alt, true);
                io.AddKeyEvent(a.key, true);
            }
            if (f == 1) {
                io.AddKeyEvent(a.key, false);
                if (a.ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, false);
                if (a.shift) io.AddKeyEvent(ImGuiMod_Shift, false);
                if (a.alt) io.AddKeyEvent(ImGuiMod_Alt, false);
            }
            break;
        case Action::KeyDown:
        case Action::KeyUp:
            // A key (or modifier) pressed or let go, staying that way until the matching action.
            if (f == 0) {
                bool down = a.kind == Action::KeyDown;
                if (a.ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, down);
                if (a.shift) io.AddKeyEvent(ImGuiMod_Shift, down);
                if (a.alt) io.AddKeyEvent(ImGuiMod_Alt, down);
                io.AddKeyEvent(a.key, down);
            }
            break;
        case Action::MouseDown:
            if (f == 0) postMousePos(io, a.x0, a.y0);
            if (f == 1) io.AddMouseButtonEvent(a.button, true);
            break;
        case Action::MouseUp:
            if (f == 0) io.AddMouseButtonEvent(a.button, false);
            break;
        case Action::Move: {
            // From wherever the mouse is to (x1, y1), in 12 steps.
            const int steps = 12;
            if (f >= 1 && f <= steps) {
                ImVec2 from = io.MousePos;
                float t = 1.0f / (steps - f + 1);
                postMousePos(io, from.x + (a.x1 - from.x) * t, from.y + (a.y1 - from.y) * t);
            }
            break;
        }
        case Action::Wheel:
            if (f == 0) postMousePos(io, a.x0, a.y0);
            if (f == 1) io.AddMouseWheelEvent(0, a.wheel);
            break;
        case Action::Text:
            if (f == 0) io.AddInputCharactersUTF8(a.text.c_str());
            break;
        case Action::Maximize:
            if (f == 0) SDL_MaximizeWindow(SDL_GL_GetCurrentWindow());
            break;
        case Action::CloseWindow:
            // As the window's close button: the OS asks, the loop below answers.
            if (f == 0) {
                if (SDL_Window* w = g_panels[size_t(a.panel)].win) {
                    SDL_Event e{};
                    e.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
                    e.window.windowID = SDL_GetWindowID(w);
                    e.window.timestamp = SDL_GetTicksNS();
                    SDL_PushEvent(&e);
                } else {
                    std::fprintf(stderr, "--close-window %s: no such window open\n", a.text.c_str());
                }
            }
            break;
        case Action::FocusWindow:
            if (f == 0) {
                SDL_Window* w = a.panel < 0 ? SDL_GL_GetCurrentWindow() : g_panels[size_t(a.panel)].win;
                if (!w)
                    std::fprintf(stderr, "--focus-window %s: no such window open\n", a.text.c_str());
                else if (!SDL_RaiseWindow(w))
                    std::fprintf(stderr, "--focus-window %s: %s\n", a.text.c_str(), SDL_GetError());
                else if (SDL_Window* from = g_scriptFocus ? g_scriptFocus : SDL_GetKeyboardFocus(); from != w) {
                    // Without a window manager (xvfb) a raise moves no focus: post the events one would.
                    SDL_Event e{};
                    e.window.timestamp = SDL_GetTicksNS();
                    if (from) {
                        e.type = SDL_EVENT_WINDOW_FOCUS_LOST;
                        e.window.windowID = SDL_GetWindowID(from);
                        SDL_PushEvent(&e);
                    }
                    e.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
                    e.window.windowID = SDL_GetWindowID(w);
                    SDL_PushEvent(&e);
                    g_scriptFocus = w;
                }
            }
            break;
        case Action::Restore:
            if (f == 0) SDL_RestoreWindow(SDL_GL_GetCurrentWindow());
            break;
        case Action::HitTest:
            // What a press at x,y (UI coordinates) would hit, as the OS would ask.
            if (f == 0) {
                SDL_Window* win = SDL_GL_GetCurrentWindow();
                const SDL_Point p{(int)std::floor(ui::toWindow(a.x0, g_uiScale)),
                                  (int)std::floor(ui::toWindow(a.y0, g_uiScale))};
                static const char* names[] = {
                    "normal",       "draggable",          "resize-topleft", "resize-top",        "resize-topright",
                    "resize-right", "resize-bottomright", "resize-bottom",  "resize-bottomleft", "resize-left"};
                const SDL_HitTestResult r = hitTest(win, &p, nullptr);
                const int i = (int)r;
                std::printf("hittest: %d,%d %s maximized=%d window=%d,%d\n", (int)a.x0, (int)a.y0,
                            i >= 0 && i < (int)(sizeof names / sizeof *names) ? names[i] : "?",
                            (SDL_GetWindowFlags(win) & SDL_WINDOW_MAXIMIZED) ? 1 : 0, p.x, p.y);
                std::fflush(stdout);
            }
            break;
        case Action::CopyFile:
            // Another program writing a file the editor has open.
            if (f == 0) {
                std::error_code ec;
                std::filesystem::copy_file(a.text, a.text2, std::filesystem::copy_options::overwrite_existing, ec);
                if (ec) std::fprintf(stderr, "--copy-file: %s\n", ec.message().c_str());
            }
            break;
        case Action::DeleteFile:
            // Another program deleting a file the editor has open.
            if (f == 0) {
                std::error_code ec;
                if (!std::filesystem::remove(a.text, ec))
                    std::fprintf(stderr, "--delete-file: %s\n", ec ? ec.message().c_str() : "no such file");
            }
            break;
        case Action::Wait:
        case Action::Drop:  // the loop below hands these to the editor
        case Action::Shot:
        case Action::WaitImport:
        case Action::WaitExport:
        case Action::WaitPlay:
        case Action::WaitStop:
            break;
    }
}

Args parse(int argc, char** argv) {
    Args a;
    // --in: the panel for the next action, and how many actions there were then.
    int pendingPanel = -1;
    size_t pendingAt = 0;
    const auto applyIn = [&] {
        if (pendingPanel < 0 || a.actions.size() <= pendingAt) return;
        Action& act = a.actions[pendingAt];
        if (act.kind != Action::CloseWindow && act.kind != Action::FocusWindow) act.panel = pendingPanel;
        pendingPanel = -1;
    };
    for (int i = 1; i < argc; ++i) {
        applyIn();
        auto next = [&] { return i + 1 < argc ? argv[++i] : ""; };
        if (!std::strcmp(argv[i], "--screenshot"))
            a.screenshot = next();
        else if (!std::strcmp(argv[i], "--size"))
            a.sized = std::sscanf(next(), "%dx%d", &a.width, &a.height) == 2;
        else if (!std::strcmp(argv[i], "--ui-scale")) {
            const char* v = next();
            if (!ui::parseUiScale(v, a.uiScale))
                std::fprintf(stderr, "--ui-scale %s: want a number from 0.5 to 4; using the display's scale\n", v);
        } else if (!std::strcmp(argv[i], "--mouse"))
            std::sscanf(next(), "%f,%f", &a.mouseX, &a.mouseY);
        else if (!std::strcmp(argv[i], "--drag-over"))
            std::sscanf(next(), "%f,%f", &a.dragX, &a.dragY);
        else if (!std::strcmp(argv[i], "--drop")) {
            std::string v = next();
            size_t at = v.rfind('@');
            if (at == std::string::npos || std::sscanf(v.c_str() + at + 1, "%f,%f", &a.dropX, &a.dropY) != 2) {
                std::fprintf(stderr, "--drop wants <file>@x,y\n");
                std::exit(2);
            }
            a.dropFile = v.substr(0, at);
        } else if (!std::strcmp(argv[i], "--frames"))
            a.frames = std::atoi(next());
        else if (!std::strcmp(argv[i], "--shot-at"))
            a.shotAt = std::atoi(next());
        else if (!std::strcmp(argv[i], "--clean"))
            a.viewMode = 1;
        else if (!std::strcmp(argv[i], "--no-overlays"))
            a.overlays = false;
        else if (!std::strcmp(argv[i], "--no-cull"))
            a.cullBack = false;
        else if (!std::strcmp(argv[i], "--wireframe"))
            a.wireframe = true;
        else if (!std::strcmp(argv[i], "--project"))
            a.project = next();
        else if (!std::strcmp(argv[i], "--scene"))
            a.scene = next();
        else if (!std::strcmp(argv[i], "--select"))
            a.select = next();
        else if (!std::strcmp(argv[i], "--timeline"))
            a.timeline = next();
        else if (!std::strcmp(argv[i], "--frame"))
            a.frame = next();
        else if (!std::strcmp(argv[i], "--ui"))
            a.ui = true;
        else if (!std::strcmp(argv[i], "--export-to"))
            a.exportTo = next();
        else if (!std::strcmp(argv[i], "--export-player-to"))
            a.playerTo = next();
        else if (!std::strcmp(argv[i], "--export-web-to"))
            a.webTo = next();
        else if (!std::strcmp(argv[i], "--export-web-link-to"))
            a.webLinkTo = next();
        else if (!std::strcmp(argv[i], "--play-settings"))
            a.playSettings = next();
        else if (!std::strcmp(argv[i], "--recent-projects"))
            a.recentProjects = next();
        else if (!std::strcmp(argv[i], "--prefs-dir"))
            a.prefsDir = next();
        else if (!std::strcmp(argv[i], "--click") || !std::strcmp(argv[i], "--dblclick")) {
            Action act(!std::strcmp(argv[i], "--click") ? Action::Click : Action::DoubleClick);
            const char* v = next();
            if (v[0] == '@')
                parseTarget(v, act);
            else
                std::sscanf(v, "%f,%f,%d", &act.x0, &act.y0, &act.button);
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--click-import-cancel")) {
            // Clicks the status bar's import Cancel where it is when the click starts
            // (it moves with the budget meters beside it); nowhere when it is not shown.
            Action act(Action::Click);
            act.importCancel = true;
            act.x0 = act.y0 = -1;
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--drag") || !std::strcmp(argv[i], "--drag-hold")) {
            Action act(Action::Drag);
            act.hold = !std::strcmp(argv[i], "--drag-hold");
            const char* v = next();
            if (v[0] == '@') {
                std::string s = v + 1;
                const size_t comma = s.find(',');
                if (comma != std::string::npos)
                    std::sscanf(s.c_str() + comma + 1, "%f,%f,%f,%f", &act.dx, &act.dy, &act.dx1, &act.dy1);
                act.target = s.substr(0, comma);
            } else {
                std::sscanf(v, "%f,%f,%f,%f,%d", &act.x0, &act.y0, &act.x1, &act.y1, &act.button);
            }
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--drag-into")) {
            // --drag-into <panel> @from[,dx,dy] @to[,dx,dy]: pressed on a main
            // window control, let go over one of that panel's own window's (#345).
            Action act(Action::Drag);
            const char* v = next();
            act.endPanel = panelByName(v);
            if (act.endPanel < 0) {
                std::fprintf(stderr, "--drag-into wants %s\n", panelNames().c_str());
                std::exit(2);
            }
            const char* from = next();
            const char* to = next();
            if (from[0] != '@' || to[0] != '@') {
                std::fprintf(stderr, "--drag-into %s: wants @from[,dx,dy] @to[,dx,dy]\n", v);
                std::exit(2);
            }
            parseTarget(from, act);
            Action end(Action::Drag);
            parseTarget(to, end);
            act.endTarget = end.target, act.ex = end.dx, act.ey = end.dy;
            act.button = 0;
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--wheel")) {
            Action act(Action::Wheel);
            std::sscanf(next(), "%f,%f,%f", &act.x0, &act.y0, &act.wheel);
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--key")) {
            Action act(Action::Key);
            const char* spec = next();
            if (parseKey(spec, act))
                a.actions.push_back(act);
            else
                std::fprintf(stderr, "unknown key '%s'\n", spec);
        } else if (!std::strcmp(argv[i], "--keydown") || !std::strcmp(argv[i], "--keyup")) {
            // Holds a key ("w", "shift", "alt+...") until --keyup of the same spec.
            Action act(!std::strcmp(argv[i], "--keydown") ? Action::KeyDown : Action::KeyUp);
            const char* spec = next();
            if (parseKey(spec, act))
                a.actions.push_back(act);
            else
                std::fprintf(stderr, "unknown key '%s'\n", spec);
        } else if (!std::strcmp(argv[i], "--mousedown")) {
            Action act(Action::MouseDown);
            const char* v = next();
            if (v[0] == '@')
                parseTarget(v, act);
            else
                std::sscanf(v, "%f,%f,%d", &act.x0, &act.y0, &act.button);
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--mouseup")) {
            Action act(Action::MouseUp);
            act.button = std::atoi(next());
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--move")) {
            Action act(Action::Move);
            const char* v = next();
            if (v[0] == '@')
                parseTarget(v, act);
            else
                std::sscanf(v, "%f,%f", &act.x1, &act.y1);
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--wait")) {
            // Idle frames before the next action (lets the background export finish).
            Action act(Action::Wait);
            act.waitFrames = std::atoi(next());
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--drop-now")) {
            // --drop-now <file>@x,y: releases a file there at this point of the script;
            // <file>@@name[,dx,dy] on the control ui::nameRect() named.
            Action act(Action::Drop);
            std::string v = next();
            const size_t named = v.find("@@");
            if (named != std::string::npos) {
                parseTarget(v.c_str() + named + 1, act);
                act.text = v.substr(0, named);
                a.actions.push_back(act);
                continue;
            }
            size_t at = v.rfind('@');
            if (at == std::string::npos || std::sscanf(v.c_str() + at + 1, "%f,%f", &act.x0, &act.y0) != 2) {
                std::fprintf(stderr, "--drop-now wants <file>@x,y\n");
                std::exit(2);
            }
            act.text = v.substr(0, at);
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--shot")) {
            // --shot <file.png>: a screenshot at this point of the script, as well as the one at the end.
            Action act(Action::Shot);
            act.text = next();
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--wait-export")) {
            // Holds the script here until the live export has caught up with the scene, up to 90 s.
            a.actions.push_back(Action(Action::WaitExport));
        } else if (!std::strcmp(argv[i], "--scroll-to")) {
            // --scroll-to @name: wheels the panel the control lies across (a named
            // "<x>.panel" rect: the scene or object inspector) until the control is
            // inside it, then goes on; up to 90 s, or until the panel scrolls no further.
            Action act(Action::ScrollTo);
            const char* v = next();
            if (v[0] != '@') {
                std::fprintf(stderr, "--scroll-to wants @name\n");
                std::exit(2);
            }
            parseTarget(v, act);
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--wait-play")) {
            // Holds the script here while a Play, Run on hardware or Export build, or a licence preview, is running, up
            // to 90 s.
            a.actions.push_back(Action(Action::WaitPlay));
        } else if (!std::strcmp(argv[i], "--wait-stop")) {
            // Holds the script here while a Play runs and its game is not stopped at a Lua breakpoint, up to 90 s.
            a.actions.push_back(Action(Action::WaitStop));
        } else if (!std::strcmp(argv[i], "--wait-import")) {
            // Holds the script here while a model import is running (in the background), up to 90 s.
            a.actions.push_back(Action(Action::WaitImport));
        } else if (!std::strcmp(argv[i], "--maximize")) {
            a.actions.push_back(Action(Action::Maximize));
        } else if (!std::strcmp(argv[i], "--assume-maximized")) {
            a.assumeMaximized = true;
        } else if (!std::strcmp(argv[i], "--restore")) {
            a.actions.push_back(Action(Action::Restore));
        } else if (!std::strcmp(argv[i], "--hittest")) {
            // --hittest x,y: prints `hittest: x,y <result> maximized=<0|1>`.
            Action act(Action::HitTest);
            std::sscanf(next(), "%f,%f", &act.x0, &act.y0);
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--copy-file")) {
            // --copy-file <from>@<to>: copies over <to> at this point of the run.
            Action act(Action::CopyFile);
            std::string v = next();
            size_t at = v.rfind('@');
            if (at == std::string::npos) {
                std::fprintf(stderr, "--copy-file wants <from>@<to>\n");
                std::exit(2);
            }
            act.text = v.substr(0, at);
            act.text2 = v.substr(at + 1);
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--delete-file")) {
            // --delete-file <path>: deletes it at this point of the run.
            Action act(Action::DeleteFile);
            act.text = next();
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--text")) {
            Action act(Action::Text);
            act.text = next();
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--pad")) {
            // Holds one button of a virtual gamepad ("a", "start", "dpad_up", ...) for the whole run.
            const char* spec = next();
            a.padButton = SDL_GetGamepadButtonFromString(spec);
            if (a.padButton == SDL_GAMEPAD_BUTTON_INVALID) std::fprintf(stderr, "unknown gamepad button '%s'\n", spec);
        } else if (!std::strcmp(argv[i], "--in")) {
            // --in <panel>: the next action's input goes to that panel's own window.
            const char* v = next();
            pendingPanel = panelByName(v);
            pendingAt = a.actions.size();
            if (pendingPanel < 0) {
                std::fprintf(stderr, "--in wants %s\n", panelNames().c_str());
                std::exit(2);
            }
            continue;
        } else if (!std::strcmp(argv[i], "--close-window") || !std::strcmp(argv[i], "--focus-window")) {
            // --close-window <panel>: the OS asks that panel's own window to close (its close button).
            // --focus-window <panel|main>: that window takes the keyboard, as a click on it would.
            Action act(!std::strcmp(argv[i], "--close-window") ? Action::CloseWindow : Action::FocusWindow);
            act.text = next();
            if (act.text != "main" || act.kind == Action::CloseWindow) {
                act.panel = panelByName(act.text);
                if (act.panel < 0) {
                    std::fprintf(stderr, "%s wants %s%s\n", argv[i], panelNames().c_str(),
                                 act.kind == Action::FocusWindow ? " or main" : "");
                    std::exit(2);
                }
            }
            a.actions.push_back(act);
        } else if (!std::strcmp(argv[i], "--splash")) {
            // Screenshot runs skip the startup splash unless asked; it plays silent there.
            a.splash = true;
        } else if (!std::strcmp(argv[i], "--ctrl-held")) {
            // Holds Ctrl down for the whole run (Ctrl-snapping while dragging, Ctrl-click).
            a.ctrlHeld = true;
            continue;  // takes no action, so a --in before it still names the next one
        } else if (argv[i][0] != '-') {
            // A project file, a scene or a project folder, as the desktop opens one.
            a.open = argv[i];
        }
    }
    applyIn();
    return a;
}

void applyOpen(Args& a) {
    if (a.open.empty() || a.project) return;
    std::error_code ec;
    std::filesystem::path p =
        std::filesystem::absolute(std::filesystem::path(std::u8string(a.open.begin(), a.open.end())), ec)
            .lexically_normal();
    if (!p.has_filename()) p = p.parent_path();  // a trailing separator
    const auto text = [](const std::filesystem::path& v) {
        const std::u8string u = v.u8string();
        return std::string(u.begin(), u.end());
    };
    const bool scene = p.extension() == ".scene", project = p.extension() == splash::kProjectExtension;
    if (!scene && !project && !std::filesystem::is_directory(p, ec)) {
        std::fprintf(stderr, "%s is not a project, a scene or a project's folder\n", a.open.c_str());
        return;
    }
    const std::filesystem::path root = scene ? splash::projectRootOf(p) : project ? p.parent_path() : p;
    if (scene && !a.scene) {
        a.openScene = text(p.lexically_relative(root));
        a.scene = a.openScene.c_str();
    }
    a.open = text(root);
    a.project = a.open.c_str();
}

}  // namespace app::detail
