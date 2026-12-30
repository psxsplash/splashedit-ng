#include "test_helpers.hh"

using namespace edtest;

namespace {

static void setEnv(const char* k, const char* v) {
#ifdef _WIN32
    _putenv_s(k, v);
#else
    if (*v)
        setenv(k, v, 1);
    else
        unsetenv(k);
#endif
}

void testPlay() {
    namespace fs = std::filesystem;
    const fs::path src = SPLASHEDIT_SOURCE_DIR;
    const fs::path project = src / "examples" / "courtyard";
    splash::Scene scene = splash::loadScene(project / "courtyard.scene");
    const fs::path dir = g_outDir / "play";
    fs::remove_all(dir);

    // The export lands under the names psxsplash's PCdrv loader opens.
    splash::ExportResult r = editor::exportForPlay(scene, project, dir);
    CHECK(r.ok());
    std::error_code ec;
    CHECK(fs::file_size(dir / "scene_0.splashpack", ec) == r.stats.splashpackBytes && r.stats.splashpackBytes > 0);
    CHECK(fs::file_size(dir / "scene_0.vram", ec) == r.stats.vramFileBytes && r.stats.vramFileBytes > 0);
    CHECK(fs::exists(dir / "scene_0.spu"));

    // A failed export leaves nothing behind to boot.
    splash::Scene bad = scene;
    splash::Object o = named("broken");
    o.mesh = splash::MeshComponent{};
    o.mesh->mesh = "no/such.mesh";  // and no materials: an export error
    bad.objects.push_back(o);
    splash::ExportResult b = editor::exportForPlay(bad, project, dir);
    CHECK(!b.ok());
    CHECK(!fs::exists(dir / "scene_0.splashpack") && !fs::exists(dir / "scene_0.vram") &&
          !fs::exists(dir / "scene_0.spu"));

    // Live edits: a good export replaces the files and bumps the flag the game
    // polls; a bad one leaves both as they were. Play writes the flag at 0.
    auto flag = [&] {
        std::ifstream in(dir / "reload.flag");
        std::string v;
        std::getline(in, v);
        return v;
    };
    CHECK(editor::exportForPlay(scene, project, dir).ok() && !fs::exists(dir / "reload.flag"));
    CHECK(editor::writeReloadFlag(dir, 0) && flag() == "0");
    splash::Scene moved = scene;
    moved.objects.push_back(named("added during play"));
    splash::ExportResult lr = editor::reloadForPlay(moved, project, dir, 3);
    CHECK(lr.ok() && flag() == "3");
    CHECK(fs::file_size(dir / "scene_0.splashpack", ec) == lr.stats.splashpackBytes);
    const auto packTime = fs::last_write_time(dir / "scene_0.splashpack", ec);
    CHECK(!editor::reloadForPlay(bad, project, dir, 4).ok());
    CHECK(flag() == "3" && fs::exists(dir / "scene_0.vram") &&
          fs::last_write_time(dir / "scene_0.splashpack", ec) == packTime);
    // Issue #358: refused access to a build file says a previous player
    // (an orphan from an editor that crashed) still has it; another failure does not.
    {
        const std::string held =
            splash::replaceError(dir / "psxsplash.bin", std::make_error_code(std::errc::permission_denied));
        CHECK(held.rfind("Cannot replace ", 0) == 0 && held.find("psxsplash.bin: ") != std::string::npos);
        CHECK(held.find("a previous player, pcsx-redux, is probably still running") != std::string::npos);
        CHECK(held.find('\n') == std::string::npos);
        const std::string other =
            splash::replaceError(dir / "psxsplash.bin", std::make_error_code(std::errc::no_space_on_device));
        CHECK(other.find("Cannot replace ") == 0 && other.find("previous player") == std::string::npos);
#ifdef _WIN32
        // What MoveFileEx reports over a file pcsx-redux has open, as Win32 codes.
        CHECK(splash::replaceError(dir / "psxsplash.bin", std::error_code(5, std::system_category()))
                  .find("previous player") != std::string::npos);
        CHECK(splash::replaceError(dir / "psxsplash.bin", std::error_code(32, std::system_category()))
                  .find("previous player") != std::string::npos);
#endif
    }

    // Settings: round trip (non-ASCII path), missing file, unknown keys.
    const fs::path cfg = g_outDir / "play" / "play.cfg";
    editor::PlayTools t;
    t.redux = fs::path(u8"/opt/rédux/pcsx-redux");
    t.psxsplash = "/x/psxsplash.ps-exe";
    t.disc = "/x/psxsplash-cdrom.ps-exe";
    t.port = "tcp:localhost:6699";
    t.reduxWeb = fs::path(u8"/opt/rédux/web");
    CHECK(editor::savePlayTools(cfg, t));
    { std::ofstream(cfg, std::ios::app) << "colour=blue\nnot a pair\n"; }
    editor::PlayTools l = editor::loadPlayTools(cfg);
    CHECK(l.redux == t.redux && l.psxsplash == t.psxsplash && l.bios.empty() && l.disc == t.disc && l.port == t.port &&
          l.reduxWeb == t.reduxWeb);
    editor::PlayTools noPort = l;
    noPort.port.clear();
    CHECK(editor::missingHardwareTools(noPort).size() == 2);  // the build is not on disk either
    editor::PlayTools none = editor::loadPlayTools(dir / "absent.cfg");
    CHECK(none.redux.empty() && none.psxsplash.empty());

    // Environment fills only what the settings left empty.
    setEnv("SPLASHEDIT_PSXSPLASH", "/env/psxsplash.ps-exe");
    setEnv("SPLASHEDIT_REDUX", "/env/pcsx-redux");
    editor::PlayTools onDisk = l;
    onDisk.redux = cfg;  // an existing file stands in for the programs
    onDisk.psxsplash = cfg;
    editor::PlayTools e = editor::withDefaults(onDisk);
    CHECK(e.redux == cfg && e.psxsplash == cfg);
    // A saved path that is gone falls through to what is there now.
    editor::PlayTools gone = editor::withDefaults(l);
    CHECK(gone.redux == fs::path("/env/pcsx-redux") && gone.psxsplash == fs::path("/env/psxsplash.ps-exe"));
    editor::PlayTools e2 = editor::withDefaults({});
    CHECK(e2.redux == fs::path("/env/pcsx-redux") && e2.psxsplash == fs::path("/env/psxsplash.ps-exe"));

    // A packaged editor carries redux/ and engine/ beside itself; the
    // environment still wins over them, and they win over PATH.
    fs::path bundle = dir / "bundle";
    fs::create_directories(bundle / "redux");
    fs::create_directories(bundle / "engine");
    std::ofstream(bundle / "redux" / "pcsx-redux") << "x";
    std::ofstream(bundle / "engine" / "psxsplash.ps-exe") << "x";
    CHECK(!editor::missingDiscTools(editor::withDefaults({}, bundle)).empty());
    std::ofstream(bundle / "engine" / "psxsplash-cdrom.ps-exe") << "x";
    setEnv("SPLASHEDIT_DISC_ENGINE", "/env/psxsplash-cdrom.ps-exe");
    editor::PlayTools envWins = editor::withDefaults({}, bundle);
    CHECK(envWins.redux == fs::path("/env/pcsx-redux") && envWins.psxsplash == fs::path("/env/psxsplash.ps-exe") &&
          envWins.disc == fs::path("/env/psxsplash-cdrom.ps-exe"));
    setEnv("SPLASHEDIT_PSXSPLASH", "");
    setEnv("SPLASHEDIT_REDUX", "");
    setEnv("SPLASHEDIT_DISC_ENGINE", "");
    editor::PlayTools fromBundle = editor::withDefaults({}, bundle);
    CHECK(fromBundle.redux == bundle / "redux" / "pcsx-redux" &&
          fromBundle.psxsplash == bundle / "engine" / "psxsplash.ps-exe" &&
          fromBundle.disc == bundle / "engine" / "psxsplash-cdrom.ps-exe");
    CHECK(editor::missingTools(fromBundle).empty());
    CHECK(editor::missingDiscTools(fromBundle).empty());
    editor::PlayTools empty = editor::withDefaults({}, dir / "nothing-here");
    CHECK(empty.psxsplash.empty());
    // A stale saved build loses to the packaged one.
    editor::PlayTools stale;
    stale.psxsplash = dir / "old-build" / "psxsplash.ps-exe";
    CHECK(editor::withDefaults(stale, bundle).psxsplash == bundle / "engine" / "psxsplash.ps-exe");

    // Windows: the pcsx-redux.exe launcher hands off to pcsx-redux.main, so
    // Play runs .main directly when it is there.
    fs::path win = dir / "winbundle";
    fs::create_directories(win / "redux");
    std::ofstream(win / "redux" / "pcsx-redux.exe") << "x";
    CHECK(editor::withDefaults({}, win).redux == win / "redux" / "pcsx-redux.exe");
    std::ofstream(win / "redux" / "pcsx-redux.main") << "x";
    CHECK(editor::withDefaults({}, win).redux == win / "redux" / "pcsx-redux.main");
    editor::PlayTools picked;
    picked.redux = win / "redux" / "pcsx-redux.exe";
    CHECK(editor::withDefaults(picked).redux == win / "redux" / "pcsx-redux.main");

    // What is missing, and the command once nothing is.
    CHECK(editor::missingTools({}).size() == 2);
    editor::PlayTools real;
    real.redux = dir / "play.cfg";  // any existing file stands in for the programs here
    real.psxsplash = dir / "play.cfg";
    CHECK(editor::missingTools(real).empty());
    real.bios = dir / "absent.bin";
    CHECK(editor::missingTools(real).size() == 1);
    real.bios.clear();
    std::vector<std::string> cmd = editor::reduxCommand(t, "/b");
    std::vector<std::string> want = {(const char*)u8"/opt/rédux/pcsx-redux",
                                     "-run",
                                     "-fastboot",
                                     "-no-ui",
                                     "-shmdisplay",
                                     "-loadexe",
                                     "/x/psxsplash.ps-exe",
                                     "-pcdrv",
                                     "-pcdrvbase",
                                     "/b"};
    CHECK(cmd == want);
    t.bios = "/x/openbios.bin";
    cmd = editor::reduxCommand(t, "/b");
    CHECK(cmd.size() == want.size() + 2 && cmd[5] == "-bios" && cmd[6] == "/x/openbios.bin");
}

// Play's disc (#345): the project's disc.json tracks and movies as
// dir/playdisc.cue, which reduxCommand mounts with -iso; none without either,
// kept when they are unchanged, rewritten when one changes, a warning when one
// fails (no music then; a bad movie is left out); movies only for an engine
// that plays them over PCdrv.
void testPlayDisc() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "playdisc";
    fs::remove_all(dir);
    const fs::path project = dir / "proj", play = dir / "play";
    fs::create_directories(project / "audio");
    fs::create_directories(play);
    fs::copy_file(fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "audio" / "noise22.wav", project / "audio" / "a.wav");
    editor::PlayTools t;
    t.redux = "/r/pcsx-redux";
    t.psxsplash = "/x/psxsplash.ps-exe";
    auto isoOf = [&]() -> std::string {
        const std::vector<std::string> cmd = editor::reduxCommand(t, play);
        for (size_t i = 0; i + 1 < cmd.size(); i++)
            if (cmd[i] == "-iso") return cmd[i + 1];
        return {};
    };
    auto slurp = [](const fs::path& f) { return fileBytes(f); };
    const fs::path cue = play / splash::kPlayDiscCue, bin = play / splash::kPlayDiscImage;
    const std::string cueText = std::string((const char*)(play / splash::kPlayDiscCue).u8string().c_str());

