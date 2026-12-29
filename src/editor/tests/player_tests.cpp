#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

// splash::writePlayer over each kind of pcsx-redux install, with stand-in
// files: what is copied, the launcher each writes, the seeded pcsx.json, a
// previous export written over and a folder that is neither refused.
void testStandalonePlayer() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "player";
    fs::remove_all(dir);
    fs::create_directories(dir / "disc");
    auto write = [](const fs::path& p, const std::string& text) { makeTextFile(p, text); };
    auto read = [](const fs::path& p) { return fileBytes(p); };
    auto executable = [](const fs::path& p) {
#ifdef _WIN32
        (void)p;
        return true;
#else
        std::error_code ec;
        return (fs::status(p, ec).permissions() & fs::perms::owner_exec) != fs::perms::none;
#endif
    };
    const fs::path bin = dir / "disc" / "My Game.bin";
    write(bin, "raw sectors");
    write(dir / "disc" / "My Game.cue", "FILE \"My Game.bin\" BINARY\n");
    // The seeded pcsx.json: no update prompt or checks, sharp pixels as the
    // editor draws them, no BIOS shell, a 2x (640 x 480) window.
    auto seeded = [&](const fs::path& out) {
        const nlohmann::json j = nlohmann::json::parse(read(out / "config" / "pcsx.json"), nullptr, false);
        return j.is_object() && j["emulator"]["ShownAutoUpdateConfig"] == true &&
               j["emulator"]["AutoUpdate"] == false && j["emulator"]["LinearFiltering"] == false &&
               j["emulator"]["FastBoot"] == true && j["gui"]["WindowSizeX"] == 640 && j["gui"]["WindowSizeY"] == 480;
    };
    auto gameCopied = [&](const fs::path& out) {
        return read(out / "game" / "My Game.bin") == "raw sectors" &&
               read(out / "game" / "My Game.cue") == "FILE \"My Game.bin\" BINARY\n";
    };

    CHECK(splash::playerFileName("My: Game?") == "My Game");
    CHECK(splash::playerFileName(" ..\"$`%!*") == "Game");
    CHECK(splash::playerFileName("nul") == "nul Game" && splash::playerFileName("Con.txt") == "Con.txt Game");
    CHECK(splash::playerFileName("Caf\xc3\xa9 ok.") == "Caf\xc3\xa9 ok" &&
          splash::playerFileName("Caf\xc3\xa9", true) == "Caf");

    // Windows: Play runs pcsx-redux.main (editor::withDefaults); the whole folder goes, the .exe is started.
    {
        const fs::path r = dir / "win" / "redux";
        write(r / "pcsx-redux.exe", "exe");
        write(r / "pcsx-redux.main", "main");
        write(r / "SDL3.dll", "dll");
        write(r / "share" / "fonts.dat", "fonts");
        splash::ReduxInstall ri;
        std::string error;
        CHECK(splash::findReduxInstall(r / "pcsx-redux.main", ri, error));
        CHECK(ri.kind == splash::ReduxKind::Folder && ri.exe == "pcsx-redux.exe" && ri.os == splash::PlayerOs::Windows);
        const fs::path out = dir / "out-win";
        splash::PlayerResult p = splash::writePlayer(bin, r / "pcsx-redux.main", out, "My Game");
        CHECK(p.error.empty() && p.warnings.empty() && p.os == splash::PlayerOs::Windows);
        CHECK(p.launcher == out / "My Game.bat");
        CHECK(read(out / "redux" / "pcsx-redux.exe") == "exe" && read(out / "redux" / "pcsx-redux.main") == "main" &&
              read(out / "redux" / "SDL3.dll") == "dll" && read(out / "redux" / "share" / "fonts.dat") == "fonts");
        CHECK(gameCopied(out) && seeded(out));
        const std::string bat = read(p.launcher);
        CHECK(bat.rfind("@echo off\r\n", 0) == 0);
        CHECK(
            bat.find("start \"\" \"%~dp0redux\\pcsx-redux.exe\" -kiosk -run -iso \"%~dp0game\\My Game.cue\" -portable "
                     "\"%~dp0config\"\r\n") != std::string::npos);
        CHECK(fs::is_regular_file(out / splash::kPlayerMarker));
        // The player folder inside the folder it copies would copy itself.
        splash::PlayerResult in = splash::writePlayer(bin, r / "pcsx-redux.exe", r / "player", "My Game");
        CHECK(in.error.find("inside the pcsx-redux") != std::string::npos && !fs::exists(r / "player"));
    }

    // Windows with the launcher (kLauncherStub): <title>.exe, a copy of it,
    // and config/launch.txt naming what it starts.
    {
        const fs::path r = dir / "win" / "redux";
        const fs::path stub = dir / "stub" / splash::kLauncherStub;
        write(stub, std::string("MZ stub\0launcher", 16));
        const fs::path out = dir / "out-exe";
        splash::PlayerResult p = splash::writePlayer(bin, r / "pcsx-redux.main", out, "My: Game", stub);
        CHECK(p.error.empty() && p.warnings.empty() && p.os == splash::PlayerOs::Windows);
        CHECK(p.launcher == out / "My Game.exe");
        CHECK(read(p.launcher) == read(stub) && read(p.launcher).size() == 16);
        CHECK(read(out / "config" / "launch.txt") == "redux/pcsx-redux.exe\ngame/My Game.cue\nconfig\n");
        CHECK(read(out / splash::kPlayerMarker) == "game\nredux\nconfig\nMy Game.exe\n");
        CHECK(!fs::exists(out / "My Game.bat") && gameCopied(out) && seeded(out) &&
              read(out / "redux" / "pcsx-redux.exe") == "exe");
        // Over it with the stub gone: the .bat, with a warning; the .exe goes.
        splash::PlayerResult bat =
            splash::writePlayer(bin, r / "pcsx-redux.main", out, "My Game", dir / "stub" / "gone.exe");
        CHECK(bat.error.empty() && bat.launcher == out / "My Game.bat" && fs::is_regular_file(bat.launcher));
        CHECK(bat.warnings.size() == 1 &&
              bat.warnings[0].find("gone.exe is missing: the player starts from a .bat") != std::string::npos);
        CHECK(!fs::exists(out / "My Game.exe") && !fs::exists(out / "config" / "launch.txt"));
        CHECK(read(out / splash::kPlayerMarker) == "game\nredux\nconfig\nMy Game.bat\n");
#ifndef _WIN32
        // An icon off Windows: the .exe all the same, the stub's icon kept, saying so.
        const std::vector<uint32_t> icon(256, 0xff0000ffu);
        splash::PlayerResult ic =
            splash::writePlayer(bin, r / "pcsx-redux.main", dir / "out-exe-icon", "My Game", stub, &icon);
        CHECK(ic.error.empty() && ic.launcher == dir / "out-exe-icon" / "My Game.exe" &&
              read(ic.launcher) == read(stub));
        CHECK(ic.warnings.size() == 1 && ic.warnings[0].find("keeps the default icon") != std::string::npos);
        std::string error;
        CHECK(!splash::setExeIcon(ic.launcher, icon, error) && error.find("Windows only") != std::string::npos);
#endif
    }

    // macOS: the .app around the program.
    {
        const fs::path app = dir / "mac" / "PCSX-Redux.app";
        write(app / "Contents" / "MacOS" / "PCSX-Redux", "macho");
        write(app / "Contents" / "Info.plist", "plist");
        write(app / "Contents" / "Frameworks" / "libSDL3.dylib", "dylib");
        const fs::path out = dir / "out-mac";
        splash::PlayerResult p = splash::writePlayer(bin, app / "Contents" / "MacOS" / "PCSX-Redux", out, "My Game");
        CHECK(p.error.empty() && p.os == splash::PlayerOs::Mac && p.launcher == out / "My Game.command");
        const fs::path copied = out / "redux" / "PCSX-Redux.app" / "Contents";
        CHECK(read(copied / "MacOS" / "PCSX-Redux") == "macho" && read(copied / "Info.plist") == "plist" &&
              read(copied / "Frameworks" / "libSDL3.dylib") == "dylib");
        CHECK(gameCopied(out) && seeded(out) && executable(p.launcher) && executable(copied / "MacOS" / "PCSX-Redux"));
        const std::string sh = read(p.launcher);
        CHECK(sh.rfind("#!/bin/sh\n", 0) == 0 &&
              sh.find("here=$(cd \"$(dirname \"$0\")\" && pwd)\n") != std::string::npos);
        CHECK(sh.find("exec \"$here\"/\"redux/PCSX-Redux.app/Contents/MacOS/PCSX-Redux\" -kiosk -run -iso "
                      "\"$here\"/\"game/My Game.cue\" -portable \"$here\"/\"config\"\n") != std::string::npos);
    }

    // Linux: redux/pcsx-redux -> pcsx-redux.AppDir/AppRun -> usr/bin/pcsx-redux, as the bundle has it.
    {
        const fs::path r = dir / "lin" / "redux";
        write(r / "pcsx-redux.AppDir" / "usr" / "bin" / "pcsx-redux", "elf");
        write(r / "pcsx-redux.AppDir" / "usr" / "lib" / "libfoo.so", "so");
        std::error_code ec;
        fs::create_symlink("usr/bin/pcsx-redux", r / "pcsx-redux.AppDir" / "AppRun", ec);
        if (!ec) fs::create_symlink("pcsx-redux.AppDir/AppRun", r / "pcsx-redux", ec);
        if (ec) {
            std::fprintf(stderr, "testStandalonePlayer: no symlinks here (%s), AppDir case skipped\n",
                         ec.message().c_str());
        } else {
            splash::ReduxInstall ri;
            std::string error;
            CHECK(splash::findReduxInstall(r / "pcsx-redux", ri, error) && ri.kind == splash::ReduxKind::AppDir &&
                  ri.exe == "pcsx-redux.AppDir/AppRun" && ri.os == splash::PlayerOs::Linux);
            // The AppRun itself (an extracted AppImage) is the same install.
            CHECK(splash::findReduxInstall(r / "pcsx-redux.AppDir" / "AppRun", ri, error) &&
                  ri.kind == splash::ReduxKind::AppDir && ri.root.filename() == "pcsx-redux.AppDir");
            const fs::path out = dir / "out-lin";
            splash::PlayerResult p = splash::writePlayer(bin, r / "pcsx-redux", out, "My Game");
            CHECK(p.error.empty() && p.warnings.empty() && p.os == splash::PlayerOs::Linux &&
                  p.launcher == out / "My Game.sh");
            const fs::path appdir = out / "redux" / "pcsx-redux.AppDir";
            CHECK(fs::is_symlink(appdir / "AppRun") && fs::read_symlink(appdir / "AppRun") == "usr/bin/pcsx-redux");
            CHECK(read(appdir / "AppRun") == "elf" && read(appdir / "usr" / "lib" / "libfoo.so") == "so");
            CHECK(!fs::exists(out / "redux" / "pcsx-redux"));  // the AppDir, not the bundle's folder
            CHECK(gameCopied(out) && seeded(out) && executable(p.launcher));
            CHECK(read(p.launcher)
                      .find("exec \"$here\"/\"redux/pcsx-redux.AppDir/AppRun\" -kiosk -run -iso "
                            "\"$here\"/\"game/My Game.cue\" -portable \"$here\"/\"config\"\n") != std::string::npos);

            // Written again under another title: what the first export wrote
            // is replaced, a file someone added stays.
            write(out / "config" / "memcard1.mcd", "card");
            write(out / "README.txt", "readme");
            splash::PlayerResult again = splash::writePlayer(bin, r / "pcsx-redux", out, "Other");
            CHECK(again.error.empty() && again.launcher == out / "Other.sh");
            CHECK(!fs::exists(out / "My Game.sh") && !fs::exists(out / "config" / "memcard1.mcd") && seeded(out));
            CHECK(read(out / "README.txt") == "readme");
        }
    }

    // Anything else (an AppImage) is copied on its own.
    {
        const fs::path img = dir / "img" / "pcsx-redux-x86_64.AppImage";
        write(img, std::string("\x7f"
                               "ELF\x02\x01\x01\0AI\x02",
                               11) +
                       "rest");
        const fs::path out = dir / "out-img";
        splash::PlayerResult p = splash::writePlayer(bin, img, out, "My Game");
        CHECK(p.error.empty());
        CHECK(read(out / "redux" / "pcsx-redux-x86_64.AppImage").size() == 15 &&
              executable(out / "redux" / "pcsx-redux-x86_64.AppImage"));
        CHECK(gameCopied(out) && seeded(out) && executable(p.launcher));
#if !defined(_WIN32) && !defined(__APPLE__)
        CHECK(p.launcher == out / "My Game.sh" && p.warnings.size() == 1 &&
              p.warnings[0].find("FUSE") != std::string::npos);
        CHECK(read(p.launcher).find("exec \"$here\"/\"redux/pcsx-redux-x86_64.AppImage\" -kiosk -run -iso ") !=
              std::string::npos);
#endif
        // Not an AppImage: the libraries it needs are not copied with it, so it says so.
        write(dir / "plain" / "pcsx-redux", "elf");
        splash::PlayerResult lone =
            splash::writePlayer(bin, dir / "plain" / "pcsx-redux", dir / "out-plain", "My Game");
        CHECK(lone.error.empty() && lone.warnings.size() == 1 &&
              lone.warnings[0].find("libraries") != std::string::npos);
    }

    // A folder holding anything but a player export is refused, and left as it was.
    {
        const fs::path out = dir / "foreign";
        write(out / "notes.txt", "mine");
        CHECK(splash::playerDirError(out).find("not empty") != std::string::npos);
        splash::PlayerResult p = splash::writePlayer(bin, dir / "img" / "pcsx-redux-x86_64.AppImage", out, "My Game");
        CHECK(p.error.find("not empty") != std::string::npos && p.launcher.empty());
        CHECK(!fs::exists(out / "game") && !fs::exists(out / "redux") && read(out / "notes.txt") == "mine");
        write(dir / "afile", "x");
        CHECK(splash::playerDirError(dir / "afile").find("not a folder") != std::string::npos);
        CHECK(splash::playerDirError(dir / "missing").empty());
        fs::create_directories(dir / "empty");
        CHECK(splash::playerDirError(dir / "empty").empty());
    }

    // No pcsx-redux, or no disc.
    splash::PlayerResult none = splash::writePlayer(bin, dir / "nothing" / "pcsx-redux", dir / "out-none", "My Game");
    CHECK(none.error.find("pcsx-redux not found") != std::string::npos && !fs::exists(dir / "out-none"));
    splash::PlayerResult nodisc = splash::writePlayer(
        dir / "disc" / "gone.bin", dir / "img" / "pcsx-redux-x86_64.AppImage", dir / "out-nodisc", "My Game");
    CHECK(nodisc.error.find("disc image not found") != std::string::npos && !fs::exists(dir / "out-nodisc"));
}

