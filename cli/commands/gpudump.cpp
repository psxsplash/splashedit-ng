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

int cmdGpudump(int argc, char** argv) {
    std::string in, vramOut, ownerOut, namesFrom;
    bool list = false, redux = false;
    for (int i = 2; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--vram" && i + 1 < argc) vramOut = argv[++i];
        else if (a == "--owner" && i + 1 < argc) ownerOut = argv[++i];
        else if (a == "--list") list = true;
        else if (a == "--names" && i + 1 < argc) namesFrom = argv[++i];
        else if (a == "--redux") redux = true;
        else if (in.empty() && a[0] != '-') in = a;
        else return usage();
    }
    if (in.empty()) return usage();
    gpudump::Dump dump;
    std::string err;
    if (!gpudump::load(fs::path(in), dump, &err)) {
        std::fprintf(stderr, "%s: %s\n", in.c_str(), err.c_str());
        return 1;
    }
    const gpudump::CommandList cl = gpudump::decode(dump);
    std::printf("packets %zu commands %zu primitives %zu frames %d%s%s\n", dump.packets.size(), cl.commands.size(),
                cl.drawn.size(), cl.frames, dump.truncated ? " truncated" : "", cl.incomplete ? " incomplete" : "");
    gpudump::TagScene scene;
    if (cl.tagged) {
        std::printf("tagged %d\n", cl.tagged);
        if (!namesFrom.empty()) {
            if (!gpudump::loadTagScene(fs::path(namesFrom), scene, &err)) {
                std::fprintf(stderr, "%s: %s\n", namesFrom.c_str(), err.c_str());
                return 1;
            }
            if (gpudump::matchTagScene(cl, {scene}) < 0) std::printf("warning: the tags do not fit %s\n", namesFrom.c_str());
        }
    }
    if (list)
        for (size_t i = 0; i < cl.drawn.size(); i++) {
            const gpudump::Command& c = cl.commands[size_t(cl.drawn[i])];
            if (c.tag.present)
                std::printf("#%zu cmd %d %s %08x  %s\n", i, cl.drawn[i], gpudump::typeName(c).c_str(), c.op,
                            gpudump::tagText(c.tag, scene.objects.empty() ? nullptr : &scene).c_str());
            else
                std::printf("#%zu cmd %d %s %08x\n", i, cl.drawn[i], gpudump::typeName(c).c_str(), c.op);
        }
    gpuraster::Gpu gpu;
    if (redux) gpu.options = gpuraster::Options::redux();
    gpuraster::replay(cl, cl.commands.size(), gpu);
    if (!vramOut.empty()) {
        std::ofstream out(fs::path(vramOut), std::ios::binary);
        for (uint16_t p : gpu.vram) {
            const char b[2] = {char(p & 0xff), char(p >> 8)};
            out.write(b, 2);
        }
        if (!out) {
            std::fprintf(stderr, "cannot write %s\n", vramOut.c_str());
            return 1;
        }
    }
    if (!ownerOut.empty()) {
        std::ofstream out(fs::path(ownerOut), std::ios::binary);
        for (int32_t o : gpu.owner) {
            const uint32_t u = uint32_t(o);
            const char b[4] = {char(u & 0xff), char(u >> 8 & 0xff), char(u >> 16 & 0xff), char(u >> 24)};
            out.write(b, 4);
        }
    }
    return 0;
}

}  // namespace cli