    // No tracks: no disc, no -iso.
    splash::PlayDisc m = editor::discForPlay(project, play, {});
    CHECK(m.cue.empty() && !m.written && m.warnings.empty());
    CHECK(!fs::exists(cue) && isoOf().empty());

    // A track: the disc, its cue mounted.
    splash::DiscSettings ds;
    ds.tracks = {"audio/a.wav"};
    CHECK(editor::saveDiscSettings(project, ds));
    m = editor::discForPlay(project, play, {});
    CHECK(m.cue == cue && m.written && m.warnings.empty());
    const std::string sheet = slurp(cue);
    CHECK(sheet.find("FILE \"playdisc.bin\" BINARY") != std::string::npos);
    CHECK(sheet.find("TRACK 01 MODE2/2352") != std::string::npos);
    CHECK(sheet.find("TRACK 02 AUDIO") != std::string::npos);
    CHECK(sheet.find("TRACK 03") == std::string::npos);
    CHECK(fs::file_size(bin) % 2352 == 0 && fs::file_size(bin) > 150 * 2352);
    CHECK(isoOf() == cueText);
    // -iso goes after the PCdrv flags; the rest of the command is as before.
    const std::vector<std::string> cmd = editor::reduxCommand(t, play);
    CHECK(cmd.size() == 12 && cmd[9] == std::string((const char*)play.u8string().c_str()) && cmd[10] == "-iso");

    // Unchanged tracks: the image is not written again.
    std::ofstream(bin, std::ios::binary | std::ios::trunc) << "kept";
    m = editor::discForPlay(project, play, {});
    CHECK(m.cue == cue && !m.written && m.warnings.empty());
    CHECK(slurp(bin) == "kept");
    // A changed track: written again.
    fs::last_write_time(project / "audio" / "a.wav",
                        fs::last_write_time(project / "audio" / "a.wav") + std::chrono::seconds(5));
    m = editor::discForPlay(project, play, {});
    CHECK(m.cue == cue && m.written && slurp(bin) != "kept");

    // A track that is not there: a warning, no disc, no -iso.
    ds.tracks = {"audio/a.wav", "audio/gone.wav"};
    CHECK(editor::saveDiscSettings(project, ds));
    m = editor::discForPlay(project, play, {});
    CHECK(m.cue.empty() && m.warnings.size() == 1);
    CHECK(!m.warnings.empty() && m.warnings[0].rfind("music track 3: ", 0) == 0);
    CHECK(!fs::exists(cue) && !fs::exists(bin) && isoOf().empty());