// A standalone player's options (splash::PlayerOptions, player.json): the
// pcsx.json it starts with and the project's own over it, the launcher's
// name, the settings file, the icon image and the Windows details resource.
void testPlayerOptions() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "player-options";
    fs::remove_all(dir);
    auto write = [](const fs::path& p, const std::string& text) { makeTextFile(p, text); };
    auto read = [](const fs::path& p) { return fileBytes(p); };
    // Not const: a missing key reads as null, so a CHECK fails rather than the json asserting.
    auto parse = [](const std::string& t) { return nlohmann::json::parse(t, nullptr, false); };

    // pcsx.json: the defaults, then what the options and the project change.
    std::string error;
    {
        splash::PlayerOptions o;
        nlohmann::json d = parse(splash::reduxConfig(o, error));
        CHECK(error.empty() && d["emulator"]["LinearFiltering"] == false && d["emulator"]["FastBoot"] == true);
        CHECK(d["gui"]["WindowSizeX"] == 640 && d["gui"]["WindowSizeY"] == 480 && d["emulator"]["AutoUpdate"] == false);
        CHECK(parse(splash::seededReduxConfig()) == d);
        o.linearFiltering = true;
        o.fastBoot = false;
        o.windowScale = 3;
        nlohmann::json c = parse(splash::reduxConfig(o, error));
        CHECK(c["emulator"]["LinearFiltering"] == true && c["emulator"]["FastBoot"] == false);
        CHECK(c["gui"]["WindowSizeX"] == 960 && c["gui"]["WindowSizeY"] == 720);
        o.windowScale = 9;  // out of 1-4: 2x
        CHECK(parse(splash::reduxConfig(o, error))["gui"]["WindowSizeX"] == 640);
        // The project's own: its keys win, the rest stays, null removes one.
        o = splash::PlayerOptions();
        o.reduxConfig =
            R"({"emulator":{"FastBoot":false,"Dither":0,"AutoUpdate":null},"gui":{"WindowSizeX":1000},"extra":[1]})";
        nlohmann::json m = parse(splash::reduxConfig(o, error));
        CHECK(error.empty() && m["emulator"]["FastBoot"] == false && m["emulator"]["Dither"] == 0);
        CHECK(!m["emulator"].contains("AutoUpdate") && m["emulator"]["ShownAutoUpdateConfig"] == true &&
              m["emulator"]["LinearFiltering"] == false);
        CHECK(m["gui"]["WindowSizeX"] == 1000 && m["gui"]["WindowSizeY"] == 480 &&
              m["extra"] == nlohmann::json::array({1}));
        o.reduxConfig = "{not json";
        CHECK(splash::reduxConfig(o, error).empty() && error == "it is not valid JSON");
        o.reduxConfig = "[1, 2]";
        CHECK(splash::reduxConfig(o, error).empty() && error == "it is not a JSON object");
    }

    // writePlayer with options: the launcher's own name, the project's pcsx.json.
    const fs::path bin = dir / "disc" / "My Game.bin";
    write(bin, "raw sectors");
    write(dir / "disc" / "My Game.cue", "FILE \"My Game.bin\" BINARY\n");
    write(dir / "img" / "pcsx-redux-x86_64.AppImage", "image");
    const fs::path redux = dir / "img" / "pcsx-redux-x86_64.AppImage";
    {
        splash::PlayerOptions o;
        o.exeName = "start: here";  // differs from the title beyond case: macOS and Windows fold case
        o.fastBoot = false;
        o.reduxConfig = R"({"emulator":{"Dither":0}})";
        const fs::path out = dir / "out";
        splash::PlayerResult p = splash::writePlayer(bin, redux, out, "My Game", {}, o);
        const std::string ext = p.os == splash::PlayerOs::Windows ? ".bat"
                                : p.os == splash::PlayerOs::Mac   ? ".command"
                                                                  : ".sh";
        CHECK(p.error.empty() && p.launcher == out / ("start here" + ext) && fs::is_regular_file(p.launcher));
        CHECK(!fs::exists(out / ("My Game" + ext)) &&
              read(out / splash::kPlayerMarker) == "game\nredux\nconfig\nstart here" + ext + "\n");
        nlohmann::json c = parse(read(out / "config" / "pcsx.json"));
        CHECK(c["emulator"]["FastBoot"] == false && c["emulator"]["Dither"] == 0 &&
              c["emulator"]["LinearFiltering"] == false);
        // Bad project JSON: refused before anything is written.
        o.reduxConfig = "nope";
        splash::PlayerResult bad = splash::writePlayer(bin, redux, dir / "out-bad", "My Game", {}, o);
        CHECK(bad.error == "the project's pcsx.json is not used: it is not valid JSON" && !fs::exists(dir / "out-bad"));
        // The Windows launcher stub gets the name too.
        write(dir / "win" / "pcsx-redux.exe", "exe");
        const fs::path stub = dir / "stub" / splash::kLauncherStub;
        write(stub, "MZ stub");
        o = splash::PlayerOptions();
        o.exeName = "Launch Me";
        splash::PlayerResult w =
            splash::writePlayer(bin, dir / "win" / "pcsx-redux.exe", dir / "out-win", "My Game", stub, o);
        CHECK(w.error.empty() && w.warnings.empty() && w.launcher == dir / "out-win" / "Launch Me.exe" &&
              read(w.launcher) == "MZ stub");
#ifndef _WIN32
        // Details off Windows: the stub as it is, saying so.
        o.details.product = "My Game";
        splash::PlayerResult wd =
            splash::writePlayer(bin, dir / "win" / "pcsx-redux.exe", dir / "out-win", "My Game", stub, o);
        CHECK(wd.error.empty() && read(wd.launcher) == "MZ stub" && wd.warnings.size() == 1 &&
              wd.warnings[0].find("keeps the default details") != std::string::npos);
#endif
    }

    // player.json: the defaults read from nothing and write nothing.
    {
        const fs::path f = dir / "project" / "player.json";
        fs::create_directories(f.parent_path());
        splash::PlayerSettings d = splash::readPlayerSettings(f);
        CHECK(d.name.empty() && !d.linearFiltering && d.fastBoot && d.windowScale == 2);
        CHECK(splash::writePlayerSettings(f, d) && parse(read(f)) == nlohmann::json::object());
        splash::PlayerSettings s;
        s.name = "Caf\xc3\xa9";
        s.exe = "cafe";
        s.icon = "textures/icon.png";
        s.company = "Co";
        s.version = "1.2";
        s.copyright = "(c)";
        s.pcsxJson = "player/pcsx.json";
        s.linearFiltering = true;
        s.fastBoot = false;
        s.windowScale = 3;
        CHECK(splash::writePlayerSettings(f, s));
        nlohmann::json j = parse(read(f));
        CHECK(j["name"] == "Caf\xc3\xa9" && j["exe"] == "cafe" && j["linearFiltering"] == true &&
              j["fastBoot"] == false && j["windowScale"] == 3 && j["pcsxJson"] == "player/pcsx.json");
        const splash::PlayerSettings back = splash::readPlayerSettings(f);
        CHECK(back.name == s.name && back.exe == s.exe && back.icon == s.icon && back.company == s.company &&
              back.version == s.version && back.copyright == s.copyright && back.pcsxJson == s.pcsxJson &&
              back.linearFiltering && !back.fastBoot && back.windowScale == 3);
        CHECK(editor::loadPlayerSettings(f.parent_path()).exe == "cafe");
        write(f, R"({"name": 3, "fastBoot": "no", "windowScale": 7, "exe": "ok"})");
        const splash::PlayerSettings wrong = splash::readPlayerSettings(f);
        CHECK(wrong.name.empty() && wrong.fastBoot && wrong.windowScale == 2 && wrong.exe == "ok");
    }

    // playerOptions: the icon image squared, the pcsx.json read, the details named.
    {
        const fs::path root = dir / "project";
        splash::Image img;  // 4 wide, 2 tall, rows bottom up: red on top, blue below
        img.width = 4;
        img.height = 2;
        img.pixels.assign(8, {0, 0, 1, 1});
        for (int x = 0; x < 4; ++x) img.pixels[size_t(4 + x)] = {1, 0, 0, 1};
        fs::create_directories(root / "textures");
        splash::savePng(img, root / "textures" / "icon.png");
        write(root / "player" / "pcsx.json", R"({"emulator":{"Dither":0}})");
        splash::PlayerSettings s;
        s.icon = "textures/icon.png";
        s.pcsxJson = "player/pcsx.json";
        s.exe = "go";
        s.company = "Co";
        s.version = "1.2";
        s.fastBoot = false;
        splash::PlayerOptions o;
        CHECK(splash::playerOptions(s, root, "The Game", o).empty());
        CHECK(o.exeName == "go" && !o.fastBoot && o.details.product == "The Game" &&
              o.details.description == "The Game" && o.details.company == "Co" && o.details.version == "1.2");
        CHECK(o.icon.size == 4 && o.icon.rgba.size() == 16);
        // Centred: row 0 and 3 clear, row 1 red, row 2 blue.
        CHECK(o.icon.rgba[0] == 0 && o.icon.rgba[12] == 0 && o.icon.rgba[4] == 0xff0000ffu &&
              o.icon.rgba[8] == 0xffff0000u);
        CHECK(parse(o.reduxConfig) == parse(R"({"emulator":{"Dither":0}})"));
        s.icon = "textures/gone.png";
        s.pcsxJson = "player/gone.json";
        const std::string e = splash::playerOptions(s, root, "The Game", o);
        CHECK(e.find("the player's icon textures/gone.png cannot be read") == 0 &&
              e.find("the player's pcsx.json player/gone.json is not used: it cannot be read or is empty") !=
                  std::string::npos);
        CHECK(o.icon.size == 0 && o.reduxConfig.empty() && o.exeName == "go");
        CHECK(splash::squareIcon({1, 2}, 1, 2).size == 2 &&
              splash::squareIcon({1, 2}, 1, 2).rgba == std::vector<uint32_t>({1, 0, 2, 0}));
        CHECK(splash::squareIcon({1, 2}, 3, 3).size == 0);
    }

    // The VERSIONINFO: blocks whose lengths add up, the fixed version, the strings in UTF-16.
    {
        splash::ExeDetails d{"My Caf\xc3\xa9", "My Game", "Co", "1.2.3", ""};
        const std::vector<uint8_t> v = splash::versionResource(d, "go.exe");
        auto u16 = [&](size_t at) { return uint32_t(v[at]) | uint32_t(v[at + 1]) << 8; };
        auto u32 = [&](size_t at) { return u16(at) | u16(at + 2) << 16; };
        auto wide = [](const std::string& ascii) {
            std::string w;
            for (char c : ascii) w += c, w += '\0';
            return w;
        };
        const std::string bytes(v.begin(), v.end());
        CHECK(v.size() > 92 && u16(0) == v.size() && u16(2) == 52 && bytes.find(wide("VS_VERSION_INFO")) == 6);
        // VS_FIXEDFILEINFO at 40: the signature, then 1.2 and 3.0.
        CHECK(u32(40) == 0xfeef04bdu && u32(48) == 0x00010002u && u32(52) == 0x00030000u && u32(56) == 0x00010002u);
        // A string: its key, padding to 32 bits, the value with its NUL.
        auto value = [&](const std::string& key) -> std::string {
            const size_t k = bytes.find(wide(key) + std::string(2, '\0'));
            if (k == std::string::npos || k < 6) return "<none>";
            size_t at = k + wide(key).size() + 2;
            at = (at + 3) / 4 * 4;
            const size_t len = u16(k - 6), valueLen = u16(k - 4);
            if (k - 6 + len > v.size() || at + 2 * valueLen > k - 6 + len) return "<bad>";
            std::string out;
            for (size_t i = 0; i + 1 < valueLen; ++i) {
                const uint32_t c = u16(at + 2 * i);
                out += c < 0x80 ? char(c) : '?';
            }
            return out;
        };
        CHECK(value("ProductName") == "My Game" && value("FileDescription") == "My Caf?" &&
              value("CompanyName") == "Co");
        CHECK(value("FileVersion") == "1.2.3" && value("OriginalFilename") == "go.exe" &&
              value("LegalCopyright") == "<none>");
        CHECK(bytes.find(wide("Translation")) != std::string::npos &&
              bytes.find(wide("040904b0")) != std::string::npos);
        // A version that is not up to four numbers: 0.0.0.0, the text as it is.
        d.version = "1.2.x";
        const std::vector<uint8_t> z = splash::versionResource(d, "go.exe");
        CHECK(z[48] == 0 && z[49] == 0 && z[50] == 0 && z[51] == 0 && z[52] == 0 && z[53] == 0);
    }
}

