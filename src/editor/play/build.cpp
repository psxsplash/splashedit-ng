#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <map>
#include <optional>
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

static const char* const kSceneExts[] = {".splashpack", ".vram", ".spu", ".geo", ".loading"};

static std::string sceneStem(size_t i) { return "scene_" + std::to_string(i); }

static splash::ExportOptions playOptions(const fs::path& projectRoot) {
    splash::ExportOptions opt;
    opt.luaBytecode = true;
    // Line numbers and local names for the engine's Lua debugger, only while
    // the project has breakpoints: they about double the bytecode, in RAM too.
    opt.luaDebugInfo = !loadBreakpoints(projectRoot).empty();
    opt.vram = loadVramSettings(projectRoot);
    return opt;
}

static void removeSceneFiles(const fs::path& dir, size_t i) {
    std::error_code ec;
    for (const char* ext : kSceneExts) fs::remove(dir / (sceneStem(i) + ext), ec);
}

// What the running game gave away, from the pack it has; nothing when there is none.
static uint32_t unusedFeaturesOf(const fs::path& splashpack) {
    std::ifstream f(splashpack, std::ios::binary);
    unsigned char b[4] = {};
    f.seekg(splash::kHeaderUnusedFeatures);
    f.read(reinterpret_cast<char*>(b), sizeof b);
    return f ? b[0] | b[1] << 8 | b[2] << 16 | uint32_t(b[3]) << 24 : 0;
}

// Exports `scene` alone as dir/scene_<i>.*, removing that scene's old files
// first so a failed export leaves none of them to boot.
static splash::ExportResult exportScene(const splash::Scene& scene, const fs::path& projectRoot, const fs::path& dir,
                                        size_t i, std::optional<uint32_t> unused) {
    removeSceneFiles(dir, i);
    splash::ExportOptions opt = playOptions(projectRoot);
    opt.unusedFeatures = unused;
    return splash::exportBuild(
               {&scene}, projectRoot, [&](size_t) { return dir / (sceneStem(i) + ".splashpack"); }, opt)
        .front();
}

// dir/psxsplash.bin with the project's songs and sound banks; one that fails is a warning, and Play
// runs without it.
static std::string writeImage(const fs::path& projectRoot, const fs::path& dir, const splash::DiscSettings& ds,
                              const std::map<std::string, std::vector<uint8_t>>& banks, splash::ExportResult& r) {
    std::vector<std::string> left;
    std::vector<splash::DiscFile> more = splash::songFiles(projectRoot, ds.songs, left);
    for (const std::string& m : left) r.warnings.push_back(m + " (Play runs without it)");
    for (const auto& [file, data] : banks) more.push_back({"BANKS/" + file, data});
    return splash::writePcdrvImage(dir, size_t(-1), more);
}

static std::map<std::string, std::vector<uint8_t>> banksForPlay(const fs::path& projectRoot,
                                                                const splash::DiscSettings& ds,
                                                                splash::ExportResult& r) {
    std::vector<std::string> left;
    std::map<std::string, std::vector<uint8_t>> banks = splash::buildBankFiles(ds.banks, projectRoot, left);
    for (const std::string& m : left) r.warnings.push_back(m + " (Play runs without it)");
    return banks;
}

