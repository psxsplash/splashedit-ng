// Build > Performance Map: the editor's half of psxsplash's performance map
// walk (psxsplash src/debug/perfmap.hh, under PROFILER=1 with PCdrv).
//
// Editor to game: "perfmap.pos" in the PCdrv directory, poses sampled from the
// export's nav regions (perfMapPoints, perfMapFile). The engine reads it at
// the first scene's start, holds the player at every point and yaw in turn
// and prints one line per pose on the emulator's TTY:
//   psxsplash: perf begin <count> <yawCount>
//   psxsplash: perf point I yaw K total T max M render R anim A coll C lua L
//              ctrl P nav N other O stream S
//   psxsplash: perf done <count>
// or "perf noplayer", "perf badfile <size>", "perf abort I" instead.
// Times are microseconds averaged over the pose's sampled frames.
//
// The map paints `render`, not `total`: total includes Lua, which varies by
// tens of milliseconds in scripted scenes and says nothing about the place.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "unitymath.hh"

namespace splash {
struct ExportStats;
}

namespace editor {

// One place the walk holds the player: `at` on the nav floor (world metres,
// Y up), the nav region it was sampled from, and the raw 20.12 numbers the
// engine's Player.SetPosition takes (PS1 Y down, y at eye height).
struct PerfMapPoint {
    splash::Vec3 at;
    int region = 0;
    int32_t x = 0, y = 0, z = 0;
};

// How a walk is laid out: about `maxPoints` points spread on a square grid
// over every nav region (at least one per region, its centroid when no grid
// point falls inside), `yaws` facings per point, `settle` frames at a pose
// before `sample` frames are averaged.
struct PerfMapLayout {
    int maxPoints = 64;
    int yaws = 4;
    int settle = 2;
    int sample = 4;
};

// The points for `s`'s nav regions (navOutlines, navInfo planes) with the
// scene's GTE scaling and the player height the splashpack carries, in PS1
// units (ExportStats::gteScaling, playerHeightPsx). `spacing` gets the grid
// step used, in metres (0 when every region got its centroid only).
std::vector<PerfMapPoint> perfMapPoints(const splash::ExportStats& s, int maxPoints, float* spacing = nullptr);
// The perfmap.pos image for `points` (psxsplash src/debug/perfmap.hh, version 1).
std::vector<uint8_t> perfMapFile(const std::vector<PerfMapPoint>& points, const PerfMapLayout& layout);
// Writes it into the PCdrv directory `dir`; false with `error` on failure.
bool writePerfMapFile(const std::filesystem::path& dir, const std::vector<uint8_t>& image, std::string* error);
// Removes dir/perfmap.pos, so a plain Play after a map run walks nothing.
void removePerfMapFile(const std::filesystem::path& dir);

// One "psxsplash: perf ..." line.
struct PerfLine {
    enum Kind { Begin, Point, Done, NoPlayer, BadFile, Abort, Other } kind = Other;
    int point = 0, yaw = 0;       // Point; Abort's point
    int count = 0, yawCount = 0;  // Begin (count also Done, BadFile's size)
    uint32_t total = 0, max = 0, render = 0, anim = 0, coll = 0, lua = 0, ctrl = 0, nav = 0, other = 0;
    int stream = 0;
};
// Parses one output line (a "[tty] " or other prefix before "psxsplash: "
// is allowed); false if it is not a perf line or a known one is malformed.
// An unknown "psxsplash: perf ..." line parses as Other.
bool parsePerfLine(const std::string& line, PerfLine* out);

// One walk's lines as they arrive.
struct PerfMapRun {
    enum State { Waiting, Walking, Finished, Failed } state = Waiting;
    std::string error;  // Failed: what the engine said, in plain words
    int count = 0, yawCount = 0;
    std::vector<PerfLine> poses;  // the Point lines, in arrival order
    // Takes a line; true when it was a perf line (consumed).
    bool feed(const std::string& line);
    bool done() const { return state == Finished || state == Failed; }
};

// What the Scene view paints. `pointRender[i]` is point i's worst yaw (the
// largest average render over its facings), `regionRender[r]` the worst of
// region r's points; -1 where no pose reported. min, median and max are over
// every pose reading, in microseconds; poses is how many there were.
// paintMin and paintMax bound what is painted (the points' worst facings),
// the ends of the colour ramp: a facing into a wall a step away renders
// almost nothing and would leave the ramp's low end unused.
struct PerfMapResult {
    std::vector<int64_t> pointRender;
    std::vector<int64_t> regionRender;
    uint32_t min = 0, median = 0, max = 0;
    uint32_t paintMin = 0, paintMax = 0;
    int poses = 0;
    int worstPoint = -1, worstYaw = -1;  // the single slowest pose
    bool empty() const { return poses == 0; }
};
PerfMapResult aggregatePerfMap(const std::vector<PerfMapPoint>& points, const std::vector<PerfLine>& poses,
                               int regions);

// Where `us` sits between lo and hi, 0..1 (0 when they are equal).
float perfMapLevel(int64_t us, uint32_t lo, uint32_t hi);
// The heat ramp at level t (0 fast .. 1 slow): green, yellow, orange, red.
void perfMapRamp(float t, uint8_t* r, uint8_t* g, uint8_t* b);
// "12.3 ms" for a microsecond reading.
std::string perfMapMs(int64_t us);

}  // namespace editor