// A standalone player's window (pcsx-redux's gui.WindowTitle and gui.WindowIcon):
// the game's name, and its icon image (here RGB, 3 channels) written beside
// pcsx.json as an RGBA PNG; the project's pcsx.json over both; neither without
// a name or an icon of its own (the memory card's is the launcher's only).
void testPlayerWindow() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "player-window";
    fs::remove_all(dir);
    auto write = [](const fs::path& p, const std::string& text) { makeTextFile(p, text); };
    auto read = [](const fs::path& p) { return fileBytes(p); };
    auto parse = [](const std::string& t) { return nlohmann::json::parse(t, nullptr, false); };
    auto be32 = [](uint32_t v) {
        std::string s;
        for (int k = 3; k >= 0; --k) s += char(uint8_t(v >> (8 * k)));
        return s;
    };
    auto crc = [](const std::string& s) {
        uint32_t c = 0xffffffffu;
        for (unsigned char b : s) {
            c ^= b;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
        }
        return ~c;
    };
    auto chunk = [&](const std::string& type, const std::string& data) {
        return be32(uint32_t(data.size())) + type + data + be32(crc(type + data));
    };
    // A PNG of colour type 2 (RGB, no alpha), deflate's stored blocks: savePng writes RGBA only.
    auto rgbPng = [&](int w, int h) {
        std::string raw;
        for (int y = 0; y < h; ++y) {
            raw += '\0';
            for (int x = 0; x < w; ++x) raw += {char(200), char(uint8_t(x)), char(uint8_t(y))};
        }
        std::string z = "\x78\x01";
        for (size_t at = 0; at < raw.size(); at += 65535) {
            const size_t n = std::min<size_t>(65535, raw.size() - at);
            z += char(at + n == raw.size() ? 1 : 0);
            z += {char(n & 0xff), char(n >> 8), char(~n & 0xff), char((~n >> 8) & 0xff)};
            z += raw.substr(at, n);
        }
        uint32_t a = 1, b = 0;
        for (unsigned char c : raw) a = (a + c) % 65521, b = (b + a) % 65521;
        z += be32(b << 16 | a);
        return std::string("\x89PNG\r\n\x1a\n", 8) +
               chunk("IHDR", be32(uint32_t(w)) + be32(uint32_t(h)) + std::string("\x08\x02\x00\x00\x00", 5)) +
               chunk("IDAT", z) + chunk("IEND", "");
    };
    auto byteAt = [](const std::string& s, size_t i) { return i < s.size() ? int(uint8_t(s[i])) : -1; };
    auto ihdrSize = [&](const std::string& s, size_t at) {
        uint32_t v = 0;
        for (size_t k = 0; k < 4; ++k) v = v << 8 | uint32_t(std::max(byteAt(s, at + k), 0));
        return v;
    };

    const fs::path bin = dir / "disc" / "Night Drive.bin";
    write(bin, "raw sectors");
    write(dir / "disc" / "Night Drive.cue", "FILE \"Night Drive.bin\" BINARY\n");
    const fs::path redux = dir / "img" / "pcsx-redux-x86_64.AppImage";
    write(redux, "image");
    const fs::path root = dir / "project";
    const std::string big = rgbPng(300, 200), small = rgbPng(40, 30);
    CHECK(byteAt(big, 25) == 2 && byteAt(small, 25) == 2);  // the sources are RGB
    write(root / "art" / "badge-rgb.png", big);
    write(root / "art" / "tiny-rgb.png", small);

    // The name and an RGB icon: the title, and an RGBA PNG, 256 square, beside pcsx.json.
    {
        splash::PlayerSettings s;
        s.name = "Night Drive";
        s.icon = "art/badge-rgb.png";
        splash::PlayerOptions o;
        CHECK(splash::playerOptions(s, root, s.name, o).empty());
        const fs::path out = dir / "out";
        const splash::PlayerResult p = splash::writePlayer(bin, redux, out, s.name, {}, o);
        CHECK(p.error.empty());
        nlohmann::json c = parse(read(out / "config" / "pcsx.json"));
        CHECK(c["gui"]["WindowTitle"] == "Night Drive" && c["gui"]["WindowSizeX"] == 640);
        CHECK(c["gui"]["WindowIcon"].is_string());
        const std::string name = c["gui"]["WindowIcon"].is_string() ? c["gui"]["WindowIcon"].get<std::string>() : "";
        CHECK(!name.empty() && fs::path(name).filename() == fs::path(name) && name != "pcsx.json");
        const std::string png = name.empty() ? "" : read(out / "config" / name);
        CHECK(png.compare(0, 8, std::string("\x89PNG\r\n\x1a\n", 8)) == 0 && png.compare(12, 4, "IHDR") == 0);
        CHECK(ihdrSize(png, 16) == 256 && ihdrSize(png, 20) == 256 && byteAt(png, 24) == 8);
        CHECK(byteAt(png, 25) == 6);  // RGBA: pcsx-redux decodes no other
        // A smaller icon keeps its size (squared).
        s.icon = "art/tiny-rgb.png";
        CHECK(splash::playerOptions(s, root, s.name, o).empty());
        CHECK(splash::writePlayer(bin, redux, dir / "out-small", s.name, {}, o).error.empty());
        const std::string sp = read(dir / "out-small" / "config" / splash::kWindowIconFile);
        CHECK(ihdrSize(sp, 16) == 40 && ihdrSize(sp, 20) == 40 && byteAt(sp, 25) == 6);
    }

    // The project's pcsx.json wins over both.
    {
        write(root / "player" / "own-pcsx.json",
              R"({"gui":{"WindowTitle":"Custom Title","WindowIcon":"own-icon.png"}})");
        splash::PlayerSettings s;
        s.name = "Night Drive";
        s.icon = "art/badge-rgb.png";
        s.pcsxJson = "player/own-pcsx.json";
        splash::PlayerOptions o;
        CHECK(splash::playerOptions(s, root, s.name, o).empty());
        CHECK(splash::writePlayer(bin, redux, dir / "out-own", s.name, {}, o).error.empty());
        nlohmann::json c = parse(read(dir / "out-own" / "config" / "pcsx.json"));
        CHECK(c["gui"]["WindowTitle"] == "Custom Title" && c["gui"]["WindowIcon"] == "own-icon.png" &&
              c["gui"]["WindowSizeY"] == 480);
        // null removes them: pcsx-redux's own.
        o.reduxConfig = R"({"gui":{"WindowTitle":null,"WindowIcon":null}})";
        std::string error;
        nlohmann::json d = parse(splash::reduxConfig(o, error));
        CHECK(error.empty() && !d["gui"].contains("WindowTitle") && !d["gui"].contains("WindowIcon"));
    }

    // No name, no icon of its own (the memory card's for the launcher): neither key, no PNG.
    {
        splash::PlayerOptions o;
        CHECK(splash::playerOptions(splash::PlayerSettings(), root, "", o).empty());
        o.icon = {16, std::vector<uint32_t>(256, 0xff00ff00u)};
        const fs::path out = dir / "out-none";
        CHECK(splash::writePlayer(bin, redux, out, "Night Drive", {}, o).error.empty());
        nlohmann::json c = parse(read(out / "config" / "pcsx.json"));
        CHECK(c["gui"]["WindowSizeX"] == 640 && !c["gui"].contains("WindowTitle") && !c["gui"].contains("WindowIcon"));
        CHECK(!fs::exists(out / "config" / splash::kWindowIconFile));
        CHECK(parse(splash::seededReduxConfig()) == c);
    }
}

