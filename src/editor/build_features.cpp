#include "editor/build_features.hh"

#include <algorithm>
#include <exception>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

#include "blocks.hh"
#include "editor/project.hh"
#include "luascan.hh"
#include "strings.hh"

namespace fs = std::filesystem;

namespace editor {

uint32_t fileFeatures(const fs::path& root, const fs::path& file, std::vector<fs::path>& read) {
    if (std::find(read.begin(), read.end(), file) != read.end()) return 0;
    read.push_back(file);
    std::ifstream in(root / file, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const fs::path ext = file.extension();
    if (ext == ".lua") return splash::luaFeatures(text);
    if (ext == ".blocks") {
        try {
            return splash::luaFeatures(splash::blocksFileToLua(text, file.string()));
        } catch (const std::exception&) {
            return 0;  // the export says what is wrong with it
        }
    }
    // A scene or a prefab: JSON, whose quoted strings name the component types and the files.
    uint32_t features = 0;
    for (size_t from = text.find('"'); from != std::string::npos; from = text.find('"', from)) {
        size_t to = ++from;
        while (to < text.size() && text[to] != '"') to += text[to] == '\\' ? 2 : 1;
        if (to >= text.size()) break;
        const std::string s = text.substr(from, to - from);
        from = to + 1;
        static const std::map<std::string, uint32_t> kKeys = {
            {"agent", splash::kFeatureAgents},
            {"skin", splash::kFeatureSkin},
            {"shadow", splash::kFeatureShadows},
            {"terrain", splash::kFeatureTerrain},
            {"particles", splash::kFeatureParticles | splash::kFeatureSprites},
            {"spriteSheets", splash::kFeatureSprites},
            {"tilemap", splash::kFeatureSprites},
            {"cutscenes", splash::kFeatureCutscene},
            {"animations", splash::kFeatureCutscene}};
        if (const auto it = kKeys.find(s); it != kKeys.end()) features |= it->second;
        if (s.ends_with(".lua") || s.ends_with(".blocks") || s.ends_with(".prefab"))
            features |= fileFeatures(root, fs::path(std::u8string(s.begin(), s.end())), read);
    }
    return features;
}

bool BuildFeatures::update(const fs::path& root, const fs::path& open) {
    std::vector<fs::path> scenes;
    if (!root.empty()) scenes = buildScenes(root, open);
    std::erase_if(scenes, [&](const fs::path& s) { return s.lexically_normal() == open.lexically_normal(); });
    const bool same = scenes == m_scenes && std::all_of(m_stamps.begin(), m_stamps.end(),
                                                        [](const auto& s) { return s.second == fileStamp(s.first); });
    if (same) return false;
    m_scenes = std::move(scenes);
    std::vector<fs::path> read;
    uint32_t features = 0;
    for (const fs::path& s : m_scenes) features |= fileFeatures(root, s, read);
    // The strings library can keep the language on the card.
    const fs::path strings = splash::stringTablePath(root);
    if (!m_scenes.empty() && fs::exists(strings)) features |= splash::kFeatureMemCard;
    m_stamps = {{strings, fileStamp(strings)}};
    for (const fs::path& f : read) m_stamps.push_back({root / f, fileStamp(root / f)});
    return std::exchange(m_features, features) != features;
}

}  // namespace editor
