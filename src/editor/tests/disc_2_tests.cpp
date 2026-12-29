#include <algorithm>

#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

// loadCdAudio, writeDiscImage with music tracks, and exportDisc's music errors.
void testDiscMusic() {
    using namespace disctest;
    const fs::path src = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "audio" / "formats";

    // Settings round-trip carries the track list; a missing key reads as empty.
    const fs::path dir = g_outDir / "discmusic";
    fs::remove_all(dir);
    fs::create_directories(dir);
    splash::DiscSettings s;
    s.tracks = {"music/one.wav", "two.flac"};
    CHECK(splash::writeDiscSettings(dir / "disc.json", s));
    splash::DiscSettings back = splash::readDiscSettings(dir / "disc.json");
    CHECK(back.tracks.size() == 2 && back.tracks[0] == "music/one.wav" && back.tracks[1] == "two.flac");
    std::ofstream(dir / "old.json", std::ios::binary) << R"({"volume": "V", "licence": ""})";
    CHECK(splash::readDiscSettings(dir / "old.json").tracks.empty());
    std::ofstream(dir / "mixed.json", std::ios::binary) << R"({"tracks": ["a.wav", 7, "b.wav"]})";
    splash::DiscSettings mixed = splash::readDiscSettings(dir / "mixed.json");
    CHECK(mixed.tracks.size() == 2 && mixed.tracks[0] == "a.wav" && mixed.tracks[1] == "b.wav");

    // loadCdAudio: interleaved stereo 44100; a mono clip has L == R and the
    // resampled frame count.
    const std::vector<int16_t> cd = splash::loadCdAudio(src / "tone.wav");
    const size_t frames = splash::resampledCount(5512, 22050, 44100);
    CHECK(cd.size() == frames * 2);
    bool lr = true;
    for (size_t i = 0; i < frames; i++) lr = lr && cd[2 * i] == cd[2 * i + 1];
    CHECK(lr);
    // A 44100 stereo clip is passed through at its own rate (frames unchanged).
    const std::vector<int16_t> st = splash::loadCdAudio(src / "tone-st44.flac");
    CHECK(st.size() == 11025 * 2);

    // writeDiscImage with two small tracks: the cue text, the DiscInfo, zero
    // pregaps, the PCM bytes at the track start.
    const char* cnf = "BOOT = cdrom:\\PSX.EXE;1\r\n";
    std::vector<splash::DiscFile> files = {{"SYSTEM.CNF", std::vector<uint8_t>(cnf, cnf + std::strlen(cnf))}};
    std::vector<int16_t> a(1000), b(600);  // one sector and change, one short of a sector
    for (size_t i = 0; i < a.size(); i++) a[i] = int16_t((i * 131) % 40000 - 20000);
    for (size_t i = 0; i < b.size(); i++) b[i] = int16_t((i * 977) % 40000 - 20000);
    splash::DiscInfo info = splash::writeDiscImage(files, "MUSIC", dir / "m.bin", {}, {a, b});
    std::vector<uint8_t> bin = bytesOf(dir / "m.bin");

    CHECK(info.tracks.size() == 2);
    CHECK(info.tracks[0].start == info.dataSectors + splash::kAudioPregap);
    const uint32_t secA = uint32_t((a.size() * 2 + 2351) / 2352);
    const uint32_t secB = uint32_t((b.size() * 2 + 2351) / 2352);
    CHECK(info.tracks[0].sectors == secA && info.tracks[1].sectors == secB);
    CHECK(info.tracks[1].start == info.tracks[0].start + secA + splash::kAudioPregap);
    CHECK(info.sectors == info.tracks[1].start + secB);
    CHECK(bin.size() == size_t(info.sectors) * 2352);

    // The pregap before each track is 150 zero sectors.
    bool pregapZero = true;
    for (uint32_t lba = info.dataSectors; lba < info.tracks[0].start; lba++)
        pregapZero = pregapZero &&
                     std::all_of(rawSector(bin, lba), rawSector(bin, lba) + 2352, [](uint8_t v) { return v == 0; });
    CHECK(pregapZero);

    // The PCM, little-endian, starts at INDEX 01.
    bool pcmOk = true;
    const uint8_t* p = rawSector(bin, info.tracks[0].start);
    for (size_t i = 0; i < a.size(); i++) {
        uint16_t v = uint16_t(uint8_t(p[2 * i]) | (uint8_t(p[2 * i + 1]) << 8));
        pcmOk = pcmOk && int16_t(v) == a[i];
    }
    CHECK(pcmOk);
    // The last sector of track 1 is zero-padded past the PCM.
    const uint8_t* last = rawSector(bin, info.tracks[0].start + secA - 1);
    CHECK(last[2351] == 0 || a.size() * 2 % 2352 == 0);

    // The cue text, exact.
    std::ifstream cf(dir / "m.cue", std::ios::binary);
    std::string cue((std::istreambuf_iterator<char>(cf)), {});
    std::string want = "FILE \"m.bin\" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n";
    want += "  TRACK 02 AUDIO\r\n    INDEX 00 " + splash::cueTime(info.dataSectors) + "\r\n    INDEX 01 " +
            splash::cueTime(info.tracks[0].start) + "\r\n";
    want += "  TRACK 03 AUDIO\r\n    INDEX 00 " + splash::cueTime(info.tracks[0].start + secA) + "\r\n    INDEX 01 " +
            splash::cueTime(info.tracks[1].start) + "\r\n";
    CHECK(cue == want);

    // Empty tracks: the image is the one without music (its pinned hash).
    splash::writeDiscImage(files, "PLAIN", dir / "plain.bin", {});
    std::vector<uint8_t> plain = bytesOf(dir / "plain.bin");
    CHECK(plain.size() >= 16 * 2352 && fnv(plain.data(), 16 * 2352) == 0x618f843db4644257ull);

    // exportDisc: a missing music track is "music track 2: ..." and no image.
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    writeBytes(dir / "cd.ps-exe", cdEngine());
    splash::Scene scene = splash::loadScene(project / "courtyard.scene");
    splash::DiscSettings ds;
    ds.tracks = {"nope.wav"};
    splash::DiscResult r = splash::exportDisc(scene, project, dir / "cd.ps-exe", dir / "miss.bin", "courtyard", {}, ds);
    CHECK(!r.exported.ok() && !fs::exists(dir / "miss.bin"));
    CHECK(!r.exported.errors.empty() && r.exported.errors[0].find("music track 2") != std::string::npos);
}

