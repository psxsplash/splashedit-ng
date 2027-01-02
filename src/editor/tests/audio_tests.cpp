#include "reverb.hh"
#include "spu_voice.hh"
#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

// The size helpers the inspector estimates with match what export makes.
void testAudioSizes() {
    // 84 and 196 samples fill 3 and 7 blocks, where the trap block alone
    // crosses the 64-byte padding.
    for (size_t n : {size_t(0), size_t(1), size_t(27), size_t(28), size_t(29), size_t(84), size_t(196), size_t(1000)})
        for (bool loop : {true, false}) {
            std::vector<int16_t> pcm(n);
            for (size_t i = 0; i < n; i++) pcm[i] = int16_t((i * 977) % 20000) - 10000;
            CHECK(splash::spuAdpcmBytes(n, loop) == splash::encodeSpuAdpcm(pcm, loop).size());
        }
    struct Case {
        size_t n;
        int from, to;
    };
    for (Case c : {Case{0, 44100, 22050}, Case{1000, 22050, 22050}, Case{1000, 44100, 22050}, Case{1001, 44100, 11025},
                   Case{777, 8000, 44100}, Case{12345, 32000, 22050}}) {
        splash::MonoAudio a;
        a.rate = c.from;
        a.samples.assign(c.n, 0.25f);
        CHECK(splash::resampledCount(c.n, c.from, c.to) == splash::resample(a, c.to).samples.size());
    }
}

// The inspector's Play button: a clip as a voice of the console plays it.
void testConsoleSound() {
    splash::MonoAudio a;
    a.rate = 44100;
    a.samples.assign(4410, 0.f);  // 0.1 s of silence, then 0.1 s of a 441 Hz tone
    for (int i = 0; i < 4410; i++) a.samples.push_back(0.5f * float(std::sin(i * 2 * 3.14159265358979 * 441 / 44100)));
    for (bool loop : {false, true}) {
        const std::vector<int16_t> s = splash::consoleSound(a, 22050, false, loop);
        CHECK(s.size() == (4410 + 27) / 28 * 28);
        int64_t worst = 0;
        for (size_t i = 2205 + 100; i < 4410 - 100; i++) {
            const double want = 16383 * std::sin(double(i - 2205) * 2 * 3.14159265358979 * 441 / 22050);
            worst = std::max<int64_t>(worst, std::llabs(int64_t(s[i]) - int64_t(want)));
        }
        CHECK(worst < 400);
    }
    // Trimmed, it starts 4 ms before the tone.
    CHECK(splash::consoleSound(a, 22050, true, false).size() == (2205 + 88 + 27) / 28 * 28);
    CHECK(splash::consoleSound({{}, 44100}, 22050, true, true).empty());
}

// The reverb unit against psx-spx's formula as pcsx-redux has it, which is checked against consoles: these are the
// sums of what both gave for the same noise.
void testSpuReverb() {
    constexpr uint32_t kSums[] = {0x73A68BFA, 0xF6FB319D, 0xFE8AB9DD, 0xC922611E, 0x273C3BF1,
                                  0x7CD1E88B, 0xE231C13D, 0xEDA1C002, 0x6C9652B9};
    for (int preset = 1; preset < splash::kReverbPresetCount; preset++) {
        splash::SpuReverb unit(preset);
        uint32_t random = 1, sum = 2166136261u;
        const auto noise = [&] { return int16_t((random = random * 1103515245u + 12345u) >> 16); };
        for (int n = 0; n < 120000; n++) {
            const int left = n < 20000 ? noise() : 0, right = n < 20000 ? noise() : 0;
            int a = 0, b = 0;
            unit.step(left, right, a, b);
            sum = (sum ^ uint16_t(a)) * 16777619u;
            sum = (sum ^ uint16_t(b)) * 16777619u;
        }
        CHECK(sum == kSums[preset - 1]);
    }
}

// A voice ends with its sound, or with its echoes; a loop never does.
void testSpuVoice() {
    std::vector<int16_t> sound(2800);
    for (size_t i = 0; i < sound.size(); i++) sound[i] = int16_t(int(i * 977 % 20000) - 10000);
    const auto length = [&](bool loop, int reverb) {
        splash::SpuVoice v(sound, 22050, loop, reverb);
        int16_t frame[2];
        int n = 0;
        for (; n < 20 * 44100 && !v.done(); n++) v.render(frame, 1);
        return n;
    };
    CHECK(std::abs(length(false, 0) - 5600) < 8);
    CHECK(length(false, 1) > 5600 + 20000 && length(false, 5) > length(false, 1));
    CHECK(length(false, 8) <= 5608 + splash::SpuVoice::kLongestTail * 44100);
    CHECK(length(true, 1) == 20 * 44100);
    // Dry, both sides are the sound itself.
    splash::SpuVoice flat(std::vector<int16_t>(2800, 10000), 11025, false, 0);
    std::vector<int16_t> out(2 * 1000);
    flat.render(out.data(), 1000);
    CHECK(std::abs(out[1000] - 10000) < 60 && out[1000] == out[1001]);
}

