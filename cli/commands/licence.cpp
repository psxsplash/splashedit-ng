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

int cmdLicence(int argc, char** argv) {
    std::string out, tmdPath, from = "psxsplash", top, bottom, regionName = "japan", simOut, fonts, model, tmdOut, logoSize;
    bool hasTop = false, hasBottom = false, hasRegion = false;
    for (int i = 2; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--out" && i + 1 < argc) out = argv[++i];
        else if (a == "--tmd" && i + 1 < argc) tmdPath = argv[++i];
        else if (a == "--model" && i + 1 < argc) model = argv[++i];
        else if (a == "--logo-size" && i + 1 < argc) logoSize = argv[++i];
        else if (a == "--tmd-out" && i + 1 < argc) tmdOut = argv[++i];
        else if (a == "--from" && i + 1 < argc) from = argv[++i];
        else if (a == "--top" && i + 1 < argc) {
            top = argv[++i];
            hasTop = true;
        } else if (a == "--bottom" && i + 1 < argc) {
            bottom = argv[++i];
            hasBottom = true;
        } else if (a == "--region" && i + 1 < argc) {
            regionName = argv[++i];
            hasRegion = true;
        } else if (a == "--preview-sim" && i + 1 < argc) simOut = argv[++i];
        else if (a == "--fonts" && i + 1 < argc) fonts = argv[++i];
        else return usage();
    }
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
