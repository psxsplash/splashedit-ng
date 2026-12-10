#include "disc_internal.h"

#include <lz4.h>
#include <lz4hc.h>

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

uint64_t archiveHash(const std::string& name) {
    uint64_t h = 5381;
    for (unsigned char c : name) h = ((h << 5) + h) ^ c;
    return h;
}

uint32_t lz4Sequences(const uint8_t* block, size_t size) {
    // lz4_Block_format.md: token, literal length bytes, literals, then (but
    // not after the last literals) a 2-byte offset and match length bytes.
    uint32_t count = 0;
    size_t i = 0;
    while (i < size) {
        const uint8_t token = block[i++];
        count++;
        size_t literals = token >> 4;
        if (literals == 15) {
            uint8_t b;
            do {
                if (i >= size) return count;
                b = block[i++];
                literals += b;
            } while (b == 255);
        }
        i += literals;
        if (i >= size) break;  // the last sequence has no match
        i += 2;
        if ((token & 15) == 15) {
            uint8_t b;
            do {
                if (i >= size) return count;
                b = block[i++];
            } while (b == 255);
        }
    }
    return count;
}

DiscInfo writeArchiveImage(const std::vector<ArchiveFile>& files, const std::vector<uint8_t>& exe,
                           const std::string& volume, const fs::path& bin, const std::vector<LicenceSector>& licence,
                           const std::vector<std::vector<int16_t>>& tracks, uint32_t tail) {
    checkTrackCount(tracks.size());
    // The index entry's fields (psyqo-paths archive-manager.hh): 21-bit size,
    // 11-bit padding, 19-bit sector offset, 10-bit sector count, 3-bit method.
    constexpr size_t kMaxFileBytes = (size_t(1) << 21) - 1;
    constexpr uint32_t kMaxEntrySectors = 1023;
    constexpr uint32_t kMaxLba = (1u << 19) - 1;
    constexpr uint32_t kMethodStored = 0, kMethodLz4 = 2, kMethodStream = 3;
    // The header keeps the margin as one byte of 16-byte blocks, read as (byte + 1) * 16.
    constexpr uint32_t kMaxMargin = 4095;
    struct Packed {
        uint64_t hash = 0;
        uint32_t size = 0, padding = 0, sectors = 0, method = kMethodStored, lba = 0, sequences = 0;
        std::vector<uint8_t> bytes;  // what goes on the disc, front padding included
    };
    std::vector<Packed> packed;
    uint32_t margin = 0;
    std::map<uint64_t, std::string> names;
    for (const ArchiveFile& f : files) {
        Packed p;
        p.hash = archiveHash(f.name);
        auto [it, fresh] = names.emplace(p.hash, f.name);
        if (!fresh) throw std::runtime_error("Two archive files named " + f.name + " (or with the hash of " + it->second + ")");
        if (f.stream) {
            // Raw sectors, each written with its own subheader; the entry's
            // first word is the sector count (psyqo-paths' STREAM method).
            if (f.data.empty() || f.data.size() % kMode2Sector != 0)
                throw std::runtime_error(f.name + " is not whole Mode 2 sectors of " + std::to_string(kMode2Sector) +
                                         " bytes");
            p.method = kMethodStream;
            p.sectors = uint32_t(f.data.size() / kMode2Sector);
            p.bytes = f.data;
            packed.push_back(std::move(p));
            continue;
        }
        if (f.data.size() > kMaxFileBytes)
            throw std::runtime_error(f.name + " is " + std::to_string(f.data.size()) +
                                     " bytes; an archive file must be under 2 MiB");
        p.size = uint32_t(f.data.size());
        const uint32_t plain = std::max<uint32_t>(1, uint32_t((f.data.size() + kSector - 1) / kSector));
        if (!f.stored && !f.data.empty()) {
            std::vector<uint8_t> out(size_t(LZ4_compressBound(int(f.data.size()))));
            const int n = LZ4_compress_HC(reinterpret_cast<const char*>(f.data.data()), reinterpret_cast<char*>(out.data()),
                                          int(f.data.size()), int(out.size()), LZ4HC_CLEVEL_MAX);
            const uint32_t sectors = n > 0 ? uint32_t((size_t(n) + kSector - 1) / kSector) : plain;
            // Compressed only when it saves a sector; padded at the front so the
            // data ends on the sector the in-place decompression reads last.
            if (n > 0 && sectors < plain) {
                p.method = kMethodLz4;
                p.sectors = sectors;
                p.padding = sectors * uint32_t(kSector) - uint32_t(n);
                p.bytes.assign(p.padding, 0);
                p.bytes.insert(p.bytes.end(), out.begin(), out.begin() + n);
                p.sequences = lz4Sequences(out.data(), size_t(n));
                // LZ4's in-place margin (lz4.h LZ4_DECOMPRESS_INPLACE_MARGIN).
                margin = std::max(margin, (uint32_t(n) >> 8) + 32);
            }
        }
        if (p.method == kMethodStored) {
            p.sectors = plain;
            p.bytes = f.data;
        }
        if (p.sectors > kMaxEntrySectors)
            throw std::runtime_error(f.name + " takes " + std::to_string(p.sectors) +
                                     " sectors on the disc; an archive entry holds at most " +
                                     std::to_string(kMaxEntrySectors));
        packed.push_back(std::move(p));
    }
    if (margin > kMaxMargin)
        throw std::runtime_error("The archive's LZ4 decompression margin is " + std::to_string(margin) +
                                 " bytes; its header holds at most " + std::to_string(kMaxMargin));

    // Layout: index, entries, SYSTEM.CNF, PSX.EXE, the tail.
    const uint32_t indexSectors = uint32_t(((packed.size() + 1) * 16 + kSector - 1) / kSector);
    uint32_t next = kArchiveLba + indexSectors;
    for (Packed& p : packed) {
        p.lba = next;
        next += p.sectors;
    }
    if (next > kMaxLba) throw std::runtime_error("The archive runs past LBA " + std::to_string(kMaxLba));
    const std::string cnf = kSystemCnf;
    const uint32_t cnfLba = next++;
    const uint32_t exeLba = next;
    const uint32_t exeSectors = std::max<uint32_t>(1, uint32_t((exe.size() + kSector - 1) / kSector));
    next += exeSectors;
    const uint32_t total = next + tail;

    // The index: header, then the entries sorted by hash for its binary search.
    std::vector<uint8_t> index(indexSectors * kSector, 0);
    std::memcpy(index.data(), "PSX-ARC1", 8);
    le32(&index[8], uint32_t(packed.size()) | ((margin >> 4) << 24));
    le32(&index[12], total);
    std::vector<const Packed*> sorted;
    for (const Packed& p : packed) sorted.push_back(&p);
    std::sort(sorted.begin(), sorted.end(), [](const Packed* a, const Packed* b) { return a->hash < b->hash; });
    for (size_t i = 0; i < sorted.size(); i++) {
        uint8_t* e = &index[16 * (i + 1)];
        const Packed& p = *sorted[i];
        le32(e, uint32_t(p.hash));
        le32(e + 4, uint32_t(p.hash >> 32));
        if (p.method == kMethodStream) {
            // The sector count does not fit the 10-bit size field, so it takes the first word.
            le32(e + 8, p.sectors);
            le32(e + 12, p.lba | (p.method << 29));
            continue;
        }
        le32(e + 8, p.size | (p.padding << 21));
        le32(e + 12, p.lba | (p.sectors << 19) | (p.method << 29));
    }

    // ISO 9660: one directory, the root at 22, which the BIOS boots from.
    const DiscDate date = discDate();
    constexpr uint32_t kRootLba = 22;
    Dir root;
    root.lba = kRootLba;
    root.entries = {{"PSX.EXE;1", false, exeLba, uint32_t(exe.size())},
                    {"SYSTEM.CNF;1", false, cnfLba, uint32_t(cnf.size())}};
    if (sectorsFor(root) != 1) throw std::runtime_error("archive root directory overflows its sector");
    std::array<uint8_t, kSector> lt{}, mt{};
    lt[0] = mt[0] = 1;  // the root: an identifier of one 0 byte
    le32(&lt[2], kRootLba);
    le16(&lt[6], 1);
    be32(&mt[2], kRootLba);
    be16(&mt[6], 1);
    const std::array<uint8_t, kSector> pvd = makePvd(volume, total, 10, 18, 19, 20, 21, kRootLba, kSector, date);
    const std::array<uint8_t, kSector> term = makeTerminator();

    ImageWriter w(bin);
    w.systemArea(licence);
    w.emit(pvd.data(), kSubmodeData | kSubmodeEor);
    w.emit(term.data(), kSubmodeData | kSubmodeEor | kSubmodeEof);
    for (const auto* t : {&lt, &lt, &mt, &mt}) w.emitRun(t->data(), t->size(), 1);
    std::vector<uint8_t> rootBytes = dirBytes(root, kRootLba, kSector, date.d7);
    w.emitRun(rootBytes.data(), rootBytes.size(), 1);
    w.emitRun(index.data(), index.size(), indexSectors);
    for (const Packed& p : packed) {
        if (w.lba() != p.lba) throw std::runtime_error("archive layout drifted at " + names[p.hash]);
        if (p.method == kMethodStream)
            w.emitMode2(p.bytes.data(), p.bytes.size());
        else
            w.emitRun(p.bytes.data(), p.bytes.size(), p.sectors);
    }
    w.emitRun(reinterpret_cast<const uint8_t*>(cnf.data()), cnf.size(), 1);
    if (w.lba() != exeLba) throw std::runtime_error("archive layout drifted at PSX.EXE");
    w.emitRun(exe.data(), exe.size(), exeSectors);
    while (w.lba() < total) w.emit(nullptr, 0);
    DiscInfo info = w.finish(tracks);
    for (const Packed& p : packed)
        info.entries.push_back({names[p.hash], p.lba, p.sectors, p.size, p.method == kMethodLz4,
                                p.method == kMethodStream, p.sequences});
    return info;
}

}  // namespace splash
