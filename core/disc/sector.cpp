#include "disc_internal.h"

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

struct Tables {
    uint8_t eccF[256], eccB[256];
    uint32_t edc[256];
    Tables() {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t j = (i << 1) ^ ((i & 0x80) ? 0x11d : 0);
            eccF[i] = uint8_t(j);
            eccB[i ^ j] = uint8_t(i);
            uint32_t e = i;
            for (int k = 0; k < 8; k++) e = (e >> 1) ^ ((e & 1) ? 0xd8018001u : 0);
            edc[i] = e;
        }
    }
};
const Tables& tables() {
    static const Tables t;
    return t;
}

uint32_t edc(const uint8_t* p, size_t n) {
    const Tables& t = tables();
    uint32_t e = 0;
    for (size_t i = 0; i < n; i++) e = (e >> 8) ^ t.edc[(e ^ p[i]) & 0xff];
    return e;
}

// ECMA-130 annex A: one parity block (P: 86 x 24, Q: 52 x 43) over the
// 2340 bytes that start at the header.
void eccBlock(const uint8_t* src, uint32_t majorCount, uint32_t minorCount, uint32_t majorMult, uint32_t minorInc,
              uint8_t* dest) {
    const Tables& t = tables();
    uint32_t size = majorCount * minorCount;
    for (uint32_t major = 0; major < majorCount; major++) {
        uint32_t index = (major >> 1) * majorMult + (major & 1);
        uint8_t a = 0, b = 0;
        for (uint32_t minor = 0; minor < minorCount; minor++) {
            uint8_t v = src[index];
            index += minorInc;
            if (index >= size) index -= size;
            a ^= v;
            b ^= v;
            a = t.eccF[a];
        }
        a = t.eccB[t.eccF[a] ^ b];
        dest[major] = a;
        dest[major + majorCount] = a ^ b;
    }
}

uint8_t bcd(uint32_t v) { return uint8_t((v / 10) * 16 + v % 10); }

}  // namespace

namespace disc_detail {

void le16(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v);
    p[1] = uint8_t(v >> 8);
}
void be16(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v >> 8);
    p[1] = uint8_t(v);
}
void le32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = uint8_t(v >> (8 * i));
}
void be32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = uint8_t(v >> (24 - 8 * i));
}
void both16(uint8_t* p, uint32_t v) {
    le16(p, v);
    be16(p + 2, v);
}
void both32(uint8_t* p, uint32_t v) {
    le32(p, v);
    be32(p + 4, v);
}
void padded(uint8_t* p, size_t n, const std::string& s) {
    std::memset(p, ' ', n);
    std::memcpy(p, s.data(), std::min(n, s.size()));
}

bool nameChar(char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

std::string utf8(const fs::path& p) {
    std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

std::vector<uint8_t> readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot read " + utf8(p));
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), {});
}

}  // namespace disc_detail

namespace {

// Sync, BCD header (lba + 150, mode 2) and the 8-byte subheader; the rest zero.
void mode2Header(uint8_t* out, uint32_t lba, const uint8_t* sub) {
    std::memset(out, 0, kRawSectorSize);
    std::memset(out + 1, 0xff, 10);
    uint32_t a = lba + 150;
    out[12] = bcd(a / 4500);
    out[13] = bcd((a / 75) % 60);
    out[14] = bcd(a % 75);
    out[15] = 2;
    std::memcpy(out + 16, sub, 8);
}

// EDC and P/Q parity of a Form 1 sector whose header, subheader and data are in.
void finishForm1(uint8_t* out) {
    le32(out + 24 + kSector, edc(out + 16, 8 + kSector));
    uint8_t address[4];
    std::memcpy(address, out + 12, 4);
    std::memset(out + 12, 0, 4);
    eccBlock(out + 12, 86, 24, 2, 86, out + 0x81c);
    eccBlock(out + 12, 52, 43, 86, 88, out + 0x8c8);
    std::memcpy(out + 12, address, 4);
}

}  // namespace

void encodeForm2(uint8_t* out, uint32_t lba, const uint8_t* data, uint8_t submode) {
    const uint8_t sub[8] = {0, 0, submode, 0, 0, 0, submode, 0};
    mode2Header(out, lba, sub);
    if (data) std::memcpy(out + 24, data, kForm2Data);
    le32(out + 24 + kForm2Data, edc(out + 16, 8 + kForm2Data));
}

void encodeForm1(uint8_t* out, uint32_t lba, const uint8_t* data, uint8_t submode) {
    const uint8_t sub[8] = {0, 0, submode, 0, 0, 0, submode, 0};
    mode2Header(out, lba, sub);
    if (data) std::memcpy(out + 24, data, kSector);
    finishForm1(out);
}


namespace disc_detail {

// A sector at `lba` with the subheader it came with: Form 2 when sub[2] & 0x20.
void encodeSubheader(uint8_t* out, uint32_t lba, const uint8_t* sub, const uint8_t* data) {
    mode2Header(out, lba, sub);
    if (sub[2] & 0x20) {
        std::memcpy(out + 24, data, kForm2Data);
        le32(out + 24 + kForm2Data, edc(out + 16, 8 + kForm2Data));
    } else {
        std::memcpy(out + 24, data, kSector);
        finishForm1(out);
    }
}

void encodeLicence(uint8_t* out, uint32_t lba, const LicenceSector& s) { encodeSubheader(out, lba, s.sub, s.data); }

}  // namespace disc_detail


}  // namespace splash
