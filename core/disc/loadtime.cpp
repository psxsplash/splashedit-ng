#include "disc.hh"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace splash {

namespace {

// "scene_<i>.<kind>" -> i and the kind's place in SceneManager::loadScene's
// order, or false for any other name (movies, .geo, which streams).
bool sceneFile(const std::string& name, int& scene, int& kind) {
    static const char* const kKinds[] = {"loading", "vram", "spu", "splashpack"};
    if (name.compare(0, 6, "scene_") != 0) return false;
    const char* p = name.c_str() + 6;
    char* end = nullptr;
    const long i = std::strtol(p, &end, 10);
    if (end == p || *end != '.' || i < 0) return false;
    for (int k = 0; k < 4; k++)
        if (std::strcmp(end + 1, kKinds[k]) == 0) {
            scene = int(i);
            kind = k;
            return true;
        }
    return false;
}

}  // namespace

// Fitted to psxsplash 127ceb6 loading lamplighter's four scenes (0, 2, 3, 0, 1)
// off an archive disc in PCSX-Redux (bc94041, SCPH-7003 BIOS, dynarec), once at
// each speed, timed by hblank counter around every drive read and every load:
// 20 chunk reads a speed (1 to 32 sectors) fit read + sectors x sector within
// -25..+17 ms at single speed and -13..+11 ms at double; the 30 LZ4 entries'
// decompression fits bytes and sequences within 0.5%. Spin-up is the mean
// extra of the two first reads behind CD music at each speed. Redux, not a
// console: a real drive's seeks and spin-up differ.
const ArchiveLoadModel& measuredArchiveLoadModel() {
    static const ArchiveLoadModel m = [] {
        ArchiveLoadModel r;
        r.readMs[0] = 114.7;
        r.readMs[1] = 71.1;
        r.sectorMs[0] = 14.38;
        r.sectorMs[1] = 7.17;
        r.lz4UsPerByte = 0.478;
        r.lz4UsPerSequence = 2.65;
        r.vramUsPerByte = 0.0125;
        r.spuUsPerByte = 0.0063;
        r.spinUpMs[0] = 1465;
        r.spinUpMs[1] = 2237;
        return r;
    }();
    return m;
}

ArchiveLoadCost archiveEntryLoad(const ArchiveEntryInfo& e, bool singleSpeed, const ArchiveLoadModel& m) {
    ArchiveLoadCost c;
    if (e.stream || e.sectors == 0) return c;
    const int speed = singleSpeed ? 0 : 1;
    c.reads = (e.sectors + m.chunkSectors - 1) / m.chunkSectors;
    c.sectors = e.sectors;
    c.readMs = c.reads * m.readMs[speed] + e.sectors * m.sectorMs[speed];
    if (e.lz4) c.decompressMs = (e.size * m.lz4UsPerByte + e.lz4Sequences * m.lz4UsPerSequence) / 1000.0;
    return c;
}

std::vector<SceneLoadEstimate> estimateArchiveLoads(const std::vector<ArchiveEntryInfo>& entries, bool singleSpeed,
                                                    const ArchiveLoadModel& m) {
    std::vector<SceneLoadEstimate> out;
    for (const ArchiveEntryInfo& e : entries) {
        int scene = 0, kind = 0;
        if (!sceneFile(e.name, scene, kind)) continue;
        if (size_t(scene) >= out.size()) {
            const size_t from = out.size();
            out.resize(size_t(scene) + 1);
            for (size_t i = from; i < out.size(); i++) out[i].scene = int(i);
        }
        SceneLoadEstimate& s = out[size_t(scene)];
        const ArchiveLoadCost c = archiveEntryLoad(e, singleSpeed, m);
        s.files++;
        s.reads += c.reads;
        s.sectors += c.sectors;
        if (e.lz4) s.lz4Bytes += e.size;
        s.readMs += c.readMs;
        s.decompressMs += c.decompressMs;
        if (kind == 1) s.uploadMs += e.size * m.vramUsPerByte / 1000.0;
        if (kind == 2) s.uploadMs += e.size * m.spuUsPerByte / 1000.0;
        s.spinUpMs = m.spinUpMs[singleSpeed ? 0 : 1];
    }
    // A scene with no files of its own is not a scene the disc holds.
    std::vector<SceneLoadEstimate> held;
    for (SceneLoadEstimate& s : out) {
        if (s.files == 0) continue;
        s.totalMs = s.readMs + s.decompressMs + s.uploadMs;
        held.push_back(s);
    }
    return held;
}

std::string sceneLoadLine(const SceneLoadEstimate& s, bool singleSpeed, bool cdMusic) {
    char line[240];
    int n = std::snprintf(line, sizeof line, "scene %d load ~%.2f s at %s speed (%u reads, %u sectors, %.0f KB LZ4",
                          s.scene, s.totalMs / 1000.0, singleSpeed ? "single" : "double", s.reads, s.sectors,
                          double(s.lz4Bytes) / 1024.0);
    if (cdMusic && n > 0 && size_t(n) < sizeof line)
        n += std::snprintf(line + n, sizeof line - size_t(n), "; +%.2f s after CD music", s.spinUpMs / 1000.0);
    if (n > 0 && size_t(n) < sizeof line) std::snprintf(line + n, sizeof line - size_t(n), ")");
    return line;
}

}  // namespace splash