    // Tracks removed: the files go.
    ds.tracks = {"audio/a.wav"};
    CHECK(editor::saveDiscSettings(project, ds));
    CHECK(!editor::discForPlay(project, play, {}).cue.empty() && !isoOf().empty());
    ds.tracks.clear();
    CHECK(editor::saveDiscSettings(project, ds));
    m = editor::discForPlay(project, play, {});
    CHECK(m.cue.empty() && m.warnings.empty());
    CHECK(!fs::exists(cue) && !fs::exists(bin) && !fs::exists(play / splash::kPlayDiscKey) && isoOf().empty());
    // Movies: an engine that cannot open them over PCdrv gets none, and a warning.
    auto writeFile = [](const fs::path& f, const std::string& bytes) { std::ofstream(f, std::ios::binary) << bytes; };
    const fs::path oldEngine = dir / "old.ps-exe", newEngine = dir / "new.ps-exe";
    writeFile(oldEngine, "PS-X EXE scene_%d.splashpack");
    writeFile(newEngine, "PS-X EXE FileLoader: movies from the disc in the drive, %u files");
    CHECK(!editor::playsMoviesOverPcdrv(oldEngine) && editor::playsMoviesOverPcdrv(newEngine));
    CHECK(!editor::playsMoviesOverPcdrv(dir / "none.ps-exe"));
    // A two-sector STR in the 2336-byte layout: 2336-byte sectors, a video subheader and an MDEC frame header.
    std::string str;
    for (int i = 0; i < 2; i++) {
        std::string sector(splash::kMode2Sector, '\0');
        const uint8_t sub[8] = {1, 1, 0x48, 0, 1, 1, 0x48, 0};
        const uint8_t head[32] = {0x60, 0x01, 0x01, 0x80, uint8_t(i), 0,    2,    0, 1, 0,    0, 0, 0xe0, 0x07,
                                  0,    0,    0x40, 0x01, 0xf0,       0x00, 0x40, 0, 0, 0x38, 2, 0, 2,    0};
        std::memcpy(sector.data(), sub, 8);
        std::memcpy(sector.data() + 8, head, 32);
        str += sector;
    }
    fs::create_directories(project / "movies");
    writeFile(project / "movies" / "intro.str", str);
    writeFile(project / "movies" / "bad.str", "not a movie");
    ds.tracks.clear();
    ds.movies = {"movies/intro.str"};
    CHECK(editor::saveDiscSettings(project, ds));
    m = editor::discForPlay(project, play, oldEngine);
    CHECK(m.cue.empty() && m.warnings.size() == 1 && isoOf().empty());
    CHECK(!m.warnings.empty() && m.warnings[0].find("Build > Disc image") != std::string::npos);
    // A movie-playing engine: the movie in an archive on track 1, no music track.
    m = editor::discForPlay(project, play, newEngine);
    CHECK(m.cue == cue && m.written && m.warnings.empty() && isoOf() == cueText);
    {
        const std::string sheet2 = slurp(cue), image = slurp(bin);
        CHECK(sheet2.find("TRACK 01 MODE2/2352") != std::string::npos && sheet2.find("TRACK 02") == std::string::npos);
        // The archive index psxsplash opens at LBA 23, in the sector's Form 1 payload.
        CHECK(image.size() > 24 * 2352 && image.compare(23 * 2352 + 24, 8, "PSX-ARC1") == 0);
        CHECK(fs::exists(play / splash::kPlayDiscKey));
    }
    // Unchanged: kept.
    m = editor::discForPlay(project, play, newEngine);
    CHECK(m.cue == cue && !m.written);
    // Music and movies on one disc.
    ds.tracks = {"audio/a.wav"};
    CHECK(editor::saveDiscSettings(project, ds));
    m = editor::discForPlay(project, play, newEngine);
    CHECK(m.cue == cue && m.written && m.warnings.empty());
    CHECK(slurp(cue).find("TRACK 02 AUDIO") != std::string::npos &&
          slurp(bin).compare(23 * 2352 + 24, 8, "PSX-ARC1") == 0);
    // A file that is not a movie: left out with a warning, the rest stays, no cache.
    ds.movies = {"movies/intro.str", "movies/bad.str"};
    CHECK(editor::saveDiscSettings(project, ds));
    m = editor::discForPlay(project, play, newEngine);
    CHECK(m.cue == cue && m.written && m.warnings.size() == 1);
    CHECK(!m.warnings.empty() && m.warnings[0].rfind("movie bad.str: ", 0) == 0);
    CHECK(!fs::exists(play / splash::kPlayDiscKey) && slurp(cue).find("TRACK 02 AUDIO") != std::string::npos);
    // Nothing left: the files go.
    ds.tracks.clear();
    ds.movies.clear();
    CHECK(editor::saveDiscSettings(project, ds));
    m = editor::discForPlay(project, play, newEngine);
    CHECK(m.cue.empty() && !fs::exists(cue) && !fs::exists(bin) && isoOf().empty());
}

