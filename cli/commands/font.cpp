#include "font.hh"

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

int cmdFont(int argc, char** argv) {
    splash::UIFont f;
    f.name = "font";
    Parser p("font", "Builds one UI font sheet the way export does and prints its cell size and height.");
    args::Positional<std::string> inArg(p.args, "font",
                                        "a TrueType font (with --size) or a bitmap font PNG (with --cell)");
    args::ValueFlag<std::string> outArg(p.args, "sheet.png", "the sheet to write", {'o'});
    args::ValueFlag<std::string> sizeArg(p.args, "px", "the pixel size of a TrueType font", {"size"});
    args::ValueFlag<std::string> cellArg(p.args, "WxH", "the cell size of a bitmap font", {"cell"});
    args::Flag greyArg(p.args, "grey", "greyLevels: anti-aliased glyphs", {"grey"});
    if (const int rc = p.parse(argc, argv); rc >= 0) return rc;
    const std::string in = args::get(inArg), out = args::get(outArg);
    if (sizeArg) f.size = std::atoi(args::get(sizeArg).c_str());
    if (greyArg) f.greyLevels = true;
    if (cellArg && std::sscanf(args::get(cellArg).c_str(), "%dx%d", &f.glyphWidth, &f.glyphHeight) != 2) return usage();
    if (in.empty() || out.empty()) return usage();
    (fs::path(in).extension() == ".png" ? f.bitmap : f.source) = fs::absolute(in).string();
    try {
        splash::FontSheet s = splash::buildFont(f, "/");
        for (const std::string& w : s.warnings) std::fprintf(stderr, "warning: %s\n", w.c_str());
        splash::Image img;
        img.width = 256;
        img.height = s.height;
        img.pixels.resize(s.texels.size());
        for (int y = 0; y < s.height; y++)
            for (int x = 0; x < 256; x++) {
                const uint16_t c = s.texels[size_t(y) * 256 + x] ? s.clut[s.texels[size_t(y) * 256 + x] & 15] : 0;
                img.pixels[size_t(s.height - 1 - y) * 256 + x] = {(c & 31) / 31.f, (c >> 5 & 31) / 31.f,
                                                                  (c >> 10 & 31) / 31.f, 1};
            }
        splash::savePng(img, out);
        int ink = 0;
        for (uint8_t t : s.texels) ink += t != 0;
        std::printf("%s cell=%dx%d height=%d vram_bytes=%zu ink=%d\n", in.c_str(), s.glyphWidth, s.glyphHeight,
                    s.height, s.vramBytes().size(), ink);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}

}  // namespace cli
