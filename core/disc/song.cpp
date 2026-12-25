#include "disc_internal.h"

#include "budget.hh"
#include "support/file.h"
#include "supportpsx/xm-convert.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace splash {

using namespace disc_detail;

// What psxsplash can give a song's samples: sound RAM from 0x1010 up to its largest reverb's work area,
// less whatever the scene's clips take.
static constexpr size_t kSongRam = kSpuRamCapacity - kSongReverbBytes - 0x1010;

bool isSongFile(const fs::path& file) {
    const std::string ext = lowerExtension(file);
    return ext == ".xm" || ext == ".mod";
}

Song loadSong(const fs::path& file) {
    if (!movieNameFits(file))
        throw std::runtime_error("the name has to be 1 to 8 letters, digits or _, for the disc and Music.Play");
    std::vector<uint8_t> bytes = readFile(file);
    PCSX::IO<PCSX::File> in(new PCSX::BufferFile(bytes.data(), bytes.size()));
    PCSX::IO<PCSX::File> patterns(new PCSX::BufferFile(PCSX::FileOps::READWRITE));
    PCSX::IO<PCSX::File> samples(new PCSX::BufferFile(PCSX::FileOps::READWRITE));
    std::string log;
    PCSX::XMConvert::Options options;
    options.fit = true;
    options.spuMemory = kSongRam;
    options.log = [&log](std::string_view text) { log += text; };
    if (!PCSX::XMConvert::convert(in, utf8(file.filename()), patterns, samples, options)) {
        // The reason is the log's last line.
        while (!log.empty() && log.back() == '\n') log.pop_back();
        throw std::runtime_error(log.substr(log.rfind('\n') + 1));
    }
    std::string stem = utf8(file.stem());
    for (char& ch : stem)
        if (ch >= 'a' && ch <= 'z') ch = char(ch - 32);
    auto content = [](PCSX::IO<PCSX::File>& f) {
        std::vector<uint8_t> v(f->size());
        f->readAt(v.data(), v.size(), 0);
        return v;
    };
    if (samples->size() > kSongRam)
        throw std::runtime_error("its samples take " + std::to_string(samples->size() / 1024) + " KB of sound RAM, and a song has " +
                                 std::to_string(kSongRam / 1024));
    Song song;
    song.patterns = {"MUSIC/" + stem + ".XMP", content(patterns)};
    song.samples = {"MUSIC/" + stem + ".SMP", content(samples)};
    song.channels = song.patterns.data.size() > 8 ? song.patterns.data[8] : 0;  // XMSongHeader::channels
    return song;
}

std::vector<DiscFile> songFiles(const fs::path& projectRoot, const std::vector<std::string>& songs,
                                std::vector<std::string>& errors) {
    std::vector<DiscFile> out;
    for (const std::string& s : songs) {
        fs::path p = fs::path(std::u8string(s.begin(), s.end()));
        if (p.is_relative() && !projectRoot.empty()) p = projectRoot / p;
        const std::string tag = "song " + utf8(p.filename()) + ": ";
        std::error_code ec;
        if (!fs::is_regular_file(p, ec)) {
            errors.push_back(tag + utf8(p) + ": no such file");
            continue;
        }
        try {
            Song song = loadSong(p);
            if (std::any_of(out.begin(), out.end(), [&](const DiscFile& f) { return f.path == song.patterns.path; })) {
                errors.push_back(tag + "another song in the list has that name");
                continue;
            }
            out.push_back(std::move(song.patterns));
            out.push_back(std::move(song.samples));
        } catch (const std::exception& e) {
            errors.push_back(tag + e.what());
        }
    }
    return out;
}

std::vector<SongSize> songSizes(const fs::path& projectRoot, const std::vector<std::string>& songs) {
    std::vector<std::string> left;
    const std::vector<DiscFile> files = songFiles(projectRoot, songs, left);
    std::vector<SongSize> out;
    for (size_t i = 0; i + 1 < files.size(); i += 2)
        out.push_back({utf8(fs::path(files[i].path).stem()), files[i].data.size(), files[i + 1].data.size()});
    return out;
}

}  // namespace splash
