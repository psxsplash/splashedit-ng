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

namespace fs = std::filesystem;

namespace cli {

// splashpack-cli build <scene>... -o <dir> [--project <dir>] [--lua-bytecode]
int cmdBuild(int argc, char** argv) {
    std::vector<std::string> scenePaths;
    std::string outDir, project;
    for (int i = 2; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-o" && i + 1 < argc) outDir = argv[++i];
        else if (a == "--project" && i + 1 < argc) project = argv[++i];
        else if (a == "--lua-bytecode") continue;  // always on: kept so older command lines still work
        else if (!a.empty() && a[0] != '-') scenePaths.push_back(a);
        else return usage();
    }
    if (scenePaths.empty() || outDir.empty()) return usage();
    std::vector<splash::Scene> scenes;
    for (const std::string& path : scenePaths) {
        try {
            scenes.push_back(splash::loadScene(path));
        } catch (const std::exception& e) {
            std::fprintf(stderr, "error: %s: %s\n", path.c_str(), e.what());
            return 1;
        }
    }
    try {
        std::vector<const splash::Scene*> ptrs;
        for (const splash::Scene& s : scenes) ptrs.push_back(&s);
        const fs::path root = project.empty() ? fs::path(scenePaths.front()).parent_path() : fs::path(project);
        fs::create_directories(outDir);
        splash::ExportOptions opt;
        // The bundled engines are NOPARSER builds: Lua source does not load there.
        opt.luaBytecode = true;
        opt.vram = splash::readVramSettings(root / "vram.json");
        auto spk = [&](size_t i) { return fs::path(outDir) / ("scene_" + std::to_string(i) + ".splashpack"); };
        const std::vector<splash::ExportResult> all = splash::exportBuild(ptrs, root, spk, opt);
        bool ok = true;
        for (size_t i = 0; i < all.size(); i++) {
            const std::string tag = "scene " + std::to_string(i) + " (" + fs::path(scenePaths[i]).stem().string() + "): ";
            for (auto& m : all[i].warnings) std::fprintf(stderr, "warning: %s%s\n", tag.c_str(), m.c_str());
            for (auto& m : all[i].errors) std::fprintf(stderr, "error: %s%s\n", tag.c_str(), m.c_str());
            ok = ok && all[i].ok();
            if (all[i].ok())
                std::printf("%s ordering_table=%u bump=%u\n", spk(i).string().c_str(), all[i].stats.orderingTableSize,
                            all[i].stats.bumpAllocatorSize);
        }
        if (!all.empty()) printRaised(all[0].stats);
        if (ok) {
            // psxsplash's archive loader reads the build from this image over PCdrv.
            const std::string error = splash::writePcdrvImage(outDir, all.size());
            if (!error.empty()) {
                std::fprintf(stderr, "error: %s\n", error.c_str());
                return 1;
            }
        }
        return ok ? 0 : 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}

}  // namespace cli