splash::ExportResult exportForPlay(const std::vector<const splash::Scene*>& scenes, const fs::path& projectRoot,
                                   const fs::path& dir, const std::vector<std::string>& names) {
    splash::ExportResult r;
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) {
        r.errors.push_back("Cannot create " + utf8(dir) + ": " + ec.message());
        return r;
    }
    // Stale files from an earlier play must not be booted if this export fails,
    // nor scenes the list no longer has be opened by Scene.Load.
    std::vector<fs::path> stale;
    for (const fs::directory_entry& e : fs::directory_iterator(dir, ec)) {
        const std::string name = utf8(e.path().filename());
        unsigned long n = 0;
        int used = 0;
        if (std::sscanf(name.c_str(), "scene_%lu%n", &n, &used) != 1 || n < scenes.size()) continue;
        const std::string ext = name.substr(size_t(used));
        for (const char* known : kSceneExts)
            if (ext == known) stale.push_back(e.path());
    }
    for (const fs::path& f : stale) fs::remove(f, ec);
    fs::remove(dir / "reload.flag", ec);
    fs::remove(dir / splash::kPcdrvImage, ec);
    // Scene 0's render buffers come out as the build's largest (exportBuild).
    for (size_t i = 0; i < scenes.size(); ++i) removeSceneFiles(dir, i);
    std::vector<splash::ExportResult> all = splash::exportBuild(
        scenes, projectRoot, [&](size_t i) { return dir / (sceneStem(i) + ".splashpack"); }, playOptions(projectRoot));
    const splash::DiscSettings ds = loadDiscSettings(projectRoot);
    const std::map<std::string, std::vector<uint8_t>> banks = banksForPlay(projectRoot, ds, r);
    for (size_t i = 0; i < scenes.size(); ++i) {
        const std::string tag = splash::sceneTag(i, scenes.size(), i < names.size() ? names[i] : std::string());
        splash::ExportResult& one = all[i];
        splash::checkPreloads(scenes[i]->settings.preloadBanks, banks, one.stats.spuEnd + one.stats.reverbBytes,
                              one.warnings);
        for (const std::string& m : one.errors) r.errors.push_back(tag + m);
        for (const std::string& m : one.warnings) r.warnings.push_back(tag + m);
        if (i == 0)
            r.stats = std::move(one.stats);
        else if (r.stats.luaDecimals.empty())
            r.stats.luaDecimals = one.stats.luaDecimals;
    }
    if (r.errors.empty()) {
        const std::string error = writeImage(projectRoot, dir, ds, banks, r);
        if (!error.empty()) r.errors.push_back(error);
    }
    return r;
}

splash::ExportResult exportForPlay(const splash::Scene& scene, const fs::path& projectRoot, const fs::path& dir) {
    return exportForPlay(std::vector<const splash::Scene*>{&scene}, projectRoot, dir);
}

std::vector<const splash::Scene*> BuildScenes::pointers() const {
    std::vector<const splash::Scene*> out;
    for (const splash::Scene& s : scenes) out.push_back(&s);
    return out;
}

BuildScenes loadBuildScenes(const fs::path& project, const std::vector<fs::path>& files, const fs::path& openFile,
                            const splash::Scene& open) {
    BuildScenes b;
    const fs::path openKey = openFile.lexically_normal();
    for (const fs::path& f : files) {
        b.names.push_back(utf8(f.stem()));
        if (f.lexically_normal() == openKey) {
            b.scenes.push_back(open);
            continue;
        }
        try {
            b.scenes.push_back(splash::loadScene(project / f));
        } catch (const std::exception& e) {
            b.scenes.emplace_back();
            b.errors.push_back("Cannot load " + utf8(f) + ": " + e.what());
        }
    }
    return b;
}

BuildReport buildReport(const std::string& what, size_t scenes, const splash::ExportResult& build,
                        const std::optional<std::string>& openTag, const splash::ExportResult* live) {
    BuildReport r;
    r.what = what;
    r.scenes = scenes;
    // A message about the open scene that its live export also lists is shown once, there.
    auto listed = [&](const std::string& m, const std::vector<std::string>& in) {
        if (!openTag || !live || m.compare(0, openTag->size(), *openTag) != 0) return false;
        const std::string bare = m.substr(openTag->size());
        for (const std::string& l : in)
            if (l == bare) return true;
        return false;
    };
    for (const std::string& m : build.errors)
        if (!listed(m, live ? live->errors : std::vector<std::string>())) r.errors.push_back(m);
    for (const std::string& m : build.warnings)
        if (!listed(m, live ? live->warnings : std::vector<std::string>())) r.warnings.push_back(m);
    return r;
}

