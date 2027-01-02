// Listening to audio files in the editor: one sound at a time, on the
// system's default device. Files are decoded on a thread of their own.
#pragma once

#include <filesystem>
#include <string>

namespace ui::sound {

// How an Audio clip component plays its file. With rate 0 the file plays as it is.
struct Settings {
    int rate = 0;    // Hz; resampled to it and through the SPU's ADPCM, as export does, then played by a voice of it
    int reverb = 0;  // a preset of core/reverb.hh
    bool trim = false;
    bool loop = false;
    float gain = 1;
    bool operator==(const Settings&) const = default;
};

// Plays `file` from its start. `key` names the button it belongs to; the sound that played before stops.
void play(const std::string& key, const std::filesystem::path& file, const Settings& s = {});
void stop();
// From play() until the sound ends or stops, decoding included.
bool playing(const std::string& key);
// The button of `key` is on the screen: a sound whose button is not drawn for a frame stops.
// With `s`, the settings that hold now: gain changes at once, the others start the sound again.
void keep(const std::string& key);
void keep(const std::string& key, const std::filesystem::path& file, const Settings& s);
// Why the last play(key) made no sound, or empty.
std::string error(const std::string& key);

// Once per frame, before the panels draw.
void update();
// "playing <key> <samples> at <Hz>", "loading <key>", "failed <key>: why" or "silent", for scripted checks.
std::string state();

}  // namespace ui::sound
