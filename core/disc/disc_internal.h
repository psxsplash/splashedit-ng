// Internals shared by the disc image writers (core/disc/*.cpp); not part of the public disc.hh API.
#pragma once

#include "disc.hh"

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace splash::disc_detail {

namespace fs = std::filesystem;

constexpr size_t kSector = 2048;
constexpr uint32_t kFirstFree = 18;  // after the system area, the PVD and the terminator
constexpr uint32_t kTrailingGap = 150;
// What the BIOS reads to boot the disc: PSX.EXE in the root.
constexpr const char* kSystemCnf = "BOOT = cdrom:\\PSX.EXE;1\r\nTCB = 4\r\nEVENT = 10\r\nSTACK = 801FFF00\r\n";
constexpr size_t kForm2Data = 2324;

// Byte order and field helpers (sector.cpp).
uint8_t bcd(uint32_t v);
void le16(uint8_t* p, uint32_t v);
void be16(uint8_t* p, uint32_t v);
void le32(uint8_t* p, uint32_t v);
void be32(uint8_t* p, uint32_t v);
void both16(uint8_t* p, uint32_t v);
void both32(uint8_t* p, uint32_t v);
void padded(uint8_t* p, size_t n, const std::string& s);
bool nameChar(char c);
std::string utf8(const fs::path& p);
std::vector<uint8_t> readFile(const fs::path& p);

// A sector at `lba` with the subheader it came with (sector.cpp).
void encodeSubheader(uint8_t* out, uint32_t lba, const uint8_t* sub, const uint8_t* data);
void encodeLicence(uint8_t* out, uint32_t lba, const LicenceSector& s);

// ISO 9660 directories (iso.cpp).
void checkName(const std::string& name, bool dir);
struct Entry {
    std::string id;  // as recorded: "NAME.EXT;1" or "DIR"
    bool dir = false;
    uint32_t lba = 0, size = 0;
};

struct Dir {
    std::string name;  // "" for the root
    std::vector<Entry> entries;
    uint32_t lba = 0, sectors = 1;
};

std::vector<uint8_t> dirBytes(const Dir& d, uint32_t parentLba, uint32_t parentSize, const uint8_t* date);
uint32_t sectorsFor(const Dir& d);
// Recording date, in the 7-byte directory form and the 17-byte PVD form.
struct DiscDate {
    uint8_t d7[7];
    char d17[17];
};
DiscDate discDate();
std::array<uint8_t, kSector> makePvd(const std::string& volume, uint32_t total, uint32_t pathTableSize, uint32_t lTable,
                                     uint32_t lOpt, uint32_t mTable, uint32_t mOpt, uint32_t rootLba,
                                     uint32_t rootBytes, const DiscDate& date);
std::array<uint8_t, kSector> makeTerminator();

// image.cpp
void checkTrackCount(size_t tracks);

// movie.cpp
std::string lowerExtension(const fs::path& file);
std::string numbers(const std::vector<uint32_t>& v);


// Raw sectors in order into a .bin, then its .cue.
class ImageWriter {
  public:
    explicit ImageWriter(const fs::path& bin) : m_bin(bin) {
        std::error_code ec;
        if (bin.has_parent_path()) fs::create_directories(bin.parent_path(), ec);
        m_out.open(bin, std::ios::binary | std::ios::trunc);
        if (!m_out) throw std::runtime_error("Cannot write " + utf8(bin));
    }
    uint32_t lba() const { return m_lba; }

    void emit(const uint8_t* data, uint8_t submode) {
        encodeForm1(m_raw, m_lba++, data, submode);
        m_out.write(reinterpret_cast<const char*>(m_raw), kRawSectorSize);
    }
    // Mode 2 sectors as they are stored (8-byte subheader, then 2328 bytes),
    // each written with its own subheader, as a movie needs.
    void emitMode2(const uint8_t* data, size_t bytes) {
        for (size_t off = 0; off < bytes; off += kMode2Sector) {
            encodeSubheader(m_raw, m_lba++, data + off, data + off + 8);
            m_out.write(reinterpret_cast<const char*>(m_raw), kRawSectorSize);
        }
    }
    // A run of sectors; the last one closes the record and the file.
    void emitRun(const uint8_t* data, size_t bytes, uint32_t sectors) {
        uint8_t buf[kSector];
        for (uint32_t s = 0; s < sectors; s++) {
            std::memset(buf, 0, kSector);
            size_t off = size_t(s) * kSector;
            if (off < bytes) std::memcpy(buf, data + off, std::min(kSector, bytes - off));
            emit(buf, uint8_t(kSubmodeData | (s + 1 == sectors ? kSubmodeEor | kSubmodeEof : 0)));
        }
    }
    // Sectors 0-15: the licence, then blank Form 2 up to the PVD (mkpsxiso's
    // LBA 12-15); with no licence, empty Form 1 data sectors.
    void systemArea(const std::vector<LicenceSector>& licence) {
        if (licence.empty()) {
            while (m_lba < 16) emit(nullptr, kSubmodeData);
            return;
        }
        for (; m_lba < 16; m_lba++) {
            if (m_lba < licence.size())
                encodeLicence(m_raw, m_lba, licence[m_lba]);
            else
                encodeForm2(m_raw, m_lba, nullptr, 0x20);
            m_out.write(reinterpret_cast<const char*>(m_raw), kRawSectorSize);
        }
    }
    // The data track ends here: the CD-DA tracks (a 150-sector silent
    // pregap, then the PCM, last sector padded), then the .cue.
    DiscInfo finish(const std::vector<std::vector<int16_t>>& tracks) {
        DiscInfo info;
        info.dataSectors = m_lba;
        std::memset(m_raw, 0, kRawSectorSize);
        for (const std::vector<int16_t>& pcm : tracks) {
            for (uint32_t s = 0; s < kAudioPregap; s++, m_lba++)
                m_out.write(reinterpret_cast<const char*>(m_raw), kRawSectorSize);
            const size_t bytes = pcm.size() * 2;
            const uint32_t sectors = uint32_t((bytes + kRawSectorSize - 1) / kRawSectorSize);
            info.tracks.push_back({m_lba, sectors});
            uint8_t buf[kRawSectorSize];
            for (uint32_t s = 0; s < sectors; s++, m_lba++) {
                std::memset(buf, 0, kRawSectorSize);
                const size_t first = size_t(s) * (kRawSectorSize / 2);
                const size_t n = std::min(kRawSectorSize / 2, pcm.size() - first);
                for (size_t k = 0; k < n; k++) le16(buf + 2 * k, uint16_t(pcm[first + k]));
                m_out.write(reinterpret_cast<const char*>(buf), kRawSectorSize);
            }
        }
        info.sectors = m_lba;
        m_out.close();
        if (!m_out) throw std::runtime_error("Cannot write " + utf8(m_bin));

        fs::path cue = m_bin;
        cue.replace_extension(".cue");
        std::ofstream c(cue, std::ios::binary | std::ios::trunc);
        c << "FILE \"" << utf8(m_bin.filename()) << "\" BINARY\r\n"
          << "  TRACK 01 MODE2/2352\r\n"
          << "    INDEX 01 00:00:00\r\n";
        for (size_t i = 0; i < info.tracks.size(); i++) {
            char num[8];
            std::snprintf(num, sizeof num, "%02u", unsigned(i + 2));
            c << "  TRACK " << num << " AUDIO\r\n"
              << "    INDEX 00 " << cueTime(info.tracks[i].start - kAudioPregap) << "\r\n"
              << "    INDEX 01 " << cueTime(info.tracks[i].start) << "\r\n";
        }
        if (!c) throw std::runtime_error("Cannot write " + utf8(cue));
        return info;
    }

  private:
    fs::path m_bin;
    std::ofstream m_out;
    uint8_t m_raw[kRawSectorSize];
    uint32_t m_lba = 0;
};

}  // namespace splash::disc_detail
