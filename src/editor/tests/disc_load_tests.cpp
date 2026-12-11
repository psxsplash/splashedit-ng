#include "test_helpers.hh"

#include <cmath>

using namespace edtest;

namespace fs = std::filesystem;

// lz4Sequences counts the turns lz4_decompress_block takes over a block.
void testLz4Sequences() {
    // One sequence of literals alone (the last of a block has no match).
    const uint8_t lit[] = {0x40, 'a', 'b', 'c', 'd'};
    CHECK(splash::lz4Sequences(lit, sizeof lit) == 1);
    // A literal and an 8-byte match (offset 1), then the last 5 literals.
    const uint8_t two[] = {0x14, 'a', 0x01, 0x00, 0x50, 'v', 'w', 'x', 'y', 'z'};
    CHECK(splash::lz4Sequences(two, sizeof two) == 2);
    // Length bytes after a 15: 15 + 255 + 3 = 273 literals, then a match of
    // 15 + 4 + 255 + 0 (two extra bytes), then the last literals.
    std::vector<uint8_t> ext = {0xFF, 255, 3};
    ext.insert(ext.end(), 273, 'q');
    ext.insert(ext.end(), {0x02, 0x00, 255, 0, 0x10, 'e'});
    CHECK(splash::lz4Sequences(ext.data(), ext.size()) == 2);
    CHECK(splash::lz4Sequences(nullptr, 0) == 0);
}

// writeArchiveImage lists its entries: LBA, sectors, the file's size, and
// for an LZ4 one its sequences.
void testArchiveEntryInfo() {
    const fs::path dir = g_outDir / "discload";
    fs::remove_all(dir);
    fs::create_directories(dir);
    std::vector<uint8_t> zeros(20000, 0), text;
    for (int i = 0; i < 4000; i++) text.push_back(uint8_t("load order "[i % 11]));
    std::vector<uint8_t> noise(5000);
    uint32_t x = 1;
    for (uint8_t& b : noise) b = uint8_t((x = x * 1103515245u + 12345u) >> 24);
    std::vector<splash::ArchiveFile> files = {{"scene_0.vram", zeros},
                                              {"scene_0.splashpack", text},
                                              {"scene_0.geo", zeros, true},
                                              {"scene_0.spu", noise}};
    const splash::DiscInfo info = splash::writeArchiveImage(files, std::vector<uint8_t>(2048, 0), "T", dir / "a.bin", {}, {}, 0);
    CHECK(info.entries.size() == 4);
    if (info.entries.size() != 4) return;
    const splash::ArchiveEntryInfo &v = info.entries[0], &s = info.entries[1], &g = info.entries[2],
                                   &n = info.entries[3];
    CHECK(v.name == "scene_0.vram" && v.lz4 && v.size == 20000 && v.sectors == 1 && v.lz4Sequences >= 1);
    CHECK(v.lba == splash::kArchiveLba + 1);
    CHECK(s.lz4 && s.size == 4000 && s.lba == v.lba + v.sectors && s.lz4Sequences >= 1);
    CHECK(!g.lz4 && g.size == 20000 && g.sectors == 10 && g.lz4Sequences == 0);
    // Noise does not compress, so it is stored.
    CHECK(!n.lz4 && n.size == 5000 && n.sectors == 3 && n.lba == g.lba + 10);
}