// splash::writeWeb with a stand-in pcsx-redux web build: what is copied, the
// page, a missing file, the folders it refuses and a previous export written over.
void testWebExport() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "web";
    fs::remove_all(dir);
    auto write = [](const fs::path& p, const std::string& text) { makeTextFile(p, text); };
    auto read = [](const fs::path& p) { return fileBytes(p); };
    const fs::path redux = dir / "redux-web", bin = dir / "disc" / "My Game.bin";
    for (const char* f : splash::kReduxWebFiles) write(redux / f, std::string("web ") + f);
    write(bin, "raw sectors");
    write(dir / "disc" / "My Game.cue", "FILE \"My Game.bin\" BINARY\n");

    // Happy path: the build's files, the game, the page and the marker.
    {
        const fs::path out = dir / "out";
        CHECK(splash::writeWeb(bin, redux, out, "Tom & \"Jerry's\" <Game>").empty());
        bool copied = true;
        for (const char* f : splash::kReduxWebFiles) copied = copied && read(out / f) == std::string("web ") + f;
        CHECK(copied);
        CHECK(read(out / "game" / "My Game.bin") == "raw sectors" &&
              read(out / "game" / "My Game.cue") == "FILE \"My Game.bin\" BINARY\n");
        const std::string page = read(out / "index.html");
        CHECK(page.find("<title>Tom &amp; &quot;Jerry&#39;s&quot; &lt;Game&gt;</title>") != std::string::npos);
        CHECK(page.find("var cue = \"My Game.cue\";") != std::string::npos);
        CHECK(page.find("'-kiosk', '-run', '-iso', '/disc/' + cue") != std::string::npos);
        CHECK(page.find("<script src=\"enable-threads.js\"></script>") < page.find("pcsx-redux.js"));
        CHECK(read(out / splash::kWebMarker).find("index.html\n") != std::string::npos);
    }
    // File names go into the page as JavaScript strings that cannot end the script.
    {
        const std::string page = splash::webPage("t", "a\"\\</script>.cue");
        CHECK(page.find("var cue = \"a\\u0022\\u005c\\u003c/script\\u003e.cue\";") != std::string::npos);
        CHECK(page.find("</script>.cue") == std::string::npos);
    }
    // A web build missing a file: named, nothing written.
    {
        const fs::path partial = dir / "partial";
        for (const char* f : splash::kReduxWebFiles)
            if (std::string(f) != "pcsx-redux.data") write(partial / f, "x");
        const std::string e = splash::writeWeb(bin, partial, dir / "out-partial", "My Game");
        CHECK(e.find("pcsx-redux.data") != std::string::npos && !fs::exists(dir / "out-partial"));
        const std::string nodisc = splash::writeWeb(dir / "disc" / "gone.bin", redux, dir / "out-nodisc", "My Game");
        CHECK(nodisc.find("disc image not found") != std::string::npos && !fs::exists(dir / "out-nodisc"));
    }
    // webDirError: missing, empty or a web export pass; a file, a folder of
    // other things or a standalone player do not.
    {
        fs::create_directories(dir / "empty");
        write(dir / "afile", "x");
        write(dir / "busy" / "notes.txt", "x");
        write(dir / "player" / splash::kPlayerMarker, "game\n");
        CHECK(splash::webDirError(dir / "missing").empty() && splash::webDirError(dir / "empty").empty());
        CHECK(splash::webDirError(dir / "out").empty());
        CHECK(splash::webDirError(dir / "afile").find("not a folder") != std::string::npos);
        CHECK(splash::webDirError(dir / "busy").find("holds no web export") != std::string::npos);
        CHECK(!splash::webDirError(dir / "player").empty());
        CHECK(splash::writeWeb(bin, redux, dir / "busy", "My Game").find("holds no web export") != std::string::npos &&
              !fs::exists(dir / "busy" / "index.html"));
    }
    // Over a previous export: what it wrote goes, anything else stays.
    {
        const fs::path out = dir / "out";
        write(out / "keep.txt", "mine");
        const fs::path other = dir / "disc2" / "Other.bin";
        write(other, "other sectors");
        write(dir / "disc2" / "Other.cue", "FILE \"Other.bin\" BINARY\n");
        CHECK(splash::writeWeb(other, redux, out, "Second").empty());
        CHECK(!fs::exists(out / "game" / "My Game.bin") && read(out / "game" / "Other.bin") == "other sectors");
        CHECK(read(out / "keep.txt") == "mine");
        const std::string page = read(out / "index.html");
        CHECK(page.find("<title>Second</title>") != std::string::npos &&
              page.find("var cue = \"Other.cue\";") != std::string::npos);
    }
}

