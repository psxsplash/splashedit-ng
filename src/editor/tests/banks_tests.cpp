#include "test_helpers.hh"

#include "disc.hh"

using namespace edtest;

namespace fs = std::filesystem;

namespace {

// 16-bit mono PCM, a square wave.
void writeWav(const fs::path& p, int rate, uint32_t frames) {
    std::ofstream out(p, std::ios::binary);
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) out.put(char((v >> (8 * i)) & 0xff)); };
    auto u16 = [&](uint16_t v) { out.put(char(v & 0xff)); out.put(char(v >> 8)); };
    out.write("RIFF", 4);
    u32(36 + frames * 2);
    out.write("WAVEfmt ", 8);
    u32(16);
    u16(1);
    u16(1);
    u32(uint32_t(rate));
    u32(uint32_t(rate * 2));
    u16(2);
    u16(16);
    out.write("data", 4);
    u32(frames * 2);
    for (uint32_t i = 0; i < frames; i++) u16(uint16_t((i / 25) % 2 ? -8000 : 8000));
}

uint32_t le32(const std::vector<uint8_t>& b, size_t o) {
    return uint32_t(b[o]) | uint32_t(b[o + 1]) << 8 | uint32_t(b[o + 2]) << 16 | uint32_t(b[o + 3]) << 24;
}

std::vector<uint8_t> readAll(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

}  // namespace

// disc.json keeps the banks, with only what is not a default written.
void testBankSettings() {
    const fs::path dir = g_outDir / "banksettings";
    fs::remove_all(dir);
    fs::create_directories(dir);
    splash::DiscSettings s;
    splash::SoundBank b;
    b.name = "forest";
    b.clips.push_back({"audio/bird.wav", "bird", 11025, true, false, true});
    b.clips.push_back({"audio/wind.wav", "wind"});
    s.banks.push_back(b);
    CHECK(splash::writeDiscSettings(dir / "disc.json", s));
    splash::DiscSettings back = splash::readDiscSettings(dir / "disc.json");
    CHECK(back.banks.size() == 1);
    if (back.banks.size() != 1) return;
    const splash::SoundBank& r = back.banks[0];
    CHECK(r.name == "forest" && r.clips.size() == 2);
    if (r.clips.size() != 2) return;
    CHECK(r.clips[0].clip == "audio/bird.wav" && r.clips[0].name == "bird" && r.clips[0].sampleRate == 11025);
    CHECK(r.clips[0].loop && !r.clips[0].reverbSend && r.clips[0].trimLeadingSilence);
    CHECK(r.clips[1].sampleRate == 22050 && !r.clips[1].loop && r.clips[1].reverbSend);
    // No banks, no key.
    CHECK(splash::writeDiscSettings(dir / "none.json", {}));
    std::ifstream in(dir / "none.json");
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(text.find("banks") == std::string::npos);
}

// The .SPB layout psxsplash's src/soundbank.hh reads.
void testBankFile() {
    const fs::path dir = g_outDir / "bankfile";
    fs::remove_all(dir);
    fs::create_directories(dir);
    writeWav(dir / "a.wav", 22050, 2205);
    writeWav(dir / "b.wav", 11025, 900);
    CHECK(splash::validBankName("Swap_2-x") && !splash::validBankName("a/b") && !splash::validBankName(""));
    CHECK(!splash::validBankName("1234567890123456"));
    CHECK(splash::bankFileName("forest") == "FOREST.SPB");

    splash::SoundBank bank{"swap", {{"a.wav", "tone", 22050, false, true}, {"b.wav", "loop_1", 11025, true, false}}};
    std::string error;
    std::vector<uint8_t> f = splash::buildBankFile(bank, dir, error);
    CHECK(error.empty());
    CHECK(f.size() > 16 && f[0] == 'S' && f[1] == 'B' && f[2] == 1 && f[4] == 2 && f[5] == 0);
    if (f.size() < 16) return;
    // Names: 4 "tone", 6 "loop_1", then aligned to 4.
    CHECK(f[8] == 4 && std::string(f.begin() + 9, f.begin() + 13) == "tone");
    CHECK(f[13] == 6 && std::string(f.begin() + 14, f.begin() + 20) == "loop_1");
    size_t o = 20;
    const std::vector<uint8_t> a = splash::encodeSpuAdpcm(
        splash::toPcm16(splash::resample(splash::loadAudioMono(dir / "a.wav"), 22050).samples), false);
    CHECK(le32(f, o) == a.size() && f[o + 4] == 0x22 && f[o + 5] == 0x56 && f[o + 6] == 0 && f[o + 7] == 1);
    CHECK(std::equal(a.begin(), a.end(), f.begin() + long(o) + 8));
    o = (o + 8 + a.size() + 3) & ~size_t(3);
    CHECK(f[o + 6] == 1 && f[o + 7] == 0);  // loops, no reverb send
    o = (o + 8 + le32(f, o) + 3) & ~size_t(3);
    CHECK(o == f.size());
    CHECK(splash::bankSpuBytes(f) == ((a.size() + 15) & ~size_t(15)) + ((le32(f, 20 + 8 + ((a.size() + 3) & ~size_t(3))) + 15) & ~size_t(15)));

    // Refused: a bad bank or clip name, two clips of one name, no clips, a missing file.
    auto fails = [&](splash::SoundBank b, const char* what) {
        std::string e;
        CHECK(splash::buildBankFile(b, dir, e).empty() && e.find(what) != std::string::npos);
    };
    fails({"bad/name", {{"a.wav", "x"}}}, "bank name");
    fails({"ok", {{"a.wav", "x y"}}}, "needs a name");
    fails({"ok", {{"a.wav", "x"}, {"b.wav", "x"}}}, "two clips");
    fails({"ok", {}}, "no clips");
    fails({"ok", {{"missing.wav", "x"}}}, "Sound bank ok");

    std::vector<std::string> errors;
    auto files = splash::buildBankFiles({bank, {"SWAP", {{"a.wav", "x"}}}}, dir, errors);
    CHECK(files.size() == 1 && files.count("SWAP.SPB") && errors.size() == 1);

    // Preloads: a bank the project lacks, and one past sound RAM.
    std::vector<std::string> warnings;
    splash::checkPreloads({"swap", "nope"}, files, 1000, warnings);
    CHECK(warnings.size() == 1 && warnings[0].find("nope") != std::string::npos);
    warnings.clear();
    splash::checkPreloads({"Swap"}, files, splash::kSpuRamCapacity - 16, warnings);
    CHECK(warnings.size() == 1 && warnings[0].find("does not fit") != std::string::npos);
}