std::string buildFailure(const std::string& what, const splash::ExportResult& build) {
    if (build.errors.empty()) return std::string();
    if (build.errors.size() == 1) return what + ": " + build.errors.front();
    return what + ", " + std::to_string(build.errors.size()) + " errors: " + build.errors.front();
}

bool parseRenderPeak(const std::string& line, RenderPeak* out) {
    const char* tag = "psxsplash: render peak depth ";
    size_t at = line.find(tag);
    if (at == std::string::npos) return false;
    RenderPeak p;
    if (std::sscanf(line.c_str() + at + std::strlen(tag), "%d of %u, bump %u of %u", &p.depth, &p.orderingTable,
                    &p.bump, &p.bumpSize) != 4)
        return false;
    *out = p;
    return true;
}

bool parseRenderLost(const std::string& line, RenderLost* out) {
    const char* tag = "psxsplash: render lost ot ";
    size_t at = line.find(tag);
    if (at == std::string::npos) return false;
    RenderLost l;
    if (std::sscanf(line.c_str() + at + std::strlen(tag), "%u skinnear %u leaf %u clamp %u of %u tris", &l.ot,
                    &l.skinNear, &l.leaf, &l.clamp, &l.tris) != 5)
        return false;
    const size_t full = line.find(" full ", at);
    if (full != std::string::npos && std::sscanf(line.c_str() + full, " full %u", &l.full) != 1) return false;
    *out = l;
    return true;
}

std::string describeRenderLost(const RenderLost& lost) {
    // "triangles" once, on the first cause that counts triangles: "5 triangles
    // past the draw distance, 9 squashed at the screen edge".
    std::string s;
    bool named = false;
    auto add = [&](uint32_t n, const char* kind, const char* what, bool triangles) {
        if (!n) return;
        if (!s.empty()) s += ", ";
        s += std::to_string(n) + kind;
        if (!triangles || !named)
            s += n == 1 ? (triangles ? " triangle" : " piece") : (triangles ? " triangles" : " pieces");
        named = named || triangles;
        s += what;
    };
    add(lost.full, "", " dropped, primitive buffer full", true);
    add(lost.ot, "", " past the draw distance", true);
    add(lost.skinNear, " skinned", " too close to the camera", true);
    add(lost.clamp, "", " squashed at the screen edge", true);
    add(lost.leaf, " near-camera", " drawn rough", false);
    return s;
}

RenderLost maxRenderLost(const RenderLost& a, const RenderLost& b) {
    RenderLost m;
    m.ot = std::max(a.ot, b.ot);
    m.skinNear = std::max(a.skinNear, b.skinNear);
    m.leaf = std::max(a.leaf, b.leaf);
    m.clamp = std::max(a.clamp, b.clamp);
    m.tris = std::max(a.tris, b.tris);
    m.full = std::max(a.full, b.full);
    return m;
}

bool writeReloadFlag(const fs::path& dir, unsigned generation) {
    const fs::path tmp = dir / "reload.flag.tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << generation;
        if (!out) return false;
    }
    std::error_code ec;
    fs::rename(tmp, dir / "reload.flag", ec);
    return !ec;
}

splash::ExportResult reloadForPlay(const splash::Scene& scene, const fs::path& projectRoot, const fs::path& dir,
                                   unsigned generation, size_t index) {
    const fs::path next = dir / "next";
    std::error_code ec;
    fs::remove_all(next, ec);
    fs::create_directories(next, ec);
    if (ec) {
        splash::ExportResult r;
        r.errors.push_back("Cannot create " + utf8(next) + ": " + ec.message());
        return r;
    }
    splash::ExportResult r =
        exportScene(scene, projectRoot, next, index, unusedFeaturesOf(dir / (sceneStem(index) + ".splashpack")));
    if (!r.ok()) return r;
    const splash::DiscSettings ds = loadDiscSettings(projectRoot);
    const std::map<std::string, std::vector<uint8_t>> banks = banksForPlay(projectRoot, ds, r);
    splash::checkPreloads(scene.settings.preloadBanks, banks, r.stats.spuEnd + r.stats.reverbBytes, r.warnings);
    for (const fs::directory_entry& e : fs::directory_iterator(next, ec)) {
        fs::rename(e.path(), dir / e.path().filename(), ec);
        if (ec) {
            r.errors.push_back(splash::replaceError(dir / e.path().filename(), ec));
            return r;
        }
    }
    const std::string error = writeImage(projectRoot, dir, ds, banks, r);
    if (!error.empty()) {
        r.errors.push_back(error);
        return r;
    }
    if (!writeReloadFlag(dir, generation)) r.errors.push_back("Cannot write " + utf8(dir / "reload.flag"));
    return r;
}

