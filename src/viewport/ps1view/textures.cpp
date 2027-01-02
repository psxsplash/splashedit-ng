#include <stb_image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

#include "decal.hh"
#include "editor/document.hh"
#include "editor/palette_edit.hh"
#include "editor/pick.hh"
#include "gl.h"
#include "scene.hh"
#include "splashpack.hh"
#include "terrain.hh"
#include "unitymath.hh"
#include "viewport/ps1view.h"
#include "viewport/ps1view/internal.hh"

namespace viewport {

using namespace gl;
using namespace detail;

unsigned Ps1View::textureFor(const std::string& projectPath) {
    if (projectPath.empty()) return m_white;
    auto it = m_texCache.find(projectPath);
    if (it != m_texCache.end()) return it->second;

    unsigned id = m_fallback;
    std::string file = m_doc->resolve(projectPath).string();
    int w = 0, h = 0, n = 0;
    // Row 0 at the bottom, so UV v=0 is the bottom edge. Only for this load and
    // this thread: the global flag would flip every image export decodes later.
    stbi_set_flip_vertically_on_load_thread(1);
    unsigned char* data = stbi_load(file.c_str(), &w, &h, &n, 4);
    stbi_set_flip_vertically_on_load_thread(0);
    if (data) {
        try {
            splash::applyTextureSettings(splash::loadTextureSettings(m_doc->resolve(projectPath)), data, size_t(w) * h);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "viewport: %s\n", e.what());
            stbi_image_free(data);
            return m_texCache[projectPath] = id;
        }
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        m_texSize[id] = {w, h};
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        stbi_image_free(data);
    } else {
        std::fprintf(stderr, "viewport: cannot load texture %s\n", file.c_str());
    }
    m_texCache[projectPath] = id;
    return id;
}

const Ps1View::SkinBake& Ps1View::skinBake(const splash::FlatObject& fo, const std::string& meshPath,
                                           const splash::MeshSkin& skin) {
    const splash::SkinComponent& sc = *fo.object->skin;
    const float gte = m_doc->scene().settings.gteScaling;
    // Whatever the bake reads: the files (by write time), the rate, the scale.
    auto stamp = [&](const std::string& p) {
        std::error_code ec;
        auto t = std::filesystem::last_write_time(m_doc->resolve(p), ec);
        return ec ? std::string("-") : std::to_string(static_cast<long long>(t.time_since_epoch().count()));
    };
    char nums[96];
    std::snprintf(nums, sizeof nums, "%d %.9g %.9g %.9g %.9g", sc.fps, fo.lossyScale.x, fo.lossyScale.y,
                  fo.lossyScale.z, gte);
    std::string key = meshPath + "@" + stamp(meshPath) + " " + nums;
    for (const std::string& c : sc.clips) key += "|" + c + "@" + stamp(c);
    SkinBake& b = m_skinCache[fo.object->name];
    if (b.key == key) return b;
    b = SkinBake{};
    b.key = key;
    std::vector<std::string> errors;
    bool clamped = false;
    for (const std::string& c : sc.clips) {
        try {
            b.clips.push_back(splash::bakeClip(skin, splash::loadAnim(m_doc->resolve(c)), sc.fps, fo.lossyScale, gte,
                                               errors, clamped));
        } catch (const std::exception& e) {
            errors.push_back(e.what());
        }
    }
    b.bind = splash::bindPositions(skin, fo.lossyScale, gte, errors, clamped);
    b.vertexBone = splash::dominantJoints(skin);
    b.ok = errors.empty() && !b.clips.empty();
    if (!errors.empty())
        std::fprintf(stderr, "viewport: skin preview of %s: %s\n", fo.object->name.c_str(), errors[0].c_str());
    return b;
}

unsigned Ps1View::cyclingTextureFor(const std::string& projectPath, splash::BitDepth depth) {
    const std::string key = projectPath + " " + std::to_string(int(depth));
    if (auto seen = m_cycleSeen.find(key); seen != m_cycleSeen.end()) return seen->second;
    const unsigned id = cyclingTextureLoad(key, projectPath, depth);
    m_cycleSeen[key] = id;
    return id;
}

