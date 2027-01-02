#include "main_screen/main_screen_internal.h"

namespace mainscreen {

// The engine a finished build boots, with its logo and loader notes, and the
// version note against the folder `dir()` gives, added to a good build's warnings.
static std::filesystem::path engineWithNotes(const editor::PlayTools& eff, splash::ExportResult& r,
                                             std::filesystem::path (*dir)()) {
    std::string logoNote;
    const std::filesystem::path engine = editor::engineFor(eff, &logoNote);
    if (r.ok() && !logoNote.empty()) r.warnings.push_back(logoNote);
    r.stats.engine = splash::engineInfo(engine);
    if (const std::string n = editor::engineLoaderNote(r.stats.engine, engine, false); r.ok() && !n.empty())
        r.warnings.push_back(n);
    if (r.ok()) {
        const std::string versionNote = editor::engineVersionNote(engine, dir());
        if (!versionNote.empty()) r.warnings.push_back(versionNote);
        const std::string decimals =
            splash::luaDecimalsNote(r.stats.engine, utf8(engine.filename()), r.stats.luaDecimals);
        if (!decimals.empty()) r.warnings.push_back(decimals);
    }
    return engine;
}

void updatePlay(State& st, const editor::Document& doc) {
    State::Play& p = st.play;
    pollLicencePreview(p.licencePreview);
    sendEdits(st, doc);
    if (p.hwBuild.valid() && p.hwBuild.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        splash::ExportResult r = p.hwBuild.get();
        const editor::PlayTools eff = editor::withDefaults(p.tools, p.bundleDir);
        const std::filesystem::path engine = engineWithNotes(eff, r, hardwareDir);
        reportBuild(st, "Run on hardware", p.hwLaunch, r);
        if (!r.ok())
            p.message = editor::buildFailure("Run on hardware", r);
        else {
            p.hwPort = eff.port;
            scriptLine(nullptr, "hardware: boots " + utf8(engine.filename()));
            p.hw.start(editor::HardwareRun::port(eff.port), engine, hardwareDir());
            editor::restartLog(p.hwLog);
            p.consoles.hwGone = 0;  // the new run counts its lines from 0
        }
    }
    for (State::Play::Console& c : p.cons) c.emu.poll();
    pollLive(st);
    pollConsoles(st);
    // Every console's link reports; console 1's lines also its render reports.
    for (int k = 0; k < editor::kMaxPlayers; ++k) {
        State::Play::Console& c = p.cons[size_t(k)];
        const std::deque<std::string>& out = c.emu.output();
        if (c.emu.lineCount() < c.linesSeen) c.linesSeen = 0;  // restarted
        const uint64_t first = c.emu.lineCount() - out.size();
        for (uint64_t i = std::max(c.linesSeen, first); i < c.emu.lineCount(); ++i) {
            const std::string& line = out[size_t(i - first)];
            editor::RenderPeak rp;
            editor::RenderLost rl;
            editor::LinkStatus ls;
            if (editor::parseLinkStatus(line, &ls))
                c.link = ls;
            else if (k > 0)
                continue;
            else if (st.perfMap.walking && st.perfMap.run.feed(line))
                perfMapLine(st);
            else if (p.debugOn && p.debug.feed(line))
                continue;
            else if (editor::parseRenderPeak(line, &rp))
                p.peak = rp;
            else if (editor::parseRenderLost(line, &rl)) {
                const double now = ImGui::GetTime();
                p.lostGap = p.lost ? now - p.lostAt : 0;
                p.lostAt = now;
                p.lost = rl;
                p.lostMax = editor::maxRenderLost(p.lostMax, rl);
            }
        }
        c.linesSeen = c.emu.lineCount();
    }
    // A new stop at a breakpoint: show its line and the Debugger tab.
    if (p.debug.stops() != p.debugShown) {
        p.debugShown = p.debug.stops();
        if (p.debug.stopped()) {
            const editor::DebugStop& s = p.debug.stop();
            std::string err;
            const std::filesystem::path file =
                doc.projectRoot() / std::filesystem::path(std::u8string(s.chunk.begin(), s.chunk.end()));
            if (!st.scripts.showLine(file, s.line, &err))
                notify(st, "Stopped at " + s.chunk + ":" + std::to_string(s.line) + "; " + err, true);
            ++st.debugger.shows;
            scriptLine(nullptr,
                       "play: stopped " + std::to_string(s.id) + " at " + s.chunk + ":" + std::to_string(s.line));
        }
    }
    // Console k starts once console k-1 has connected: to console 1's link
    // server with 2 linked directly, to the relay (its k-th connection, which
    // is how the relay's connections map to consoles) otherwise. Redux's
    // client tries to connect once, at startup.
    if (p.starting > 0) {
        const int k = p.starting;
        const uint64_t waited = SDL_GetTicks() - p.startSince;
        const bool ready = p.relayed ? p.relay && p.relay->accepted() >= k : editor::linkPortTaken(p.linkPort);
        if (!p.cons[0].emu.running())
            p.starting = 0;
        else if (ready) {
            std::string err;
            const editor::PlayTools eff = editor::withDefaults(p.tools, p.bundleDir);
            State::Play::Console& c = p.cons[size_t(k)];
            if (!c.emu.start(
                    editor::reduxCommand(eff, playDir(), p.captureScript, editor::consoleDir(playDir(), k), p.pcdrvNet),
                    &err)) {
                p.linkError = "Console " + std::to_string(k + 1) + " could not start pcsx-redux: " + err;
                p.starting = 0;
            } else {
                editor::restartLog(c.log);
                scriptLine(nullptr,
                           "play: console " + std::to_string(k + 1) + " started, " +
                               (p.relayed ? "relay port " + std::to_string(p.relay->port()) +
                                                (p.pcdrvNet ? " tcp " + std::to_string(p.relay->rawPort()) : "")
                                          : "link port " + std::to_string(p.linkPort)));
                p.starting = k + 1 < p.players ? k + 1 : 0;
                p.startSince = SDL_GetTicks();
            }
        } else if (waited > (p.relayed ? 30000u : 15000u)) {
            p.starting = 0;
            p.linkError =
                p.relayed && p.pcdrvNet
                    ? "Console " + std::to_string(k + 1) + " not started: console " + std::to_string(k) +
                          " never connected to the relay over PCDRV tcp://127.0.0.1:" +
                          std::to_string(p.relay ? p.relay->rawPort() : 0) +
                          "; its game must call Net.Connect() (with no address, or that one) soon after it boots"
                : p.relayed
                    ? "Console " + std::to_string(k + 1) + " not started: console " + std::to_string(k) +
                          " never connected to the relay (port " + std::to_string(p.relay ? p.relay->port() : 0) +
                          "); this pcsx-redux may lack SIO1 client support"
                    : "Not started: console 1 never opened its link port (" + std::to_string(p.linkPort) +
                          "); this pcsx-redux may lack SIO1 server support";
            scriptLine(nullptr, "play: console " + std::to_string(k + 1) + " not started: " + p.linkError);
        }
    }
    if (p.cons[0].emu.running()) {
        // The game takes the keyboard as it starts; with the Game view out in
        // its own window only while that window has the focus (#345), so a
        // Play from the main window leaves the keyboard there.
        if (!p.cons[0].game.attached() && p.cons[0].game.attach(p.cons[0].emu.pid()))
            p.gameFocus = !p.tools.gameWindow.detached || p.gameWindowFocused;
        p.cons[0].game.update();
        checkPause(st);
        if (p.screenshot) saveGameScreenshot(st, doc);
        p.screenshot = false;
        if (!p.cons[0].game.attached() && p.message.empty() && SDL_GetTicks() - p.startedAt > 10000)
            p.message = "pcsx-redux started but shows nothing here; it needs -shmdisplay support";
    } else {
        // A stop dies with the game: no marker, no Continue.
        if (p.debug.on() || p.debug.stopped()) p.debug.reset();
        if (!p.build.valid()) perfMapPlayEnded(st);
        // Console 1 gone ends the session: the others and the relay go with it.
        if (p.starting ||
            std::any_of(p.cons.begin() + 1, p.cons.end(),
                        [](const State::Play::Console& c) { return c.emu.running(); }) ||
            (p.relay && p.relay->running()))
            stopPlay(p);
        if (p.cons[0].game.attached()) {
            p.cons[0].game.detach();
            p.gameFocus = false;
        }
        p.paused = false;
        p.screenshot = false;
        releaseMouse(p);
    }
    for (int k = 1; k < editor::kMaxPlayers; ++k) {
        State::Play::Console& c = p.cons[size_t(k)];
        if (c.emu.running()) {
            if (!c.game.attached()) c.game.attach(c.emu.pid());
            c.game.update();
        } else if (c.game.attached()) {
            c.game.detach();
            if (p.focus == k) p.focus = 0;
        }
    }
    pollFrameCapture(st);
    if (!p.build.valid() || p.build.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    splash::ExportResult r = p.build.get();
    // Build > Performance Map boots the profiler build of the engine.
    const bool mapRun = st.perfMap.asked;
    st.perfMap.asked = false;
    const editor::PlayTools eff =
        mapRun ? perfMapTools(editor::withDefaults(p.tools, p.bundleDir)) : editor::withDefaults(p.tools, p.bundleDir);
    const std::filesystem::path engine = engineWithNotes(eff, r, playDir);
    reportBuild(st, "Play", p.playLaunch, r);
    if (!r.ok()) {
        p.message = editor::buildFailure("Play", r);
        if (mapRun) st.perfMap.status = "The build failed";
        return;
    }
    // perfmap.pos beside the game is what makes a profiler engine walk.
    editor::removePerfMapFile(playDir());
    st.perfMap.walking = false;
    if (mapRun && !beginPerfMap(st, doc, r, eff)) return;
    std::string err;
    // Console 1's directory: its pcsx.json (redux -portable) and capture
    // files, with 1 console as with linked ones, so redux never
    // reads the user's own pcsx.json (#345).
    std::filesystem::path console;
    std::vector<std::string> relayNotes;  // put in console 1's output once it starts
    // The memory cards outlive the Play directory, per project, under the
    // user's preferences (editor::cardsDir); without them, or when that is
    // not writable, they stay in the console's directory as before.
    std::filesystem::path cards;
    {
        const std::filesystem::path project = doc.projectRoot().empty() ? doc.scenePath() : doc.projectRoot();
        const std::filesystem::path dir = editor::cardsDir(p.prefDir, project);
        std::string cardErr = p.prefDir.empty() ? "no preferences directory" : project.empty() ? "no project" : "";
        if (!dir.empty() && editor::prepareCards(dir, project, p.players, &cardErr))
            cards = dir;
        else
            std::fprintf(stderr, "splashedit: Play keeps memory cards in the temporary Play directory: %s\n",
                         cardErr.c_str());
        scriptLine(nullptr, "play: memory cards " + (cards.empty() ? std::string("temporary") : utf8(cards)));
    }
    const auto consoleCards = [&](int i) { return cards.empty() ? cards : editor::consoleDir(cards, i); };
    if (p.players >= 2) {
        // Relayed, every console is a client of the relay, which listens
        // first; linked directly, console 1 is the server of console 2.
        // An engine and redux with the PCDRV socket reach it on its raw port
        // (where Net.Connect() looks by default); when that port is taken,
        // or either lacks the socket, over SIO1 as before.
        if (p.relayed) {
            if (!p.relay) p.relay = std::make_unique<editor::relay::Relay>();
            p.netFrozen.clear();
            p.netPaused = false;
            const editor::RelayWire wire = editor::relayWire(eff);
            if (!wire.note.empty()) relayNotes.push_back(wire.note);
            std::string rawErr;
            if (p.relay->start(&err, wire.pcdrvNet ? std::optional<uint16_t>(editor::relay::kRawPort) : std::nullopt,
                               &rawErr))
                p.linkPort = p.relay->port();
            p.pcdrvNet = wire.pcdrvNet && p.relay->running() && p.relay->rawPort() != 0;
            if (wire.pcdrvNet && !rawErr.empty())
                relayNotes.push_back("Play could not take tcp://127.0.0.1:" + std::to_string(editor::relay::kRawPort) +
                                     ", where the consoles' Net.Connect() looks: " + rawErr +
                                     ". Stop that server to link them over PCDRV; they link over SIO1 instead.");
        } else {
            p.linkPort = editor::pickLinkPort();
            if (!p.linkPort) err = "no free TCP port for the link between the consoles";
        }
        for (int i = 0; i < p.players && err.empty(); ++i)
            editor::prepareConsole(editor::consoleDir(playDir(), i), !p.relayed && i == 0, p.linkPort, &err,
                                   !p.pcdrvNet, p.tools.dither, consoleCards(i), p.tools.wireframe);
        if (!err.empty()) {
            if (p.relay) p.relay->stop();
            p.message = "Could not start " + std::to_string(p.players) + " linked consoles: " + err;
            return;
        }
        console = editor::consoleDir(playDir(), 0);
        if (p.relayed) scriptLine(nullptr, "play: relay listening, port " + std::to_string(p.linkPort));
        if (p.relayed)
            scriptLine(nullptr, p.pcdrvNet ? "play: relay wire tcp, raw port " + std::to_string(p.relay->rawPort())
                                           : std::string("play: relay wire sio1"));
        for (const std::string& n : relayNotes) scriptLine(nullptr, "play: relay note: " + n);
    } else {
        console = editor::consoleDir(playDir(), 0);
        if (!editor::prepareConsole(console, false, 0, &err, false, p.tools.dither, consoleCards(0),
                                    p.tools.wireframe)) {
            p.message = "Could not start pcsx-redux: " + err;
            return;
        }
    }
    // Lua breakpoints: luabp.txt in the PCdrv directory turns the engine's
    // debugger on; linked consoles share that directory, so only 1 player.
    editor::removeDebugFiles(playDir());
    for (int i = 0; i < editor::kMaxPlayers; ++i) editor::removeLiveFiles(editor::consoleDir(playDir(), i));
    p.live = {};
    p.debug.reset();
    p.debugShown = 0;
    p.debugOn = p.players < 2 && editor::writeBreakpointsFile(playDir(), st.breakpoints, ++p.bpGeneration);
    p.debugBuilt = !st.breakpoints.empty();  // the build read the same .breakpoints.json
    if (!p.cons[0].emu.start(editor::reduxCommand(eff, playDir(), p.captureScript, console, p.pcdrvNet), &err)) {
        p.message = "Could not start pcsx-redux: " + err;
        if (p.relay) p.relay->stop();
    } else {
        p.startedAt = SDL_GetTicks();
        p.paused = false;
        editor::restartLog(p.cons[0].log);
        for (const std::string& n : relayNotes) p.cons[0].emu.note("splashedit: " + n);
        scriptLine(nullptr, "play: boots " + utf8(engine.filename()));
        scriptLine(nullptr, "play: started");
        if (p.players >= 2) {
            p.starting = 1;
            p.startSince = SDL_GetTicks();
            scriptLine(nullptr, std::string("play: console 1 started, ") + (p.relayed ? "relay port " : "link port ") +
                                    std::to_string(p.linkPort));
        }
    }
}

// A file dialog answers on its own thread; the setup popup picks it up next frame.
std::mutex g_pickMutex;

static int g_pickWhich = -1;

static std::string g_pickPath;

int resizePort(ImGuiInputTextCallbackData* d) {
    if (d->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        auto* str = static_cast<std::string*>(d->UserData);
        str->resize(size_t(d->BufTextLen));
        d->Buf = str->data();
    }
    return 0;
}

static void SDLCALL onToolPicked(void* which, const char* const* files, int) {
    if (!files || !files[0]) return;
    std::lock_guard<std::mutex> lock(g_pickMutex);
    g_pickWhich = static_cast<int>(reinterpret_cast<intptr_t>(which));
    g_pickPath = files[0];
}

std::string utf8(const std::filesystem::path& p) {
    std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

std::filesystem::path fromUtf8(const std::string& s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

float buttonWidth(const char* ic, const char* label) {
    Fonts& f = fonts();
    const float iconW = ic ? measure(f.medium, type::icon, ic).x + space::sm - 2 : 0;
    return space::md * 2 + iconW + measure(f.medium, type::body, label).x;
}

void pushPopupStyle() {
    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::raised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::borderStrong);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space::lg, space::lg));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, radius::card);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(space::sm, space::sm));
}