// A scene's preload list goes after its clips in the .spu; the disc files each
// bank as BANKS/<NAME>.SPB.
void testBankExport() {
    const fs::path dir = g_outDir / "bankexport";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    splash::Scene scene = splash::loadScene(project / "courtyard.scene");
    scene.settings.preloadBanks = {"music", "bad/name", "music", "sfx"};
    splash::ExportOptions opt;
    std::vector<splash::ExportResult> res =
        splash::exportBuild({&scene}, project, [&](size_t) { return dir / "scene_0.splashpack"; }, opt);
    CHECK(res.size() == 1 && res[0].ok());
    std::vector<uint8_t> spu = readAll(dir / "scene_0.spu");
    CHECK(spu.size() >= 4 && spu[0] == 'S' && spu[1] == 'A');
    if (spu.size() < 4) return;
    size_t o = 4;
    for (unsigned i = 0, n = unsigned(spu[2] | spu[3] << 8); i < n; i++) o = (o + 8 + le32(spu, o) + 3) & ~size_t(3);
    // The bad name is left out (with a warning), the repeat dropped.
    const std::vector<uint8_t> want = {'B', 'K', 2, 0, 5, 'm', 'u', 's', 'i', 'c', 3, 's', 'f', 'x'};
    CHECK(spu.size() == o + want.size() && std::equal(want.begin(), want.end(), spu.begin() + long(o)));
    bool warned = false;
    for (const std::string& w : res[0].warnings) warned |= w.find("bad/name") != std::string::npos;
    CHECK(warned);

    // Play's image: banks beside the scenes are filed under BANKS/.
    writeWav(dir / "t.wav", 22050, 500);
    std::string error;
    std::vector<uint8_t> f = splash::buildBankFile({"music", {{"t.wav", "t"}}}, dir, error);
    { std::ofstream(dir / "MUSIC.SPB", std::ios::binary).write(reinterpret_cast<const char*>(f.data()), long(f.size())); }
    CHECK(splash::writePcdrvImage(dir).empty());
    // The archive index holds each entry's djb2 hash (psyqo-paths), little-endian.
    auto indexed = [&](const std::string& key) {
        uint64_t h = 5381;
        for (char c : key) h = ((h << 5) + h) ^ uint8_t(c);
        uint8_t le[8];
        for (int i = 0; i < 8; i++) le[i] = uint8_t(h >> (8 * i));
        const std::vector<uint8_t> img = readAll(dir / splash::kPcdrvImage);
        return std::search(img.begin(), img.end(), le, le + 8) != img.end();
    };
    CHECK(indexed("BANKS/MUSIC.SPB"));
    CHECK(indexed("scene_0.spu"));       // positive control: a scene file is found the same way
    CHECK(!indexed("BANKS/MISSING.SPB"));  // and a name that is not there is not
}

TEST(Banks, testBankSettings) { testBankSettings(); }
TEST(Banks, testBankFile) { testBankFile(); }
TEST(Banks, testBankExport) { testBankExport(); }