// Play with 2 linked consoles: each console's pcsx.json (the SIO1 keys redux
// reads, Clienthost with its lowercase h), its directory and -portable
// command, the capture redirect, the port helpers, the players setting and
// the link reporter's lines.
// What Play writes into redux's -shmdisplay header: who drives each player,
// the words that makes (slot masks, device types, mouse motion to add), and
// the writer, which leaves a version 1 header's bytes past hostPads alone.
void testHostInput() {
    using editor::PlayDevice;
    namespace shm = editor::shm;
    // Pad bits, active-low (the app's padbit).
    struct padbit {
        enum : uint16_t { start = 1 << 3, up = 1 << 4, circle = 1 << 13, cross = 1 << 14, square = 1 << 15 };
    };
    // A block whose header says `version` and `headerSize`, the rest 0xAB.
    auto block = [](uint32_t version, uint32_t headerSize, size_t size = 4096) {
        std::vector<uint8_t> b(size, 0xab);
        std::memcpy(b.data() + 0, "PXSD", 4);
        std::memcpy(b.data() + shm::kVersion, &version, 4);
        std::memcpy(b.data() + shm::kHeaderSize, &headerSize, 4);
        return b;
    };
    auto u32 = [](const std::vector<uint8_t>& b, size_t off) {
        uint32_t v;
        std::memcpy(&v, b.data() + off, 4);
        return v;
    };
    auto setI32 = [](std::vector<uint8_t>& b, size_t off, int32_t v) { std::memcpy(b.data() + off, &v, 4); };

    // Version gating: 2 and a header (and mapping) of 132 bytes or more.
    {
        std::vector<uint8_t> v1 = block(1, 60), v2 = block(2, 132), shortHdr = block(2, 60),
                             shortMap = block(2, 132, 100);
        CHECK(!editor::shmHasV2(v1.data(), v1.size()) && editor::shmHasV2(v2.data(), v2.size()));
        CHECK(!editor::shmHasV2(shortHdr.data(), shortHdr.size()) &&
              !editor::shmHasV2(shortMap.data(), shortMap.size()) && !editor::shmHasV2(nullptr, 4096));
        std::vector<uint8_t> v3 = block(3, 200);
        CHECK(editor::shmHasV2(v3.data(), v3.size()));
        // The version decides on its own: a version 1 header as big as a version 2 one is still version 1,
        // and the writer leaves its bytes past hostPads alone.
        std::vector<uint8_t> big1 = block(1, 132);
        CHECK(!editor::shmHasV2(big1.data(), big1.size()));
        editor::ShmInput in;
        in.multitap[0] = 1;
        in.device[0] = shm::kMouse;
        in.mouseDX[0] = 9;
        editor::writeShmInput(big1.data(), big1.size(), in);
        bool kept = true;
        for (size_t i = shm::kMultitap; i < shm::kV2Size; ++i) kept = kept && big1[i] == 0xab;
        CHECK(kept && u32(big1, shm::kHostInput) == 1);
    }

    // Defaults: every player a pad, no tap. Keyboard and gamepad 1 on player 1, gamepad 2 on player 2.
    const editor::PlayInput def;
    {
        const editor::ControllerMap m = editor::mapControllers(def, 2, true);
        CHECK(m.keyboard == 0 && m.gamepad[0] == 0 && m.gamepad[1] == 1 && m.mouse < 0);
        CHECK(m.present[0] && m.present[1] && !m.present[2] && !m.present[7]);
        CHECK(editor::describeControllers(def, m, true) ==
              (std::vector<std::string>{"Player 1: keyboard + gamepad 1", "Player 2: gamepad 2"}));
        // None connected: player 2 has nothing, player 1 the keyboard.
        const editor::ControllerMap none = editor::mapControllers(def, 0, true);
        CHECK(none.keyboard == 0 && none.gamepad[0] == -1 && none.gamepad[1] == -1);
        CHECK(editor::describeControllers(def, none, true)[1] ==
              "Player 2: no gamepad connected (pcsx-redux's own port setting)");
    }
    // Version 1: Play as before, whatever the settings ask.
    {
        editor::PlayInput in;
        in.device[0] = PlayDevice::Mouse;
        in.multitap = {true, true};
        const editor::ControllerMap m = editor::mapControllers(in, 4, false);
        CHECK(m.keyboard == 0 && m.gamepad[0] == 0 && m.gamepad[1] == -1 && m.mouse < 0 && !m.present[2]);
        CHECK(editor::describeControllers(in, m, false) ==
              (std::vector<std::string>{"Player 1: keyboard + gamepad 1",
                                        "Player 2: nothing (this pcsx-redux takes input for player 1 only)"}));
        editor::HostFrame fr;
        fr.keyboard = 0xffff & ~padbit::cross;
        fr.gamepads = {uint16_t(0xffff & ~padbit::start), uint16_t(0xffff & ~padbit::circle)};
        const editor::ShmInput s = editor::shmInput(in, m, fr);
        CHECK(s.pads[0] == (0xffffu & ~padbit::cross & ~padbit::start) && s.pads[1] == 0xffff);
        // The writer leaves everything past hostPads as redux put it, and sets hostInput.
        std::vector<uint8_t> b = block(1, 60);
        editor::writeShmInput(b.data(), b.size(), s);
        bool untouched = true;
        for (size_t i = shm::kMultitap; i < shm::kV2Size; ++i) untouched = untouched && b[i] == 0xab;
        CHECK(untouched && u32(b, shm::kHostPads) == s.pads[0] && u32(b, shm::kHostPads + 4) == 0xffff &&
              u32(b, shm::kHostInput) == 1);
    }
    // Player 1 a mouse, a tap on port 1: gamepads 1-3 go to players 2, 3 and 4, the keyboard to player 2;
    // with 3 gamepads player 5's slot stays empty.
    {
        editor::PlayInput in;
        in.device[0] = PlayDevice::Mouse;
        in.multitap[0] = true;
        const editor::ControllerMap m = editor::mapControllers(in, 3, true);
        CHECK(m.mouse == 0 && m.gamepad[0] == -1 && m.keyboard == 1 && m.gamepad[1] == 0 && m.gamepad[2] == 1 &&
              m.gamepad[3] == 2 && m.gamepad[4] == -1 && m.present[4] && !m.present[5]);
        CHECK(editor::describeControllers(in, m, true) ==
              (std::vector<std::string>{"Player 1: mouse (click the game to capture it)",
                                        "Player 2: keyboard + gamepad 1", "Player 3: gamepad 2", "Player 4: gamepad 3",
                                        "Player 5: empty slot, no gamepad connected"}));
        editor::HostFrame fr;
        fr.gamepads = {0xffff, uint16_t(0xffff & ~padbit::square), uint16_t(0xffff & ~padbit::up)};
        fr.mouseDX = 7;
        fr.mouseDY = -3;
        fr.mouseButtons = 1 | 4;  // bit 2 is not a mouse button
        fr.mouseCaptured = true;
        editor::ShmInput s = editor::shmInput(in, m, fr);
        CHECK(s.device[0] == shm::kMouse && s.device[1] == shm::kDigital && s.multitap[0] == 1 && s.multitap[1] == 0);
        CHECK(s.slots[0][1] == (0xffffu & ~padbit::square) && s.slots[0][2] == (0xffffu & ~padbit::up) &&
              s.slots[0][3] == shm::kSlotEmpty && s.slots[1][1] == shm::kSlotEmpty && s.slots[0][0] == shm::kSlotEmpty);
        CHECK(s.mouseDX[0] == 7 && s.mouseDY[0] == -3 && s.mouseButtons[0] == 1 && s.mouseDX[1] == 0 &&
              s.pads[0] == 0xffff);
        // Written into a version 2 header: at redux's offsets, the motion added to what redux has not taken.
        std::vector<uint8_t> b = block(2, 132);
        setI32(b, shm::kMouseDX, 5);
        setI32(b, shm::kMouseDY, 0);
        setI32(b, shm::kMouseDX + 4, 0);
        setI32(b, shm::kMouseDY + 4, 0);
        editor::writeShmInput(b.data(), b.size(), s);
        editor::writeShmInput(b.data(), b.size(), s);
        CHECK(int32_t(u32(b, shm::kMouseDX)) == 5 + 14 && int32_t(u32(b, shm::kMouseDY)) == -6 &&
              u32(b, shm::kMouseDX + 4) == 0);
        CHECK(u32(b, shm::kMouseButtons) == 1 && u32(b, shm::kMouseButtons + 4) == 0 &&
              u32(b, shm::kDevice) == shm::kMouse && u32(b, shm::kDevice + 4) == shm::kDigital &&
              u32(b, shm::kMultitap) == 1 && u32(b, shm::kMultitap + 4) == 0);
        CHECK(u32(b, shm::kSlotPads + 4) == (0xffffu & ~padbit::square) &&
              u32(b, shm::kSlotPads + 8) == (0xffffu & ~padbit::up) && u32(b, shm::kSlotPads + 12) == shm::kSlotEmpty &&
              u32(b, shm::kSlotPads + 16 + 4) == shm::kSlotEmpty);
        // Slot A's word is redux's to ignore: the writer leaves it.
        CHECK(u32(b, shm::kSlotPads) == 0xabababab && u32(b, shm::kSlotPads + 16) == 0xabababab &&
              u32(b, shm::kHostInput) == 1);
        // Not captured: no motion, no buttons, the device still a mouse.
        fr.mouseCaptured = false;
        s = editor::shmInput(in, m, fr);
        CHECK(s.mouseDX[0] == 0 && s.mouseDY[0] == 0 && s.mouseButtons[0] == 0 && s.device[0] == shm::kMouse);
        editor::writeShmInput(b.data(), b.size(), s);
        CHECK(int32_t(u32(b, shm::kMouseDX)) == 19 && u32(b, shm::kMouseButtons) == 0);
    }
    // hostDevice plugs a port's device in while something drives its player, every frame: player 2
    // undriven is left to redux (0), and takes a pad the frame a second gamepad shows up.
    {
        editor::HostFrame fr;
        fr.gamepads = {0xffff};
        editor::ShmInput s = editor::shmInput(def, editor::mapControllers(def, 1, true), fr);
        CHECK(s.device[0] == shm::kDigital && s.device[1] == 0 && s.pads[1] == 0xffff);
        fr.gamepads = {0xffff, uint16_t(0xffff & ~padbit::cross)};
        s = editor::shmInput(def, editor::mapControllers(def, 2, true), fr);
        CHECK(s.device[1] == shm::kDigital && s.pads[1] == (0xffffu & ~padbit::cross));
        // Player 1 a mouse, no gamepad: the keyboard drives player 2, so it is plugged in.
        editor::PlayInput in;
        in.device[0] = PlayDevice::Mouse;
        fr.gamepads.clear();
        s = editor::shmInput(in, editor::mapControllers(in, 0, true), fr);
        CHECK(s.device[0] == shm::kMouse && s.device[1] == shm::kDigital);
        // An analog pad with nothing driving it: redux's setting.
        editor::PlayInput an;
        an.device[1] = PlayDevice::Analog;
        s = editor::shmInput(an, editor::mapControllers(an, 1, true), fr);
        CHECK(s.device[1] == 0);
        fr.gamepads = {0xffff, 0xffff};
        s = editor::shmInput(an, editor::mapControllers(an, 2, true), fr);
        CHECK(s.device[1] == shm::kAnalog);
    }
    // Both taps: players 3-8 after player 2, in player order; None players skipped; analog and
    // None on the ports; the host mouse goes to player 2 when player 1 is not one.
    {
        editor::PlayInput in;
        in.multitap = {true, true};
        in.device[1] = PlayDevice::Mouse;
        in.device[3] = PlayDevice::None;
        in.device[0] = PlayDevice::Analog;
        const editor::ControllerMap m = editor::mapControllers(in, 8, true);
        CHECK(m.mouse == 1 && m.keyboard == 0 && m.gamepad[0] == 0 && m.gamepad[1] == -1 && m.gamepad[2] == 1 &&
              m.gamepad[3] == -1 && m.gamepad[4] == 2 && m.gamepad[5] == 3 && m.gamepad[7] == 5 && !m.present[3]);
        const std::vector<std::string> d = editor::describeControllers(in, m, true);
        CHECK(d.size() == 7 && d[0] == "Player 1 (analog pad): keyboard + gamepad 1" &&
              d[1] == "Player 2: mouse (click the game to capture it)" && d[3] == "Player 5: gamepad 3" &&
              d[6] == "Player 8: gamepad 6");
        editor::HostFrame fr;
        fr.gamepads.assign(8, 0xffff);
        const editor::ShmInput s = editor::shmInput(in, m, fr);
        CHECK(s.device[0] == shm::kAnalog && s.device[1] == shm::kMouse && s.slots[0][2] == shm::kSlotEmpty &&
              s.slots[0][1] == 0xffff && s.slots[1][3] == 0xffff && s.multitap[1] == 1);
        // Both ports None: no device override, nothing driven.
        editor::PlayInput off;
        off.device[0] = off.device[1] = PlayDevice::None;
        const editor::ControllerMap mo = editor::mapControllers(off, 2, true);
        const editor::ShmInput so = editor::shmInput(off, mo, fr);
        CHECK(mo.keyboard == -1 && mo.gamepad[0] == -1 && so.device[0] == 0 && so.device[1] == 0 &&
              so.pads[0] == 0xffff);
        CHECK(editor::describeControllers(off, mo, true) ==
              (std::vector<std::string>{"Player 1: none (pcsx-redux's own port setting)",
                                        "Player 2: none (pcsx-redux's own port setting)"}));
        // The mouse player's line follows the capture.
        CHECK(editor::describeControllers(in, m, true, true)[1] == "Player 2: mouse (captured, Esc releases it)");
        // Two mice: the host mouse is player 1's; player 2 is left to redux.
        editor::PlayInput mice;
        mice.device[0] = mice.device[1] = PlayDevice::Mouse;
        const editor::ControllerMap mm = editor::mapControllers(mice, 1, true);
        CHECK(mm.mouse == 0 && mm.keyboard == -1 &&
              editor::describeControllers(mice, mm, true)[1] ==
                  "Player 2: no mouse, the host mouse is player 1's (pcsx-redux's own port setting)");
        const editor::ShmInput sm = editor::shmInput(mice, mm, fr);
        CHECK(sm.device[0] == shm::kMouse && sm.device[1] == 0);
    }
}

