#include "splashpack/internal.hh"

namespace splash {

uint32_t hashSceneId(const std::string& id) {
    if (id.empty()) return 0;
    uint32_t h = 2166136261u;
    auto mix = [&](uint32_t unit) {
        h ^= unit & 0xffu;
        h *= 16777619u;
    };
    // FNV-1a over the low byte of each UTF-16 unit, as Unity hashes its C#
    // string: decode the UTF-8, split code points above U+FFFF into a
    // surrogate pair. A malformed byte counts as one unit of its own value.
    for (size_t i = 0; i < id.size();) {
        const unsigned char c = static_cast<unsigned char>(id[i]);
        const size_t len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        bool ok = len && i + len <= id.size();
        uint32_t cp = len == 1 ? c : len == 2 ? c & 0x1fu : len == 3 ? c & 0x0fu : c & 0x07u;
        for (size_t k = 1; ok && k < len; k++) {
            const unsigned char cc = static_cast<unsigned char>(id[i + k]);
            if ((cc >> 6) != 2) ok = false;
            cp = (cp << 6) | (cc & 0x3fu);
        }
        if (!ok) {
            mix(c);
            i++;
            continue;
        }
        if (cp >= 0x10000) {
            cp -= 0x10000;
            mix(0xd800u + (cp >> 10));
            mix(0xdc00u + (cp & 0x3ffu));
        } else {
            mix(cp);
        }
        i += len;
    }
    // 0 means "not authored" to the engine, which then derives its own id.
    return h == 0 ? 1 : h;
}

namespace splashpack_detail {

// Sets STP on every texel a shine overlay draws (palette entries, or 16bpp
// words), leaving a cutout's transparent 0 alone: the GPU blends a
// semi-transparent primitive only over texels with STP set.
// A shine strength 0..1 as the overlay's grey: 128 draws the reflection
// texture as it is.
uint8_t shineStrengthByte(float s) { return uint8_t(std::lround(std::clamp(s, 0.f, 1.f) * 128.f)); }

void setAllStp(PsxTexture& t) {
    if (t.hasPalette) {
        for (uint16_t& c : t.palette)
            if (c != 0) c |= 0x8000;
    } else {
        for (uint16_t& c : t.imageData)
            if (c != 0) c |= 0x8000;
    }
}

// String.Substring(0, 24) counts UTF-16 code units; names are stored as UTF-8.
std::string truncateUtf16(const std::string& s, size_t units) {
    size_t i = 0, n = 0;
    while (i < s.size()) {
        unsigned char c = uint8_t(s[i]);
        size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        size_t u = len == 4 ? 2 : 1;
        if (n + u > units) break;
        n += u;
        i += len;
    }
    return s.substr(0, i);
}

std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + p.string());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Cut a UTF-8 string to at most `bytes` bytes without splitting a character.
std::string truncateBytes(const std::string& s, size_t bytes) {
    if (s.size() <= bytes) return s;
    size_t cut = bytes;
    while (cut > 0 && (uint8_t(s[cut]) & 0xC0) == 0x80) cut--;
    return s.substr(0, cut);
}

}  // namespace splashpack_detail

std::string hiresVramProblem(const std::vector<PsxTexture*>& textures) {
    std::set<std::string> all, deep;
    for (const PsxTexture* t : textures) {
        all.insert(t->source);
        if (t->bitDepth == BitDepth::Bpp16) deep.insert(t->source);
    }
    std::string msg = "this scene runs at 640x480 and its textures do not fit in VRAM: the 640x480 frame buffer takes x 0 "
                      "to 639, which leaves the strip from x 640 to 959 for textures (" +
                      std::to_string(all.size()) + (all.size() == 1 ? " texture" : " textures") +
                      " here). Cut what the scene loads: fewer or smaller textures";
    if (!deep.empty())
        msg += ", or 8 or 4 bpp instead of 16 bpp (" + std::to_string(deep.size()) + " of them are 16 bpp)";
    return msg + "; or set the scene's Video mode back to 320x240.";
}

std::vector<const FlatObject*> exportedTriggers(const std::vector<FlatObject>& flat) {
    std::vector<const FlatObject*> out;
    for (const FlatObject& fo : flat)
        if (fo.activeInHierarchy && fo.object->active && fo.object->trigger) out.push_back(&fo);
    return out;
}

int exportedTriggerIndex(const Scene& scene, const Object* object) {
    if (!object || !object->trigger) return -1;
    const std::vector<FlatObject> flat = flatten(scene);
    const std::vector<const FlatObject*> triggers = exportedTriggers(flat);
    for (size_t i = 0; i < triggers.size(); i++)
        if (triggers[i]->object == object) return int(i);
    return -1;
}

}  // namespace splash
