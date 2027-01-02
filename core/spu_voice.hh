// What the console plays of a sound: one voice of the SPU, and the reverb unit behind it.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "scene.hh"

namespace splash {

// The reverb unit with one of core/reverb.hh's presets, as psx-spx's "Reverb Precision" and "Reverb Buffer
// Resampling" have it, bit for bit.
class SpuReverb {
  public:
    explicit SpuReverb(int preset);
    // One sample of 44100 Hz: what the voices send in, and what comes out before the output volume.
    void step(int inLeft, int inRight, int& outLeft, int& outRight);
    // Nothing is left to hear in the work area.
    bool quiet() const;

  private:
    struct Side {
        std::array<int16_t, 39> in{};   // at 44100 Hz, the newest first
        std::array<int16_t, 20> out{};  // at 22050 Hz, the same
    };
    int address(int offset, int extra) const;

    int m_preset;
    std::vector<int16_t> m_ram;
    int m_start, m_at;  // in samples
    bool m_rightsTurn = false;
    Side m_side[2];
};

// A voice at full volume in the middle, through the interpolation of the SPU, with what the reverb makes of it.
class SpuVoice {
  public:
    // `samples` at `rate` Hz, from consoleSound(). `reverb` is a preset of core/reverb.hh, 0 = dry.
    SpuVoice(std::vector<int16_t> samples, int rate, bool loop, int reverb);
    // The next `frames` of 44100 Hz stereo.
    void render(int16_t* stereo, size_t frames);
    // The sound and its echoes are over. Echoes end after kLongestTail seconds: some presets never do.
    bool done() const { return m_done; }
    static constexpr int kLongestTail = 12;

  private:
    std::vector<int16_t> m_samples;
    uint32_t m_step;
    bool m_loop;
    bool m_wet;
    SpuReverb m_reverb;
    size_t m_next = 0;               // the sample that comes in next
    uint32_t m_phase = 0;            // 12 bits of fraction
    std::array<int, 4> m_history{};  // the newest last
    bool m_ended = false, m_done = false;
    int m_tail = 0;  // samples since the end
};

// The preset that plays for a camera or player at `at`: of the smallest trigger box around it that has one, else of the
// room, else the scene's.
int reverbAt(const Scene& scene, Vec3 at);

}  // namespace splash