// Play's relayed consoles over PCDRV tcp:// (psxsplash#121): only when both
// the engine and redux have "probe:net"; otherwise SIO1, argv unchanged.
void testPlayPcdrvNet() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = g_outDir / "play-pcdrvnet";
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    auto put = [&](const char* name, const std::string& body) {
        std::ofstream(dir / name, std::ios::binary) << body;
        return dir / name;
    };
    std::string big(3 << 20, 'x');  // the name across a 1 MiB read boundary
    big.replace((1 << 20) - 4, 9, "probe:net");
    const fs::path newEngine = put("new.ps-exe", std::string("PS-X EXE\0scene_%d.splashpack\0probe:net\0", 40));
    const fs::path oldEngine = put("old.ps-exe", std::string("PS-X EXE\0scene_%d.splashpack\0", 30));
    const fs::path newRedux = put("pcsx-redux-new", big), oldRedux = put("pcsx-redux-old", std::string(3 << 20, 'y'));
    CHECK(editor::hasPcdrvNet(newEngine) && !editor::hasPcdrvNet(oldEngine));
    CHECK(editor::hasPcdrvNet(newRedux) && !editor::hasPcdrvNet(oldRedux) && !editor::hasPcdrvNet(dir / "missing"));

    editor::PlayTools t;
    t.players = 3;
    t.psxsplash = newEngine;
    t.redux = newRedux;
    editor::RelayWire w = editor::relayWire(t);
    CHECK(w.pcdrvNet && w.note.empty());
    auto u8 = [](const fs::path& p) {
        const std::u8string s = p.u8string();
        return std::string(s.begin(), s.end());
    };
    const std::vector<std::string> base = {u8(newRedux), "-run",        "-fastboot", "-no-ui",     "-shmdisplay",
                                           "-loadexe",   u8(newEngine), "-pcdrv",    "-pcdrvbase", "/b"};
    std::vector<std::string> want = base;
    want.insert(want.end(), {"-pcdrvnet", "-portable", "/b/console2"});
    CHECK(editor::reduxCommand(t, "/b", {}, "/b/console2", w.pcdrvNet) == want);
    std::string err;
    const fs::path c2 = editor::consoleDir(dir, 1);
    CHECK(editor::prepareConsole(c2, false, 41234, &err, !w.pcdrvNet));
    auto slurp = [](const fs::path& f) { return fileBytes(f); };
    const std::string net = slurp(c2 / "pcsx.json");
    CHECK(net == editor::noLinkSettings() && net.find("\"SIO1Client\":false") != std::string::npos &&
          net.find("SIO1ClientPort") == std::string::npos);

    // An engine from before the socket: SIO1 client, argv as it always was.
    t.psxsplash = oldEngine;
    w = editor::relayWire(t);
    CHECK(!w.pcdrvNet && w.note.empty());
    want = base;
    want[6] = u8(oldEngine);
    want.insert(want.end(), {"-portable", "/b/console2"});
    CHECK(editor::reduxCommand(t, "/b", {}, "/b/console2", w.pcdrvNet) == want);
    CHECK(editor::reduxCommand(t, "/b", {}, "/b/console2", w.pcdrvNet) ==
          editor::reduxCommand(t, "/b", {}, "/b/console2"));
    CHECK(editor::prepareConsole(c2, false, 41234, &err, !w.pcdrvNet) &&
          slurp(c2 / "pcsx.json") == editor::linkSettings(false, 41234));
    // The new engine on a redux without -pcdrvnet (which takes the flag silently): SIO1, and a note why.
    t.psxsplash = newEngine;
    t.redux = oldRedux;
    w = editor::relayWire(t);
    CHECK(!w.pcdrvNet && w.note.find("no -pcdrvnet") != std::string::npos && w.note.find("SIO1") != std::string::npos);
    const std::vector<std::string> fallback = editor::reduxCommand(t, "/b", {}, "/b/console2", w.pcdrvNet);
    CHECK(std::find(fallback.begin(), fallback.end(), "-pcdrvnet") == fallback.end());
}

