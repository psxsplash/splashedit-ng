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

int cmdLicence(int argc, char** argv) {
    Parser p("licence", "Builds a 12-sector licence file (28032 bytes, for disc --licence) from a TMD logo and two text "
                        "lines; what is not given comes from the --from licence.");
    args::ValueFlag<std::string> outArg(p.args, "file", "the licence file to write", {"out"});
    args::ValueFlag<std::string> tmdArg(p.args, "file", "the logo: a TMD (flat triangles, at most 14336 bytes)", {"tmd"});
    args::ValueFlag<std::string> topArg(p.args, "text", "the top text line (at most 32 printable ASCII bytes)", {"top"});
    args::ValueFlag<std::string> bottomArg(p.args, "text",
                                           "the bottom text line (at most 32 bytes, 38 for america and europe)",
                                           {"bottom"});
    args::ValueFlag<std::string> fromArg(p.args, "file|psxsplash", "the licence the rest comes from (default psxsplash)",
                                         {"from"}, "psxsplash");
    args::ValueFlag<std::string> regionArg(p.args, "japan|america|europe", "the sector layout (default japan)",
                                           {"region"}, "japan");
    args::ValueFlag<std::string> modelArg(p.args, "file",
                                          "instead of --tmd: a model (glTF, FBX, OBJ, .blend) turned into the logo, "
                                          "simplified when it does not fit",
                                          {"model"});
    args::ValueFlag<std::string> logoSizeArg(p.args, "percent", "scales the --model logo (10..200, default 100)",
                                             {"logo-size"});
    args::ValueFlag<std::string> tmdOutArg(p.args, "file", "writes the logo TMD used", {"tmd-out"});
    args::ValueFlag<std::string> simOutArg(p.args, "out.png",
                                           "instead renders the --from licence's boot screen in software (640x480)",
                                           {"preview-sim"});
    args::ValueFlag<std::string> fontsArg(p.args, "dir", "for --preview-sim: Inter's directory, else no text", {"fonts"});
    if (const int rc = p.parse(argc, argv); rc >= 0) return rc;
    const std::string out = args::get(outArg), tmdPath = args::get(tmdArg), from = args::get(fromArg),
                      regionName = args::get(regionArg), simOut = args::get(simOutArg), fonts = args::get(fontsArg),
                      model = args::get(modelArg), tmdOut = args::get(tmdOutArg), logoSize = args::get(logoSizeArg);
    std::string top = args::get(topArg), bottom = args::get(bottomArg);
    const bool hasTop = topArg, hasBottom = bottomArg, hasRegion = regionArg;
    if (out.empty() && simOut.empty()) return usage();
    splash::LicenceRegion region = splash::LicenceRegion::Japan;
    if (!splash::parseLicenceRegion(regionName, region)) {
        std::fprintf(stderr, "error: --region %s is not japan, america or europe\n", regionName.c_str());
        return 1;
    }
    if (!simOut.empty()) {
        // The boot screen re-rendered (licencesim.hh) from the --from licence.
        std::string error;
        const std::vector<splash::LicenceSector> sectors = splash::resolveLicence(from, fs::current_path(), error);
        splash::LicenceSimOptions opt;
        opt.fontDir = fonts;
        if (hasRegion) opt.region = int(region);
        splash::LicenceSimStats st;
        std::vector<uint8_t> rgb;
        if (!error.empty() || !splash::simulateLicence(sectors, rgb, error, opt, &st)) {
            std::fprintf(stderr, "error: %s\n", error.c_str());
            return 1;
        }
        splash::Image img;
        img.width = splash::kLicenceSimWidth;
        img.height = splash::kLicenceSimHeight;
        for (int y = img.height - 1; y >= 0; y--)
            for (int x = 0; x < img.width; x++) {
                const uint8_t* q = &rgb[(size_t(y) * img.width + x) * 3];
                img.pixels.push_back({q[0] / 255.f, q[1] / 255.f, q[2] / 255.f, 1.f});
            }
        splash::savePng(img, simOut);
        std::printf("licence preview %dx%d simulated, %d of %d triangles, box x %d..%d y %d..%d\n", img.width, img.height,
                    st.trianglesDrawn, st.trianglesTotal, st.x0, st.x1, st.y0, st.y1);
        return 0;
    }
    auto read = [](const std::string& path, std::vector<uint8_t>& bytes) {
        std::ifstream f(fs::path(path), std::ios::binary);
        if (!f) return false;
        bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        return true;
    };
    if (!model.empty() && !tmdPath.empty()) {
        std::fprintf(stderr, "error: --model and --tmd both give the logo; pick one\n");
        return 1;
    }
    int sizePercent = 100;
    if (!logoSize.empty()) {
        char* end = nullptr;
        const long v = std::strtol(logoSize.c_str(), &end, 10);
        if (model.empty() || *end != 0 || v < 10 || v > 200) {
            std::fprintf(stderr, model.empty() ? "error: --logo-size needs --model\n"
                                               : "error: --logo-size wants a percent from 10 to 200\n");
            return 1;
        }
        sizePercent = int(v);
    }
    std::vector<uint8_t> tmd;
    if (!tmdPath.empty() && !read(tmdPath, tmd)) {
        std::fprintf(stderr, "error: cannot read %s\n", tmdPath.c_str());
        return 1;
    }
    std::string converted;
    if (!model.empty()) {
        splash::LicenceTmdOptions opt;
        opt.size = float(sizePercent) / 100;
        splash::LicenceTmdReport rep;
        std::string error;
        if (!splash::modelToLicenceTmd(fs::path(model), opt, tmd, rep, error)) {
            std::fprintf(stderr, "error: %s: %s\n", model.c_str(), error.c_str());
            return 1;
        }
        for (const std::string& w : rep.warnings) std::fprintf(stderr, "warning: %s\n", w.c_str());
        converted = ", from " + std::to_string(rep.trianglesIn) + " model triangles, " + std::to_string(rep.bytes) + " TMD bytes" +
                    (rep.simplified ? " (simplified)" : "");
    }
    if ((tmdPath.empty() && model.empty()) || !hasTop || !hasBottom) {
        // What is not given comes from the --from licence.
        std::string error;
        std::vector<splash::LicenceSector> sectors = splash::resolveLicence(from, {}, error);
        if (!error.empty()) {
            std::fprintf(stderr, "error: %s\n", error.c_str());
            return 1;
        }
        if (sectors.size() < 12) {
            std::fprintf(stderr, "error: --from %s has no licence logo or text\n", from.c_str());
            return 1;
        }
        if (tmdPath.empty() && model.empty()) tmd = splash::licenceTmd(sectors);
        std::pair<std::string, std::string> text = splash::licenceText(sectors);
        if (!hasTop) top = text.first;
        if (!hasBottom) bottom = text.second;
    }
    std::vector<uint8_t> bytes;
    std::string error;
    if (!splash::buildLicence(tmd, top, bottom, bytes, error, region)) {
        std::fprintf(stderr, "error: %s\n", error.c_str());
        return 1;
    }
    std::ofstream f(fs::path(out), std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    f.close();
    if (!f) {
        std::fprintf(stderr, "error: cannot write %s\n", out.c_str());
        return 1;
    }
    if (!tmdOut.empty()) {
        std::ofstream t(fs::path(tmdOut), std::ios::binary | std::ios::trunc);
        t.write(reinterpret_cast<const char*>(tmd.data()), std::streamsize(tmd.size()));
        t.close();
        if (!t) {
            std::fprintf(stderr, "error: cannot write %s\n", tmdOut.c_str());
            return 1;
        }
    }
    std::printf("licence %zu bytes, %d triangles%s, %s: \"%s\" / \"%s\"\n", bytes.size(),
                splash::checkLicenceTmd(tmd).triangles, converted.c_str(), splash::licenceRegionName(region), top.c_str(),
                bottom.c_str());
    return 0;
}

}  // namespace cli
