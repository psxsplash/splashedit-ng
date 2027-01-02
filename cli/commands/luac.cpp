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
#include "blocks.hh"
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

int cmdLuac(int argc, char** argv) {
    Parser p("luac", "Compiles one Lua file to PS1 bytecode, as export --lua-bytecode does.");
    args::Positional<std::string> inArg(p.args, "in.lua", "the Lua file");
    args::ValueFlag<std::string> outArg(p.args, "out.luac", "the bytecode to write", {'o'});
    args::Flag debugArg(p.args, "debug", "keeps line numbers and local names, as export --lua-debug does", {"debug"});
    if (const int rc = p.parse(argc, argv); rc >= 0) return rc;
    const bool debug = debugArg;
    if (!inArg || !outArg) return usage();
    const std::string inPath = args::get(inArg), outPath = args::get(outArg);
    try {
        std::ifstream in(inPath, std::ios::binary);
        if (!in) throw std::runtime_error(std::string("cannot open ") + inPath);
        std::string src((std::istreambuf_iterator<char>(in)), {});
        std::vector<uint8_t> bc = splash::compileLua(src, fs::path(inPath).filename().string(), debug);
        std::ofstream out(outPath, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bc.data()), std::streamsize(bc.size()));
        if (!out) throw std::runtime_error(std::string("cannot write ") + outPath);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}

}  // namespace cli