// The smallest zone, then the room, then the scene.
void testReverbAt() {
    splash::Scene s;
    s.settings.reverb = 1;
    const auto add = [&](float size) -> splash::Object& {
        splash::Object o;
        o.active = true;
        (size == 10 ? s.objects.emplace_back(o).room.emplace().size
                    : s.objects.emplace_back(o).trigger.emplace().size) = {size, size, size};
        return s.objects.back();
    };
    CHECK(splash::reverbAt(s, {0, 0, 0}) == 1);
    add(10).room->reverb = 2;
    CHECK(splash::reverbAt(s, {4, 0, 0}) == 2 && splash::reverbAt(s, {6, 0, 0}) == 1);
    add(6).trigger->reverb = 3;
    add(2).trigger->reverb = 4;
    add(1);
    CHECK(splash::reverbAt(s, {0, 0, 0}) == 4 && splash::reverbAt(s, {2, 0, 0}) == 3 &&
          splash::reverbAt(s, {4, 0, 0}) == 2);
    s.objects.back().active = s.objects[2].active = false;
    CHECK(splash::reverbAt(s, {0, 0, 0}) == 3);
}

// A 16-bit PCM WAV with `frames` frames of `channels` channels at `rate`.
static void writeWav16(const fs::path& p, int rate, int channels, uint32_t frames) {
    std::ofstream out(p, std::ios::binary);
    auto u32 = [&](uint32_t v) {
        for (int i = 0; i < 4; i++) out.put(char((v >> (8 * i)) & 0xff));
    };
    auto u16 = [&](uint16_t v) {
        out.put(char(v & 0xff));
        out.put(char(v >> 8));
    };
    const uint32_t data = frames * uint32_t(channels) * 2;
    out.write("RIFF", 4);
    u32(36 + data);
    out.write("WAVEfmt ", 8);
    u32(16);
    u16(1);
    u16(uint16_t(channels));
    u32(uint32_t(rate));
    u32(uint32_t(rate * channels * 2));
    u16(uint16_t(channels * 2));
    u16(16);
    out.write("data", 4);
    u32(data);
    for (uint32_t i = 0; i < frames * uint32_t(channels); i++) u16(uint16_t(int16_t((i * 131) % 8000 - 4000)));
}

// audioFileInfo reads a WAV header; the document caches it for audio clips.
void testWavInfo() {
    const fs::path dir = g_outDir / "wavinfo";
    fs::remove_all(dir);
    fs::create_directories(dir);
    writeWav16(dir / "st.wav", 32000, 2, 4321);
    splash::AudioFileInfo w = splash::audioFileInfo(dir / "st.wav");
    CHECK(w.rate == 32000 && w.channels == 2 && w.frames == 4321);
    { std::ofstream(dir / "bad.wav", std::ios::binary) << "not a wav"; }
    bool threw = false;
    try {
        splash::audioFileInfo(dir / "bad.wav");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);

    splash::Scene s;
    splash::Object o = named("Sound");
    o.audio.emplace();
    o.audio->clip = "st.wav";
    s.objects.push_back(o);
    o.name = "Bad";
    o.audio->clip = "bad.wav";
    s.objects.push_back(o);
    o.name = "Gone";
    o.audio->clip = "gone.wav";
    s.objects.push_back(o);
    editor::Document d;
    d.reset(s, dir);
    const editor::AudioInfo* ai = d.audio("st.wav");
    CHECK(ai && ai->status == editor::AssetStatus::Ok && ai->rate == 32000 && ai->channels == 2 && ai->frames == 4321);
    CHECK(d.audio("bad.wav") && d.audio("bad.wav")->status == editor::AssetStatus::Unreadable);
    CHECK(d.audio("gone.wav") && d.audio("gone.wav")->status == editor::AssetStatus::Missing);
    CHECK(d.fileExists("st.wav"));
    // A rewritten file is re-read.
    writeWav16(dir / "st.wav", 11025, 1, 100);
    d.refreshAssets({"st.wav"});
    ai = d.audio("st.wav");
    CHECK(ai && ai->rate == 11025 && ai->channels == 1 && ai->frames == 100);
    CHECK(d.fileExists("st.wav"));
}