// A CD-ROM psxsplash build booted by Play (or a PCdrv one put on a disc)
// stops on the boot logo: the build report says which build it is.
void testEngineLoaderNote() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = g_outDir / "engine-loader";
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    auto exe = [&](const char* name, const std::string& body) {
        const fs::path p = dir / name;
        std::ofstream(p, std::ios::binary) << std::string("PS-X EXE") + std::string(2040, '\0') + body;
        return p;
    };
    const fs::path pcdrv = exe("pcdrv.ps-exe", "x scene_%d.splashpack x scene_%d.vram");
    const fs::path cdrom = exe("cdrom.ps-exe", "x CDRomDevice::readSectors called with pending action");
    const fs::path archive =
        exe("archive.ps-exe", "x FileLoader: archive of %u files x scene_%d.splashpack x CDRomDevice::readSectors");
    const fs::path neither = exe("neither.ps-exe", "nothing to tell");
    CHECK(editor::engineLoaderNote(pcdrv, false).empty());
    CHECK(editor::engineLoaderNote(cdrom, true).empty());
    const std::string play = editor::engineLoaderNote(cdrom, false);
    CHECK(play.find("cdrom.ps-exe is the CD-ROM build") == 0);
    CHECK(play.find("boot logo") != std::string::npos &&
          play.find("psxsplash.ps-exe from running xmake") != std::string::npos);
    CHECK(editor::engineLoaderNote(pcdrv, true).find("pcdrv.ps-exe is the PCdrv build") == 0 &&
          editor::engineLoaderNote(pcdrv, true).find("psxsplash-cdrom.ps-exe from running xmake") != std::string::npos);
    CHECK(editor::engineLoaderNote(archive, false).empty());
    CHECK(editor::engineLoaderNote(archive, true).empty());
    // No loader's string: Play needs the PCdrv names and it has none, so it gets the CD-ROM build's note.
    CHECK(editor::engineLoaderNote(neither, false).find("neither.ps-exe is the CD-ROM build") == 0);
    CHECK(editor::engineLoaderNote(neither, true).empty());
    CHECK(editor::engineLoaderNote(dir / "missing.ps-exe", false).empty());
    CHECK(editor::engineLoaderNote(dir / "missing.ps-exe", true).empty());
    // The PCdrv names decide, as they do for a disc export, whatever else is in it.
    const fs::path both = exe("both.ps-exe", "x scene_%d.splashpack x CDRomDevice::readSectors");
    CHECK(editor::engineLoaderNote(both, false).empty());
    CHECK(editor::engineLoaderNote(both, true).find("both.ps-exe is the PCdrv build") == 0);
    // From an EngineInfo already read, the same notes.
    for (const fs::path& p : {pcdrv, cdrom, archive, neither, both})
        for (bool disc : {false, true})
            CHECK(editor::engineLoaderNote(splash::engineInfo(p), p, disc) == editor::engineLoaderNote(p, disc));

    // The cache reads the file again when it changes, and gives the defaults for none.
    editor::EngineInfoCache cache;
    const fs::path e = dir / "cached.ps-exe";
    CHECK(cache.get(e).kind == splash::EngineKind::NotExe);
    std::ofstream(e, std::ios::binary) << std::string("PS-X EXE") + std::string(2040, '\0') + "scene_%d.splashpack";
    CHECK(cache.get(e).kind == splash::EngineKind::Pcdrv);
    std::ofstream(e, std::ios::binary) << std::string("PS-X EXE") + std::string(2040, '\0') +
                                              "FileLoader: archive of, more";
    CHECK(cache.get(e).kind == splash::EngineKind::Archive);  // size changed
    fs::remove(e, ec);
    CHECK(cache.get(e).kind == splash::EngineKind::NotExe);
}

