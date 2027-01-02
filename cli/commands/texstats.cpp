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

int cmdTexstats(int argc, char** argv) {
    Parser p("texstats", "Converts one image the way export does and prints its error against the source.");
    args::Positional<std::string> pathArg(p.args, "image", "the image");
    args::ValueFlag<std::string> bppArg(p.args, "4|8|16", "the bit depth (default 8)", {"bpp"});
    args::Flag cutoutArg(p.args, "cutout", "converts as a cutout texture", {"cutout"});
    args::ValueFlag<std::string> outArg(p.args, "decoded.png", "writes the converted texture, decoded", {"out"});
    if (const int rc = p.parse(argc, argv); rc >= 0) return rc;
    const std::string path = args::get(pathArg);
    splash::BitDepth depth = splash::BitDepth::Bpp8;
    if (bppArg) {
        std::string v = args::get(bppArg);
        if (v == "4")
            depth = splash::BitDepth::Bpp4;
        else if (v == "8")
            depth = splash::BitDepth::Bpp8;
        else if (v == "16")
            depth = splash::BitDepth::Bpp16;
        else
            return usage();
    }
    const bool cutout = cutoutArg;
    const std::string outPng = args::get(outArg);
    if (path.empty()) return usage();
    try {
        splash::Image img = splash::loadImage(path);
        splash::PsxTexture t = splash::convertTexture(img, depth, cutout);
        splash::TextureError e = splash::measureTexture(img, t);
        if (!outPng.empty()) splash::savePng(splash::decodeTexture(t), outPng);
        std::printf("%s bpp=%d psnr=%.2f deltaE=%.3f deltaE_blur=%.3f colors=%d\n", path.c_str(), int(depth), e.psnr,
                    e.deltaE, e.deltaEBlur, e.colorsUsed);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}

}  // namespace cli
