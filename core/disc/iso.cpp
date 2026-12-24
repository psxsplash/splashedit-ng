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

namespace disc_detail {

// 8.3 upper case, as the BIOS and psyqo match them.
void checkName(const std::string& name, bool dir) {
    size_t dot = name.find('.');
    std::string base = name.substr(0, dot), ext = dot == std::string::npos ? "" : name.substr(dot + 1);
    bool ok = !base.empty() && base.size() <= 8 && ext.size() <= 3 && (!dir || dot == std::string::npos) &&
              std::all_of(base.begin(), base.end(), nameChar) && std::all_of(ext.begin(), ext.end(), nameChar);
    if (!ok) throw std::runtime_error("Not a disc file name: " + name);
}

}  // namespace disc_detail

namespace {

uint32_t recordSize(const std::string& id) { return uint32_t(33 + id.size() + ((id.size() & 1) ? 0 : 1)); }

void writeRecord(uint8_t* p, const std::string& id, uint32_t lba, uint32_t size, bool dir, const uint8_t* date) {
    uint32_t len = recordSize(id);
    std::memset(p, 0, len);
    p[0] = uint8_t(len);
    both32(p + 2, lba);
    both32(p + 10, size);
    std::memcpy(p + 18, date, 7);
    p[25] = dir ? 2 : 0;
    both16(p + 28, 1);
    p[32] = uint8_t(id.size());
    std::memcpy(p + 33, id.data(), id.size());
}

}  // namespace

namespace disc_detail {

// Records of one directory, laid into sectors; a record never straddles one.
std::vector<uint8_t> dirBytes(const Dir& d, uint32_t parentLba, uint32_t parentSize, const uint8_t* date) {
    std::vector<uint8_t> out(d.sectors * kSector, 0);
    size_t at = 0;
    auto put = [&](const std::string& id, uint32_t lba, uint32_t size, bool dir) {
        uint32_t len = recordSize(id);
        if (at / kSector != (at + len - 1) / kSector) at = (at / kSector + 1) * kSector;
        writeRecord(&out[at], id, lba, size, dir, date);
        at += len;
    };
    put(std::string(1, '\0'), d.lba, d.sectors * kSector, true);
    put(std::string(1, '\1'), parentLba, parentSize, true);
    for (const Entry& e : d.entries) put(e.id, e.lba, e.size, e.dir);
    return out;
}

uint32_t sectorsFor(const Dir& d) {
    size_t at = 0;
    auto add = [&](uint32_t len) {
        if (at / kSector != (at + len - 1) / kSector) at = (at / kSector + 1) * kSector;
        at += len;
    };
    add(34);
    add(34);
    for (const Entry& e : d.entries) add(recordSize(e.id));
    return uint32_t((at + kSector - 1) / kSector);
}

DiscDate discDate() {
    std::time_t now = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &now);
#else
    gmtime_r(&now, &tm);
#endif
    DiscDate d{{uint8_t(tm.tm_year), uint8_t(tm.tm_mon + 1), uint8_t(tm.tm_mday), uint8_t(tm.tm_hour),
                uint8_t(tm.tm_min), uint8_t(tm.tm_sec), 0},
               {}};
    char b[40];
    std::snprintf(b, sizeof b, "%04d%02d%02d%02d%02d%02d00", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
                  tm.tm_min, tm.tm_sec);
    std::memcpy(d.d17, b, 16);
    d.d17[16] = 0;
    return d;
}

// The primary volume descriptor. `lOpt`/`mOpt` 0 = no optional path table.
std::array<uint8_t, kSector> makePvd(const std::string& volume, uint32_t total, uint32_t pathTableSize, uint32_t lTable,
                                     uint32_t lOpt, uint32_t mTable, uint32_t mOpt, uint32_t rootLba,
                                     uint32_t rootBytes, const DiscDate& date) {
    const char noDate[17] = {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', 0};
    std::array<uint8_t, kSector> pvd{};
    pvd[0] = 1;
    std::memcpy(&pvd[1], "CD001", 5);
    pvd[6] = 1;
    padded(&pvd[8], 32, "PLAYSTATION");
    padded(&pvd[40], 32, volume);
    both32(&pvd[80], total);
    both16(&pvd[120], 1);
    both16(&pvd[124], 1);
    both16(&pvd[128], kSector);
    both32(&pvd[132], pathTableSize);
    le32(&pvd[140], lTable);
    le32(&pvd[144], lOpt);
    be32(&pvd[148], mTable);
    be32(&pvd[152], mOpt);
    writeRecord(&pvd[156], std::string(1, '\0'), rootLba, rootBytes, true, date.d7);
    padded(&pvd[190], 128, volume);
    padded(&pvd[318], 128, "");
    padded(&pvd[446], 128, "");
    padded(&pvd[574], 128, "PLAYSTATION");
    padded(&pvd[702], 37, "");
    padded(&pvd[739], 37, "");
    padded(&pvd[776], 37, "");
    std::memcpy(&pvd[813], date.d17, 17);
    std::memcpy(&pvd[830], date.d17, 17);
    std::memcpy(&pvd[847], noDate, 17);
    std::memcpy(&pvd[864], noDate, 17);
    pvd[881] = 1;
    return pvd;
}

std::array<uint8_t, kSector> makeTerminator() {
    std::array<uint8_t, kSector> term{};
    term[0] = 255;
    std::memcpy(&term[1], "CD001", 5);
    term[6] = 1;
    return term;
}

}  // namespace disc_detail

