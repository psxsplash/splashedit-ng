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

int cmdFont(int argc, char** argv) {
    splash::UIFont f;
    f.name = "font";
    std::string in, out;
    for (int i = 2; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-o" && i + 1 < argc) out = argv[++i];
        else if (a == "--size" && i + 1 < argc) f.size = std::atoi(argv[++i]);
        else if (a == "--grey") f.greyLevels = true;
        else if (a == "--cell" && i + 1 < argc) {
            if (std::sscanf(argv[++i], "%dx%d", &f.glyphWidth, &f.glyphHeight) != 2) return usage();
        } else if (in.empty()) in = a;
        else return usage();
    }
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
                img.pixels[size_t(s.height - 1 - y) * 256 + x] = {(c & 31) / 31.f, (c >> 5 & 31) / 31.f, (c >> 10 & 31) / 31.f, 1};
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
