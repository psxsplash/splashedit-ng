#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <initializer_list>
#include <iterator>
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

using play_detail::fromUtf8;
using play_detail::utf8;

// Drops the first of `suffixes` that `stem` ends with (and is more than).
static void dropSuffix(std::string& stem, std::initializer_list<const char*> suffixes) {
    for (const char* suffix : suffixes) {
        const std::string sfx = suffix;
        if (stem.size() > sfx.size() && stem.compare(stem.size() - sfx.size(), sfx.size(), sfx) == 0) {
            stem.resize(stem.size() - sfx.size());
            return;
        }
    }
}

fs::path overlayEngine(const fs::path& engine, bool perf, bool rooms, bool nologo) {
    if ((!perf && !rooms && !nologo) || engine.empty()) return engine;
    // A variant picked as the psxsplash build names the same family as the plain build.
    std::string stem = utf8(engine.stem());
    const std::string plain = stem;
    dropSuffix(stem, {"-nologo"});
    dropSuffix(stem, {"-perf-rooms", "-perf", "-rooms"});
    std::string want = stem;
    if (perf && rooms)
        want += "-perf-rooms";
    else if (perf)
        want += "-perf";
    else if (rooms)
        want += "-rooms";
    if (nologo) want += "-nologo";
    if (want == plain) return engine;
    fs::path name = fromUtf8(want);
    name += engine.extension();
    return engine.parent_path() / name;
}

fs::path profilerEngine(const fs::path& engine) {
    if (engine.empty()) return engine;
    std::string stem = utf8(engine.stem());
    dropSuffix(stem, {"-nologo"});
    dropSuffix(stem, {"-perf-rooms", "-perf", "-rooms", "-profiler"});
    fs::path name = fromUtf8(stem + "-profiler");
    name += engine.extension();
    return engine.parent_path() / name;
}

fs::path discEngine(const fs::path& disc, bool nologo) {
    if (!nologo || disc.empty()) return disc;
    std::string stem = utf8(disc.stem());
    const std::string plain = stem;
    dropSuffix(stem, {"-nologo"});
    if (nologo) stem += "-nologo";
    if (stem == plain) return disc;
    fs::path name = fromUtf8(stem);
    name += disc.extension();
    return disc.parent_path() / name;
}

// `nologo` when it is there, else `logo`, saying so in `note`.
static fs::path logoFallback(const fs::path& logo, const fs::path& nologo, const char* what, std::string* note) {
    std::error_code ec;
    if (fs::is_regular_file(nologo, ec)) return nologo;
    if (note)
        *note = std::string(what) + " without the boot logo not found: " + utf8(nologo) + ". Booting " +
                utf8(logo.filename()) + " instead, so the boot logo plays.";
    return logo;
}

fs::path engineFor(const PlayTools& t, std::string* note) {
    if (note) note->clear();
    const fs::path logo = overlayEngine(t.psxsplash, t.overlayPerf, t.overlayRooms);
    if (t.bootLogo || logo.empty()) return logo;
    return logoFallback(logo, overlayEngine(t.psxsplash, t.overlayPerf, t.overlayRooms, true), "The psxsplash build",
                        note);
}

fs::path discEngineFor(const fs::path& disc, bool bootLogo, std::string* note) {
    if (note) note->clear();
    const fs::path logo = discEngine(disc, false);
    if (bootLogo || logo.empty()) return logo;
    return logoFallback(logo, discEngine(disc, true), "The psxsplash disc build", note);
}

std::string engineLoaderNote(const splash::EngineInfo& info, const fs::path& exe, bool disc) {
    if (!disc && info.kind == splash::EngineKind::Cdrom)
        return utf8(exe.filename()) +
               " is the CD-ROM build of psxsplash (LOADER=cdrom). Play and Run on hardware "
               "load the scene over PCdrv, so it stops on the boot logo: use psxsplash.ps-exe from running xmake in "
               "psxsplash (or a make build without LOADER=cdrom).";
    if (disc && info.kind == splash::EngineKind::Pcdrv)
        return utf8(exe.filename()) +
               " is the PCdrv build of psxsplash. A disc image needs the CD-ROM build, "
               "psxsplash-cdrom.ps-exe from running xmake in psxsplash (or make LOADER=cdrom), or it stops on the boot "
               "logo.";
    return {};
}

std::string engineLoaderNote(const fs::path& exe, bool disc) {
    return engineLoaderNote(splash::engineInfo(exe), exe, disc);
}

const splash::EngineInfo& EngineInfoCache::get(const fs::path& exe) {
    std::error_code ec;
    const std::uintmax_t size = fs::file_size(exe, ec);
    const fs::file_time_type time = ec ? fs::file_time_type{} : fs::last_write_time(exe, ec);
    if (ec) {  // no file (yet): the defaults, and a fresh read once there is one
        m_valid = false;
        m_info = {};
        return m_info;
    }
    if (!m_valid || m_path != exe || m_size != size || m_time != time) {
        m_info = splash::engineInfo(exe);
        m_path = exe;
        m_size = size;
        m_time = time;
        m_valid = true;
    }
    return m_info;
}

