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
#include "../parser.h"
#include "commands.h"

namespace fs = std::filesystem;

namespace cli {

int cmdImportUnity(int argc, char** argv) {
    Parser p("import-unity", "Makes a new project in <destDir> (new or empty) from the scenes of a Unity SplashEdit "
                             "project. Prints what it did not bring over and a summary line, and writes the same "
                             "report to <destDir>/import-report.txt.");
    args::Positional<std::string> unityArg(p.args, "unityProject", "the Unity project");
    args::Positional<std::string> destArg(p.args, "destDir", "the project to make");
    args::ValueFlagList<std::string> scenesArg(p.args, "Name1,Name2",
                                               "the scenes, in this order (default: every scene with a "
                                               "PSXSceneExporter, in Build Settings order, then by name)",
                                               {"scenes"});
    args::ValueFlagList<std::string> cdTrackArg(p.args, "N=file",
                                                "CD music track N (2 and up, no gaps; Audio.PlayCDDA(N) plays it), "
                                                "copied into <destDir>/music and listed in the project file",
                                                {"cd-track"});
    args::Flag bakeDetailArg(p.args, "bake-detail", "bakes each material's _BumpMap and _OcclusionMap into its texture",
                             {"bake-detail"});
    if (const int rc = p.parse(argc, argv); rc >= 0) return rc;
    if (!unityArg || !destArg) return usage();
    splash::unity::ImportOptions opt;
    for (const std::string& list : args::get(scenesArg)) {
        size_t p = 0;
        while (p <= list.size()) {
            size_t c = list.find(',', p);
            if (c == std::string::npos) c = list.size();
            if (c > p) opt.scenes.push_back(list.substr(p, c - p));
            p = c + 1;
        }
    }
    if (bakeDetailArg) opt.bakeDetail = true;
    for (const std::string& v : args::get(cdTrackArg)) {
        // N=path: disc track N (2 and up) plays that audio file.
        const size_t eq = v.find('=');
        char* end = nullptr;
        const long n = eq == std::string::npos ? 0 : std::strtol(v.substr(0, eq).c_str(), &end, 10);
        if (eq == std::string::npos || eq == 0 || !end || *end || eq + 1 >= v.size()) {
            std::fprintf(stderr, "error: --cd-track wants N=path (N the disc track, 2 and up), not %s\n", v.c_str());
            return 2;
        }
        opt.cdTracks.push_back({int(n), v.substr(eq + 1)});
    }
    try {
        const splash::unity::ImportReport r = splash::unity::importProject(args::get(unityArg), args::get(destArg), opt);
        if (!r.ok()) {
            std::fprintf(stderr, "error: %s\n", r.error.c_str());
            return 1;
        }
        for (const std::string& s : r.scenes) std::printf("scene %s\n", s.c_str());
        for (const splash::unity::ReportItem& it : r.items) std::printf("%s\n", it.line().c_str());
        std::printf("%s\n", r.summary().c_str());
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}

}  // namespace cli
