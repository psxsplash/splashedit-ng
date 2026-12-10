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

int cmdImportUnity(int argc, char** argv) {
    if (argc < 4) return usage();
    splash::unity::ImportOptions opt;
    for (int i = 4; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--scenes" && i + 1 < argc) {
            std::string list = argv[++i];
            size_t p = 0;
            while (p <= list.size()) {
                size_t c = list.find(',', p);
                if (c == std::string::npos) c = list.size();
                if (c > p) opt.scenes.push_back(list.substr(p, c - p));
                p = c + 1;
            }
        } else if (a == "--bake-detail") {
            opt.bakeDetail = true;
        } else if (a == "--cd-track" && i + 1 < argc) {
            // N=path: disc track N (2 and up) plays that audio file.
            const std::string v = argv[++i];
            const size_t eq = v.find('=');
            char* end = nullptr;
            const long n = eq == std::string::npos ? 0 : std::strtol(v.substr(0, eq).c_str(), &end, 10);
            if (eq == std::string::npos || eq == 0 || !end || *end || eq + 1 >= v.size()) {
                std::fprintf(stderr, "error: --cd-track wants N=path (N the disc track, 2 and up), not %s\n", v.c_str());
                return 2;
            }
            opt.cdTracks.push_back({int(n), v.substr(eq + 1)});
        } else return usage();
    }
    try {
        const splash::unity::ImportReport r = splash::unity::importProject(argv[2], argv[3], opt);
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
