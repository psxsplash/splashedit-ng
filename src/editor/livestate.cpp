#include "editor/livestate.hh"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

#include "scene.hh"
#include "splashpack/internal.hh"

namespace editor {

namespace fs = std::filesystem;

namespace {

// Whole or not at all: written beside it, then renamed over it.
bool writeWhole(const fs::path& path, const std::string& text) {
    fs::path part = path;
    part += ".part";
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out << text;
        if (!out) return false;
    }
    std::error_code ec;
    fs::rename(part, path, ec);
    return !ec;
}

}  // namespace

std::string LiveWant::line() const { return name.empty() ? "player" : "object " + std::to_string(nth) + " " + name; }

std::optional<LiveWant> liveWantFor(const splash::Scene& scene, const splash::Object* o) {
    if (!o) return std::nullopt;
    // The objects collectExporters() puts in the pack, in scene order.
    auto exported = [](const splash::Object& ob) { return ob.mesh || ob.script || ob.agent || ob.decal || ob.hitBox; };
    // The pack keeps this much of a name.
    auto packed = [](const splash::Object& ob) { return splash::splashpack_detail::truncateUtf16(ob.name, 24); };
    const std::string name = packed(*o);
    int nth = 0;
    for (const splash::FlatObject& fo : splash::flatten(scene)) {
        if (fo.object == o) {
            if (!fo.activeInHierarchy) return std::nullopt;
            if (o->player) return LiveWant{};
            if (!exported(*o) || name.empty()) return std::nullopt;
            return LiveWant{name, nth};
        }
        if (fo.activeInHierarchy && exported(*fo.object) && packed(*fo.object) == name)
            nth += std::max(1, fo.object->spawnPool);
    }
    return std::nullopt;
}

bool parseLiveState(const std::string& text, LiveState* out) {
    LiveState s;
    std::istringstream in(text);
    std::string line;
    bool state = false;
    while (std::getline(in, line)) {
        std::istringstream l(line);
        std::string what;
        l >> what;
        if (what == "for") {
            s.wanted = line.size() > 4 ? line.substr(4) : std::string();
        } else if (what == "error") {
            s.error = line.size() > 6 ? line.substr(6) : "error";
        } else if (what == "state") {
            if (!(l >> s.loads >> s.scene >> s.objects)) return false;
            state = true;
        } else if (what == "object") {
            LiveObject o;
            for (int32_t& v : o.position) l >> v;
            for (int32_t& v : o.rotation) l >> v;
            if (!(l >> o.flags)) return false;
            s.object = o;
        } else if (what == "player") {
            std::array<int32_t, 3> p{};
            for (int32_t& v : p) l >> v;
            if (!l) return false;
            s.player = p;
        }
    }
    if (!state && s.error.empty()) return false;
    *out = std::move(s);
    return true;
}

splash::Vec3 livePosition(const std::array<int32_t, 3>& p, float gteScaling) {
    const float k = gteScaling / 4096.f;
    return {float(p[0]) * k, -float(p[1]) * k, float(p[2]) * k};
}

std::array<int32_t, 3> livePositionRaw(splash::Vec3 world, float gteScaling) {
    auto raw = [&](float v) { return int32_t(std::lround(double(v) / gteScaling * 4096.0)); };
    return {raw(world.x), raw(-world.y), raw(world.z)};
}

// splash::psxRotation undone: the Y row and column carry the axis flip.
splash::Quat liveRotation(const std::array<int32_t, 9>& r) {
    double m[9];
    for (size_t i = 0; i < 9; i++) m[i] = r[i] / 4096.0 * (i % 2 ? -1 : 1);
    splash::Quat q;
    const double t = m[0] + m[4] + m[8];
    if (t > 0) {
        const double s = std::sqrt(t + 1) * 2;
        q = {float((m[7] - m[5]) / s), float((m[2] - m[6]) / s), float((m[3] - m[1]) / s), float(s / 4)};
    } else if (m[0] > m[4] && m[0] > m[8]) {
        const double s = std::sqrt(1 + m[0] - m[4] - m[8]) * 2;
        q = {float(s / 4), float((m[1] + m[3]) / s), float((m[2] + m[6]) / s), float((m[7] - m[5]) / s)};
    } else if (m[4] > m[8]) {
        const double s = std::sqrt(1 + m[4] - m[0] - m[8]) * 2;
        q = {float((m[1] + m[3]) / s), float(s / 4), float((m[5] + m[7]) / s), float((m[2] - m[6]) / s)};
    } else {
        const double s = std::sqrt(1 + m[8] - m[0] - m[4]) * 2;
        q = {float((m[2] + m[6]) / s), float((m[5] + m[7]) / s), float(s / 4), float((m[3] - m[1]) / s)};
    }
    return q;
}

bool writeLiveWant(const fs::path& dir, const std::optional<LiveWant>& want) {
    if (want) return writeWhole(dir / "live.want", want->line() + "\n");
    std::error_code ec;
    fs::remove(dir / "live.want", ec);
    return !ec;
}

bool readLiveState(const fs::path& dir, LiveState* out) {
    std::ifstream in(dir / "live.txt", std::ios::binary);
    if (!in) return false;
    return parseLiveState(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()), out);
}

bool sendLiveChange(const fs::path& dir, const LiveWant& want, LiveChange* change) {
    std::error_code ec;
    if (want.name.empty() || change->empty() || fs::exists(dir / "live.set", ec)) return false;
    std::string s = std::to_string(want.nth);
    for (const std::optional<int32_t>& v : change->position) s += " " + (v ? std::to_string(*v) : std::string("-"));
    s += " " + std::to_string(change->mask) + " " + std::to_string(change->flags) + " " + want.name + "\n";
    if (!writeWhole(dir / "live.set", s)) return false;
    *change = {};
    return true;
}

void removeLiveFiles(const fs::path& dir) {
    std::error_code ec;
    for (const char* f : {"live.want", "live.txt", "live.set"}) fs::remove(dir / f, ec);
}

}  // namespace editor