// splash::writeWebLink (splashedit-ng#406): the disc and a page sending the
// browser to the hosted pcsx-redux with ?cue= the disc's absolute address.
void testWebLinkExport() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "weblink";
    fs::remove_all(dir);
    auto write = [](const fs::path& p, const std::string& text) { makeTextFile(p, text); };
    auto read = [](const fs::path& p) { return fileBytes(p); };
    auto has = [](const std::string& s, const std::string& what) { return s.find(what) != std::string::npos; };
    const fs::path bin = dir / "disc" / "My Game.bin";
    write(bin, "raw sectors");
    write(dir / "disc" / "My Game.cue", "FILE \"My Game.bin\" BINARY\r\n  TRACK 01 MODE2/2352\r\n");

    // The address of the cue: under game/, every byte but A-Z a-z 0-9 - . _ ~ percent-encoded.
    CHECK(splash::webLinkPath("My Game.cue") == "game/My%20Game.cue");
    CHECK(splash::webLinkPath("a#b&c?\xC3\xA9~_-.cue") == "game/a%23b%26c%3F%C3%A9~_-.cue");
    CHECK(std::string(splash::kReduxLinkBase) == "https://tools.psx.dev/redux/");

    // Happy path: the disc, the page and the marker, no emulator.
    {
        const fs::path out = dir / "out";
        CHECK(splash::writeWebLink(bin, out, "Tom & <Game>").empty());
        CHECK(read(out / "game" / "My Game.bin") == "raw sectors" &&
              read(out / "game" / "My Game.cue") == read(dir / "disc" / "My Game.cue"));
        bool none = true;
        for (const char* f : splash::kReduxWebFiles) none = none && !fs::exists(out / f);
        CHECK(none);
        const std::string page = read(out / "index.html");
        CHECK(has(page, "<title>Tom &amp; &lt;Game&gt;</title>"));
        // The redirect: the base, ?cue= and the cue's address made absolute against the page's.
        CHECK(has(page, "var redux = \"https://tools.psx.dev/redux/\";"));
        CHECK(
            has(page,
                "var to = redux + '?cue=' + encodeURIComponent(new URL(\"game/My%20Game.cue\", location.href).href);"));
        CHECK(has(page, "location.replace(to);") && has(page, "go.href = to;"));
        CHECK(has(page, "<a id=\"go\" href=\"https://tools.psx.dev/redux/\">"));
        CHECK(has(page, "Access-Control-Allow-Origin"));
        CHECK(has(page, "location.protocol === 'file:'"));
        // Served from this computer or its network, or over http: a note, no redirect, the link kept.
        CHECK(has(page, "function isLocalHost(h) {") && has(page, "} else if (isLocalHost(location.hostname)) {"));
        CHECK(has(page, "h === 'localhost'") &&
              has(page, "a === 127 || a === 10 || (a === 172 && b >= 16 && b <= 31)") &&
              has(page, "(a === 192 && b === 168) || (a === 169 && b === 254)") && has(page, "/\\.local$/"));
        CHECK(has(page, "This game has to be on a public web host: the browser blocks the public pcsx-redux site"));
        CHECK(has(page, "} else if (location.protocol === 'http:') {") &&
              has(page, "This game has to be served over https: pcsx-redux is an https site"));
        // The checks run in that order, and only the last one redirects.
        CHECK(page.find("'file:'") < page.find("isLocalHost(location.hostname)") &&
              page.find("isLocalHost(location.hostname)") < page.find("=== 'http:'") &&
              page.find("=== 'http:'") < page.find("location.replace(to);"));
        CHECK(read(out / splash::kWebMarker) == "game\nindex.html\n");
    }
    // A # in the disc's name is dropped from the files and the cue's FILE line.
    {
        const fs::path hash = dir / "disc3" / "Level #2.bin";
        write(hash, "level two");
        write(dir / "disc3" / "Level #2.cue", "FILE \"Level #2.bin\" BINARY\r\n");
        const fs::path out = dir / "out-hash";
        CHECK(splash::writeWebLink(hash, out, "Level #2").empty());
        CHECK(read(out / "game" / "Level 2.bin") == "level two" &&
              read(out / "game" / "Level 2.cue") == "FILE \"Level 2.bin\" BINARY\r\n");
        CHECK(has(read(out / "index.html"), "new URL(\"game/Level%202.cue\", location.href)"));
    }
    // The cue's name cannot end the script.
    CHECK(!has(splash::webLinkPage("t", "</script>.cue"), "</script>.cue"));
    // Errors: no disc, a folder of other things; nothing written.
    {
        CHECK(has(splash::writeWebLink(dir / "disc" / "gone.bin", dir / "out-nodisc", "x"), "disc image not found") &&
              !fs::exists(dir / "out-nodisc"));
        write(dir / "busy" / "notes.txt", "x");
        CHECK(has(splash::writeWebLink(bin, dir / "busy", "x"), "holds no web export") &&
              !fs::exists(dir / "busy" / "index.html"));
        CHECK(!splash::writeWebLink(bin, dir / "disc", "x").empty() && !fs::exists(dir / "disc" / "index.html"));
    }
    // Over an Export for the Web: the emulator it copied goes, anything else stays.
    {
        const fs::path redux = dir / "redux-web", out = dir / "over";
        for (const char* f : splash::kReduxWebFiles) write(redux / f, "x");
        CHECK(splash::writeWeb(bin, redux, out, "Full").empty() && fs::exists(out / "pcsx-redux.wasm"));
        write(out / "keep.txt", "mine");
        CHECK(splash::writeWebLink(bin, out, "Link").empty());
        CHECK(!fs::exists(out / "pcsx-redux.wasm") && !fs::exists(out / "enable-threads.js") &&
              read(out / "keep.txt") == "mine");
        CHECK(has(read(out / "index.html"), "<title>Link</title>") && fs::exists(out / "game" / "My Game.bin"));
    }
}