unsigned Ps1View::cyclingTextureLoad(const std::string& key, const std::string& projectPath, splash::BitDepth depth) {
    const std::filesystem::path file = m_doc->resolve(projectPath);
    const std::filesystem::path scPath = splash::paletteSidecarPath(file);
    std::string text;
    {
        std::ifstream in(scPath, std::ios::binary);
        if (in) text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    auto drop = [&]() -> unsigned {
        auto it = m_cycling.find(key);
        if (it != m_cycling.end()) {
            if (it->second.id) {
                m_texSize.erase(it->second.id);
                glDeleteTextures(1, &it->second.id);
            }
            m_cycling.erase(it);
        }
        return 0;
    };
    if (text.empty()) return drop();
    auto it = m_cycling.find(key);
    if (it != m_cycling.end() && it->second.sidecarText == text) {
        it->second.used = true;
        return it->second.id;
    }
    splash::PaletteSidecar side;
    try {
        side = splash::parsePaletteSidecar(text, scPath);
    } catch (const std::exception&) {
        return drop();
    }
    if (side.cycles.empty()) return drop();
    CyclingTex& c = m_cycling[key];
    try {
        const std::string baseKey =
            std::to_string(int(depth)) + (side.fromFile ? " file " + side.file.string() : " quantize");
        if (c.baseKey != baseKey || c.base.imageData.empty()) {
            const splash::Image img = splash::loadImage(file);
            c.base = splash::convertTextureForSidecar(img, depth, splash::hasCutoutTexels(img), side, scPath);
            c.baseKey = baseKey;
        }
        splash::PsxTexture t = c.base;
        splash::applyPaletteSidecar(t, side, scPath);
        c.palette = t.palette;
        c.cycles = t.cycles;
        c.w = t.width, c.h = t.height;
        const int per = depth == splash::BitDepth::Bpp8 ? 2 : 4, bits = 16 / per;
        c.indices.assign(size_t(t.width) * t.height, 0);
        // imageData rows run top-down; the GL texture's row 0 is the bottom (UV v = 0).
        for (int row = 0; row < t.height; row++)
            for (int x = 0; x < t.width; x++)
                c.indices[size_t(t.height - 1 - row) * t.width + x] =
                    uint8_t((t.word(x / per, row) >> ((x % per) * bits)) & ((1 << bits) - 1));
    } catch (const std::exception& e) {
        std::fprintf(stderr, "viewport: palette cycling %s: %s\n", projectPath.c_str(), e.what());
        return drop();
    }
    c.sidecarText = text;
    c.used = true;
    c.steps.clear();
    const std::vector<uint8_t> rgba =
        editor::palettedRgba(c.indices, splash::cycledPalette(c.palette, c.cycles, editor::paletteClockSeconds()));
    if (!c.id) glGenTextures(1, &c.id);
    glBindTexture(GL_TEXTURE_2D, c.id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, c.w, c.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    m_texSize[c.id] = {c.w, c.h};
    for (const splash::ClutCycle& cy : c.cycles)
        c.steps.push_back(splash::clutCycleStepAt(cy, editor::paletteClockSeconds()));
    return c.id;
}

// Each frame: a cycling texture whose ranges stepped since its last upload gets the new image.
void Ps1View::tickCycles() {
    const double now = editor::paletteClockSeconds();
    for (auto& [key, c] : m_cycling) {
        if (!c.id) continue;
        std::vector<int> steps;
        for (const splash::ClutCycle& cy : c.cycles) steps.push_back(splash::clutCycleStepAt(cy, now));
        if (steps == c.steps) continue;
        c.steps = steps;
        const std::vector<uint8_t> rgba =
            editor::palettedRgba(c.indices, splash::cycledPalette(c.palette, c.cycles, now));
        glBindTexture(GL_TEXTURE_2D, c.id);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, c.w, c.h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        glBindTexture(GL_TEXTURE_2D, 0);
    }
}

std::vector<std::string> Ps1View::cyclingTextures() const {
    std::vector<std::string> out;
    for (const auto& [key, c] : m_cycling) {
        std::string l = key.substr(0, key.rfind(' ')) + " " + key.substr(key.rfind(' ') + 1) + "bpp step ";
        for (size_t i = 0; i < c.steps.size(); i++) l += (i ? "," : "") + std::to_string(c.steps[i]);
        out.push_back(l);
    }
    return out;
}

const splash::Scene* Ps1View::drawnScene() const {
    if (m_posed) return &*m_posed;
    return m_doc ? &m_doc->scene() : nullptr;
}

}  // namespace viewport