// Build > Performance / Room Debug Overlay: Play and Run on hardware boot the
// psxsplash build beside the chosen one that has them; the disc never does.
void testPlayOverlays() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = g_outDir / "play-overlays";
    fs::remove_all(dir, ec);
    const fs::path e = "/x/engine/psxsplash.ps-exe";
    CHECK(editor::overlayEngine(e, false, false) == e);
    CHECK(editor::overlayEngine(e, true, false) == fs::path("/x/engine/psxsplash-perf.ps-exe"));
    CHECK(editor::overlayEngine(e, false, true) == fs::path("/x/engine/psxsplash-rooms.ps-exe"));
    // A variant located as the psxsplash build maps to its siblings, never "-rooms-rooms".
    CHECK(editor::overlayEngine(fs::path("/x/engine/psxsplash-rooms.ps-exe"), false, true) ==
          fs::path("/x/engine/psxsplash-rooms.ps-exe"));
    CHECK(editor::overlayEngine(fs::path("/x/engine/psxsplash-perf-rooms.ps-exe"), true, false) ==
          fs::path("/x/engine/psxsplash-perf.ps-exe"));
    CHECK(editor::overlayEngine(e, true, true) == fs::path("/x/engine/psxsplash-perf-rooms.ps-exe"));
    CHECK(editor::overlayEngine("/y/my build.exe", true, false) == fs::path("/y/my build-perf.exe"));
    CHECK(editor::overlayEngine({}, true, true).empty());

    // The two keys round-trip; a file written before them reads both off.
    const fs::path cfg = dir / "play.cfg";
    for (int k = 0; k < 4; ++k) {
        editor::PlayTools t;
        t.psxsplash = e;
        t.overlayPerf = k & 1;
        t.overlayRooms = k & 2;
        CHECK(editor::savePlayTools(cfg, t));
        const editor::PlayTools l = editor::loadPlayTools(cfg);
        CHECK(l.overlayPerf == t.overlayPerf && l.overlayRooms == t.overlayRooms && l.psxsplash == e);
    }
    { std::ofstream(cfg, std::ios::trunc) << "redux=/r\npsxsplash=/p.ps-exe\nport=COM3\n"; }
    const editor::PlayTools old = editor::loadPlayTools(cfg);
    CHECK(!old.overlayPerf && !old.overlayRooms && old.port == "COM3");

    // A bundle carrying the variants: Play's command boots them, Export keeps the disc build.
    setEnv("SPLASHEDIT_PSXSPLASH", "");
    setEnv("SPLASHEDIT_DISC_ENGINE", "");
    const fs::path bundle = dir / "bundle";
    fs::create_directories(bundle / "engine");
    for (const char* n : {"psxsplash.ps-exe", "psxsplash-cdrom.ps-exe", "psxsplash-perf.ps-exe",
                          "psxsplash-rooms.ps-exe", "psxsplash-perf-rooms.ps-exe"})
        std::ofstream(bundle / "engine" / n) << "x";
    editor::PlayTools want;
    want.redux = cfg;  // any existing file stands in for pcsx-redux
    want.port = "COM3";
    const char* names[4] = {"psxsplash.ps-exe", "psxsplash-perf.ps-exe", "psxsplash-rooms.ps-exe",
                            "psxsplash-perf-rooms.ps-exe"};
    for (int k = 0; k < 4; ++k) {
        want.overlayPerf = k & 1;
        want.overlayRooms = k & 2;
        const editor::PlayTools eff = editor::withDefaults(want, bundle);
        CHECK(editor::engineFor(eff) == bundle / "engine" / names[k]);
        CHECK(eff.disc == bundle / "engine" / "psxsplash-cdrom.ps-exe");
        CHECK(editor::missingTools(eff).empty() && editor::missingHardwareTools(eff).empty());
        const std::vector<std::string> cmd = editor::reduxCommand(eff, "/b");
        // Compared as paths: the bundle default keeps "engine/..." with a forward slash on Windows.
        CHECK(std::find_if(cmd.begin(), cmd.end(), [&](const std::string& a) {
                  return fs::path(a) == bundle / "engine" / names[k];
              }) != cmd.end());
    }
    // A missing variant is reported by name, not swapped for the plain build.
    fs::remove(bundle / "engine" / "psxsplash-rooms.ps-exe", ec);
    want.overlayPerf = false;
    want.overlayRooms = true;
    const editor::PlayTools eff = editor::withDefaults(want, bundle);
    CHECK(editor::engineFor(eff) == bundle / "engine" / "psxsplash-rooms.ps-exe");
    const std::vector<std::string> miss = editor::missingTools(eff), hwMiss = editor::missingHardwareTools(eff);
    CHECK(miss.size() == 1 && miss[0].find("room debug overlay") != std::string::npos &&
          miss[0].find("psxsplash-rooms.ps-exe") != std::string::npos);
    // It says how to make one, naming only the flag that overlay needs.
    CHECK(miss.size() == 1 &&
          miss[0].find("Running xmake in psxsplash builds it under that name") != std::string::npos &&
          miss[0].find("with ROOMDEBUG=1 and save it under that name") != std::string::npos &&
          miss[0].find("FPSOVERLAY") == std::string::npos);
    CHECK(hwMiss.size() == 1 && hwMiss[0].find("psxsplash-rooms.ps-exe") != std::string::npos);
    CHECK(editor::missingDiscTools(eff).empty());
    // The performance overlay build carries the profiler too (#488).
    fs::remove(bundle / "engine" / "psxsplash-perf.ps-exe", ec);
    want.overlayPerf = true;
    want.overlayRooms = false;
    const std::vector<std::string> perfMiss = editor::missingTools(editor::withDefaults(want, bundle));
    CHECK(perfMiss.size() == 1 &&
          perfMiss[0].find("with FPSOVERLAY=1 MEMOVERLAY=1 PROFILER=1 and save it") != std::string::npos);
}

// Play and Run on hardware warn when the engine is older or newer than the
// splashpack version the exported scenes carry.
void testEngineVersionNote() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = g_outDir / "engine-version";
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    auto pack = [&](int v) {
        const char h[4] = {'S', 'P', char(v & 0xFF), char(v >> 8)};
        std::ofstream(dir / "scene_0.splashpack", std::ios::binary).write(h, 4);
    };
    auto engine = [&](const char* name, const std::string& text) {
        std::ofstream(dir / name, std::ios::binary) << std::string("\0\x01junk", 6) << text << std::string(1, '\0');
        return dir / name;
    };
    const fs::path e28 =
        engine("e28.ps-exe", "Scene is newer than this engine (splashpack v28 newest): update psxsplash");
    const fs::path old = engine("old.ps-exe", "Splashpack version too old (need v20+): re-export from SplashEdit");
    pack(28);
    CHECK(editor::engineVersionNote(e28, dir).empty());
    const std::string pre = editor::engineVersionNote(old, dir);
    CHECK(pre.find("old.ps-exe predates") != std::string::npos && pre.find("splashpack v28") != std::string::npos);
    pack(27);  // a scene without shadows: no note for a build without the check
    CHECK(editor::engineVersionNote(old, dir).empty());
    pack(29);
    const std::string newer = editor::engineVersionNote(e28, dir);
    CHECK(newer.find("up to splashpack v28") != std::string::npos && newer.find("splashpack v29") != std::string::npos);
    fs::remove(dir / "scene_0.splashpack", ec);
    CHECK(editor::engineVersionNote(old, dir).empty());  // nothing exported, nothing to say
}

