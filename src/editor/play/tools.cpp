#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <sstream>
#include <string>
#include <system_error>

#include "disc.hh"
#include "editor/luadebug.hh"
#include "editor/play.hh"
#include "editor/play/internal.hh"
#include "editor/project.hh"
#include "editor/tv_preview.hh"
#include "scene.hh"

namespace fs = std::filesystem;

namespace editor {

namespace play_detail {

// Paths travel as UTF-8 std::string (settings file, UI, process arguments).
std::string utf8(const fs::path& p) {
    std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}
fs::path fromUtf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

}  // namespace play_detail

using play_detail::fromUtf8;
using play_detail::utf8;

const char* playDeviceName(PlayDevice d) {
    switch (d) {
        case PlayDevice::Analog:
            return "analog";
        case PlayDevice::Mouse:
            return "mouse";
        case PlayDevice::None:
            return "none";
        default:
            return "pad";
    }
}

// "a,b,c" split at the commas.
static std::vector<std::string> commaList(const std::string& v) {
    std::vector<std::string> out;
    size_t start = 0;
    for (;;) {
        const size_t c = v.find(',', start);
        out.push_back(v.substr(start, c == std::string::npos ? std::string::npos : c - start));
        if (c == std::string::npos) return out;
        start = c + 1;
    }
}

PlayTools loadPlayTools(const fs::path& file) {
    PlayTools t;
    std::ifstream in(file);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        fs::path p = fromUtf8(value);
        if (key == "redux")
            t.redux = p;
        else if (key == "reduxweb")
            t.reduxWeb = p;
        else if (key == "psxsplash")
            t.psxsplash = p;
        else if (key == "bios")
            t.bios = p;
        else if (key == "disc")
            t.disc = p;
        else if (key == "port")
            t.port = value;
        else if (key == "overlay_perf")
            t.overlayPerf = value == "1";
        else if (key == "overlay_rooms")
            t.overlayRooms = value == "1";
        else if (key == "boot_logo")
            t.bootLogo = value != "0";
        else if (key == "players") {
            char* end = nullptr;
            const long n = std::strtol(value.c_str(), &end, 10);
            t.players = value.empty() || *end ? 1 : int(std::clamp<long>(n, 1, kMaxPlayers));
        } else if (key == "relay")
            t.relay = value == "1";
        else if (key == "game_safe_area")
            t.safeArea = value == "1";
        else if (key == "game_aspect")
            t.tvAspect = value != "integer" && value != "square";  // square: before integer
        else if (key == "game_dither")
            t.dither = value != "0";
        else if (key == "game_wireframe")
            t.wireframe = value == "1";
        else if (key == "game_look")
            t.look = int(tv::lookFromName(value.c_str()));
        else if (key == "game_overlay")
            t.gameOverlay = std::max(0, gameOverlayFromName(value));
        else if (key == "game_crop")
            t.gameCrop = std::max(0, gameCropFromName(value));
        else if (key == "game_fps")
            t.gameFps = value == "1";
        else if (key == "ui_safe_area")
            t.uiSafeArea = value == "1";
        else if (key == "ui_borders")
            t.uiBorders = value != "0";
        else if (key == "ui_overlay")
            t.uiOverlay = value == "1" ? 1 : value == "2" ? 2 : 0;
        else if (key == "scale_lock")
            t.scaleLock = value == "1";
        else if (key == "snap_steps") {
            // move,turn,scale
            SnapSteps s;
            float* const to[3] = {&s.move, &s.turn, &s.scale};
            const std::vector<std::string> steps = commaList(value);
            for (size_t i = 0; i < steps.size() && i < 3; ++i) {
                std::istringstream number(steps[i]);
                if (float v; number >> v) *to[i] = v;
            }
            t.snapSteps = clampSnapSteps(s);
        } else if (key == "game_every_tab")
            t.gameEveryTab = value != "0";
        else if (key == "console_docked")
            t.consoleDocked = value == "1";
        else if (key == "dock_height") {
            std::istringstream number(value);
            if (float v; number >> v && v > 0) t.dockHeight = v;
        } else if (key == "tree_width" || key == "inspector_width") {
            std::istringstream number(value);
            if (float v; number >> v && v > 0) (key == "tree_width" ? t.treeWidth : t.inspectorWidth) = v;
        } else if (key == "play_devices") {
            const std::vector<std::string> names = commaList(value);
            for (size_t i = 0; i < names.size() && i < t.input.device.size(); ++i)
                for (PlayDevice d : {PlayDevice::Pad, PlayDevice::Analog, PlayDevice::Mouse, PlayDevice::None})
                    if (names[i] == playDeviceName(d)) t.input.device[i] = d;
        } else if (key == "multitap") {
            const std::vector<std::string> on = commaList(value);
            for (size_t i = 0; i < on.size() && i < 2; ++i) t.input.multitap[i] = on[i] == "1";
        } else
            for (int k = 0; k < kDetachPanels; ++k) {
                const std::string name = detachPanelName(DetachPanel(k));
                if (key == name + "_detached")
                    t.window(DetachPanel(k)).detached = value == "1";
                else if (key == name + "_window")
                    parseWindowRect(value, t.window(DetachPanel(k)).rect);
            }
    }
    return t;
}

