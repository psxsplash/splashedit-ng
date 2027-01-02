#include "blocks.hh"

#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "audio.hh"
#include "budget.hh"
#include "cli/common.h"
#include "cli/parser.h"
#include "commands.h"
#include "disc.hh"
#include "font.hh"
#include "gpu_raster.hh"
#include "gpudump.hh"
#include "import.hh"
#include "licencesim.hh"
#include "licencetmd.hh"
#include "luacompile.hh"
#include "player.hh"
#include "splashpack.hh"
#include "texture.hh"
#include "unity_import.hh"
#include "webexport.hh"

namespace fs = std::filesystem;

namespace cli {

int cmdBlocks(int argc, char** argv) {
    Parser p("blocks", "Prints the Lua a block script exports as.");
    args::Positional<std::string> pathArg(p.args, "in.blocks", "the block script");
    if (const int rc = p.parse(argc, argv); rc >= 0) return rc;
    if (!pathArg) return usage();
    const std::string path = args::get(pathArg);
    std::string name = fs::path(path).filename().string();
    try {
        std::ifstream in(path, std::ios::binary);
        if (!in) throw std::runtime_error(std::string("cannot open ") + path);
        std::string src((std::istreambuf_iterator<char>(in)), {});
        splash::LuaGen g = splash::blocksToLua(splash::parseBlocks(src, name));
        for (const std::string& e : g.errors) std::fprintf(stderr, "error: %s: %s\n", name.c_str(), e.c_str());
        if (!g.errors.empty()) return 1;
        std::fwrite(g.lua.data(), 1, g.lua.size(), stdout);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}

}  // namespace cli
