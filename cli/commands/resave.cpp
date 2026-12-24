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

int cmdResave(int argc, char** argv) {
    Parser p("resave", "Loads and saves a scene or mesh file.");
    args::Positional<std::string> inArg(p.args, "in", "the .scene or .mesh file");
    args::Positional<std::string> outArg(p.args, "out", "the file to write");
    if (const int rc = p.parse(argc, argv); rc >= 0) return rc;
    if (!inArg || !outArg) return usage();
    try {
        fs::path in = args::get(inArg);
        if (in.extension() == ".mesh")
            splash::saveMesh(splash::loadMesh(in), args::get(outArg));
        else
            splash::saveScene(splash::loadScene(in), args::get(outArg));
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}

}  // namespace cli