// Emulator arguments and extra files (splashedit-ng#472): the fourth line of
// launch.txt, the .bat and .sh commands, the folder copied in, player.json.
void testPlayerArgs() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "player-args";
    fs::remove_all(dir);
    auto write = [](const fs::path& p, const std::string& text) { makeTextFile(p, text); };
    auto read = [](const fs::path& p) { return fileBytes(p); };
    auto has = [](const std::string& s, const std::string& what) { return s.find(what) != std::string::npos; };
    const fs::path bin = dir / "disc" / "My Game.bin";
    write(bin, "raw sectors");
    write(dir / "disc" / "My Game.cue", "FILE \"My Game.bin\" BINARY\n");
    const fs::path win = dir / "win" / "redux";
    write(win / "pcsx-redux.exe", "exe");
    const fs::path stub = dir / "stub" / splash::kLauncherStub;
    write(stub, "MZ stub");
    const std::string args = "-dofile \"redux/patch.lua\"";

    CHECK(splash::emulatorArgsLine("  -a\r\n-b\t\"c d\"  ") == "-a  -b \"c d\"" &&
          splash::emulatorArgsLine(" \n ").empty());
    // No arguments: launch.txt and the launchers exactly as before.
    CHECK(splash::launchConfig("pcsx-redux.exe", "game/g.cue", "config") ==
          "redux/pcsx-redux.exe\ngame/g.cue\nconfig\n");
    CHECK(splash::launchConfig("pcsx-redux.exe", "game/g.cue", "config", " \n") ==
          "redux/pcsx-redux.exe\ngame/g.cue\nconfig\n");
    CHECK(splash::launchConfig("pcsx-redux.exe", "game/g.cue", "config", args + "\n") ==
          "redux/pcsx-redux.exe\ngame/g.cue\nconfig\n-dofile \"redux/patch.lua\"\n");
    CHECK(has(
        splash::launcherText(splash::PlayerOs::Windows, "pcsx-redux.exe", "game/g.cue", "config"),
        "cd /d \"%~dp0\"\r\nstart \"\" \"%~dp0redux\\pcsx-redux.exe\" -kiosk -run -iso \"%~dp0game\\g.cue\" -portable "
        "\"%~dp0config\"\r\n"));
    CHECK(has(splash::launcherText(splash::PlayerOs::Windows, "pcsx-redux.exe", "game/g.cue", "config", args),
              "-portable \"%~dp0config\" -dofile \"redux/patch.lua\"\r\n"));
    CHECK(has(splash::launcherText(splash::PlayerOs::Mac, "R.app/Contents/MacOS/R", "game/g.cue", "config", args),
              "cd \"$here\" || exit 1\nexec \"$here\"/\"redux/R.app/Contents/MacOS/R\" -kiosk -run -iso "
              "\"$here\"/\"game/g.cue\" "
              "-portable \"$here\"/\"config\" -dofile \"redux/patch.lua\"\n"));

    // The extra files: a redux folder merged into the player's, a file of its own.
    const fs::path extra = dir / "project" / "player" / "files";
    write(extra / "redux" / "patch.lua", "-- keys");
    write(extra / "manual.txt", "read me");
    splash::PlayerOptions o;
    o.emulatorArgs = args;
    o.extraFiles = extra;
    {
        const fs::path out = dir / "out-exe";
        splash::PlayerResult p = splash::writePlayer(bin, win / "pcsx-redux.exe", out, "My Game", stub, o);
        CHECK(p.error.empty() && p.launcher == out / "My Game.exe");
        CHECK(read(out / "config" / "launch.txt") ==
              "redux/pcsx-redux.exe\ngame/My Game.cue\nconfig\n-dofile \"redux/patch.lua\"\n");
        CHECK(read(out / "redux" / "patch.lua") == "-- keys" && read(out / "redux" / "pcsx-redux.exe") == "exe" &&
              read(out / "manual.txt") == "read me");
        CHECK(read(out / splash::kPlayerMarker) == "game\nredux\nconfig\nMy Game.exe\nmanual.txt\n");
        // Again without them: what they put there goes, launch.txt is three lines.
        splash::PlayerResult plain =
            splash::writePlayer(bin, win / "pcsx-redux.exe", out, "My Game", stub, splash::PlayerOptions());
        CHECK(plain.error.empty() && !fs::exists(out / "manual.txt") && !fs::exists(out / "redux" / "patch.lua"));
        CHECK(read(out / "config" / "launch.txt") == "redux/pcsx-redux.exe\ngame/My Game.cue\nconfig\n");
        // A file of someone's where an extra file goes: refused, theirs kept.
        write(out / "manual.txt", "mine");
        splash::PlayerResult clash = splash::writePlayer(bin, win / "pcsx-redux.exe", out, "My Game", stub, o);
        CHECK(has(clash.error, "the extra file manual.txt would replace") && read(out / "manual.txt") == "mine");
        fs::remove(out / "manual.txt");
        // A file the export writes: refused; the next export clears what got copied.
        write(extra / "config" / "pcsx.json", "{}");
        splash::PlayerResult over = splash::writePlayer(bin, win / "pcsx-redux.exe", out, "My Game", stub, o);
        CHECK(has(over.error, "would replace") && has(over.error, "pcsx.json"));
        fs::remove_all(extra / "config");
        write(extra / "config", "a file, not a folder");
        CHECK(has(splash::writePlayer(bin, win / "pcsx-redux.exe", out, "My Game", stub, o).error,
                  "the extra file config would replace"));
        fs::remove(extra / "config");
        CHECK(splash::writePlayer(bin, win / "pcsx-redux.exe", out, "My Game", stub, o).error.empty() &&
              read(out / "manual.txt") == "read me");
        // The two folders inside one another.
        splash::PlayerOptions inside = o;
        inside.extraFiles = out / "files";
        fs::create_directories(inside.extraFiles);
        CHECK(has(splash::writePlayer(bin, win / "pcsx-redux.exe", out, "My Game", stub, inside).error,
                  "inside one another"));
        CHECK(has(splash::writePlayer(bin, win / "pcsx-redux.exe", extra / "out", "My Game", stub, o).error,
                  "inside one another"));
        inside.extraFiles = dir / "gone";
        CHECK(has(splash::writePlayer(bin, win / "pcsx-redux.exe", dir / "out-gone", "My Game", stub, inside).error,
                  "is not a folder"));
    }
    // The .bat: the arguments at the end of its command.
    {
        const fs::path out = dir / "out-bat";
        splash::PlayerResult p = splash::writePlayer(bin, win / "pcsx-redux.exe", out, "My Game", {}, o);
        CHECK(p.error.empty() && p.launcher == out / "My Game.bat");
        CHECK(has(read(p.launcher), "-portable \"%~dp0config\" -dofile \"redux/patch.lua\"\r\n") &&
              !fs::exists(out / "config" / "launch.txt"));
    }
