#include "disc_internal.h"

#include "audio.hh"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <system_error>

namespace fs = std::filesystem;

namespace splash {

using namespace disc_detail;

namespace {
fs::path scenePart(size_t i, const char* kind) { return "scene_" + std::to_string(i) + kind; }
}  // namespace

std::string replaceError(const fs::path& target, const std::error_code& ec) {
    std::string m = "Cannot replace " + utf8(target) + ": " + ec.message();
    bool held = ec == std::errc::permission_denied;
#ifdef _WIN32
    // ERROR_ACCESS_DENIED, ERROR_SHARING_VIOLATION, ERROR_LOCK_VIOLATION, however the runtime maps them.
    held = held || (ec.category() == std::system_category() && (ec.value() == 5 || ec.value() == 32 || ec.value() == 33));
#endif
    if (held) m += " (a previous player, pcsx-redux, is probably still running and holding it: close it, then try again)";
    return m;
}

std::string writePcdrvImage(const fs::path& dir, size_t scenes) {
    // The kinds in the order loadScene reads them, as the disc has them.
    static const char* const kOrder[] = {".loading", ".vram", ".spu", ".splashpack", ".geo"};
    std::error_code ec;
    std::vector<ArchiveFile> files;
    try {
        for (size_t i = 0; i < scenes && fs::is_regular_file(dir / scenePart(i, ".splashpack"), ec); ++i)
            for (const char* kind : kOrder) {
                const fs::path part = dir / scenePart(i, kind);
                if (!fs::is_regular_file(part, ec)) continue;
                std::ifstream in(part, std::ios::binary);
                std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                if (!in.eof() && in.fail()) return "Cannot read " + utf8(part);
                // StreamReader reads streamed geometry's sectors as they are.
                files.push_back({utf8(part.filename()), std::move(bytes), std::strcmp(kind, ".geo") == 0});
            }
        if (files.empty()) return "No scene_0.splashpack in " + utf8(dir);
        // Sound banks Play wrote beside the scenes (<NAME>.SPB), where psxsplash asks for them.
        for (const fs::directory_entry& e : fs::directory_iterator(dir, ec)) {
            if (!e.is_regular_file(ec) || e.path().extension() != ".SPB") continue;
            files.push_back({"BANKS/" + utf8(e.path().filename()), readFile(e.path())});
        }
        // Written beside the image and moved over it, so psxsplash never opens half of one.
        // Over PCdrv nothing reads past the archive, so no executable and no tail.
        const fs::path next = dir / "psxsplash-next.bin";
        writeArchiveImage(files, {}, "PSXSPLASH", next, {}, {}, 0);
        fs::remove(dir / "psxsplash-next.cue", ec);
        fs::rename(next, dir / kPcdrvImage, ec);
        if (ec) return replaceError(dir / kPcdrvImage, ec);
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

PlayDisc writePlayDisc(const fs::path& projectRoot, const std::vector<std::string>& tracks,
                       const std::vector<std::string>& movies, const fs::path& dir) {
    PlayDisc r;
    std::error_code ec;
    const fs::path bin = dir / kPlayDiscImage, cue = dir / kPlayDiscCue, keyFile = dir / kPlayDiscKey;
    auto clear = [&] {
        fs::remove(keyFile, ec);
        fs::remove(cue, ec);
        fs::remove(bin, ec);
    };
    if (tracks.empty() && movies.empty()) {
        clear();
        return r;
    }
    auto resolve = [&](const std::string& f) {
        fs::path p = fs::path(std::u8string(f.begin(), f.end()));
        if (p.is_relative() && !projectRoot.empty()) p = projectRoot / p;
        return p;
    };
    std::string key = "playdisc 1\n";
    auto keyLine = [&](const char* kind, const fs::path& p) {
        std::error_code fe;
        const auto size = fs::file_size(p, fe);
        const auto time = fe ? fs::file_time_type() : fs::last_write_time(p, fe);
        key += std::string(kind) + "\t" + utf8(p) + "\t" +
               (fe ? std::string("missing")
                   : std::to_string(size) + "\t" + std::to_string(static_cast<long long>(time.time_since_epoch().count()))) +
               "\n";
    };
    std::vector<fs::path> trackPaths, moviePaths;
    for (const std::string& t : tracks) keyLine("track", trackPaths.emplace_back(resolve(t)));
    for (const std::string& m : movies) keyLine("movie", moviePaths.emplace_back(resolve(m)));
    {
        std::ifstream in(keyFile, std::ios::binary);
        const std::string had((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (in && had == key && fs::is_regular_file(bin, ec) && fs::is_regular_file(cue, ec)) {
            r.cue = cue;
            return r;
        }
    }
    clear();  // a half-written image is never taken for the cached one
    // Music goes on whole or not at all: a track left out would renumber the ones after it.
    std::vector<std::vector<int16_t>> music;
    for (size_t i = 0; i < trackPaths.size(); i++) {
        const std::string tag = "music track " + std::to_string(i + 2) + ": ";
        const std::string without = " (Play runs without CD-DA music)";
        std::error_code fe;
        if (!fs::is_regular_file(trackPaths[i], fe)) {
            r.warnings.push_back(tag + utf8(trackPaths[i]) + ": no such file" + without);
            continue;
        }
        try {
            music.push_back(loadCdAudio(trackPaths[i]));
        } catch (const std::exception& e) {
            r.warnings.push_back(tag + e.what() + without);
        }
    }
    if (!r.warnings.empty()) music.clear();
    // A movie that fails is left out, the others play.
    std::vector<ArchiveFile> entries;
    for (const fs::path& p : moviePaths) {
        const std::string tag = "movie " + utf8(p.filename()) + ": ";
        const std::string without = " (Play runs without it)";
        std::error_code fe;
        if (!fs::is_regular_file(p, fe)) {
            r.warnings.push_back(tag + utf8(p) + ": no such file" + without);
            continue;
        }
        try {
            DiscFile m = loadMovie(p);
            // An .STR is a STREAM entry the player reads sector by sector; .SBS and .SRT are loaded whole.
            entries.push_back({m.path, std::move(m.data), m.mode2, m.mode2});
        } catch (const std::exception& e) {
            r.warnings.push_back(tag + e.what() + without);
        }
    }
    if (music.empty() && entries.empty()) return r;
    try {
        fs::create_directories(dir, ec);
        // With movies the data track is an archive with no scene in it, which
        // psxsplash over PCdrv opens for its movies; without, it is empty.
        if (entries.empty())
            writeDiscImage({}, "MUSIC", bin, {}, music);
        else
            writeArchiveImage(entries, {}, "MOVIES", bin, {}, music);
    } catch (const std::exception& e) {
        clear();
        r.warnings.push_back(std::string("Play disc: ") + e.what() + " (Play runs without its music and movies)");
        return r;
    }
    r.cue = cue;
    r.written = true;
    // No cache after a warning: the next Play tries the files again.
    if (!r.warnings.empty()) return r;
    std::ofstream out(keyFile, std::ios::binary | std::ios::trunc);
    out << key;
    out.close();
    if (!out) fs::remove(keyFile, ec);  // no cache next time, the image itself is fine
    return r;
}

DiscInfo writeLicenceImage(const std::vector<LicenceSector>& licence, const fs::path& bin) {
    return writeDiscImage({}, "LICENCE", bin, licence);
}

EngineKind engineKind(const std::vector<uint8_t>& exe) {
    if (exe.size() < 2048 || std::memcmp(exe.data(), "PS-X EXE", 8) != 0) return EngineKind::NotExe;
    auto has = [&](const char* s) {
        size_t n = std::strlen(s);
        return std::search(exe.begin(), exe.end(), s, s + n) != exe.end();
    };
    // The archive loader keys its files by the PCdrv names, so it goes first.
    if (has("FileLoader: archive of")) return EngineKind::Archive;
    // Each loader names its files differently (psxsplash src/fileloader.cpp).
    if (has("scene_%d.splashpack")) return EngineKind::Pcdrv;
    return EngineKind::Cdrom;
}

std::string sceneTag(size_t index, size_t count, const std::string& name) {
    if (count <= 1) return std::string();
    std::string tag = "scene " + std::to_string(index);
    if (!name.empty()) tag += " (" + name + ")";
    return tag + ": ";
}

namespace {

// exportDisc and exportArchiveDisc: the same scenes, settings and checks,
// written as an ISO tree or as an archive.
DiscResult buildDisc(const std::vector<const Scene*>& scenes, const fs::path& projectRoot, const fs::path& engine,
                     const fs::path& bin, const std::string& title, const std::vector<std::string>& names,
                     const VramSettings& vram, const DiscSettings& disc, bool archive) {
    DiscResult r;
    if (scenes.empty()) {
        r.exported.errors.push_back("No scene to put on the disc.");
        return r;
    }
    std::vector<uint8_t> exe;
    try {
        exe = readFile(engine);
    } catch (const std::exception& e) {
        r.exported.errors.push_back(e.what());
        return r;
    }
    switch (engineKind(exe)) {
        case EngineKind::NotExe:
            r.exported.errors.push_back(utf8(engine) + " is not a PS-X EXE.");
            return r;
        case EngineKind::Pcdrv:
            r.exported.errors.push_back(utf8(engine.filename()) + " is the PCdrv build of psxsplash; a disc needs the " +
                                        (archive ? "archive build (LOADER=archive)" : "CD-ROM build (LOADER=cdrom)"));
            return r;
        case EngineKind::Cdrom:
            if (archive) {
                r.exported.errors.push_back(utf8(engine.filename()) +
                                            " is the CD-ROM build of psxsplash; an archive disc needs the archive "
                                            "build (LOADER=archive)");
                return r;
            }
            break;
        case EngineKind::Archive:
            // The only loader psxsplash has had since its archive loader: it reads nothing else.
            archive = true;
            break;
    }
    std::string licenceError;
    const std::vector<LicenceSector> licence = resolveLicence(disc.licence, projectRoot, licenceError);
    if (!licenceError.empty()) {
        r.exported.errors.push_back(licenceError);
        return r;
    }
    // Music: CD-DA tracks 2 and up.
    std::vector<std::vector<int16_t>> music;
    for (size_t i = 0; i < disc.tracks.size(); i++) {
        const std::string& t = disc.tracks[i];
        fs::path p = fs::path(std::u8string(t.begin(), t.end()));
        if (p.is_relative() && !projectRoot.empty()) p = projectRoot / p;
        const std::string tag = "music track " + std::to_string(i + 2) + ": ";
        std::error_code fe;
        if (!fs::is_regular_file(p, fe)) {
            r.exported.errors.push_back(tag + utf8(p) + ": no such file");
            continue;
        }
        try {
            music.push_back(loadCdAudio(p));
        } catch (const std::exception& e) {
            r.exported.errors.push_back(tag + e.what());
        }
    }
    // Movies: MOVIES/<NAME>.STR, each with the subheaders it was encoded with.
    std::vector<DiscFile> movies;
    for (const std::string& m : disc.movies) {
        fs::path p = fs::path(std::u8string(m.begin(), m.end()));
        if (p.is_relative() && !projectRoot.empty()) p = projectRoot / p;
        const std::string tag = "movie " + utf8(p.filename()) + ": ";
        std::error_code fe;
        if (!fs::is_regular_file(p, fe)) {
            r.exported.errors.push_back(tag + utf8(p) + ": no such file");
            continue;
        }
        try {
            movies.push_back(loadMovie(p));
        } catch (const std::exception& e) {
            r.exported.errors.push_back(tag + e.what());
            continue;
        }
        if (lowerExtension(p) != ".srt") continue;
        const MovieInfo info = movieInfo(p);
        const bool manyOut = info.leftOut.size() > 1, manyWide = info.wide.size() > 1;
        if (!info.leftOut.empty())
            r.exported.warnings.push_back(tag + (manyOut ? "subtitles " : "subtitle ") + numbers(info.leftOut) +
                                          (manyOut ? " have" : " has") +
                                          " no time line (00:00:01,500 --> 00:00:04,000) and text: the player leaves " +
                                          (manyOut ? "them" : "it") + " out");
        if (!info.wide.empty())
            r.exported.warnings.push_back(tag + (manyWide ? "subtitles " : "subtitle ") + numbers(info.wide) +
                                          (manyWide ? " have" : " has") +
                                          " more than two rows of 40 characters: the rest is off screen");
        const std::string str = movies.back().path.substr(0, movies.back().path.size() - 3) + "STR";
        bool shown = false;
        for (const std::string& o : disc.movies) {
            const fs::path q = fs::path(std::u8string(o.begin(), o.end()));
            std::string stem = utf8(q.stem());
            for (char& ch : stem)
                if (ch >= 'a' && ch <= 'z') ch = char(ch - 32);
            shown = shown || ("MOVIES/" + stem + ".STR" == str && lowerExtension(q) == ".str");
        }
        if (!shown) r.exported.warnings.push_back(tag + "no movie of its name in the list, so nothing shows it");
    }
    // The engine reads this before it can read anything else, so it goes in the engine.
    if (disc.singleSpeed) {
        static const char tag[] = "psxsplash disc read speed 2";
        auto at = std::search(exe.begin(), exe.end(), tag, tag + sizeof(tag) - 1);
        if (at == exe.end())
            r.exported.errors.push_back(utf8(engine.filename()) + " has no read speed to set: a psxsplash from before single speed.");
        else
            *(at + sizeof(tag) - 2) = '1';
    }
    if (!r.exported.errors.empty()) return r;

    std::error_code ec;
    fs::path tmp = fs::temp_directory_path(ec) / ("splashedit-disc-" + std::to_string(std::time(nullptr)) + "-" +
                                                 std::to_string(reinterpret_cast<uintptr_t>(&r)));
    fs::create_directories(tmp, ec);
    if (ec) {
        r.exported.errors.push_back("Cannot create " + utf8(tmp) + ": " + ec.message());
        return r;
    }
    try {
        ExportOptions opt;
        opt.luaBytecode = true;
        opt.vram = vram;
        const char* cnf = kSystemCnf;
        std::vector<DiscFile> files;
        std::vector<ArchiveFile> entries;
        if (!archive) {
            files.push_back({"SYSTEM.CNF", std::vector<uint8_t>(cnf, cnf + std::strlen(cnf))});
            files.push_back({"PSX.EXE", exe});
        }
        // Prefab instances filled in from their files as they are now; scene
        // 0's render buffers the build's largest (exportBuild).
        auto spkOf = [&](size_t i) { return tmp / ("scene_" + std::to_string(i) + ".splashpack"); };
        std::vector<ExportResult> all = exportBuild(scenes, projectRoot, spkOf, opt);
        std::map<std::string, std::vector<uint8_t>> banks = buildBankFiles(disc.banks, projectRoot, r.exported.errors);
        for (size_t i = 0; i < scenes.size(); ++i) {
            const std::string tag = sceneTag(i, scenes.size(), i < names.size() ? names[i] : std::string());
            const fs::path spk = spkOf(i);
            ExportResult& one = all[i];
            checkPreloads(scenes[i]->settings.preloadBanks, banks, one.stats.spuEnd + one.stats.reverbBytes,
                          one.warnings);
            for (const std::string& m : one.errors) r.exported.errors.push_back(tag + m);
            for (const std::string& m : one.warnings) r.exported.warnings.push_back(tag + m);
            if (i == 0) r.exported.stats = std::move(one.stats);
            if (!one.errors.empty()) continue;
            if (archive) {
                // Under the names the engine asks for, in the order it loads them.
                for (const char* kind : {".loading", ".vram", ".spu", ".splashpack", ".geo"}) {
                    fs::path part = spk;
                    part.replace_extension(kind);
                    if (!fs::exists(part)) continue;
                    // StreamReader reads streamed geometry's sectors as they are.
                    entries.push_back({utf8(part.filename()), readFile(part), std::strcmp(kind, ".geo") == 0});
                }
                continue;
            }
            const std::string dir = "SCENE" + std::to_string(i) + "/SCENE_" + std::to_string(i);
            fs::path part = spk;
            files.push_back({dir + ".SPK", readFile(spk)});
            files.push_back({dir + ".VRM", readFile(part.replace_extension(".vram"))});
            files.push_back({dir + ".SPU", readFile(part.replace_extension(".spu"))});
            // World streaming reads its regions from here while the game runs.
            if (fs::exists(part.replace_extension(".geo"))) files.push_back({dir + ".GEO", readFile(part)});
            // The loading screen psxsplash draws while this scene loads.
            if (fs::exists(part.replace_extension(".loading"))) files.push_back({dir + ".LDG", readFile(part)});
        }
        // Sound banks: BANKS/<NAME>.SPB, read by psxsplash's archive loader only.
        if (!banks.empty() && !archive)
            r.exported.warnings.push_back("Sound banks left out: the CD-ROM build of psxsplash cannot load them");
        if (archive)
            for (auto& [file, data] : banks) entries.push_back({"BANKS/" + file, std::move(data)});
        for (DiscFile& m : movies) {
            // An .STR is a STREAM entry the player reads sector by sector; .SBS and .SRT are loaded whole.
            if (archive)
                entries.push_back({m.path, std::move(m.data), m.mode2, m.mode2});
            else
                files.push_back(std::move(m));
        }
        if (r.exported.errors.empty()) {
            // The length check needs the layout; write, then drop an over-long image.
            r.disc = archive ? writeArchiveImage(entries, exe, discVolume(disc.volume, title), bin, licence, music)
                             : writeDiscImage(files, discVolume(disc.volume, title), bin, licence, music);
            if (archive) r.loads = estimateArchiveLoads(r.disc.entries, disc.singleSpeed);
            const double minutes = double(r.disc.sectors) / (60.0 * kSectorsPerSecond);
            char len[32];
            std::snprintf(len, sizeof len, "%.1f", minutes);
            if (r.disc.sectors > kDiscMaxSectors) {
                r.exported.errors.push_back("The disc is " + std::string(len) +
                                            " minutes long; a CD holds at most 80 minutes (remove music tracks or movies)");
                fs::path cue = bin;
                cue.replace_extension(".cue");
                fs::remove(bin, ec);
                fs::remove(cue, ec);
                r.disc = {};
                r.loads.clear();
            } else if (r.disc.sectors > kDiscWarnSectors) {
                r.exported.warnings.push_back("The disc is " + std::string(len) +
                                              " minutes long; past 74 minutes it may not fit every CD-R");
            }
        }
    } catch (const std::exception& e) {
        r.exported.errors.push_back(e.what());
    }
    fs::remove_all(tmp, ec);
    return r;
}

}  // namespace

DiscResult exportDisc(const std::vector<const Scene*>& scenes, const fs::path& projectRoot, const fs::path& engine,
                      const fs::path& bin, const std::string& title, const std::vector<std::string>& names,
                      const VramSettings& vram, const DiscSettings& disc) {
    return buildDisc(scenes, projectRoot, engine, bin, title, names, vram, disc, false);
}

DiscResult exportArchiveDisc(const std::vector<const Scene*>& scenes, const fs::path& projectRoot,
                             const fs::path& engine, const fs::path& bin, const std::string& title,
                             const std::vector<std::string>& names, const VramSettings& vram,
                             const DiscSettings& disc) {
    return buildDisc(scenes, projectRoot, engine, bin, title, names, vram, disc, true);
}

DiscResult exportDisc(const Scene& scene, const fs::path& projectRoot, const fs::path& engine, const fs::path& bin,
                      const std::string& title, const VramSettings& vram, const DiscSettings& disc) {
    return exportDisc(std::vector<const Scene*>{&scene}, projectRoot, engine, bin, title, {}, vram, disc);
}

}  // namespace splash