bool beginModal(const char* id, ImVec2 size, float w, float fy) {
    ImGui::SetNextWindowPos(ImVec2(size.x * 0.5f, size.y * fy), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    pushPopupStyle();
    const bool open = ImGui::BeginPopupModal(
        id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    return open;
}

// Shown when Play is missing a program: where each one is, and a way to point at it.
void playSetup(State& st, const editor::Document& doc, ImVec2 size) {
    State::Play& p = st.play;
    {
        std::lock_guard<std::mutex> lock(g_pickMutex);
        if (g_pickWhich >= 0) {
            std::filesystem::path picked(std::u8string(g_pickPath.begin(), g_pickPath.end()));
            (g_pickWhich == 0   ? p.tools.redux
             : g_pickWhich == 1 ? p.tools.psxsplash
             : g_pickWhich == 2 ? p.tools.bios
             : g_pickWhich == 4 ? p.tools.reduxWeb
                                : p.tools.disc) = picked;
            if (!p.settingsFile.empty()) editor::savePlayTools(p.settingsFile, p.tools);
            g_pickWhich = -1;
        }
    }
    const char* id = "##playsetup";
    if (p.openSetup) {
        p.openSetup = false;
        if (p.setupFor == 2) p.ports = editor::listSerialPorts();
        ImGui::OpenPopup(id);
    }
    const float w = 560;
    ImGui::SetNextWindowPos(ImVec2(size.x * 0.5f, size.y * 0.42f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    pushPopupStyle();
    const bool open = ImGui::BeginPopup(id, ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    if (!open) return;
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float inner = w - space::lg * 2;
    float y = o.y;
    // 3: Build > Tools, every path, opened whether or not anything is missing.
    const int mode = std::clamp(p.setupFor, 0, 3);
    const char* titles[4] = {"Set up Play", "Set up Export", "Set up Run on hardware", "Tools"};
    const char* blurbs[4] = {
        "Play exports the scene and boots it in pcsx-redux on your psxsplash build.",
        "Export puts the scene on a disc image with the CD-ROM build of psxsplash.",
        "Uploads psxsplash to a console at the Unirom shell, then serves it the scene over the cable.",
        "The programs Play, Export and Run on hardware use. Locate picks another file."};
    text(dl, ImVec2(o.x, y), f.semibold, type::title, color::text, titles[mode]);
    y += 24;
    text(dl, ImVec2(o.x, y), f.regular, type::label, color::textDim, blurbs[mode]);
    y += 30;

    const editor::PlayTools eff = editor::withDefaults(p.tools, p.bundleDir);
    // With an overlay on, Play and Run boot the build beside it that has it: that file is the one shown.
    // With the boot logo off it is the -nologo build, or the one with the
    // logo when there is none beside it: `logoNote` says so under the rows.
    std::string logoNote, discNote;
    const std::filesystem::path engine = editor::engineFor(eff, &logoNote);
    const std::filesystem::path discExe =
        editor::discEngineFor(eff.disc, editor::loadDiscSettings(doc.projectRoot()).bootLogo, &discNote);
    if (mode == 1) logoNote = discNote;
    if (mode == 3 && !discNote.empty()) logoNote += (logoNote.empty() ? "" : "\n") + discNote;
    const char* engineLabel = eff.overlayPerf && eff.overlayRooms ? "psxsplash build (perf + rooms overlays)"
                              : eff.overlayPerf                   ? "psxsplash build (performance overlay)"
                              : eff.overlayRooms                  ? "psxsplash build (room debug overlay)"
                                                                  : "psxsplash build";
    struct Row {
        const char* label;
        const std::filesystem::path* path;
        bool optional;
        const char* filter;
    } rows[] = {{"pcsx-redux", &eff.redux, false, nullptr},
                {engineLabel, &engine, false, "ps-exe"},
                {"BIOS", &eff.bios, true, "bin"},
                {"psxsplash disc build", &discExe, false, "ps-exe"},
                {"pcsx-redux web build (folder)", &eff.reduxWeb, true, nullptr}};
    static const SDL_DialogFileFilter exeFilter[] = {{"PlayStation executable", "ps-exe;exe"}};
    static const SDL_DialogFileFilter biosFilter[] = {{"BIOS image", "bin;rom"}};
    // Each popup lists what its own action runs.
    const int shown[4][5] = {{0, 1, 2, -1, -1}, {3, -1, -1, -1, -1}, {1, -1, -1, -1, -1}, {0, 1, 2, 3, 4}};
    for (int i : shown[mode]) {
        if (i < 0) continue;
        const Row& r = rows[i];
        ImGui::PushID(i);
        const float rowH = 44;
        dl->AddRectFilled(ImVec2(o.x, y), ImVec2(o.x + inner, y + rowH), color::field, radius::field);
        text(dl, ImVec2(o.x + space::md, y + 6), f.medium, type::body, color::text, r.label);
        std::error_code ec;
        std::string sub;
        ImU32 tone = color::textFaint;
        if (r.path->empty()) {
            sub = i == 4       ? "Optional: Export for the Web needs it"
                  : r.optional ? "Optional: pcsx-redux uses its own"
                               : "Not set";
            if (!r.optional) tone = color::warn;
        } else if (i == 4 ? !std::filesystem::is_directory(*r.path, ec)
                          : !std::filesystem::is_regular_file(*r.path, ec)) {
            sub = "Not found: " + utf8(*r.path);
            tone = color::bad;
        } else {
            sub = utf8(*r.path);
        }
        ImGui::PushClipRect(ImVec2(o.x, y), ImVec2(o.x + inner - 100, y + rowH), true);
        text(dl, ImVec2(o.x + space::md, y + 24), f.regular, type::caption, tone, sub.c_str());
        ImGui::PopClipRect();
        const float bw = buttonWidth(icon::folderOpen, "Locate");
        static const char* const locateIds[] = {"locate.redux", "locate.psxsplash", "locate.bios", "locate.disc",
                                                "locate.reduxweb"};
        if (button(locateIds[i], ImVec2(o.x + inner - bw - space::sm, y + (rowH - size::field - 6) * 0.5f),
                   icon::folderOpen, "Locate", ButtonKind::Secondary)) {
            const SDL_DialogFileFilter* flt = i == 1 || i == 3 ? exeFilter : i == 2 ? biosFilter : nullptr;
            if (i == 4)
                ui::showOpenFolderDialog("tool", onToolPicked, reinterpret_cast<void*>(static_cast<intptr_t>(i)),
                                         nullptr, false);
            else
                ui::showOpenFileDialog("tool", onToolPicked, reinterpret_cast<void*>(static_cast<intptr_t>(i)), flt,
                                       flt ? 1 : 0, nullptr, false);
        }
        ImGui::PopID();
        y += rowH + space::sm;
    }
    if (!logoNote.empty()) {
        const ImVec4 clip(o.x, y, o.x + inner, y + 400);
        dl->AddText(f.regular, type::caption, ImVec2(o.x, y), color::warn, logoNote.c_str(), nullptr, inner, &clip);
        y += f.regular->CalcTextSizeA(type::caption, FLT_MAX, inner, logoNote.c_str()).y + space::sm;
    }
    if (mode == 2) {
        // The port: typed, or one of those found on this machine.
        const float rowH = 44;
        dl->AddRectFilled(ImVec2(o.x, y), ImVec2(o.x + inner, y + rowH), color::field, radius::field);
        text(dl, ImVec2(o.x + space::md, y + 6), f.medium, type::body, color::text, "Serial port");
        text(dl, ImVec2(o.x + space::md, y + 24), f.regular, type::caption,
             p.tools.port.empty() ? color::warn : color::textFaint,
             p.tools.port.empty() ? "Not set" : "115200 baud, 8N2");
        const float fx = o.x + 150, fw = inner - 150 - space::sm;
        ImGui::SetCursorScreenPos(ImVec2(fx, y + (rowH - size::field) * 0.5f));
        ImGui::SetNextItemWidth(fw);
        ImGui::PushFont(f.regular, type::body);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, color::raised);
        ImGui::PushStyleColor(ImGuiCol_Text, color::text);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(space::sm, (size::field - type::body) * 0.5f - 1));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, radius::field);
        if (ImGui::InputTextWithHint("##port", "COM3, /dev/ttyUSB0, or tcp:localhost:6699", p.tools.port.data(),
                                     p.tools.port.capacity() + 1, ImGuiInputTextFlags_CallbackResize, resizePort,
                                     &p.tools.port) &&
            !p.settingsFile.empty())
            editor::savePlayTools(p.settingsFile, p.tools);
        interactiveRects().push_back(ImRect(ImVec2(fx, y), ImVec2(fx + fw, y + rowH)));
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
        ImGui::PopFont();
        y += rowH + space::sm;
        if (!p.ports.empty()) {
            text(dl, ImVec2(o.x, y + 6), f.regular, type::caption, color::textFaint, "Found:");
            const float left = o.x + 50;
            float px = left;
            for (size_t i = 0; i < p.ports.size() && i < 16; ++i) {
                const float bw = buttonWidth(nullptr, p.ports[i].c_str());
                if (px > left && px + bw > o.x + inner) {  // wrap
                    px = left;
                    y += size::field + 6 + space::xs;
                }
                ImGui::PushID(int(i) + 100);
                if (button("port", ImVec2(px, y), nullptr, p.ports[i].c_str(),
                           p.tools.port == p.ports[i] ? ButtonKind::Secondary : ButtonKind::Ghost)) {
                    p.tools.port = p.ports[i];
                    if (!p.settingsFile.empty()) editor::savePlayTools(p.settingsFile, p.tools);
                }
                px += bw + space::xs;
                ImGui::PopID();
            }
            y += size::field + 6 + space::sm;
        }
    }
    y += space::sm;
    const editor::PlayTools effNow = editor::withDefaults(p.tools, p.bundleDir);
    const bool ready = mode == 3 || (mode == 1   ? editor::missingDiscTools(effNow)
                                     : mode == 2 ? editor::missingHardwareTools(effNow)
                                                 : editor::missingTools(effNow))
                                        .empty();
    const char* goIcons[4] = {icon::play, icon::package, icon::cpu, icon::check};
    const char* goLabels[4] = {"Play", "Export", "Run", "Done"};
    const char* goIcon = goIcons[mode];
    const char* goLabel = goLabels[mode];
    const float pw = buttonWidth(goIcon, goLabel), cw = buttonWidth(icon::x, "Cancel");
    float bx = o.x + inner - pw;
    if (ready) {
        if (button("go", ImVec2(bx, y), goIcon, goLabel, ButtonKind::Primary)) {
            ImGui::CloseCurrentPopup();
            if (mode == 1)
                startExport(st, doc);
            else if (mode == 2)
                toggleRun(st, doc);
            else if (mode == 0)
                togglePlay(st, doc);
        }
    }
    if (button("cancel", ImVec2(bx - cw - space::sm, y), icon::x, "Cancel", ButtonKind::Ghost))
        ImGui::CloseCurrentPopup();
    y += size::field + 6;
    // The buttons above registered items at absolute positions; size the popup from its top.
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(inner, y - o.y));
    ImGui::EndPopup();
}

// Title-bar menu labels this frame, for placing the open menu under its label.
ImRect g_menuRects[7];  // the six menus, then the Players button

// A press outside an open menu closes it; when that press lands on the same
// label, its release must not open the menu again.
int g_menuIgnoreClick = -1;

// The bottom dock: the Timeline and Frame tabs show while they are open,
// the Console tab while the console is docked; the one in front draws. The
// Project and Timeline tabs leave it while out in their own windows (#345).
bool projectOut(const State& st) { return st.play.tools.projectWindow.detached; }

bool timelineOut(const State& st) { return st.play.tools.timelineWindow.detached; }

// The Scene view (the 3D viewport) out in its own window (#345).
bool viewOut(const State& st) { return st.play.tools.viewWindow.detached; }

bool timelineDocked(const State& st) { return st.timeline.open && !timelineOut(st); }

bool timelineInFront(const State& st) { return timelineDocked(st) && st.bottomTab == State::BottomTab::Timeline; }

bool frameInFront(const State& st) { return st.frame.open && st.bottomTab == State::BottomTab::Frame; }

// The Console tab is in the bottom dock while the output is docked and not out in its own window (#345).
bool consoleTabShown(const State& st) { return st.play.tools.consoleDocked && !st.play.tools.consoleWindow.detached; }

bool consoleInFront(const State& st) { return consoleTabShown(st) && st.bottomTab == State::BottomTab::Console; }

bool debuggerInFront(const State& st) { return st.debugger.open && st.bottomTab == State::BottomTab::Debugger; }

}  // namespace mainscreen