bool playsMoviesOverPcdrv(const fs::path& exe) {
    std::ifstream in(exe, std::ios::binary);
    if (!in) return false;
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return bytes.find("FileLoader: movies from the disc in the drive") != std::string::npos;
}

splash::PlayDisc discForPlay(const fs::path& projectRoot, const fs::path& dir, const fs::path& engine) {
    splash::DiscSettings ds = loadDiscSettings(projectRoot);
    std::string note;
    if (!ds.movies.empty() && !playsMoviesOverPcdrv(engine)) {
        note = "This psxsplash build plays movies only from a disc image (Build > Disc image): Play runs without them";
        ds.movies.clear();
    }
    splash::PlayDisc r = splash::writePlayDisc(projectRoot, ds.tracks, ds.movies, dir);
    if (!note.empty()) r.warnings.push_back(note);
    return r;
}

std::vector<std::string> reduxCommand(const PlayTools& t, const fs::path& dir, const fs::path& captureScript,
                                      const fs::path& console, bool pcdrvNet) {
    std::vector<std::string> a = {utf8(t.redux), "-run", "-fastboot", "-no-ui", "-shmdisplay"};
    if (!t.bios.empty()) {
        a.push_back("-bios");
        a.push_back(utf8(t.bios));
    }
    a.insert(a.end(), {"-loadexe", utf8(engineFor(t)), "-pcdrv", "-pcdrvbase", utf8(dir)});
    std::error_code ec;
    if (fs::is_regular_file(dir / splash::kPlayDiscCue, ec))
        a.insert(a.end(), {"-iso", utf8(dir / splash::kPlayDiscCue)});
    if (pcdrvNet) a.push_back("-pcdrvnet");
    if (!console.empty()) a.insert(a.end(), {"-portable", utf8(console)});
    if (!captureScript.empty() && !console.empty()) a.insert(a.end(), {"-dofile", utf8(console / "capturedir.lua")});
    if (!captureScript.empty()) {
        a.insert(a.end(), {"-dofile", utf8(captureScript)});
        const fs::path live = captureScript.parent_path() / "livestate.lua";
        if (fs::is_regular_file(live, ec)) a.insert(a.end(), {"-dofile", utf8(live)});
    }
    return a;
}

std::vector<std::string> licencePreviewCommand(const PlayTools& t, const fs::path& cue, const fs::path& dir,
                                               const fs::path& script) {
    return {utf8(t.redux), "-no-ui",  "-testmode",  "-safe",   "-no-fastboot", "-bios",   utf8(t.bios),
            "-iso",        utf8(cue), "-pcdrvbase", utf8(dir), "-run",         "-dofile", utf8(script)};
}

