#include <bit>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>
#include <stdexcept>
#include <vector>
#include <string>

#include "luacompile.hh"
#include "audio.hh"
#include "blocks.hh"
#include "budget.hh"
#include "disc.hh"
#include "font.hh"
#include "gpu_raster.hh"
#include "gpudump.hh"
#include "import.hh"
#include "licencesim.hh"
#include "licencetmd.hh"
#include "player.hh"
#include "webexport.hh"
#include "splashpack.hh"
#include "texture.hh"
#include "unity_import.hh"

#include "../common.h"
#include "../parser.h"
#include "commands.h"

namespace fs = std::filesystem;

namespace cli {

// player, or web with `web`: the same arguments but --redux-web for --redux.
int cmdPlayer(int argc, char** argv, bool web) {
    Parser p(web ? "web" : "player",
             web ? "Writes the game for a web host: <dir>/game holds the disc image (built as player does), beside the "
                   "files of the pcsx-redux web build and an index.html that plays it in the browser."
                 : "Writes a standalone player to hand out: <dir>/game holds the disc image (built as disc does, "
                   "disc.json from --project), <dir>/redux a copy of the pcsx-redux install, and a launcher that starts "
                   "the game in pcsx-redux's kiosk mode.");
    args::PositionalList<std::string> scenesArg(p.args, "scene", "the scenes, the first one first");
    args::ValueFlag<std::string> engineArg(p.args, "psxsplash.ps-exe", "the engine", {"engine"});
    args::ValueFlag<std::string> reduxArg(p.args, web ? "dir" : "pcsx-redux",
                                          web ? "the pcsx-redux web build (pcsx-redux.js, .wasm, .data, enable-threads.js)"
                                              : "the pcsx-redux install (the folder of a .exe, the .app, the AppDir of an "
                                                "AppRun, or an AppImage on its own)",
                                          {web ? "redux-web" : "redux"});
    args::ValueFlag<std::string> outArg(p.args, "dir", "the folder to write: empty, missing or an earlier export", {'o'});
    args::ValueFlag<std::string> titleArg(p.args, "name", "names the launcher or page and the disc (default: the first "
                                                          "scene's file name)",
                                          {"title"});
    args::ValueFlag<std::string> projectArg(p.args, "dir", "the project (default: the directory holding the first scene)",
                                            {"project"});
    // web only: --link instead of --redux-web.
    std::optional<args::Flag> linkArg;
    if (web)
        linkArg.emplace(p.args, "link",
                        "instead of --redux-web: index.html sends the browser to the pcsx-redux build at "
                        "https://tools.psx.dev/redux/, so the host has to send Access-Control-Allow-Origin",
                        args::Matcher{"link"});
    if (const int rc = p.parse(argc, argv); rc >= 0) return rc;
    const std::vector<std::string> scenePaths = args::get(scenesArg);
    const std::string outPath = args::get(outArg), project = args::get(projectArg), engine = args::get(engineArg),
                      redux = args::get(reduxArg);
    std::string title = args::get(titleArg);
    const bool link = linkArg && *linkArg;
    if (scenePaths.empty() || outPath.empty() || engine.empty() || redux.empty() == !link) return usage();
    // Refused before anything is built.
    if (std::string e = web ? splash::webDirError(outPath) : splash::playerDirError(outPath); !e.empty()) {
        std::fprintf(stderr, "error: %s\n", e.c_str());
        return 1;
    }
    {
        std::string e;
        splash::ReduxInstall ri;
        if (!web && !splash::findReduxInstall(redux, ri, e)) {
            std::fprintf(stderr, "error: %s\n", e.c_str());
            return 1;
        }
    }
    std::vector<splash::Scene> scenes;
    std::vector<std::string> names;
    for (const std::string& path : scenePaths) {
        try {
            scenes.push_back(splash::loadScene(path));
            names.push_back(fs::path(path).stem().string());
        } catch (const std::exception& e) {
            std::fprintf(stderr, "error: %s: %s\n", path.c_str(), e.what());
            return 1;
        }
    }
    if (title.empty()) title = names.front();
    // The disc is built in a scratch folder, then copied into the player.
    std::error_code ec;
    const fs::path scratch = fs::temp_directory_path(ec) / ("splashedit-player-" + std::to_string(std::random_device()()));
    try {
        fs::create_directories(scratch);
        std::vector<const splash::Scene*> ptrs;
        for (const splash::Scene& s : scenes) ptrs.push_back(&s);
        fs::path root = project.empty() ? fs::path(scenePaths.front()).parent_path() : fs::path(project);
        splash::DiscSettings disc;
        if (!project.empty()) disc = splash::readDiscSettings(root / "disc.json");
        const std::string file = splash::playerFileName(title, true) + ".bin";
        const fs::path bin = scratch / fs::path(std::u8string(file.begin(), file.end()));
        splash::DiscResult r = splash::exportDisc(ptrs, root, engine, bin, title, names,
                                                  splash::readVramSettings(root / "vram.json"), disc);
        for (auto& m : r.exported.warnings) std::fprintf(stderr, "warning: %s\n", m.c_str());
        for (auto& m : r.exported.errors) std::fprintf(stderr, "error: %s\n", m.c_str());
        if (!r.exported.ok()) {
            fs::remove_all(scratch, ec);
            return 1;
        }
        if (web) {
            const std::string e = link ? splash::writeWebLink(bin, outPath, title) : splash::writeWeb(bin, redux, outPath, title);
            fs::remove_all(scratch, ec);
            if (!e.empty()) {
                std::fprintf(stderr, "error: %s\n", e.c_str());
                return 1;
            }
            std::u8string l = (fs::path(outPath) / "index.html").u8string();
            std::printf("%s sectors=%u\n", std::string(l.begin(), l.end()).c_str(), r.disc.sectors);
            printRaised(r.exported.stats);
            return 0;
        }
        const fs::path self = selfDir(argv[0]);
        splash::PlayerResult p =
            splash::writePlayer(bin, redux, outPath, title, self.empty() ? fs::path() : self / splash::kLauncherStub);
        fs::remove_all(scratch, ec);
        for (auto& m : p.warnings) std::fprintf(stderr, "warning: %s\n", m.c_str());
        if (!p.error.empty()) {
            std::fprintf(stderr, "error: %s\n", p.error.c_str());
            return 1;
        }
        std::u8string l = p.launcher.u8string();
        std::printf("%s sectors=%u\n", std::string(l.begin(), l.end()).c_str(), r.disc.sectors);
        printRaised(r.exported.stats);
        return 0;
    } catch (const std::exception& e) {
        fs::remove_all(scratch, ec);
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}

}  // namespace cli
