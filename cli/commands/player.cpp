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
#include "commands.h"


#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace cli {

// The folder this program is in (defined at the end, after windows.h).
static fs::path selfDir(const char* argv0);

// player, or web with `web`: the same arguments but --redux-web for --redux.
int cmdPlayer(int argc, char** argv, bool web) {
    std::vector<std::string> scenePaths;
    std::string outPath, project, engine, redux, title;
    bool link = false;
    for (int i = 2; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-o" && i + 1 < argc)
            outPath = argv[++i];
        else if (a == "--project" && i + 1 < argc)
            project = argv[++i];
        else if (a == "--engine" && i + 1 < argc)
            engine = argv[++i];
        else if (a == (web ? "--redux-web" : "--redux") && i + 1 < argc)
            redux = argv[++i];
        else if (a == "--title" && i + 1 < argc)
            title = argv[++i];
        else if (web && a == "--link")
            link = true;
        else if (!a.empty() && a[0] != '-')
            scenePaths.push_back(a);
        else
            return usage();
    }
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

static fs::path selfDir(const char* argv0) {
    std::error_code ec;
#if defined(_WIN32)
    (void)argv0;
    std::wstring w(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, w.data(), DWORD(w.size()));
    if (n == 0 || n >= w.size()) return {};
    w.resize(n);
    return fs::path(w).parent_path();
#elif defined(__linux__)
    (void)argv0;
    const fs::path self = fs::read_symlink("/proc/self/exe", ec);
    return ec ? fs::path() : self.parent_path();
#else
    const fs::path self = fs::absolute(argv0, ec);
    return ec || !fs::path(argv0).has_parent_path() ? fs::path() : self.parent_path();
#endif
}

}  // namespace cli