bool savePlayTools(const fs::path& file, const PlayTools& t) {
    std::error_code ec;
    if (file.has_parent_path()) fs::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary);
    out << "redux=" << utf8(t.redux) << "\n"
        << "reduxweb=" << utf8(t.reduxWeb) << "\n"
        << "psxsplash=" << utf8(t.psxsplash) << "\n"
        << "bios=" << utf8(t.bios) << "\n"
        << "disc=" << utf8(t.disc) << "\n"
        << "port=" << t.port << "\n"
        << "overlay_perf=" << (t.overlayPerf ? 1 : 0) << "\n"
        << "overlay_rooms=" << (t.overlayRooms ? 1 : 0) << "\n"
        << "boot_logo=" << (t.bootLogo ? 1 : 0) << "\n"
        << "players=" << std::clamp(t.players, 1, kMaxPlayers) << "\n"
        << "relay=" << (t.relay ? 1 : 0) << "\n"
        << "game_safe_area=" << (t.safeArea ? 1 : 0) << "\n"
        << "game_aspect=" << (t.tvAspect ? "4:3" : "integer") << "\n"
        << "game_dither=" << (t.dither ? 1 : 0) << "\n"
        << "game_wireframe=" << (t.wireframe ? 1 : 0) << "\n"
        << "game_look=" << tv::lookName(tv::Look(std::clamp(t.look, 0, 2))) << "\n"
        << "game_overlay=" << gameOverlayName(t.gameOverlay) << "\n"
        << "game_crop=" << gameCropName(t.gameCrop) << "\n"
        << "game_fps=" << (t.gameFps ? 1 : 0) << "\n"
        << "ui_safe_area=" << (t.uiSafeArea ? 1 : 0) << "\n"
        << "ui_borders=" << (t.uiBorders ? 1 : 0) << "\n"
        << "ui_overlay=" << t.uiOverlay << "\n"
        << "scale_lock=" << (t.scaleLock ? 1 : 0) << "\n"
        << "snap_steps=" << t.snapSteps.move << "," << t.snapSteps.turn << "," << t.snapSteps.scale << "\n"
        << "game_every_tab=" << (t.gameEveryTab ? 1 : 0) << "\n"
        << "console_docked=" << (t.consoleDocked ? 1 : 0) << "\n"
        << "dock_height=" << t.dockHeight << "\n"
        << "tree_width=" << t.treeWidth << "\n"
        << "inspector_width=" << t.inspectorWidth << "\n";
    for (int k = 0; k < kDetachPanels; ++k)
        out << detachPanelName(DetachPanel(k)) << "_detached=" << (t.window(DetachPanel(k)).detached ? 1 : 0) << "\n";
    for (int k = 0; k < kDetachPanels; ++k)
        if (const WindowRect& r = t.window(DetachPanel(k)).rect; !r.empty())
            out << detachPanelName(DetachPanel(k)) << "_window=" << windowRectValue(r) << "\n";
    out << "play_devices=";
    for (size_t i = 0; i < t.input.device.size(); ++i) out << (i ? "," : "") << playDeviceName(t.input.device[i]);
    out << "\n"
        << "multitap=" << (t.input.multitap[0] ? 1 : 0) << "," << (t.input.multitap[1] ? 1 : 0) << "\n";
    return bool(out);
}

namespace {
const char* const kOverlayNames[] = {"over", "strip", "hover"};
const char* const kCropNames[] = {"none", "action", "title"};
}  // namespace