// AIFF, MP3, Ogg Vorbis and FLAC clips decode to the same tone as the WAV they
// were encoded from (tests/audio/formats), are typed Audio in the asset browser
// and are cached by the document; a broken one is Unreadable.
void testAudioFormats() {
    const fs::path src = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "audio" / "formats";
    const splash::MonoAudio ref = splash::loadAudioMono(src / "tone.wav");
    CHECK(ref.rate == 22050 && ref.samples.size() == 5512);
    // Best normalised correlation over lags 0..2400 (an MP3 encoder adds a delay).
    auto match = [&](const splash::MonoAudio& a) {
        double best = 0;
        for (size_t lag = 0; lag <= 2400 && lag < a.samples.size(); lag++) {
            double xy = 0, xx = 0, yy = 0;
            for (size_t i = 0; i < ref.samples.size() && i + lag < a.samples.size(); i++) {
                const double x = ref.samples[i], y = a.samples[i + lag];
                xy += x * y;
                xx += x * x;
                yy += y * y;
            }
            if (xx > 0 && yy > 0) best = std::max(best, xy / std::sqrt(xx * yy));
        }
        return best;
    };
    struct Case {
        const char* file;
        double minMatch;
        bool exactLength;
    };
    for (const Case& c : {Case{"tone.aiff", 0.9999, true}, Case{"tone.flac", 0.9999, true},
                          Case{"tone.ogg", 0.99, true}, Case{"tone.mp3", 0.98, false}}) {
        const fs::path f = src / c.file;
        CHECK(splash::isAudioFile(f));
        const splash::MonoAudio a = splash::loadAudioMono(f);
        const double m = match(a);
        const bool lengthOk =
            c.exactLength ? a.samples.size() == 5512 : a.samples.size() >= 5512 && a.samples.size() <= 5512 + 2400;
        if (!(a.rate == 22050 && lengthOk && m >= c.minMatch))
            std::printf("  %s: rate %d samples %zu match %.5f\n", c.file, a.rate, a.samples.size(), m);
        CHECK(a.rate == 22050 && lengthOk && m >= c.minMatch);
        const splash::AudioFileInfo info = splash::audioFileInfo(f);
        CHECK(info.rate == 22050 && info.channels == 1 && info.frames == a.samples.size());
    }
    const splash::AudioFileInfo st = splash::audioFileInfo(src / "tone-st44.flac");
    CHECK(st.rate == 44100 && st.channels == 2 && st.frames == 11025);
    const splash::MonoAudio stMono = splash::loadAudioMono(src / "tone-st44.flac");
    CHECK(stMono.rate == 44100 && stMono.samples.size() == 11025);

    CHECK(splash::isAudioFile("a/B.OGG") && splash::isAudioFile("x.Mp3") && splash::isAudioFile("y.aif"));
    CHECK(!splash::isAudioFile("notes.txt") && !splash::isAudioFile("tex.png") && !splash::isAudioFile("wav"));
    using T = editor::AssetType;
    for (const char* n : {"m.ogg", "m.mp3", "m.flac", "m.aiff", "m.aif", "m.WAV"})
        CHECK(editor::classifyAsset(n, false) == T::Audio);

    const fs::path dir = g_outDir / "audioformats";
    fs::remove_all(dir);
    fs::create_directories(dir);
    fs::copy_file(src / "tone.ogg", dir / "music.ogg");
    { std::ofstream(dir / "bad.ogg", std::ios::binary) << "OggS but not really"; }
    bool threw = false;
    try {
        splash::loadAudioMono(dir / "bad.ogg");
    } catch (const std::runtime_error& e) {
        threw = std::string(e.what()).find("Ogg Vorbis") != std::string::npos;
    }
    CHECK(threw);
    splash::Scene s;
    splash::Object o = named("Music");
    o.audio.emplace();
    o.audio->clip = "music.ogg";
    s.objects.push_back(o);
    o.name = "Bad";
    o.audio->clip = "bad.ogg";
    s.objects.push_back(o);
    editor::Document d;
    d.reset(s, dir);
    const editor::AudioInfo* ai = d.audio("music.ogg");
    CHECK(ai && ai->status == editor::AssetStatus::Ok && ai->rate == 22050 && ai->channels == 1 && ai->frames == 5512);
    CHECK(d.audio("bad.ogg") && d.audio("bad.ogg")->status == editor::AssetStatus::Unreadable);
    // A re-read goes through the audio path, never the texture one.
    fs::copy_file(src / "tone-st44.flac", dir / "music.ogg", fs::copy_options::overwrite_existing);
    d.refreshAssets({"music.ogg"});
    ai = d.audio("music.ogg");
    CHECK(ai && ai->status == editor::AssetStatus::Unreadable && d.fileExists("music.ogg"));
    fs::copy_file(src / "tone.mp3", dir / "music.mp3");
    d.refreshAssets({"music.mp3"});
    ai = d.audio("music.mp3");
    CHECK(ai && ai->status == editor::AssetStatus::Ok && ai->rate == 22050 && d.fileExists("music.mp3"));
}

TEST(Audio, testAudioSizes) { testAudioSizes(); }
TEST(Audio, testConsoleSound) { testConsoleSound(); }
TEST(Audio, testSpuReverb) { testSpuReverb(); }
TEST(Audio, testSpuVoice) { testSpuVoice(); }
TEST(Audio, testReverbAt) { testReverbAt(); }
TEST(Audio, testWavInfo) { testWavInfo(); }
TEST(Audio, testAudioFormats) { testAudioFormats(); }
