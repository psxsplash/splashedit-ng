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

#include "disc_internal.h"

namespace fs = std::filesystem;

namespace splash {

using namespace disc_detail;

namespace {

const uint8_t kVideoChunk[4] = {0x60, 0x01, 0x01, 0x80};  // the first bytes of every video sector

}  // namespace

namespace disc_detail {

std::string lowerExtension(const fs::path& file) {
    std::string ext = utf8(file.extension());
    for (char& ch : ext)
        if (ch >= 'A' && ch <= 'Z') ch = char(ch + 32);
    return ext;
}

}  // namespace disc_detail

namespace {

// The sector layout a file's first bytes show: `stride` bytes a sector with its
// subheader `skip` in, the 2048-byte layout having none. 0 when it is none of the three.
void movieLayout(const uint8_t* in, size_t size, size_t& stride, size_t& skip) {
    static const uint8_t sync[12] = {0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0};
    stride = skip = 0;
    if (size >= kRawSectorSize && std::memcmp(in, sync, sizeof sync) == 0) {
        stride = kRawSectorSize;
        skip = 16;
    } else if (size >= kSector && std::memcmp(in, kVideoChunk, sizeof kVideoChunk) == 0) {
        stride = kSector;
    } else if (size >= kMode2Sector && std::memcmp(in, in + 4, 4) == 0) {
        stride = kMode2Sector;
    }
}

}  // namespace

bool isMovieFile(const fs::path& file) {
    const std::string ext = lowerExtension(file);
    return ext == ".str" || ext == ".sbs" || ext == ".srt";
}

namespace {

// psxsplash's src/movie/movieplayer.cpp, line for line: what its player does with each block of an .SRT.
bool srtTime(const char*& p, const char* end, uint32_t& ms) {
    uint32_t v[4] = {};
    while (p < end && *p == ' ') p++;
    for (int i = 0; i < 4; i++) {
        if (p >= end || *p < '0' || *p > '9') return false;
        while (p < end && *p >= '0' && *p <= '9') v[i] = v[i] * 10 + uint32_t(*p++ - '0');
        if (i < 3) {
            if (p >= end || (*p != (i < 2 ? ':' : ',') && !(i == 2 && *p == '.'))) return false;
            p++;
        }
    }
    if (v[1] > 59 || v[2] > 59 || v[3] > 999) return false;
    ms = ((v[0] * 60 + v[1]) * 60 + v[2]) * 1000 + v[3];
    return true;
}

bool srtLine(const char*& p, const char* end, const char*& from, const char*& to) {
    if (p >= end) return false;
    from = p;
    while (p < end && *p != '\n') p++;
    to = p;
    if (to > from && to[-1] == '\r') to--;
    if (p < end) p++;
    return true;
}

void readSubtitles(const std::vector<uint8_t>& file, MovieInfo& info) {
    const char* s = reinterpret_cast<const char*>(file.data());
    const char* end = s + file.size();
    if (file.size() >= 3 && file[0] == 0xef && file[1] == 0xbb && file[2] == 0xbf) s += 3;
    uint32_t number = 0;
    const char *from = nullptr, *to = nullptr;
    while (srtLine(s, end, from, to)) {
        if (from == to) continue;
        number++;
        bool digits = true;
        for (const char* c = from; c < to; c++) digits = digits && *c >= '0' && *c <= '9';
        if (digits && !srtLine(s, end, from, to)) {
            info.leftOut.push_back(number);
            break;
        }
        uint32_t a = 0, b = 0;
        const char* p = from;
        bool ok = srtTime(p, to, a);
        while (ok && p < to && *p == ' ') p++;
        ok = ok && to - p >= 3 && p[0] == '-' && p[1] == '-' && p[2] == '>';
        p += 3;
        ok = ok && srtTime(p, to, b) && b > a;
        unsigned rows = 0;
        bool wide = false;
        while (srtLine(s, end, from, to) && from != to) {
            rows++;
            wide = wide || to - from > 40;
        }
        if (!ok || !rows) {
            info.leftOut.push_back(number);
            continue;
        }
        info.subtitles++;
        if (rows > 2 || wide) info.wide.push_back(number);
    }
}

}  // namespace

namespace disc_detail {

std::string numbers(const std::vector<uint32_t>& v) {
    std::string out;
    for (size_t i = 0; i < v.size() && i < 8; i++) out += (i ? ", " : "") + std::to_string(v[i]);
    if (v.size() > 8) out += " and " + std::to_string(v.size() - 8) + " more";
    return out;
}

}  // namespace disc_detail

bool movieNameFits(const fs::path& file) {
    std::string stem = utf8(file.stem());
    for (char& ch : stem)
        if (ch >= 'a' && ch <= 'z') ch = char(ch - 32);
    return !stem.empty() && stem.size() <= 8 && std::all_of(stem.begin(), stem.end(), nameChar);
}

MovieInfo movieInfo(const fs::path& file) {
    MovieInfo info;
    std::error_code ec;
    const uintmax_t bytes = fs::file_size(file, ec);
    std::ifstream in(file, std::ios::binary);
    if (ec || !in) return info;
    if (lowerExtension(file) == ".srt") {
        info.ok = info.srt = true;
        info.sectors = uint32_t((bytes + kSector - 1) / kSector);
        readSubtitles(readFile(file), info);
        return info;
    }
    std::vector<uint8_t> head(size_t(std::min<uintmax_t>(bytes, 32 * kRawSectorSize)));
    in.read(reinterpret_cast<char*>(head.data()), std::streamsize(head.size()));
    if (!in) return info;

    if (lowerExtension(file) == ".sbs") {
        info.ok = head.size() >= 8 && head[2] == 0x00 && head[3] == 0x38;
        info.sbs = true;
        info.sectors = uint32_t((bytes + kSector - 1) / kSector);
        return info;
    }
    size_t stride = 0, skip = 0;
    movieLayout(head.data(), head.size(), stride, skip);
    if (stride == 0 || bytes % stride != 0) return info;
    info.sectors = uint32_t(bytes / stride);
    const size_t subheader = stride == kSector ? 0 : skip + 8;
    for (size_t s = 0; (s + 1) * stride <= head.size(); s++) {
        const uint8_t* sector = head.data() + s * stride;
        if (stride != kSector && (sector[skip + 2] & 0x04)) info.audio = true;
        if (info.ok || std::memcmp(sector + subheader, kVideoChunk, sizeof kVideoChunk) != 0) continue;
        info.ok = true;
        info.width = uint32_t(sector[subheader + 16] | (sector[subheader + 17] << 8));
        info.height = uint32_t(sector[subheader + 18] | (sector[subheader + 19] << 8));
    }
    return info;
}

DiscFile loadMovie(const fs::path& file) {
    const std::vector<uint8_t> in = readFile(file);
    std::string stem = utf8(file.stem());
    for (char& ch : stem)
        if (ch >= 'a' && ch <= 'z') ch = char(ch - 32);

    // Subtitles for the movie of the same name: plain data, read by the player.
    if (lowerExtension(file) == ".srt") return {"MOVIES/" + stem + ".SRT", in, false};

    // A row of BS frames for a mesh: plain data, every frame starts with this mark.
    if (lowerExtension(file) == ".sbs") {
        if (in.size() < 8 || in[2] != 0x00 || in[3] != 0x38) throw std::runtime_error("not a .sbs movie texture");
        return {"MOVIES/" + stem + ".SBS", in, false};
    }

    DiscFile movie{"MOVIES/" + stem + ".STR", {}, true};

    constexpr size_t kChunkAt = 8;  // past the subheader
    size_t stride = 0, skip = 0;
    movieLayout(in.data(), in.size(), stride, skip);
    if (stride == 0 || in.size() % stride != 0) throw std::runtime_error("not a movie");

    const size_t sectors = in.size() / stride;
    movie.data.assign(sectors * kMode2Sector, 0);
    bool video = false;
    for (size_t s = 0; s < sectors; s++) {
        const uint8_t* from = in.data() + s * stride;
        uint8_t* to = movie.data.data() + s * kMode2Sector;
        if (stride == kSector) {
            // Video only, so no subheader to keep: realtime data, on channel 1.
            static const uint8_t sub[8] = {1, 1, 0x48, 0, 1, 1, 0x48, 0};
            std::memcpy(to, sub, 8);
            std::memcpy(to + kChunkAt, from, kSector);
        } else {
            std::memcpy(to, from + skip, kMode2Sector);
        }
        video = video || std::memcmp(to + kChunkAt, kVideoChunk, sizeof kVideoChunk) == 0;
    }
    if (!video) throw std::runtime_error("no video in it");
    return movie;
}

}  // namespace splash
