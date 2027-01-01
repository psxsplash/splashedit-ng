// The live inspector while Play runs: what the selected object is doing in
// the game, and changes to it.
//
// assets/livestate.lua, beside framecapture.lua in the running pcsx-redux,
// reads and writes the engine's memory (psxsplash src/scene/inspectblock.hh). The
// editor writes live.want and live.set in the console's directory and reads
// live.txt back; the script's header has their format. Positions there are
// the engine's: 4.12, Y down, in units of the scene's GTE scaling.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include "unitymath.hh"

namespace splash {
struct Object;
struct Scene;
}  // namespace splash

namespace editor {

// GameObject flags the editor shows or changes (psxsplash src/core/gameobject.hh).
constexpr uint32_t kLiveActive = 0x01;

// The object live.want asks for: the `nth` (from 0) of that name in the pack.
struct LiveWant {
    std::string name;
    int nth = 0;
    std::string line() const;  // live.want's text, "" for none
    bool operator==(const LiveWant&) const = default;
};
// The one for `o`, an object of `scene`; none when the export leaves it out
// (off, or nothing the game keeps as an object). For the player's start, a
// want of its own that brings only the player's position.
std::optional<LiveWant> liveWantFor(const splash::Scene& scene, const splash::Object* o);

struct LiveObject {
    std::array<int32_t, 3> position{};
    std::array<int32_t, 9> rotation{};
    uint32_t flags = 0;
    bool active() const { return flags & kLiveActive; }
};
struct LiveState {
    std::string wanted;  // the live.want line it answers
    std::string error;   // set: nothing below is
    uint32_t loads = 0, objects = 0;
    int scene = -1;
    std::optional<LiveObject> object;
    std::optional<std::array<int32_t, 3>> player;  // its eye, not its feet
};
// live.txt's text; false when it is not one.
bool parseLiveState(const std::string& text, LiveState* out);

splash::Vec3 livePosition(const std::array<int32_t, 3>& p, float gteScaling);
std::array<int32_t, 3> livePositionRaw(splash::Vec3 world, float gteScaling);
splash::Quat liveRotation(const std::array<int32_t, 9>& r);

// Asks for `want`, or stops asking.
bool writeLiveWant(const std::filesystem::path& dir, const std::optional<LiveWant>& want);
bool readLiveState(const std::filesystem::path& dir, LiveState* out);
// A change to the object: where it goes on the axes `position` has, and what
// the flags under `mask` become.
using LiveMove = std::array<std::optional<int32_t>, 3>;
struct LiveChange {
    LiveMove position;
    uint32_t mask = 0, flags = 0;
    bool empty() const { return !mask && position == LiveMove{}; }
};
// Hands `change` to the game and empties it; false, leaving it, while the game
// has not taken the one before.
bool sendLiveChange(const std::filesystem::path& dir, const LiveWant& want, LiveChange* change);
// Removes the files, before a Play starts.
void removeLiveFiles(const std::filesystem::path& dir);

}  // namespace editor