// Build > Boot Logo in Test Runs and the Disc section's Boot logo: with the
// logo off, Play, Run on hardware and Export boot the -nologo build beside
// the chosen one, or the build with the logo when there is none (saying so).
void testPlayBootLogo() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = g_outDir / "play-bootlogo";
    fs::remove_all(dir, ec);

    // Names: overlays first, then -nologo; a -nologo or overlay name maps to its family.
    const fs::path e = "/x/engine/psxsplash.ps-exe";
    CHECK(editor::overlayEngine(e, false, false, true) == fs::path("/x/engine/psxsplash-nologo.ps-exe"));
    CHECK(editor::overlayEngine(e, true, false, true) == fs::path("/x/engine/psxsplash-perf-nologo.ps-exe"));
    CHECK(editor::overlayEngine(e, false, true, true) == fs::path("/x/engine/psxsplash-rooms-nologo.ps-exe"));
    CHECK(editor::overlayEngine(e, true, true, true) == fs::path("/x/engine/psxsplash-perf-rooms-nologo.ps-exe"));
    CHECK(editor::overlayEngine(fs::path("/x/engine/psxsplash-nologo.ps-exe"), false, false, true) ==
          fs::path("/x/engine/psxsplash-nologo.ps-exe"));
    CHECK(editor::overlayEngine(fs::path("/x/engine/psxsplash-perf-nologo.ps-exe"), false, true, false) ==
          fs::path("/x/engine/psxsplash-rooms.ps-exe"));
    CHECK(editor::overlayEngine(fs::path("/x/engine/psxsplash-rooms-nologo.ps-exe"), true, true, true) ==
          fs::path("/x/engine/psxsplash-perf-rooms-nologo.ps-exe"));
    CHECK(editor::overlayEngine("/y/my build.exe", false, false, true) == fs::path("/y/my build-nologo.exe"));
    CHECK(editor::overlayEngine({}, false, false, true).empty());
    const fs::path d = "/x/engine/psxsplash-cdrom.ps-exe";
    CHECK(editor::discEngine(d, false) == d);
    CHECK(editor::discEngine(d, true) == fs::path("/x/engine/psxsplash-cdrom-nologo.ps-exe"));
    CHECK(editor::discEngine(fs::path("/x/engine/psxsplash-cdrom-nologo.ps-exe"), true) ==
          fs::path("/x/engine/psxsplash-cdrom-nologo.ps-exe"));
    CHECK(editor::discEngine({}, true).empty());

    // boot_logo round-trips; a file written before it reads on.
    const fs::path cfg = dir / "play.cfg";
    for (bool logo : {false, true}) {
        editor::PlayTools t;
        t.psxsplash = e;
        t.overlayRooms = true;
        t.bootLogo = logo;
        CHECK(editor::savePlayTools(cfg, t));
        const editor::PlayTools l = editor::loadPlayTools(cfg);
        CHECK(l.bootLogo == logo && l.overlayRooms && !l.overlayPerf);
    }
    { std::ofstream(cfg, std::ios::trunc) << "redux=/r\npsxsplash=/p.ps-exe\noverlay_perf=1\n"; }
    CHECK(editor::loadPlayTools(cfg).bootLogo);
    CHECK(editor::PlayTools().bootLogo);

    // A bundle carrying all ten builds: each combination boots its own.
    setEnv("SPLASHEDIT_PSXSPLASH", "");
    setEnv("SPLASHEDIT_DISC_ENGINE", "");
    const fs::path bundle = dir / "bundle", eng = bundle / "engine";
    fs::create_directories(eng);
    for (const char* v : {"", "-cdrom", "-perf", "-rooms", "-perf-rooms"}) {
        std::ofstream(eng / (std::string("psxsplash") + v + ".ps-exe")) << "x";
        std::ofstream(eng / (std::string("psxsplash") + v + "-nologo.ps-exe")) << "x";
    }
    editor::PlayTools want;
    want.redux = cfg;  // any existing file stands in for pcsx-redux
    want.port = "COM3";
    const char* stems[4] = {"psxsplash", "psxsplash-perf", "psxsplash-rooms", "psxsplash-perf-rooms"};
    for (int k = 0; k < 8; ++k) {
        want.overlayPerf = k & 1;
        want.overlayRooms = k & 2;
        want.bootLogo = !(k & 4);
        const editor::PlayTools eff = editor::withDefaults(want, bundle);
        const fs::path boots = eng / (std::string(stems[k & 3]) + (want.bootLogo ? "" : "-nologo") + ".ps-exe");
        std::string note = "stale";
        CHECK(editor::engineFor(eff, &note) == boots);
        CHECK(note.empty());
        CHECK(editor::missingTools(eff).empty() && editor::missingHardwareTools(eff).empty());
        const std::vector<std::string> cmd = editor::reduxCommand(eff, "/b");
        CHECK(std::find_if(cmd.begin(), cmd.end(), [&](const std::string& a) { return fs::path(a) == boots; }) !=
              cmd.end());
        // The toggle is Play's: the disc build stays the one with the logo.
        CHECK(eff.disc == eng / "psxsplash-cdrom.ps-exe");
    }
    std::string note = "stale";
    CHECK(editor::discEngineFor(eng / "psxsplash-cdrom.ps-exe", true, &note) == eng / "psxsplash-cdrom.ps-exe" &&
          note.empty());
    CHECK(editor::discEngineFor(eng / "psxsplash-cdrom.ps-exe", false, &note) ==
              eng / "psxsplash-cdrom-nologo.ps-exe" &&
          note.empty());

    // A psxsplash picked by hand with no -nologo beside it: the logo build boots, and the note names the missing file.
    fs::remove(eng / "psxsplash-rooms-nologo.ps-exe", ec);
    fs::remove(eng / "psxsplash-cdrom-nologo.ps-exe", ec);
    want.overlayPerf = false;
    want.overlayRooms = true;
    want.bootLogo = false;
    const editor::PlayTools eff = editor::withDefaults(want, bundle);
    CHECK(editor::engineFor(eff, &note) == eng / "psxsplash-rooms.ps-exe");
    CHECK(note.find("without the boot logo not found") != std::string::npos &&
          note.find("psxsplash-rooms-nologo.ps-exe") != std::string::npos &&
          note.find("psxsplash-rooms.ps-exe instead") != std::string::npos);
    CHECK(editor::engineFor(eff) == eng / "psxsplash-rooms.ps-exe");  // no note asked for
    CHECK(editor::missingTools(eff).empty() && editor::missingHardwareTools(eff).empty());
    CHECK(editor::discEngineFor(eng / "psxsplash-cdrom.ps-exe", false, &note) == eng / "psxsplash-cdrom.ps-exe");
    CHECK(note.find("disc build without the boot logo not found") != std::string::npos &&
          note.find("psxsplash-cdrom-nologo.ps-exe") != std::string::npos);
    // With the logo build missing too, that one is what is reported missing.
    fs::remove(eng / "psxsplash-rooms.ps-exe", ec);
    const std::vector<std::string> miss = editor::missingTools(editor::withDefaults(want, bundle));
    CHECK(miss.size() == 1 && miss[0].find("psxsplash-rooms.ps-exe") != std::string::npos);
}

}  // namespace

TEST(Play, testPlay) { testPlay(); }
TEST(Play, testPlayDisc) { testPlayDisc(); }
TEST(Play, testPlayOverlays) { testPlayOverlays(); }
TEST(Play, testEngineLoaderNote) { testEngineLoaderNote(); }
TEST(Play, testHostInput) { testHostInput(); }
TEST(Play, testPlayPcdrvNet) { testPlayPcdrvNet(); }
TEST(Play, testPlayBootLogo) { testPlayBootLogo(); }
TEST(Play, testEngineVersionNote) { testEngineVersionNote(); }
