#include <algorithm>
#include <cctype>
#include <cstdio>
#include <memory>
#include <optional>
#include <set>
#include <system_error>

#include "audio.hh"
#include "blocks.hh"
#include "editor/asset_browser.hh"
#include "editor/asset_browser/internal.hh"
#include "editor/document.hh"
#include "import.hh"

namespace editor {

namespace fs = std::filesystem;

namespace assets::detail {

std::string utf8(const fs::path& p) {
    std::u8string u = p.generic_u8string();
    return std::string(u.begin(), u.end());
}
fs::path fromUtf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool endsWith(const std::string& s, const std::string& tail) {
    return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}
bool startsWith(const std::string& s, const std::string& head) { return s.compare(0, head.size(), head) == 0; }

// A stored asset path as the index spells it: '/'-separated, no "./".
std::string normal(const std::string& p) {
    if (p.empty()) return p;
    std::string s = p;
    std::replace(s.begin(), s.end(), '\\', '/');
    return utf8(fromUtf8(s).lexically_normal());
}

std::string parentOf(const std::string& path) {
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

std::string join(const std::string& folder, const std::string& name) {
    return folder.empty() ? name : folder + "/" + name;
}

bool inside(const std::string& path, const std::string& folder) {
    return folder.empty() || startsWith(path, folder + "/");
}

const char* kSidecar = ".import.json";
const char* kTrash = ".trash";

}  // namespace assets::detail

using namespace assets::detail;

const char* assetTypeName(AssetType t, bool plural) {
    switch (t) {
        case AssetType::Folder:
            return plural ? "Folders" : "Folder";
        case AssetType::Model:
            return plural ? "Models" : "Model";
        case AssetType::Mesh:
            return plural ? "Meshes" : "Mesh";
        case AssetType::Texture:
            return plural ? "Textures" : "Texture";
        case AssetType::Script:
            return plural ? "Scripts" : "Script";
        case AssetType::Audio:
            return plural ? "Audio" : "Audio";
        case AssetType::Animation:
            return plural ? "Animations" : "Animation";
        case AssetType::Scene:
            return plural ? "Scenes" : "Scene";
        case AssetType::Prefab:
            return plural ? "Prefabs" : "Prefab";
        case AssetType::Font:
            return plural ? "Fonts" : "Font";
        case AssetType::Other:
            return plural ? "Other files" : "File";
    }
    return "";
}

AssetType classifyAsset(const fs::path& file, bool directory) {
    if (directory) return AssetType::Folder;
    const std::string e = lower(utf8(file.extension()));
    if (splash::canImportModel(file)) return AssetType::Model;
    if (e == ".mesh") return AssetType::Mesh;
    if (e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".bmp" || e == ".tga" || e == ".gif")
        return AssetType::Texture;
    // psxsplash.d.lua is lua-language-server definitions, no script to run.
    const std::string n = lower(utf8(file.filename()));
    if (e == ".lua" && n.size() > 6 && n.compare(n.size() - 6, 6, ".d.lua") == 0) return AssetType::Other;
    if (e == ".lua" || e == ".blocks") return AssetType::Script;
    if (splash::isAudioFile(file)) return AssetType::Audio;
    if (e == ".anim") return AssetType::Animation;
    if (e == ".scene") return AssetType::Scene;
    if (e == ".prefab") return AssetType::Prefab;
    if (e == ".ttf" || e == ".otf") return AssetType::Font;
    return AssetType::Other;
}

std::string fileUrl(const fs::path& path) {
    std::string p = utf8(path);
    std::string out = "file://";
    if (!p.empty() && p[0] != '/') out += '/';  // C:/... on Windows
    static const char* hex = "0123456789ABCDEF";
    for (unsigned char c : p) {
        if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~' || c == ':')
            out += static_cast<char>(c);
        else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

std::string sizeLabel(uintmax_t bytes) {
    char buf[32];
    if (bytes < 1024)
        std::snprintf(buf, sizeof buf, "%u B", static_cast<unsigned>(bytes));
    else if (bytes < 1024 * 1024)
        std::snprintf(buf, sizeof buf, "%u KB", static_cast<unsigned>((bytes + 1023) / 1024));
    else
        std::snprintf(buf, sizeof buf, "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    return buf;
}

}  // namespace editor