DiscInfo writeDiscImage(const std::vector<DiscFile>& files, const std::string& volume, const fs::path& bin,
                        const std::vector<LicenceSector>& licence, const std::vector<std::vector<int16_t>>& tracks) {
    checkTrackCount(tracks.size());
    // Directories: the root plus one level, which is all the loader uses.
    std::map<std::string, Dir> dirs;
    dirs[""];
    struct Placed {
        const DiscFile* file;
        std::string dir;
        size_t entry;
    };
    std::vector<Placed> placed;
    for (const DiscFile& f : files) {
        size_t slash = f.path.find('/');
        std::string dir = slash == std::string::npos ? "" : f.path.substr(0, slash);
        std::string name = slash == std::string::npos ? f.path : f.path.substr(slash + 1);
        if (name.find('/') != std::string::npos) throw std::runtime_error("Too deep for the disc: " + f.path);
        checkName(name, false);
        if (!dir.empty()) {
            checkName(dir, true);
            if (!dirs.count(dir)) {
                dirs[dir].name = dir;
                dirs[""].entries.push_back({dir, true});
            }
        }
        for (const Entry& e : dirs[dir].entries)
            if (e.id == name + ";1") throw std::runtime_error("Two files named " + f.path);
        const size_t bytes = f.mode2 ? f.data.size() / kMode2Sector * kSector : f.data.size();
        dirs[dir].entries.push_back({name + ";1", false, 0, uint32_t(bytes)});
        placed.push_back({&f, dir, 0});
    }
    // ISO 9660 orders records by name (directories sort among the files).
    for (auto& [n, d] : dirs) {
        std::sort(d.entries.begin(), d.entries.end(), [](const Entry& a, const Entry& b) { return a.id < b.id; });
        d.sectors = sectorsFor(d);
    }
    for (Placed& p : placed) {
        std::string name = p.file->path.substr(p.dir.empty() ? 0 : p.dir.size() + 1) + ";1";
        auto& es = dirs[p.dir].entries;
        p.entry = size_t(std::find_if(es.begin(), es.end(), [&](const Entry& e) { return e.id == name; }) - es.begin());
    }

    // Layout: path tables, directories (root first), then file data.
    std::vector<std::string> order = {""};
    for (auto& [n, d] : dirs)
        if (!n.empty()) order.push_back(n);
    std::vector<uint8_t> pathTable;
    for (size_t i = 0; i < order.size(); i++) {
        std::string id = order[i].empty() ? std::string(1, '\0') : order[i];
        pathTable.push_back(uint8_t(id.size()));
        pathTable.push_back(0);
        pathTable.resize(pathTable.size() + 6);
        pathTable.insert(pathTable.end(), id.begin(), id.end());
        if (id.size() & 1) pathTable.push_back(0);
    }
    uint32_t tableSectors = uint32_t((pathTable.size() + kSector - 1) / kSector);
    uint32_t lTable = kFirstFree, mTable = lTable + tableSectors;
    uint32_t next = mTable + tableSectors;
    for (const std::string& n : order) {
        dirs[n].lba = next;
        next += dirs[n].sectors;
    }
    for (auto& [n, d] : dirs)
        for (Entry& e : d.entries)
            if (e.dir) {
                e.lba = dirs[e.id].lba;
                e.size = dirs[e.id].sectors * kSector;
            }
    for (const Placed& p : placed) {
        Entry& e = dirs[p.dir].entries[p.entry];
        e.lba = next;
        next += std::max<uint32_t>(1, uint32_t((e.size + kSector - 1) / kSector));
    }
    uint32_t total = next + kTrailingGap;

    // Path tables: little-endian copy then big-endian copy.
    std::vector<uint8_t> lt = pathTable, mt = pathTable;
    for (size_t i = 0, at = 0; i < order.size(); i++) {
        uint32_t parent = 1;
        le32(&lt[at + 2], dirs[order[i]].lba);
        le16(&lt[at + 6], parent);
        be32(&mt[at + 2], dirs[order[i]].lba);
        be16(&mt[at + 6], parent);
        at += 8 + lt[at] + (lt[at] & 1);
    }
    lt.resize(tableSectors * kSector);
    mt.resize(tableSectors * kSector);

    const DiscDate date = discDate();
    const Dir& root = dirs[""];
    const std::array<uint8_t, kSector> pvd = makePvd(volume, total, uint32_t(pathTable.size()), lTable, 0, mTable, 0,
                                                     root.lba, root.sectors * kSector, date);
    const std::array<uint8_t, kSector> term = makeTerminator();

    ImageWriter w(bin);
    w.systemArea(licence);
    w.emit(pvd.data(), kSubmodeData | kSubmodeEor);
    w.emit(term.data(), kSubmodeData | kSubmodeEor | kSubmodeEof);
    w.emitRun(lt.data(), lt.size(), tableSectors);
    w.emitRun(mt.data(), mt.size(), tableSectors);
    for (const std::string& n : order) {
        const Dir& d = dirs[n];
        std::vector<uint8_t> b = dirBytes(d, root.lba, root.sectors * kSector, date.d7);
        w.emitRun(b.data(), b.size(), d.sectors);
    }
    for (const Placed& p : placed) {
        const Entry& e = dirs[p.dir].entries[p.entry];
        if (w.lba() != e.lba) throw std::runtime_error("disc layout drifted at " + p.file->path);
        if (p.file->mode2) {
            w.emitMode2(p.file->data.data(), p.file->data.size());
            continue;
        }
        w.emitRun(p.file->data.data(), p.file->data.size(),
                  std::max<uint32_t>(1, uint32_t((e.size + kSector - 1) / kSector)));
    }
    while (w.lba() < total) w.emit(nullptr, 0);
    return w.finish(tracks);
}

}  // namespace splash