bool hasPcdrvNet(const fs::path& file) {
    static const std::string needle = "probe:net";
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    // In pieces: a redux binary is tens of megabytes. Each piece keeps the
    // last bytes of the one before, so the name is found across a cut.
    std::string window;
    std::vector<char> buf(1 << 20);
    while (in) {
        in.read(buf.data(), std::streamsize(buf.size()));
        const std::streamsize got = in.gcount();
        if (got <= 0) break;
        window.append(buf.data(), size_t(got));
        if (window.find(needle) != std::string::npos) return true;
        if (window.size() >= needle.size()) window.erase(0, window.size() - (needle.size() - 1));
    }
    return false;
}

RelayWire relayWire(const PlayTools& t) {
    RelayWire w;
    const fs::path engine = engineFor(t);
    if (!splash::engineInfo(engine).pcdrvNet) return w;  // an engine from before the socket: SIO1, as always
    if (!hasPcdrvNet(t.redux)) {
        w.note = utf8(engine.filename()) + " can reach the relay over PCDRV tcp://, but " + utf8(t.redux.filename()) +
                 " has no -pcdrvnet, so the consoles link over SIO1 instead.";
        return w;
    }
    w.pcdrvNet = true;
    return w;
}

// "The psxsplash build", naming the overlays it is asked to have.
static std::string engineWhat(const PlayTools& t) {
    std::string s = "The psxsplash build";
    if (t.overlayPerf && t.overlayRooms)
        s += " with the performance and room debug overlays";
    else if (t.overlayPerf)
        s += " with the performance overlay";
    else if (t.overlayRooms)
        s += " with the room debug overlay";
    return s;
}

std::string engineVersionNote(const fs::path& engine, const fs::path& dir) {
    std::error_code ec;
    int pack = 0;
    for (const fs::directory_entry& e : fs::directory_iterator(dir, ec)) {
        const std::string name = utf8(e.path().filename());
        if (name.rfind("scene_", 0) != 0 || e.path().extension() != ".splashpack") continue;
        std::ifstream f(e.path(), std::ios::binary);
        unsigned char h[4] = {};
        if (f.read(reinterpret_cast<char*>(h), 4) && h[0] == 'S' && h[1] == 'P')
            pack = std::max(pack, h[2] | h[3] << 8);
    }
    if (pack == 0) return {};
    const std::optional<int> newest = splash::engineInfo(engine).newestSplashpack;
    const std::string name = utf8(engine.filename());
    const std::string packText = "splashpack v" + std::to_string(pack);
    if (!newest) {
        if (pack < 28) return {};
        return name + " predates the scene version check and may be older than this scene (" + packText +
               "). If the game shows nothing, update psxsplash.";
    }
    if (*newest >= pack) return {};
    return name + " reads scenes up to splashpack v" + std::to_string(*newest) + " and this one is " + packText +
           ": it will stop at boot. Update psxsplash.";
}

std::vector<std::string> missingTools(const PlayTools& t) {
    std::vector<std::string> out;
    std::error_code ec;
    auto need = [&](const fs::path& p, const char* what) {
        if (p.empty())
            out.push_back(std::string(what) + " is not set.");
        else if (!fs::is_regular_file(p, ec))
            out.push_back(std::string(what) + " not found: " + utf8(p));
    };
    need(t.redux, "pcsx-redux");
    if (t.psxsplash.empty())
        need(t.psxsplash, "The psxsplash build (.ps-exe)");
    else {
        const size_t before = out.size();
        need(engineFor(t), engineWhat(t).c_str());
        // A psxsplash built by hand: the overlay build is a separate file beside it.
        if (out.size() > before && (t.overlayPerf || t.overlayRooms))
            out.back() += std::string(". Running xmake in psxsplash builds it under that name (with make: build with") +
                          (t.overlayPerf ? " FPSOVERLAY=1 MEMOVERLAY=1 PROFILER=1" : "") +
                          (t.overlayRooms ? " ROOMDEBUG=1" : "") +
                          " and save it under that name), or turn the overlay off in the Build menu.";
    }
    if (!t.bios.empty() && !fs::is_regular_file(t.bios, ec)) out.push_back("BIOS not found: " + utf8(t.bios));
    return out;
}

std::vector<std::string> missingDiscTools(const PlayTools& t) {
    std::vector<std::string> out;
    std::error_code ec;
    if (t.disc.empty())
        out.push_back("The psxsplash disc build (.ps-exe) is not set.");
    else if (!fs::is_regular_file(t.disc, ec))
        out.push_back("The psxsplash disc build not found: " + utf8(t.disc));
    return out;
}

std::vector<std::string> missingHardwareTools(const PlayTools& t) {
    std::vector<std::string> out;
    std::error_code ec;
    if (t.psxsplash.empty())
        out.push_back("The psxsplash build (.ps-exe) is not set.");
    else if (!fs::is_regular_file(engineFor(t), ec))
        out.push_back(engineWhat(t) + " not found: " + utf8(engineFor(t)));
    if (t.port.empty()) out.push_back("No serial port is set.");
    return out;
}

}  // namespace editor