// The model: reads of at most chunkSectors, a fixed cost each plus a cost a
// sector at the disc's speed, LZ4 per byte and per sequence, uploads per byte.
void testArchiveLoadModel() {
    splash::ArchiveLoadModel m;
    m.readMs[0] = 100;
    m.readMs[1] = 50;
    m.sectorMs[0] = 10;
    m.sectorMs[1] = 5;
    m.lz4UsPerByte = 0.5;
    m.lz4UsPerSequence = 4;
    m.vramUsPerByte = 0.25;
    m.spuUsPerByte = 1;
    m.spinUpMs[0] = 3000;
    m.spinUpMs[1] = 2000;
    splash::ArchiveEntryInfo spk{"scene_1.splashpack", 30, 70, 300000, true, false, 1000};
    splash::ArchiveLoadCost c = splash::archiveEntryLoad(spk, false, m);
    CHECK(c.reads == 3 && c.sectors == 70);
    CHECK(std::fabs(c.readMs - (3 * 50 + 70 * 5)) < 1e-9);
    CHECK(std::fabs(c.decompressMs - (300000 * 0.5 + 1000 * 4) / 1000.0) < 1e-9);
    c = splash::archiveEntryLoad(spk, true, m);
    CHECK(std::fabs(c.readMs - (3 * 100 + 70 * 10)) < 1e-9);
    // Exactly one chunk is one read; a stored entry is not decompressed; a stream entry costs nothing.
    splash::ArchiveEntryInfo stored{"scene_1.spu", 100, 32, 65536, false, false, 0};
    c = splash::archiveEntryLoad(stored, false, m);
    CHECK(c.reads == 1 && c.decompressMs == 0);
    splash::ArchiveEntryInfo movie{"MOVIES/A.STR", 200, 900, 0, false, true, 0};
    c = splash::archiveEntryLoad(movie, false, m);
    CHECK(c.reads == 0 && c.readMs == 0);

    // Per scene: by name, the .geo and movies left out, a scene with no files skipped.
    std::vector<splash::ArchiveEntryInfo> entries = {
        {"scene_0.vram", 24, 4, 8192, true, false, 10},
        {"scene_0.splashpack", 28, 2, 4096, false, false, 0},
        {"scene_2.loading", 30, 1, 2048, false, false, 0},
        {"scene_2.spu", 31, 3, 6000, false, false, 0},
        {"scene_2.geo", 34, 64, 131072, false, false, 0},
        movie,
        {"scene_x.vram", 40, 1, 10, false, false, 0},
    };
    std::vector<splash::SceneLoadEstimate> loads = splash::estimateArchiveLoads(entries, false, m);
    CHECK(loads.size() == 2);
    if (loads.size() != 2) return;
    CHECK(loads[0].scene == 0 && loads[0].files == 2 && loads[0].reads == 2 && loads[0].sectors == 6);
    CHECK(loads[0].lz4Bytes == 8192);
    const double read0 = 2 * 50 + 6 * 5, dec0 = (8192 * 0.5 + 10 * 4) / 1000.0, up0 = 8192 * 0.25 / 1000.0;
    CHECK(std::fabs(loads[0].readMs - read0) < 1e-9 && std::fabs(loads[0].decompressMs - dec0) < 1e-9);
    CHECK(std::fabs(loads[0].uploadMs - up0) < 1e-9);
    CHECK(std::fabs(loads[0].totalMs - (read0 + dec0 + up0)) < 1e-9);
    CHECK(loads[1].scene == 2 && loads[1].files == 2 && loads[1].reads == 2 && loads[1].sectors == 4);
    CHECK(std::fabs(loads[1].uploadMs - 6000 / 1000.0) < 1e-9);
    // Spin-up behind CD music is the speed's, and stays out of the total.
    CHECK(loads[1].spinUpMs == 2000 && std::fabs(loads[1].totalMs - (loads[1].readMs + loads[1].decompressMs +
                                                                      loads[1].uploadMs)) < 1e-9);
    CHECK(splash::sceneLoadLine(loads[1], false, true).find("0 KB LZ4; +2.00 s after CD music)") !=
          std::string::npos);
    CHECK(splash::sceneLoadLine(loads[1], true).rfind("scene 2 load ~", 0) == 0);
    CHECK(splash::sceneLoadLine(loads[1], true).find("at single speed (2 reads, 4 sectors, 0 KB LZ4)") !=
          std::string::npos);

    // The measured defaults: single speed is slower, and every term counts.
    const splash::ArchiveLoadModel& d = splash::measuredArchiveLoadModel();
    CHECK(d.readMs[0] > d.readMs[1] && d.readMs[1] > 0 && d.sectorMs[0] > d.sectorMs[1]);
    CHECK(d.lz4UsPerByte > 0 && d.chunkSectors == 32 && d.spinUpMs[0] > 0 && d.spinUpMs[1] > 0);
    const auto one = splash::estimateArchiveLoads(entries, true), two = splash::estimateArchiveLoads(entries, false);
    CHECK(one.size() == 2 && two.size() == 2 && one[0].totalMs > two[0].totalMs);
}

TEST(Disc, testLz4Sequences) { testLz4Sequences(); }
TEST(Disc, testArchiveEntryInfo) { testArchiveEntryInfo(); }
TEST(Disc, testArchiveLoadModel) { testArchiveLoadModel(); }