std::string licencePreviewBiosError(const fs::path& bios) {
    if (bios.empty()) return "no BIOS is set";
    std::error_code ec;
    if (!fs::is_regular_file(bios, ec)) return utf8(bios.filename()) + " is not there";
    std::ifstream in(bios, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (!in.eof() && in.fail()) return "cannot read " + utf8(bios.filename());
    if (bytes.find("OpenBIOS") != std::string::npos) return utf8(bios.filename()) + " is OpenBIOS";
    return {};
}

std::vector<uint8_t> decodeScreenshot(const std::vector<uint8_t>& raw, int w, int h) {
    if (w <= 0 || h <= 0) return {};
    const size_t n = size_t(w) * size_t(h);
    std::vector<uint8_t> out;
    if (raw.size() == n * 2) {
        out.resize(n * 4);
        for (size_t i = 0; i < n; i++) {
            const unsigned d = raw[2 * i] | raw[2 * i + 1] << 8;
            out[4 * i + 0] = uint8_t((d & 31) * 255 / 31);
            out[4 * i + 1] = uint8_t(((d >> 5) & 31) * 255 / 31);
            out[4 * i + 2] = uint8_t(((d >> 10) & 31) * 255 / 31);
            out[4 * i + 3] = 255;
        }
    } else if (raw.size() == n * 3) {
        out.resize(n * 4);
        for (size_t i = 0; i < n; i++) {
            out[4 * i + 0] = raw[3 * i];
            out[4 * i + 1] = raw[3 * i + 1];
            out[4 * i + 2] = raw[3 * i + 2];
            out[4 * i + 3] = 255;
        }
    }
    return out;
}

bool readLicencePreview(const fs::path& dir, LicencePreview& out, std::string& error) {
    auto slurp = [](const fs::path& p, std::string& s) {
        std::ifstream in(p, std::ios::binary);
        if (!in) return false;
        s.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        return true;
    };
    std::string txt, raw;
    if (!slurp(dir / "preview.txt", txt)) {
        std::string why;
        error = slurp(dir / "preview.err", why) && !why.empty() ? why : "no screenshot was written";
        return false;
    }
    int w = 0, h = 0;
    if (std::sscanf(txt.c_str(), "%d %d", &w, &h) != 2 || w <= 0 || h <= 0 || w > 1024 || h > 512) {
        error = "preview.txt does not give a size";
        return false;
    }
    if (!slurp(dir / "preview.raw", raw)) {
        error = "no preview.raw";
        return false;
    }
    std::vector<uint8_t> rgba = decodeScreenshot(std::vector<uint8_t>(raw.begin(), raw.end()), w, h);
    if (rgba.empty()) {
        error = "preview.raw is " + std::to_string(raw.size()) + " bytes, not " + std::to_string(w) + " x " +
                std::to_string(h) + " pixels";
        return false;
    }
    out.width = w;
    out.height = h;
    out.rgba = std::move(rgba);
    return true;
}

bool requestCapture(const fs::path& dir, std::string* error) {
    std::error_code ec;
    for (const char* stale : {"capture.gpd", "capture.err", "capture.gpd.part"}) fs::remove(dir / stale, ec);
    const fs::path tmp = dir / "capture.flag.tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << "1";
        if (!out) {
            if (error) *error = "Cannot write " + utf8(tmp);
            return false;
        }
    }
    fs::rename(tmp, dir / "capture.flag", ec);
    if (ec) {
        if (error) *error = "Cannot write capture.flag: " + ec.message();
        return false;
    }
    return true;
}

bool requestPause(const fs::path& dir, bool paused, std::string* error) {
    std::error_code ec;
    const fs::path flag = dir / "pause.flag";
    if (!paused) {
        fs::remove(flag, ec);
        if (ec && error) *error = "Cannot remove " + utf8(flag) + ": " + ec.message();
        return !ec;
    }
    std::ofstream out(flag, std::ios::binary | std::ios::trunc);
    out << "1";
    if (!out) {
        if (error) *error = "Cannot write " + utf8(flag);
        return false;
    }
    return true;
}

CaptureState pollCapture(const fs::path& dir, std::string* message) {
    std::error_code ec;
    if (fs::is_regular_file(dir / "capture.gpd", ec)) return CaptureState::Done;
    if (fs::is_regular_file(dir / "capture.err", ec)) {
        std::ifstream in(dir / "capture.err", std::ios::binary);
        std::string why((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (message) *message = why.empty() ? std::string("the capture failed") : why;
        return CaptureState::Failed;
    }
    return CaptureState::Waiting;
}

}  // namespace editor