#ifndef _WIN32
    // The .sh, run from another folder: it starts pcsx-redux in the player
    // folder, so the relative path in the arguments finds the copied file.
    {
        const fs::path fake = dir / "fake" / "pcsx-redux";
        write(fake,
              "#!/bin/sh\npwd > \"$FAKE_LOG\"\nfor a in \"$@\"; do echo \"$a\"; done >> \"$FAKE_LOG\"\ntest -f "
              "redux/patch.lua && echo found >> \"$FAKE_LOG\"\n");
        const fs::path out = dir / "out-sh";
        splash::PlayerResult p = splash::writePlayer(bin, fake, out, "My Game", {}, o);
        CHECK(p.error.empty() && p.launcher.extension() != ".exe");
        const fs::path log = dir / "fake.log";
        const std::string cmd = "cd / && FAKE_LOG='" + log.string() + "' '" + p.launcher.string() + "'";
        CHECK(std::system(cmd.c_str()) == 0);
        const std::string got = read(log);
        const std::string here = fs::absolute(out).lexically_normal().string();
        const bool ok = got == here + "\n-kiosk\n-run\n-iso\n" + here + "/game/My Game.cue\n-portable\n" + here +
                                   "/config\n-dofile\nredux/patch.lua\nfound\n";
        CHECK(ok);
        if (!ok) std::fprintf(stderr, "testPlayerArgs: the .sh logged:\n%s\n", got.c_str());
    }
