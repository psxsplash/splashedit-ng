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
#include "project_file.hh"
#include "webexport.hh"
#include "splashpack.hh"
#include "texture.hh"
#include "unity_import.hh"

#include "../common.h"
#include "../parser.h"
#include "commands.h"

namespace fs = std::filesystem;

namespace cli {

int cmdDisc(int argc, char** argv) {
    Parser p("disc", "Builds a bootable disc image (.bin + .cue) of the scenes, numbered in the order given (the game "
                     "starts in the first). With --project, the volume, licence and music tracks come from "
                     "its project file, or its disc.json; the options override it.");
    args::PositionalList<std::string> scenesArg(p.args, "scene", "the scenes, the first one first");
    args::ValueFlag<std::string> engineArg(p.args, "psxsplash.ps-exe", "the engine, a LOADER=cdrom build", {"engine"});
    args::ValueFlag<std::string> outArg(p.args, "out.bin", "the image to write", {'o'});
    args::ValueFlag<std::string> projectArg(p.args, "dir", "the project (default: the directory holding the first scene)",
                                            {"project"});
    args::ValueFlag<std::string> licenceArg(p.args, "file|psxsplash|none",
                                            "sectors 0-15: a licence file, the built-in psxsplash one (the default), "
                                            "or none",
                                            {"licence"});
    args::ValueFlag<std::string> volumeArg(p.args, "name", "the volume name (default: the first scene's file name)",
                                           {"volume"});
    args::ValueFlagList<std::string> trackArg(p.args, "audio file",
                                              "adds a CD-DA music track, 2 and up in the order given; any --track "
                                              "replaces the project's list",
                                              {"track"});
    args::ValueFlagList<std::string> movieArg(p.args, "str file",
                                              "adds a movie (or its .srt subtitles) as MOVIES/<NAME>.STR; any "
                                              "--movie replaces the project's list",
                                              {"movie"});
    args::ValueFlagList<std::string> songArg(p.args, "xm file",
                                             "adds a song (.xm or .mod) as MUSIC/<NAME>.XMP and .SMP; any --song "
                                             "replaces the project's list",
                                             {"song"});
    args::Flag singleSpeedArg(p.args, "single-speed", "has the engine read the whole disc at single speed, for burned discs",
                              {"single-speed"});
    args::Flag archiveArg(p.args, "archive",
                          "writes the scenes' files into one LZ4 archive at LBA 23, for a LOADER=archive engine",
                          {"archive"});
    if (const int rc = p.parse(argc, argv); rc >= 0) return rc;
    const std::vector<std::string> scenePaths = args::get(scenesArg);
    const std::string outPath = args::get(outArg), project = args::get(projectArg), engine = args::get(engineArg),
                      licence = args::get(licenceArg), volume = args::get(volumeArg);
    std::vector<std::string> tracks, movies, songs;
    for (const std::string& t : args::get(trackArg)) {
        std::u8string u = fs::absolute(fs::path(t)).u8string();
        tracks.push_back(std::string(u.begin(), u.end()));
    }
    for (const std::string& m : args::get(movieArg)) {
        std::u8string u = fs::absolute(fs::path(m)).u8string();
        movies.push_back(std::string(u.begin(), u.end()));
    }
    for (const std::string& s : args::get(songArg)) {
        std::u8string u = fs::absolute(fs::path(s)).u8string();
        songs.push_back(std::string(u.begin(), u.end()));
    }
    const bool hasLicence = licenceArg, hasVolume = volumeArg, singleSpeed = singleSpeedArg, archive = archiveArg;
    if (scenePaths.empty() || outPath.empty() || engine.empty()) return usage();
    std::vector<splash::Scene> scenes;
    std::vector<std::string> names;
    if (!loadScenes(scenePaths, scenes, names)) return 1;
    try {
        std::vector<const splash::Scene*> ptrs;
        for (const splash::Scene& s : scenes) ptrs.push_back(&s);
        fs::path root = project.empty() ? splash::projectRootOf(scenePaths.front()) : fs::path(project);
        splash::DiscSettings disc;
        if (!project.empty()) disc = splash::readProjectDisc(root);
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
        if (!songs.empty()) disc.songs = songs;
        if (singleSpeed) disc.singleSpeed = true;
        const splash::VramSettings vram = splash::readProjectVram(root);
        splash::DiscResult r = archive ? splash::exportArchiveDisc(ptrs, root, engine, outPath, names.front(), names,
                                                                   vram, disc)
                                       : splash::exportDisc(ptrs, root, engine, outPath, names.front(), names, vram, disc);
        for (auto& m : r.exported.warnings) std::fprintf(stderr, "warning: %s\n", m.c_str());
        for (auto& m : r.exported.errors) std::fprintf(stderr, "error: %s\n", m.c_str());
        if (!r.exported.ok()) return 1;
        std::printf("%s sectors=%u\n", outPath.c_str(), r.disc.sectors);
        printRaised(r.exported.stats);
        for (const splash::SceneLoadEstimate& l : r.loads)
            std::printf("%s\n", splash::sceneLoadLine(l, disc.singleSpeed, !r.disc.tracks.empty()).c_str());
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
