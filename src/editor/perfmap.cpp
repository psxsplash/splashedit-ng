#include "editor/perfmap.hh"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <system_error>

#include "navpoints.hh"
#include "splashpack.hh"

namespace fs = std::filesystem;

namespace editor {

static int32_t toRaw(float metres, float gte) {
    const double v = std::round(double(metres) / double(gte > 0 ? gte : 1.f) * 4096.0);
    return int32_t(std::clamp(v, -2147483648.0, 2147483647.0));
}

std::vector<PerfMapPoint> perfMapPoints(const splash::ExportStats& s, int maxPoints, float* spacing) {
    std::vector<PerfMapPoint> out;
    for (const splash::NavPoint& n : splash::navPoints(s, maxPoints, spacing)) {
        PerfMapPoint p;
        p.region = n.region;
        p.at = n.at;
        p.x = toRaw(p.at.x, s.gteScaling);
        // PS1 Y points down; the engine takes the eye, playerHeight above the floor.
        p.y = toRaw(-p.at.y, s.gteScaling) - s.playerHeightPsx;
        p.z = toRaw(p.at.z, s.gteScaling);
        out.push_back(p);
    }
    return out;
}

static void putU16(std::vector<uint8_t>& b, unsigned v) {
    b.push_back(uint8_t(v & 0xff));
    b.push_back(uint8_t((v >> 8) & 0xff));
}

static void putI32(std::vector<uint8_t>& b, int32_t v) {
    const uint32_t u = uint32_t(v);
    for (int i = 0; i < 4; i++) b.push_back(uint8_t((u >> (8 * i)) & 0xff));
}

std::vector<uint8_t> perfMapFile(const std::vector<PerfMapPoint>& points, const PerfMapLayout& layout) {
    std::vector<uint8_t> b = {'P', 'M', 'A', 'P'};
    const size_t n = std::min<size_t>(points.size(), 0xffff);
    putU16(b, 1);
    putU16(b, unsigned(n));
    putU16(b, unsigned(std::clamp(layout.yaws, 1, 0xffff)));
    putU16(b, unsigned(std::clamp(layout.settle, 1, 0xffff)));
    putU16(b, unsigned(std::clamp(layout.sample, 1, 1024)));
    putU16(b, 0);
    for (size_t i = 0; i < n; i++) {
        putI32(b, points[i].x);
        putI32(b, points[i].y);
        putI32(b, points[i].z);
    }
    return b;
}

bool writePerfMapFile(const fs::path& dir, const std::vector<uint8_t>& image, std::string* error) {
    std::ofstream f(dir / "perfmap.pos", std::ios::binary | std::ios::trunc);
    if (f) f.write(reinterpret_cast<const char*>(image.data()), std::streamsize(image.size()));
    if (!f) {
        if (error) *error = "Cannot write perfmap.pos in the Play folder";
        return false;
    }
    return true;
}

void removePerfMapFile(const fs::path& dir) {
    std::error_code ec;
    fs::remove(dir / "perfmap.pos", ec);
}

// Reads "<name> <unsigned>" at `p`, moving past it.
static bool field(const char*& p, const char* name, uint32_t* v) {
    while (*p == ' ') p++;
    const size_t n = std::strlen(name);
    if (std::strncmp(p, name, n) != 0 || p[n] != ' ') return false;
    p += n + 1;
    char* end = nullptr;
    if (*p < '0' || *p > '9') return false;
    const unsigned long long x = std::strtoull(p, &end, 10);
    if (end == p || x > 0xffffffffull) return false;
    *v = uint32_t(x);
    p = end;
    return true;
}

bool parsePerfLine(const std::string& raw, PerfLine* out) {
    static const char tag[] = "psxsplash: perf ";
    const size_t at = raw.find(tag);
    if (at == std::string::npos) return false;
    std::string line = raw.substr(at + sizeof(tag) - 1);
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
    const char* p = line.c_str();
    PerfLine l;
    uint32_t a = 0, b = 0;
    if (std::strncmp(p, "point ", 6) == 0) {
        uint32_t st = 0;
        if (!field(p, "point", &a) || !field(p, "yaw", &b) || !field(p, "total", &l.total) ||
            !field(p, "max", &l.max) || !field(p, "render", &l.render) || !field(p, "anim", &l.anim) ||
            !field(p, "coll", &l.coll) || !field(p, "lua", &l.lua) || !field(p, "ctrl", &l.ctrl) ||
            !field(p, "nav", &l.nav) || !field(p, "other", &l.other) || !field(p, "stream", &st))
            return false;
        l.kind = PerfLine::Point;
        l.point = int(a);
        l.yaw = int(b);
        l.stream = int(st);
    } else if (std::sscanf(p, "begin %u %u", &a, &b) == 2) {
        l.kind = PerfLine::Begin;
        l.count = int(a);
        l.yawCount = int(b);
    } else if (std::sscanf(p, "done %u", &a) == 1) {
        l.kind = PerfLine::Done;
        l.count = int(a);
    } else if (line == "noplayer") {
        l.kind = PerfLine::NoPlayer;
    } else if (std::sscanf(p, "badfile %u", &a) == 1) {
        l.kind = PerfLine::BadFile;
        l.count = int(a);
    } else if (std::sscanf(p, "abort %u", &a) == 1) {
        l.kind = PerfLine::Abort;
        l.point = int(a);
    } else if (!std::strncmp(p, "begin", 5) || !std::strncmp(p, "done", 4) || !std::strncmp(p, "badfile", 7) ||
               !std::strncmp(p, "abort", 5)) {
        return false;
    }
    *out = l;
    return true;
}

bool PerfMapRun::feed(const std::string& line) {
    PerfLine l;
    if (!parsePerfLine(line, &l)) return line.find("psxsplash: perf ") != std::string::npos;
    switch (l.kind) {
        case PerfLine::Begin:
            *this = PerfMapRun();
            state = Walking;
            count = l.count;
            yawCount = l.yawCount;
            break;
        case PerfLine::Point:
            if (state == Walking) poses.push_back(l);
            break;
        case PerfLine::Done:
            if (state == Walking) state = Finished;
            break;
        case PerfLine::NoPlayer:
            state = Failed;
            error = "the scene has no nav regions, so the engine has no player to walk";
            break;
        case PerfLine::BadFile:
            state = Failed;
            error = "the engine could not read perfmap.pos (" + std::to_string(l.count) + " bytes)";
            break;
        case PerfLine::Abort:
            state = Failed;
            error = "a script changed scene at point " + std::to_string(l.point) + ", so the walk stopped";
            break;
        case PerfLine::Other:
            break;
    }
    return true;
}

PerfMapResult aggregatePerfMap(const std::vector<PerfMapPoint>& points, const std::vector<PerfLine>& poses,
                               int regions) {
    PerfMapResult r;
    r.pointRender.assign(points.size(), -1);
    r.regionRender.assign(size_t(std::max(regions, 0)), -1);
    std::vector<uint32_t> all;
    uint32_t worst = 0;
    for (const PerfLine& l : poses) {
        if (l.kind != PerfLine::Point || l.point < 0 || size_t(l.point) >= points.size()) continue;
        all.push_back(l.render);
        int64_t& pr = r.pointRender[size_t(l.point)];
        pr = std::max<int64_t>(pr, l.render);
        const int reg = points[size_t(l.point)].region;
        if (reg >= 0 && reg < regions)
            r.regionRender[size_t(reg)] = std::max<int64_t>(r.regionRender[size_t(reg)], l.render);
        if (r.worstPoint < 0 || l.render > worst) {
            worst = l.render;
            r.worstPoint = l.point;
            r.worstYaw = l.yaw;
        }
    }
    if (all.empty()) return r;
    std::sort(all.begin(), all.end());
    r.poses = int(all.size());
    r.min = all.front();
    r.max = all.back();
    const size_t m = all.size() / 2;
    r.median = all.size() % 2 ? all[m] : uint32_t((uint64_t(all[m - 1]) + all[m]) / 2);
    r.paintMin = r.max;
    r.paintMax = r.min;
    for (int64_t v : r.pointRender)
        if (v >= 0) {
            r.paintMin = std::min(r.paintMin, uint32_t(v));
            r.paintMax = std::max(r.paintMax, uint32_t(v));
        }
    return r;
}

float perfMapLevel(int64_t us, uint32_t lo, uint32_t hi) {
    if (hi <= lo) return 0.f;
    return std::clamp(float(double(us - int64_t(lo)) / double(hi - lo)), 0.f, 1.f);
}

void perfMapRamp(float t, uint8_t* r, uint8_t* g, uint8_t* b) {
    // Stops: green, yellow, orange, red.
    static const float stops[4][3] = {{60, 200, 90}, {235, 215, 60}, {245, 140, 40}, {230, 50, 50}};
    t = std::clamp(t, 0.f, 1.f) * 3.f;
    const int i = std::min(int(t), 2);
    const float f = t - float(i);
    *r = uint8_t(std::lround(stops[i][0] + (stops[i + 1][0] - stops[i][0]) * f));
    *g = uint8_t(std::lround(stops[i][1] + (stops[i + 1][1] - stops[i][1]) * f));
    *b = uint8_t(std::lround(stops[i][2] + (stops[i + 1][2] - stops[i][2]) * f));
}

std::string perfMapMs(int64_t us) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.1f ms", double(us) / 1000.0);
    return buf;
}

}  // namespace editor
