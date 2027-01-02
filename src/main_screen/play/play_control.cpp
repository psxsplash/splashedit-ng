#include "main_screen/main_screen_internal.h"
#include "ui/sound_preview.hh"

namespace mainscreen {

// ---- Play: export to a scratch directory, then boot it in pcsx-redux.

std::filesystem::path playDir() {
    std::error_code ec;
    std::filesystem::path tmp = std::filesystem::temp_directory_path(ec);
    return (ec ? std::filesystem::path(".") : tmp) / "splashedit-play";
}

// Stop: every console of the session, and the relay they went through.
// Gives the host mouse back: out of SDL's relative mode, not a player's.
void releaseMouse(State::Play& p) {
    if (p.relativeMouse)
        if (SDL_Window* win = SDL_GL_GetCurrentWindow()) SDL_SetWindowRelativeMouseMode(win, false);
    if (p.mouseCaptured) scriptLine(nullptr, "game: mouse released");
    if (p.relativeMouse) ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    p.mouseCaptured = p.mouseArmed = p.relativeMouse = false;
    p.mouseRestX = p.mouseRestY = 0;
}

void stopPlay(State::Play& p) {
    releaseMouse(p);
    for (State::Play::Console& c : p.cons) c.emu.stop();
    p.starting = 0;
    if (p.relay) p.relay->stop();
}

// Console `i` (from 0) of the session.
Emulator& consoleEmu(State::Play& p, int i) { return p.cons[size_t(i)].emu; }

const GameView& consoleGame(const State::Play& p, int i) { return p.cons[size_t(i)].game; }

// Where console `i`'s capture files are: its own directory (capturedir.lua
// points framecapture.lua there), with 1 console as with more.
static std::filesystem::path captureDir(const State::Play&, int i) { return editor::consoleDir(playDir(), i); }

// Capture frame (the Game view, Build menu): asks framecapture.lua in the
// running redux for one GPU frame; pollFrameCapture opens it in the Frame tab.
// With linked consoles, the one that has the keyboard.
bool canCaptureFrame(const State& st) {
    const State::Play& p = st.play;
    const int i = p.players >= 2 ? p.focus : 0;
    return p.cons[0].emu.running() && consoleGame(p, i).attached() && !p.capturing && !p.captureScript.empty();
}

void captureFrame(State& st) {
    if (!canCaptureFrame(st)) return;
    std::string err;
    st.play.captureConsole = st.play.players >= 2 ? st.play.focus : 0;
    if (!editor::requestCapture(captureDir(st.play, st.play.captureConsole), &err)) {
        notify(st, "Capture frame: " + err, true);
        return;
    }
    st.play.capturing = true;
    st.play.captureAt = SDL_GetTicks();
    notify(st, "Capturing a frame...", false);
    scriptLine(nullptr, "frame: capture requested");
}

void pollFrameCapture(State& st) {
    State::Play& p = st.play;
    if (!p.capturing) return;
    if (!consoleEmu(p, p.captureConsole).running()) {
        p.capturing = false;
        return;
    }
    std::string why;
    const std::filesystem::path dir = captureDir(p, p.captureConsole);
    const editor::CaptureState cs = editor::pollCapture(dir, &why);
    if (cs == editor::CaptureState::Waiting) {
        if (SDL_GetTicks() - p.captureAt > 20000) {
            p.capturing = false;
            std::error_code ec;
            std::filesystem::remove(dir / "capture.flag", ec);
            notify(st,
                   "No frame came back from pcsx-redux; Capture frame needs a pcsx-redux with the GPU dump recorder",
                   true);
            scriptLine(nullptr, "frame: capture timed out");
        }
        return;
    }
    p.capturing = false;
    if (cs == editor::CaptureState::Failed) {
        notify(st, "Capture frame: " + why, true);
        scriptLine(nullptr, "frame: capture failed: " + why);
        return;
    }
    std::string err;
    if (!st.frame.load(dir / "capture.gpd", &err, playDir())) {
        notify(st, "Capture frame: " + err, true);
        return;
    }
    notify(
        st,
        p.players >= 2 ? "Captured a frame from Console " + std::to_string(p.captureConsole + 1) : "Captured a frame",
        false);
    scriptLine(nullptr, "frame: captured from console " + std::to_string(p.captureConsole + 1) + " " + utf8(dir));
}

// Pause (the Game view): framecapture.lua in each console pauses its
// emulation while that console's pause.flag is out. Linked consoles pause
// and resume together, so they stay in step.
bool canPause(const State& st) {
    const State::Play& p = st.play;
    return p.cons[0].emu.running() && consoleGame(p, 0).attached() && !p.captureScript.empty();
}

void setPaused(State& st, bool paused) {
    State::Play& p = st.play;
    if (paused && !canPause(st)) return;
    std::string err;
    bool ok = true;
    for (int i = 0; i < std::max(1, p.players); ++i) ok = editor::requestPause(captureDir(p, i), paused, &err) && ok;
    if (!ok) notify(st, (paused ? "Pause: " : "Resume: ") + err, true);
    p.paused = paused && ok;
    p.pausedAt = SDL_GetTicks();
    p.pauseChecked = false;
    scriptLine(nullptr, p.paused ? "game: pause requested" : "game: resume requested");
}

// A pause redux did not take (a pcsx-redux without luv timers keeps going):
// once the vblank rate has had time to fall, still climbing means it runs.
void checkPause(State& st) {
    State::Play& p = st.play;
    if (!p.paused || p.pauseChecked || SDL_GetTicks() - p.pausedAt < 3000) return;
    p.pauseChecked = true;
    if (consoleGame(p, 0).rate().hz() > 5) {
        setPaused(st, false);
        notify(st, "pcsx-redux did not pause; Pause needs a pcsx-redux with luv timers in its Lua", true);
        scriptLine(nullptr, "game: pause not taken");
    }
}

// Screenshot (the Game view): the frame as the console shows it, at its
// own resolution (320 x 240 for most psxsplash scenes), without the look,
// the crop, the guides or anything drawn over it. Into the project's
// screenshots folder as <scene>_NNN.png, else into the Play directory.
void saveGameScreenshot(State& st, const editor::Document& doc) {
    State::Play& p = st.play;
    const int i = p.players >= 2 ? p.focus : 0;
    const GameView& g = consoleGame(p, i);
    if (!g.texture() || g.frame().size() != size_t(g.width()) * size_t(g.height()) * 4) {
        notify(st, "Screenshot: no frame from the game yet", true);
        return;
    }
    const std::filesystem::path dir = doc.projectRoot().empty() ? playDir() : doc.projectRoot() / "screenshots";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::string stem = utf8(doc.scenePath().stem());
    if (stem.empty()) stem = "game";
    const std::filesystem::path file = editor::nextScreenshotPath(dir, stem);
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    auto put = [](void* ctx, void* data, int n) {
        static_cast<std::ofstream*>(ctx)->write(static_cast<const char*>(data), n);
    };
    const bool ok = out &&
                    stbi_write_png_to_func(put, &out, g.width(), g.height(), 4, g.frame().data(), g.width() * 4) &&
                    out.flush();
    out.close();
    if (!ok) {
        notify(st, "Screenshot: cannot write " + utf8(file), true);
        scriptLine(nullptr, "game: screenshot failed " + utf8(file));
        return;
    }
    notify(st, "Saved screenshot " + utf8(file), false);
    scriptLine(nullptr,
               "game: screenshot " + std::to_string(g.width()) + "x" + std::to_string(g.height()) + " " + utf8(file));
}

// What a click on an object in the viewport selects: a prefab instance as a
// whole (its content is edited in the prefab), else the object itself.
editor::ObjectPath pickTarget(const editor::Document& doc, const editor::ObjectPath& path) {
    if (std::optional<editor::ObjectPath> inst = doc.instanceRoot(path)) return *inst;
    return path;
}

// Renames from the hierarchy (F2) or the inspector title: portals naming a
// renamed Room follow it. Scripted runs print `rename: <old> -> <new> portals N`.
void renameFromUi(editor::Document& doc, const editor::ObjectPath& path, const std::string& typed) {
    const splash::Object* o = doc.object(path);
    if (!o) return;
    const std::string before = o->name;
    const int n = doc.renameObject(path, typed);
    if (n >= 0) scriptLine(nullptr, "rename: " + before + " -> " + typed + " portals " + std::to_string(n));
}

// A build reads scripts from disk, so the script editor's unsaved tabs are
// saved first: what runs is what is on screen. False if one could not be.
static bool saveScriptsForBuild(State& st) {
    std::string err;
    if (st.scripts.saveAll(&err)) return true;
    notify(st, "Cannot save a script: " + err, true);
    return false;
}

// The open scene's path relative to the project, as the build list names it.
std::filesystem::path openSceneFile(const editor::Document& doc) {
    if (doc.projectRoot().empty()) return doc.scenePath();
    return doc.scenePath().lexically_relative(doc.projectRoot());
}

// The build list's scenes for Play and Run on hardware, run on the worker
// thread: the open one is `scene` (unsaved edits included), the rest are read
// from disk; a file that does not load is an export error naming it.
// With a `reporter` (Play with 2 linked consoles) each scene also gets the
// link status reporter (editor::withLinkReporter), its script saved there.
splash::ExportResult exportBuild(const std::vector<std::filesystem::path>& files, const std::filesystem::path& open,
                                 const splash::Scene& scene, const std::filesystem::path& root,
                                 const std::filesystem::path& dir, const std::filesystem::path& reporter) {
    editor::BuildScenes b = editor::loadBuildScenes(root, files, open, scene);
    if (b.errors.empty() && !reporter.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(reporter.parent_path(), ec);  // the first Play: no Play folder yet
        std::ofstream out(reporter, std::ios::binary | std::ios::trunc);
        out << editor::linkReporterLua();
        if (!out) b.errors.push_back("Cannot write " + utf8(reporter));
        for (splash::Scene& sc : b.scenes) sc = editor::withLinkReporter(std::move(sc), reporter);
    }
    if (!b.errors.empty()) {
        splash::ExportResult r;
        r.errors = std::move(b.errors);
        return r;
    }
    return editor::exportForPlay(b.pointers(), root, dir, b.names);
}

// The link reporter's script, beside the Play directory's scene files.
static std::filesystem::path linkReporterFile() { return playDir() / "splashedit_link.lua"; }

// Where the open scene is in `files`; -1 when it is not there.
static int indexIn(const std::vector<std::filesystem::path>& files, const std::filesystem::path& open) {
    for (size_t i = 0; i < files.size(); ++i)
        if (files[i].lexically_normal() == open.lexically_normal()) return int(i);
    return -1;
}

// What a build of `files` needs to know to report its problems later.
State::Play::Launch launchOf(const std::vector<std::filesystem::path>& files, const std::filesystem::path& open) {
    State::Play::Launch l;
    l.scenes = files.size();
    const int i = indexIn(files, open);
    if (i >= 0) l.openTag = splash::sceneTag(size_t(i), files.size(), utf8(files[size_t(i)].stem()));
    return l;
}

// A build over the build list finished: keep what the Problems popup does not already show.
void reportBuild(State& st, const char* what, const State::Play::Launch& l, const splash::ExportResult& r) {
    const std::optional<splash::ExportResult>& live = st.live.result();
    logBuild(st, what, l.scenes, r);
    st.play.built = editor::buildReport(what, l.scenes, r, l.openTag, live ? &*live : nullptr);
    scriptLine(nullptr, std::string("build report: ") + what + " scenes " + std::to_string(l.scenes) + " errors " +
                            std::to_string(st.play.built.errors.size()) + " warnings " +
                            std::to_string(st.play.built.warnings.size()));
    // Scene 0 given the build's largest render buffers (splash::exportBuild).
    if (r.stats.renderBuffersRaised())
        scriptLine(nullptr, std::string("build buffers: ") + what + " scene 0 raised ot " +
                                std::to_string(r.stats.ownOrderingTableSize) + " -> " +
                                std::to_string(r.stats.orderingTableSize) + " bump " +
                                std::to_string(r.stats.ownBumpAllocatorSize) + " -> " +
                                std::to_string(r.stats.bumpAllocatorSize));
}

// F5 and the Play button: start, or stop what is running.
void togglePlay(State& st, const editor::Document& doc) {
    State::Play& p = st.play;
    if (p.cons[0].emu.running()) {
        stopPlay(p);
        return;
    }
    if (p.build.valid()) return;
    if (!saveScriptsForBuild(st)) return;
    if (p.reload.valid()) p.reload.wait();  // a live edit still writing the folder
    p.message.clear();
    p.peak.reset();
    p.lost.reset();
    p.lostMax = editor::RenderLost();
    p.peakScene = doc.loadId();
    if (!editor::missingTools(editor::withDefaults(p.tools, p.bundleDir)).empty()) {
        p.openSetup = true;
        p.setupFor = 0;
        return;
    }
    p.sentRev = p.seenRev = doc.revision();
    p.reloadGeneration = 0;
    std::vector<std::filesystem::path> files = editor::buildScenes(doc.projectRoot(), openSceneFile(doc));
    p.reloadIndex = indexIn(files, openSceneFile(doc));
    p.built = {};
    p.playLaunch = launchOf(files, openSceneFile(doc));
    p.players = std::clamp(p.tools.players, 1, editor::kMaxPlayers);
    p.relayed = editor::usesRelay(p.tools);
    p.pcdrvNet = false;
    p.focus = 0;
    p.v1Noted = false;
    for (State::Play::Console& c : p.cons) c.link.reset();
    p.linkError.clear();
    p.networkId = !doc.scene().settings.networkId.empty();
    const std::filesystem::path reporter = p.players >= 2 ? linkReporterFile() : std::filesystem::path();
    const std::filesystem::path engine = editor::engineFor(editor::withDefaults(p.tools, p.bundleDir));
    ui::sound::stop();
    p.build = std::async(std::launch::async, [files = std::move(files), open = openSceneFile(doc), scene = doc.scene(),
                                              root = doc.projectRoot(), reporter, engine] {
        splash::ExportResult r = exportBuild(files, open, scene, root, playDir(), reporter);
        // Its presence at boot is what makes the game watch for live edits.
        if (r.ok() && !editor::writeReloadFlag(playDir(), 0)) r.errors.push_back("Cannot write reload.flag");
        // The project's CD-DA music and movies, mounted by reduxCommand; a file that fails only warns.
        if (r.ok())
            for (std::string& w : editor::discForPlay(root, playDir(), engine).warnings)
                r.warnings.push_back(std::move(w));
        return r;
    });
}

// Ctrl+Shift+F5 and the Restart button: stop the running game, then build
// and run again, edits included, in one step.
void restartPlay(State& st, const editor::Document& doc) {
    if (!st.play.cons[0].emu.running()) return;
    stopPlay(st.play);
    togglePlay(st, doc);
}

// Run on hardware exports here, apart from Play's folder, and serves this one.
std::filesystem::path hardwareDir() {
    std::error_code ec;
    std::filesystem::path tmp = std::filesystem::temp_directory_path(ec);
    return (ec ? std::filesystem::path(".") : tmp) / "splashedit-hardware";
}

// Ctrl+F5 and the Run on hardware button: export, upload to the console and
// serve its files; or stop the session that is running.
void toggleRun(State& st, const editor::Document& doc) {
    State::Play& p = st.play;
    if (p.hw.active()) {
        p.hw.stop();
        return;
    }
    if (p.hwBuild.valid()) return;
    if (!saveScriptsForBuild(st)) return;
    p.message.clear();
    if (!editor::missingHardwareTools(editor::withDefaults(p.tools, p.bundleDir)).empty()) {
        p.openSetup = true;
        p.setupFor = 2;
        return;
    }
    std::vector<std::filesystem::path> files = editor::buildScenes(doc.projectRoot(), openSceneFile(doc));
    p.built = {};
    p.hwLaunch = launchOf(files, openSceneFile(doc));
    p.hwBuild = std::async(std::launch::async,
                           [files = std::move(files), open = openSceneFile(doc), scene = doc.scene(),
                            root = doc.projectRoot()] { return exportBuild(files, open, scene, root, hardwareDir()); });
}

// Ctrl+B and the Export button: ask where the disc image goes, then build it.

// Edits made while the game runs: once the document has stayed unchanged for
// a moment, export it again and tell the running game to reload the scene.
void sendEdits(State& st, const editor::Document& doc) {
    State::Play& p = st.play;
    const double now = ImGui::GetTime();
    if (p.reload.valid()) {
        if (p.reload.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        splash::ExportResult r = p.reload.get();
        p.message = r.ok() ? std::string() : "Live edit not sent: " + r.errors.front();
    }
    if (!p.cons[0].emu.running() || p.build.valid() || doc.loadId() != p.peakScene || p.reloadIndex < 0) return;
    if (doc.revision() != p.seenRev) {
        p.seenRev = doc.revision();
        p.seenAt = now;
    }
    if (!p.reloadDebug && (doc.revision() == p.sentRev || now - p.seenAt < 0.3)) return;
    p.reloadDebug = false;
    p.sentRev = doc.revision();
    const unsigned gen = ++p.reloadGeneration;
    splash::Scene scene = p.players >= 2 ? editor::withLinkReporter(doc.scene(), linkReporterFile()) : doc.scene();
    p.reload = std::async(std::launch::async,
                          [scene = std::move(scene), root = doc.projectRoot(), gen, index = size_t(p.reloadIndex)] {
                              return editor::reloadForPlay(scene, root, playDir(), gen, index);
                          });
}

// Preview boot screen (the Disc section): a disc of the licence alone, booted
// on the user's BIOS by a pcsx-redux with no window, which writes one
// screenshot here and quits (assets/licencepreview.lua).
static std::filesystem::path licencePreviewDir() {
    std::error_code ec;
    std::filesystem::path tmp = std::filesystem::temp_directory_path(ec);
    return (ec ? std::filesystem::path(".") : tmp) / "splashedit-licence-preview";
}

// Scripted runs: "disc: licence preview <w>x<h> <status>" each time one ends.
static void reportLicencePreview(const State::Play::LicencePreview& lp) {
    scriptLine(nullptr,
               "disc: licence preview " + std::to_string(lp.width) + "x" + std::to_string(lp.height) + " " + lp.status);
}

static void dropLicencePreview(State::Play::LicencePreview& lp) {
    if (lp.tex) {
        GLuint t = lp.tex;
        glDeleteTextures(1, &t);
    }
    lp.tex = 0;
    lp.width = lp.height = 0;
}

static unsigned uploadLicencePreview(int w, int h, const uint8_t* rgba) {
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glBindTexture(GL_TEXTURE_2D, 0);
    return t;
}

// Simulated: the boot screen re-rendered in software (splash::simulateLicence,
// no BIOS, no boot), redrawn only when the licence's sectors change.
void simulateLicencePreview(State::Play::LicencePreview& lp, const std::filesystem::path& root,
                            const std::string& licence, bool noBios) {
    std::string error;
    const std::vector<splash::LicenceSector> sectors = splash::resolveLicence(licence, root, error);
    std::vector<uint8_t> bytes;
    for (const splash::LicenceSector& s : sectors)
        bytes.insert(bytes.end(), reinterpret_cast<const uint8_t*>(&s),
                     reinterpret_cast<const uint8_t*>(&s) + sizeof s);
    if (lp.status == "simulated" && lp.licence == licence && bytes == lp.simSectors) return;
    lp.emu.stop();
    dropLicencePreview(lp);
    lp.licence = licence;
    lp.simSectors = std::move(bytes);
    splash::LicenceSimOptions opt;
    opt.fontDir = lp.fontDir;
    std::vector<uint8_t> rgb;
    if (sectors.empty() || !splash::simulateLicence(sectors, rgb, error, opt)) {
        lp.status = "failed:licence";
        lp.message = error.empty() ? std::string("No licence to preview") : error;
        return reportLicencePreview(lp);
    }
    std::vector<uint8_t> rgba(rgb.size() / 3 * 4, 255);
    for (size_t i = 0; i < rgb.size() / 3; i++) std::memcpy(&rgba[i * 4], &rgb[i * 3], 3);
    lp.tex = uploadLicencePreview(splash::kLicenceSimWidth, splash::kLicenceSimHeight, rgba.data());
    lp.width = splash::kLicenceSimWidth;
    lp.height = splash::kLicenceSimHeight;
    lp.status = "simulated";
    lp.message = std::string(noBios ? "No BIOS in Play settings: simulated. " : "Simulated. ") +
                 "The logo as the BIOS draws it; the text in the editor's font, not the BIOS's.";
    reportLicencePreview(lp);
}

void startLicencePreview(State& st, const std::filesystem::path& root, const std::string& licence) {
    namespace fs = std::filesystem;
    State::Play::LicencePreview& lp = st.play.licencePreview;
    lp.emu.stop();
    dropLicencePreview(lp);
    lp.licence = licence;
    auto fail = [&](const std::string& status, const std::string& message) {
        lp.status = status;
        lp.message = message;
        reportLicencePreview(lp);
    };
    const editor::PlayTools eff = editor::withDefaults(st.play.tools, st.play.bundleDir);
    const bool noBios = !editor::licencePreviewBiosError(eff.bios).empty();
    if (noBios || lp.simulated) {
        lp.status.clear();
        return simulateLicencePreview(lp, root, licence, noBios);
    }
    std::error_code ec;
    if (eff.redux.empty() || !fs::is_regular_file(eff.redux, ec))
        return fail("failed:no-redux", "The preview needs pcsx-redux: set it in Play settings");
    if (lp.script.empty()) return fail("failed:no-script", "assets/licencepreview.lua is missing from this install");
    std::string error;
    const std::vector<splash::LicenceSector> sectors = splash::resolveLicence(licence, root, error);
    if (sectors.empty()) return fail("failed:licence", error.empty() ? std::string("No licence to preview") : error);
    const fs::path dir = licencePreviewDir();
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    try {
        splash::writeLicenceImage(sectors, dir / "licence.bin");
    } catch (const std::exception& e) {
        return fail("failed:image", e.what());
    }
    if (!lp.emu.start(editor::licencePreviewCommand(eff, dir / "licence.cue", dir, lp.script), &error))
        return fail("failed:start", "Cannot start pcsx-redux: " + error);
    lp.startedAt = SDL_GetTicks();
    lp.status.clear();
    lp.message = "Booting " + utf8(eff.bios.filename()) + " in pcsx-redux...";
}

// Once a frame: notices the preview's redux ending (or taking over a
// minute) and shows what it left.
void pollLicencePreview(State::Play::LicencePreview& lp) {
    if (!lp.emu.running()) return;
    lp.emu.poll();
    if (lp.emu.running()) {
        if (SDL_GetTicks() - lp.startedAt < 60000) return;
        lp.emu.stop();
        lp.status = "failed:timeout";
        lp.message = "pcsx-redux took over a minute; stopped";
        reportLicencePreview(lp);
        return;
    }
    const std::filesystem::path dir = licencePreviewDir();
    editor::LicencePreview img;
    std::string error;
    if (!editor::readLicencePreview(dir, img, error)) {
        const int code = lp.emu.exitCode().value_or(-1);
        lp.status = code != 0 ? "failed:exit-" + std::to_string(code) : std::string("failed:no-capture");
        lp.message = "No boot screen: " + error;
        if (!lp.emu.output().empty()) lp.message += " (pcsx-redux: " + lp.emu.output().back() + ")";
        reportLicencePreview(lp);
        return;
    }
    lp.tex = uploadLicencePreview(img.width, img.height, img.rgba.data());
    lp.width = img.width;
    lp.height = img.height;
    // The frame as decoded, beside the capture (preview.png), for comparing
    // it with another boot of the same disc.
    splash::Image png;
    png.width = img.width;
    png.height = img.height;
    png.pixels.resize(img.rgba.size() / 4);
    for (int y = 0; y < img.height; y++)
        for (int x = 0; x < img.width; x++) {
            const uint8_t* s = &img.rgba[(size_t(y) * img.width + x) * 4];
            png.pixels[size_t(img.height - 1 - y) * img.width + x] = {s[0] / 255.f, s[1] / 255.f, s[2] / 255.f, 1.f};
        }
    try {
        splash::savePng(png, dir / "preview.png");
    } catch (const std::exception&) {
    }
    lp.status = "ok";
    lp.message = "The BIOS's boot screen in pcsx-redux, " + std::to_string(img.width) + " x " +
                 std::to_string(img.height) + ". The PCSX line is pcsx-redux's drive ID, not the licence.";
    reportLicencePreview(lp);
}

}  // namespace mainscreen