const char* gameOverlayName(int overlay) { return kOverlayNames[std::clamp(overlay, 0, 2)]; }
int gameOverlayFromName(const std::string& name) {
    for (int i = 0; i < 3; ++i)
        if (name == kOverlayNames[i]) return i;
    return -1;
}
const char* gameCropName(int crop) { return kCropNames[std::clamp(crop, 0, 2)]; }
int gameCropFromName(const std::string& name) {
    for (int i = 0; i < 3; ++i)
        if (name == kCropNames[i]) return i;
    return -1;
}

fs::path nextScreenshotPath(const fs::path& dir, const std::string& stem) {
    std::error_code ec;
    for (int n = 1;; ++n) {
        char num[16];
        std::snprintf(num, sizeof num, "_%03d.png", n);
        const fs::path p = dir / fromUtf8(stem + num);
        if (!fs::exists(p, ec)) return p;
    }
}

static void fromEnv(fs::path& p, const char* name) {
    if (!p.empty()) return;
    if (const char* v = std::getenv(name); v && *v) p = fromUtf8(v);
}

static fs::path onPath(const char* name) {
    const char* path = std::getenv("PATH");
    if (!path) return {};
#ifdef _WIN32
    const char sep = ';';
    const std::string exe = std::string(name) + ".exe";
#else
    const char sep = ':';
    const std::string exe = name;
#endif
    std::string all = path;
    for (size_t start = 0; start <= all.size();) {
        size_t end = all.find(sep, start);
        if (end == std::string::npos) end = all.size();
        if (end > start) {
            fs::path p = fromUtf8(all.substr(start, end - start)) / exe;
            std::error_code ec;
            if (fs::is_regular_file(p, ec)) return p;
        }
        start = end + 1;
    }
    return {};
}

static void fromBundle(fs::path& p, const fs::path& bundle, std::initializer_list<const char*> candidates) {
    if (!p.empty() || bundle.empty()) return;
    std::error_code ec;
    for (const char* c : candidates) {
        fs::path f = bundle / fromUtf8(c);
        if (fs::is_regular_file(f, ec)) {
            p = f;
            return;
        }
    }
}

// A saved path that no longer exists (an old build, a moved folder) must not
// hide the copy the package carries.
static void dropMissing(fs::path& p) {
    std::error_code ec;
    if (!p.empty() && !fs::is_regular_file(p, ec)) p.clear();
}

// On Windows pcsx-redux.exe only relaunches pcsx-redux.main through the shell and
// exits, so its pid never owns the display block and its output is lost. Run
// the real binary when it sits beside the launcher.
static void skipLauncher(fs::path& p) {
    std::error_code ec;
    if (p.filename() != "pcsx-redux.exe") return;
    fs::path main = p.parent_path() / "pcsx-redux.main";
    if (fs::is_regular_file(main, ec)) p = main;
}

PlayTools withDefaults(PlayTools t, const fs::path& bundle) {
    dropMissing(t.redux);
    dropMissing(t.psxsplash);
    dropMissing(t.disc);
    if (std::error_code ec; !t.reduxWeb.empty() && !fs::is_directory(t.reduxWeb, ec)) t.reduxWeb.clear();
    fromEnv(t.redux, "SPLASHEDIT_REDUX");
    fromEnv(t.reduxWeb, "SPLASHEDIT_REDUX_WEB");
    fromEnv(t.psxsplash, "SPLASHEDIT_PSXSPLASH");
    fromEnv(t.bios, "SPLASHEDIT_BIOS");
    fromEnv(t.disc, "SPLASHEDIT_DISC_ENGINE");
    if (t.port.empty())
        if (const char* v = std::getenv("SPLASHEDIT_PORT"); v && *v) t.port = v;
    fromBundle(t.redux, bundle,
               {"redux/pcsx-redux.exe", "redux/PCSX-Redux.app/Contents/MacOS/PCSX-Redux", "redux/pcsx-redux"});
    fromBundle(t.psxsplash, bundle, {"engine/psxsplash.ps-exe"});
    fromBundle(t.disc, bundle, {"engine/psxsplash-cdrom.ps-exe"});
    if (t.redux.empty()) t.redux = onPath("pcsx-redux");
    skipLauncher(t.redux);
    return t;
}

}  // namespace editor
