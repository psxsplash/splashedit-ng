#include "ui/sound_preview.hh"

#include <SDL3/SDL.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "audio.hh"
#include "spu_voice.hh"

namespace ui::sound {
namespace {

using Clock = std::chrono::steady_clock;
// A setting being dragged starts the sound again once it has rested this long.
constexpr auto kSettle = std::chrono::milliseconds(250);
// What the device still holds when the stream is empty.
constexpr auto kTail = std::chrono::milliseconds(150);

// Filled by the decoding thread, which may outlive the sound.
struct Job {
    std::vector<int16_t> samples;  // stereo, when there is no voice
    std::unique_ptr<splash::SpuVoice> voice;
    size_t frames = 0;
    int rate = 0;
    std::string error;
    std::atomic<bool> done{false};
    std::atomic<bool> over{false};  // the voice has played it all
};

struct Sound {
    std::string key;
    std::filesystem::path file;
    Settings settings;
    std::shared_ptr<Job> job;
    SDL_AudioStream* stream = nullptr;
    std::optional<Clock::time_point> emptySince;
    std::optional<Settings> next;  // asked for by keep(), not playing yet
    Clock::time_point nextSince;
    bool kept = true;

    ~Sound() {
        if (stream) SDL_DestroyAudioStream(stream);
    }
};

std::unique_ptr<Sound> g_sound;
std::string g_failedKey, g_error;

void decode(Job& j, const std::filesystem::path& file, const Settings& s) {
    try {
        if (s.rate > 0) {
            j.rate = s.rate;
            std::vector<int16_t> samples = splash::consoleSound(splash::loadAudioMono(file), s.rate, s.trim, s.loop);
            j.frames = samples.size();
            j.voice = std::make_unique<splash::SpuVoice>(std::move(samples), s.rate, s.loop, s.reverb);
        } else {
            j.samples = splash::loadStereo(file, j.rate);
            j.frames = j.samples.size() / 2;
        }
        if (!j.frames) j.error = "The file has no sound in it.";
    } catch (const std::exception& e) {
        j.error = e.what();
    }
}

// SDL's audio thread, with the stream locked.
void SDLCALL render(void* job, SDL_AudioStream* stream, int additional, int) {
    Job& j = *static_cast<Job*>(job);
    int16_t stereo[2 * 256];
    for (int put = 0; put < additional && !j.voice->done(); put += int(sizeof stereo)) {
        j.voice->render(stereo, 256);
        if (!SDL_PutAudioStreamData(stream, stereo, int(sizeof stereo))) return;
    }
    if (j.voice->done()) j.over = true;
}

void fail(const std::string& why) {
    g_failedKey = g_sound->key;
    g_error = why;
    g_sound.reset();
}

void start(Sound& p) {
    Job& j = *p.job;
    static const bool ready = SDL_InitSubSystem(SDL_INIT_AUDIO);
    const SDL_AudioSpec spec{SDL_AUDIO_S16, 2, j.voice ? 44100 : j.rate};
    if (ready) p.stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!p.stream) return fail(std::string("No sound device: ") + SDL_GetError());
    SDL_SetAudioStreamGain(p.stream, p.settings.gain);
    if (j.voice) {
        SDL_SetAudioStreamGetCallback(p.stream, render, &j);
    } else {
        SDL_PutAudioStreamData(p.stream, j.samples.data(), int(j.samples.size() * sizeof(int16_t)));
        SDL_FlushAudioStream(p.stream);
    }
    SDL_ResumeAudioStreamDevice(p.stream);
}

}  // namespace

void play(const std::string& key, const std::filesystem::path& file, const Settings& s) {
    g_error.clear();
    g_failedKey.clear();
    g_sound = std::make_unique<Sound>();
    g_sound->key = key;
    g_sound->file = file;
    g_sound->settings = s;
    g_sound->job = std::make_shared<Job>();
    std::thread([job = g_sound->job, file, s] {
        decode(*job, file, s);
        job->done = true;
    }).detach();
}

void stop() { g_sound.reset(); }

bool playing(const std::string& key) { return g_sound && g_sound->key == key; }

void keep(const std::string& key) {
    if (playing(key)) g_sound->kept = true;
}

void keep(const std::string& key, const std::filesystem::path& file, const Settings& s) {
    if (!playing(key)) return;
    Sound& p = *g_sound;
    p.kept = true;
    if (s.gain != p.settings.gain) {
        p.settings.gain = s.gain;
        if (p.stream) SDL_SetAudioStreamGain(p.stream, s.gain);
    }
    if (s == p.settings && file == p.file) {
        p.next.reset();
    } else if (p.next != s || file != p.file) {
        p.next = s;
        p.nextSince = Clock::now();
        p.file = file;
    }
}

std::string error(const std::string& key) { return g_failedKey == key ? g_error : std::string(); }

void update() {
    if (!g_sound) return;
    Sound& p = *g_sound;
    if (!p.kept) return stop();
    p.kept = false;
    if (p.next && Clock::now() - p.nextSince > kSettle) {
        const std::string key = p.key;
        const std::filesystem::path file = p.file;
        const Settings s = *p.next;
        return play(key, file, s);
    }
    if (!p.stream) {
        if (!p.job->done) return;
        if (!p.job->error.empty()) return fail(p.job->error);
        return start(p);
    }
    if ((p.job->voice && !p.job->over) || SDL_GetAudioStreamAvailable(p.stream) > 0) return;
    if (!p.emptySince) p.emptySince = Clock::now();
    if (Clock::now() - *p.emptySince > kTail) stop();
}

std::string state() {
    if (!g_sound) return g_error.empty() ? "silent" : "failed " + g_failedKey + ": " + g_error;
    if (!g_sound->stream) return "loading " + g_sound->key;
    const Job& j = *g_sound->job;
    return "playing " + g_sound->key + " " + std::to_string(j.frames) + " at " + std::to_string(j.rate) +
           (g_sound->settings.reverb ? " reverb " + std::to_string(g_sound->settings.reverb) : std::string());
}

}  // namespace ui::sound
