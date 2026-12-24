#include "disc_internal.h"

#include "supportpsx/iec-60908b.h"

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


}  // namespace

void encodeForm2(uint8_t* out, uint32_t lba, const uint8_t* data, uint8_t submode) {
    const uint8_t sub[8] = {0, 0, submode, 0, 0, 0, submode, 0};
    mode2Header(out, lba, sub);
    if (data) std::memcpy(out + 24, data, kForm2Data);
    PCSX::IEC60908b::computeEDCECC(out);
}

void encodeForm1(uint8_t* out, uint32_t lba, const uint8_t* data, uint8_t submode) {
    const uint8_t sub[8] = {0, 0, submode, 0, 0, 0, submode, 0};
    mode2Header(out, lba, sub);
    if (data) std::memcpy(out + 24, data, kSector);
    PCSX::IEC60908b::computeEDCECC(out);
}


namespace disc_detail {

// A sector at `lba` with the subheader it came with: Form 2 when sub[2] & 0x20.
void encodeSubheader(uint8_t* out, uint32_t lba, const uint8_t* sub, const uint8_t* data) {
    mode2Header(out, lba, sub);
    std::memcpy(out + 24, data, (sub[2] & 0x20) ? kForm2Data : kSector);
    // EDC, and for Form 1 the P/Q parity (computed with the address zeroed).
    PCSX::IEC60908b::computeEDCECC(out);
}

void encodeLicence(uint8_t* out, uint32_t lba, const LicenceSector& s) { encodeSubheader(out, lba, s.sub, s.data); }

}  // namespace disc_detail


}  // namespace splash
