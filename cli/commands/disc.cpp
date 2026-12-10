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

int cmdDisc(int argc, char** argv) {
    std::vector<std::string> scenePaths;
    std::string outPath, project, engine, licence, volume;
    std::vector<std::string> tracks, movies;
    bool hasLicence = false, hasVolume = false, singleSpeed = false, archive = false;
    for (int i = 2; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-o" && i + 1 < argc)
            outPath = argv[++i];
        else if (a == "--archive")
            archive = true;
        else if (a == "--licence" && i + 1 < argc) {
            licence = argv[++i];
            hasLicence = true;
        } else if (a == "--track" && i + 1 < argc) {
            std::u8string u = fs::absolute(fs::path(argv[++i])).u8string();
            tracks.push_back(std::string(u.begin(), u.end()));
        } else if (a == "--single-speed") {
            singleSpeed = true;
        } else if (a == "--movie" && i + 1 < argc) {
            std::u8string u = fs::absolute(fs::path(argv[++i])).u8string();
            movies.push_back(std::string(u.begin(), u.end()));
        } else if (a == "--volume" && i + 1 < argc) {
            volume = argv[++i];
            hasVolume = true;
        }
        else if (a == "--project" && i + 1 < argc)
            project = argv[++i];
        else if (a == "--engine" && i + 1 < argc)
            engine = argv[++i];
        else if (!a.empty() && a[0] != '-')
            scenePaths.push_back(a);
        else
            return usage();
    }
    if (scenePaths.empty() || outPath.empty() || engine.empty()) return usage();
    std::vector<splash::Scene> scenes;
    std::vector<std::string> names;
    for (const std::string& path : scenePaths) {
        try {
            scenes.push_back(splash::loadScene(path));
            names.push_back(fs::path(path).stem().string());
        } catch (const std::exception& e) {
            std::fprintf(stderr, "error: %s: %s\n", path.c_str(), e.what());
            return 1;
        }
    }
    try {
        std::vector<const splash::Scene*> ptrs;
        for (const splash::Scene& s : scenes) ptrs.push_back(&s);
        fs::path root = project.empty() ? fs::path(scenePaths.front()).parent_path() : fs::path(project);
        splash::DiscSettings disc;
        if (!project.empty()) disc = splash::readDiscSettings(root / "disc.json");
        // On the command line a licence file is relative to the working directory.
        if (hasLicence && (licence == "none" || licence == "psxsplash")) {
            disc.licence = licence;
        } else if (hasLicence) {
            std::u8string u = fs::absolute(fs::path(licence)).u8string();
            disc.licence = std::string(u.begin(), u.end());
        }
        if (hasVolume) disc.volume = volume;
        if (!tracks.empty()) disc.tracks = tracks;
        if (!movies.empty()) disc.movies = movies;
        if (singleSpeed) disc.singleSpeed = true;
        const splash::VramSettings vram = splash::readVramSettings(root / "vram.json");
        splash::DiscResult r = archive ? splash::exportArchiveDisc(ptrs, root, engine, outPath, names.front(), names,
                                                                   vram, disc)
                                       : splash::exportDisc(ptrs, root, engine, outPath, names.front(), names, vram, disc);
        for (auto& m : r.exported.warnings) std::fprintf(stderr, "warning: %s\n", m.c_str());
        for (auto& m : r.exported.errors) std::fprintf(stderr, "error: %s\n", m.c_str());
        if (!r.exported.ok()) return 1;
        std::printf("%s sectors=%u\n", outPath.c_str(), r.disc.sectors);
        printRaised(r.exported.stats);
        for (size_t t = 0; t < r.disc.tracks.size(); t++)
            std::printf("track %zu lba=%u sectors=%u length=%s\n", t + 2, r.disc.tracks[t].start,
                        r.disc.tracks[t].sectors, splash::cueTime(r.disc.tracks[t].sectors).c_str());
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}

}  // namespace cli