// Songs: disc.json's "songs", loadSong's two files, what songFiles leaves out and why, and the entries of
// the PCdrv image.
void testDiscSongs() {
    using namespace disctest;
    const fs::path tune = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "audio" / "tune.xm";
    const fs::path dir = g_outDir / "discsongs";
    fs::remove_all(dir);
    fs::create_directories(dir / "music" / "again");
    fs::copy_file(tune, dir / "music" / "tune.xm");
    fs::copy_file(tune, dir / "music" / "again" / "TUNE.XM");
    fs::copy_file(tune, dir / "music" / "averylongname.xm");
    std::ofstream(dir / "music" / "junk.xm", std::ios::binary) << "not a song, whatever its name says";

    splash::DiscSettings s;
    s.songs = {"music/tune.xm"};
    CHECK(splash::writeDiscSettings(dir / "disc.json", s));
    CHECK(splash::readDiscSettings(dir / "disc.json").songs == s.songs);
    std::ofstream(dir / "old.json", std::ios::binary) << R"({"songs": "tune.xm"})";
    CHECK(splash::readDiscSettings(dir / "old.json").songs.empty());

    CHECK(splash::isSongFile("a/b.XM") && splash::isSongFile("b.mod") && !splash::isSongFile("b.wav"));
    const splash::Song song = splash::loadSong(tune);
    CHECK(song.patterns.path == "MUSIC/TUNE.XMP" && song.samples.path == "MUSIC/TUNE.SMP");
    CHECK(song.channels == 2 && !song.patterns.mode2);
    CHECK(song.patterns.data.size() > 64 && std::memcmp(song.patterns.data.data(), "PSXM", 4) == 0);
    // XMSongHeader::sampleBytes, at 24, is the other file's size: whole ADPCM blocks.
    uint32_t sampleBytes = 0;
    std::memcpy(&sampleBytes, song.patterns.data.data() + 24, 4);
    CHECK(sampleBytes == song.samples.data.size() && sampleBytes > 0 && sampleBytes % 16 == 0);

    // Seven samples that take 461 KB as ADPCM: under sound RAM, over what a song has. They are halved until they fit.
    {
        const size_t count = 7, length = 117000;
        std::string mod(20 + 31 * 30 + 2 + 128 + 4 + 64 * 4 * 4, '\0');
        for (size_t i = 0; i < count; i++) {
            char* h = &mod[20 + i * 30];
            h[22] = char(length / 2 >> 8), h[23] = char(length / 2 & 255), h[25] = 64, h[29] = 1;
            char* note = &mod[20 + 31 * 30 + 2 + 128 + 4 + i * 16];  // row i, channel 0: C-2 (period 428)
            note[0] = 1, note[1] = char(0xac), note[2] = char((i + 1) << 4);
        }
        mod[950] = 1, mod[951] = 127;
        mod.replace(1080, 4, "M.K.");
        uint32_t noise = 1;
        for (size_t i = 0; i < count * length; i++) noise = noise * 1664525u + 1013904223u, mod += char(noise >> 26);
        std::ofstream(dir / "music" / "big.mod", std::ios::binary) << mod;
        const size_t took = splash::loadSong(dir / "music" / "big.mod").samples.data.size();
        CHECK(took < 411 * 1024 && took > 350 * 1024);
    }

    std::vector<std::string> errors;
    const std::vector<splash::DiscFile> files = splash::songFiles(
        dir, {"music/gone.xm", "music/tune.xm", "music/again/TUNE.XM", "music/averylongname.xm", "music/junk.xm"},
        errors);
    CHECK(files.size() == 2 && files[0].path == "MUSIC/TUNE.XMP" && files[1].path == "MUSIC/TUNE.SMP");
    CHECK(errors.size() == 4);
    if (errors.size() == 4) {
        CHECK(errors[0].find("song gone.xm: ") == 0 && errors[0].find("no such file") != std::string::npos);
        CHECK(errors[1] == "song TUNE.XM: another song in the list has that name");
        CHECK(errors[2].find("song averylongname.xm: the name has to be") == 0);
        CHECK(errors[3] == "song junk.xm: junk.xm is not an XM file.");
    }

    // The meters' sizes, read again only when the list or a file changes.
    const std::vector<splash::SongSize> sizes = splash::songSizes(dir, {"music/junk.xm", "music/tune.xm"});
    CHECK(sizes.size() == 1 && sizes[0].name == "TUNE");
    CHECK(sizes.size() == 1 && sizes[0].patterns == song.patterns.data.size() &&
          sizes[0].samples == song.samples.data.size());
    editor::SongSizes read;
    auto settle = [&](const fs::path& root) {
        bool changed = read.update(root);
        read.wait();
        return read.update(root) || changed;
    };
    CHECK(settle(dir) && read.sizes() == sizes);
    CHECK(!settle(dir));
    fs::remove(dir / "music" / "tune.xm");
    CHECK(settle(dir) && read.sizes().empty());
    fs::copy_file(tune, dir / "music" / "tune.xm");
    CHECK(settle(dir) && read.sizes() == sizes);
    CHECK(settle({}) && read.sizes().empty());

    // The PCdrv image has both, by the engine's names, after the scene.
    std::ofstream(dir / "scene_0.splashpack", std::ios::binary) << "a scene";
    CHECK(splash::writePcdrvImage(dir, 1).empty());
    const size_t without = bytesOf(dir / splash::kPcdrvImage).size();
    CHECK(splash::writePcdrvImage(dir, 1, files).empty());
    const std::vector<uint8_t> image = bytesOf(dir / splash::kPcdrvImage);
    CHECK(image.size() > without);
    for (const splash::DiscFile& f : files) {
        uint8_t key[8];
        const uint64_t hash = splash::archiveHash(f.path);
        for (int i = 0; i < 8; i++) key[i] = uint8_t(hash >> (8 * i));
        CHECK(std::search(image.begin(), image.end(), key, key + 8) != image.end());
    }
}

TEST(Disc, testDiscMusic) { testDiscMusic(); }
TEST(Disc, testDiscSongs) { testDiscSongs(); }