#endif

    // player.json carries them; playerOptions resolves the folder against the project.
    {
        const fs::path root = dir / "project";
        const fs::path f = root / "player.json";
        splash::PlayerSettings s;
        s.emulatorArgs = args;
        s.extraFiles = "player/files";
        CHECK(splash::writePlayerSettings(f, s));
        const nlohmann::json j = nlohmann::json::parse(read(f), nullptr, false);
        CHECK(j["emulatorArgs"] == args && j["extraFiles"] == "player/files");
        const splash::PlayerSettings back = splash::readPlayerSettings(f);
        CHECK(back.emulatorArgs == args && back.extraFiles == "player/files");
        splash::PlayerOptions po;
        CHECK(splash::playerOptions(back, root, "G", po).empty() && po.emulatorArgs == args &&
              po.extraFiles == root / "player" / "files");
        s.extraFiles = "player/nothing";
        CHECK(splash::playerOptions(s, root, "G", po) ==
                  "the player's extra files player/nothing are not copied: it is not a folder" &&
              po.extraFiles.empty());
    }
}

TEST(Player, testStandalonePlayer) { testStandalonePlayer(); }
TEST(Player, testPlayerArgs) { testPlayerArgs(); }
TEST(Player, testPlayerOptions) { testPlayerOptions(); }
TEST(Player, testPlayerWindow) { testPlayerWindow(); }
TEST(Player, testWebExport) { testWebExport(); }
TEST(Player, testWebLinkExport) { testWebLinkExport(); }
