#include <algorithm>
#include <fstream>
#include <sstream>
#include <system_error>

#include "audio.hh"
#include "unity_import_internal.h"

namespace splash::unity {

// ---- Project index ----

namespace detail {

std::string readText(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::string generic(const fs::path& p) {
    std::u8string s = p.generic_u8string();
    return std::string(s.begin(), s.end());
}

fs::path fromUtf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string extOf(const std::string& path) { return lower(fs::path(path).extension().string()); }

}  // namespace detail

std::string GuidIndex::path(const std::string& guid) const {
    auto it = paths.find(guid);
    return it == paths.end() ? std::string() : it->second;
}

fs::path GuidIndex::file(const std::string& guid) const {
    const std::string p = path(guid);
    return p.empty() ? fs::path() : root / fromUtf8(p);
}

GuidIndex indexGuids(const fs::path& unityProject) {
    GuidIndex idx;
    idx.root = unityProject;
    for (const char* top : {"Assets", "Packages"}) {
        std::error_code ec;
        const fs::path dir = unityProject / top;
        if (!fs::is_directory(dir, ec)) continue;
        for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
             it != end; it.increment(ec)) {
            if (ec) break;
            const fs::path& p = it->path();
            if (p.extension() != ".meta" || !it->is_regular_file(ec)) continue;
            std::ifstream in(p);
            std::string line;
            for (int n = 0; n < 8 && std::getline(in, line); ++n) {
                if (line.rfind("guid: ", 0) == 0) {
                    std::string g(trim(std::string_view(line).substr(6)));
                    fs::path asset = p;
                    asset.replace_extension();
                    idx.paths.emplace(std::move(g), generic(asset.lexically_relative(unityProject)));
                    break;
                }
            }
        }
    }
    return idx;
}

const std::map<std::string, std::string>& knownScriptGuids() {
    // SplashEdit's Runtime/*.cs.meta (the Unity package), guid -> class.
    static const std::map<std::string, std::string> table = {
        {"9e8622b9ef70dec4d8ccb85de1886656", "PSXAgent"},
        {"dc50b0e64e77dd74e9f85acdcf47e2b0", "PSXAnimationClip"},
        {"0da2803235be654438e86fe9d9a954d4", "PSXAudioClip"},
        {"264e92578fac5014aa24c1e38e116b3b", "PSXAudioEvent"},
        {"dc481397cd94e03409e462478df09d58", "PSXCanvas"},
        {"99c0b28de0bbbf7449afc28106b605dc", "PSXCutsceneClip"},
        {"b6e1524fb8b4b754e965d03e634658e6", "PSXData"},
        {"b5bc0d8f6252841439e81a8406c37859", "PSXFontAsset"},
        {"9b542f4ca31fa6548b8914e96dd0fae2", "PSXInteractable"},
        {"e7ee1563eea737e46af0c78394ef931d", "PSXNavigationSettings"},
        {"a4c1d3e8f7b24a6e9d0f3c5e1a8b7d42", "PSXNavWalkoffZone"},
        {"a192e0a30d827ba40be5c99d32a83a12", "PSXObjectExporter"},
        {"3cc71b54d0db2604087cd4ae7781dc98", "PSXPlayer"},
        {"b4d8e9f3a52c6b05c937fa20e48d1b6f", "PSXPortalLink"},
        {"a3c7d8e2f41b5a94b826e91f3d7c0a5e", "PSXRoom"},
        {"3efc1583a56e9024f8d08551ddfbea56", "PSXSceneExporter"},
        {"c8d5f3a16b2e4790ae3c71d9e4f2b6a8", "PSXSkinnedMeshExporter"},
        {"a3b7e2f41c9d4a8e95f6d0c3b2e1a7f4", "PSXSkinnedObjectExporter"},
        {"d2af3656393d8a64d9e21a246e89b9f5", "PSXSprite"},
        {"bb5e9ab74714f094a9e7b869b59de0dc", "PSXSpriteExporter"},
        {"59d9300751bf4164d845973ba2459642", "PSXSpriteSheet"},
        {"8521dc98f544aad489f0b7fc7ba8e3b5", "PSXTilemap"},
        {"0801f7dcc93e8a94384cc9bbe28a9042", "PSXTilemapExporter"},
        {"1079404698ca1494d8e7ceb3a7054aa2", "PSXTilemapRenderer"},
        {"72b9d8d2e8eafba46a30ba345beb9692", "PSXTriggerBox"},
        {"6d0070761745bb147bb74f85ca7960cd", "PSXUIBox"},
        {"00606032435f7154cb260ebf56f477a9", "PSXUIImage"},
        {"5bedac32cdb6b554394fc5be5c6f6fbe", "PSXUILine"},
        {"a3c1e93bdff6a714ca5b47989b5b2401", "PSXUIProgressBar"},
        {"29eca857313c556a0adc1c0d4e4556e8", "PSXUISprite"},
        {"ca4c021b4490c8f4fb9de4e14055b9e3", "PSXUIText"},
        {"80b463d892ec456d9310c0bfc0d047fa", "PSXWorldStreaming"},
        {"00e64fcbfc4e23e4dbe284131fa4d89b", "LuaFile"},
    };
    return table;
}

std::string monoClass(const YNode& mono, const GuidIndex& index) {
    const std::string& id = mono["m_EditorClassIdentifier"].str();
    if (!id.empty()) {
        std::string_view v = id;
        if (size_t c = v.rfind("::"); c != std::string_view::npos) v = v.substr(c + 2);
        if (size_t d = v.rfind('.'); d != std::string_view::npos) v = v.substr(d + 1);
        if (!v.empty()) return std::string(v);
    }
    const Ref s = refOf(mono["m_Script"]);
    if (s.guid.empty()) return {};
    const auto& known = knownScriptGuids();
    if (auto it = known.find(s.guid); it != known.end()) return it->second;
    const std::string p = index.path(s.guid);
    if (extOf(p) == ".cs") return fs::path(fromUtf8(p)).stem().string();
    return {};
}
// ---- Scenes ----

namespace {

bool holdsSceneExporter(const std::string& text, const GuidIndex& index) {
    if (text.find("RuntimeCode.PSXSceneExporter") != std::string::npos) return true;
    if (text.find("3efc1583a56e9024f8d08551ddfbea56") != std::string::npos) return true;
    for (const auto& [g, p] : index.paths)
        if (p.ends_with("/PSXSceneExporter.cs") && text.find(g) != std::string::npos) return true;
    return false;
}

}  // namespace

std::vector<SceneEntry> listScenes(const fs::path& unityProject, const GuidIndex& index) {
    std::vector<SceneEntry> all;
    std::error_code ec;
    const fs::path assets = unityProject / "Assets";
    if (fs::is_directory(assets, ec))
        for (fs::recursive_directory_iterator it(assets, fs::directory_options::skip_permission_denied, ec), end;
             it != end; it.increment(ec)) {
            if (ec) break;
            if (it->path().extension() != ".unity" || !it->is_regular_file(ec)) continue;
            SceneEntry e;
            e.name = it->path().stem().string();
            e.path = generic(it->path().lexically_relative(unityProject));
            e.hasExporter = holdsSceneExporter(readText(it->path()), index);
            all.push_back(std::move(e));
        }
    std::sort(all.begin(), all.end(), [](const SceneEntry& a, const SceneEntry& b) {
        return a.name != b.name ? a.name < b.name : a.path < b.path;
    });
    // EditorBuildSettings' scenes first, in its order.
    std::vector<std::string> order;
    for (const YDoc& d : parseYaml(readText(unityProject / "ProjectSettings" / "EditorBuildSettings.asset")))
        for (const YNode& s : d.body["m_Scenes"].seq) order.push_back(s["path"].str());
    std::vector<SceneEntry> out;
    for (const std::string& p : order)
        for (SceneEntry& e : all)
            if (e.path == p && !e.inBuildSettings) {
                e.inBuildSettings = true;
                out.push_back(e);
            }
    for (const SceneEntry& e : all)
        if (!e.inBuildSettings) out.push_back(e);
    return out;
}

std::vector<SceneEntry> listScenes(const fs::path& unityProject) {
    return listScenes(unityProject, indexGuids(unityProject));
}

std::vector<SceneEntry> defaultScenes(const std::vector<SceneEntry>& all) {
    std::vector<SceneEntry> out;
    for (const SceneEntry& e : all)
        if (e.hasExporter) out.push_back(e);
    return out;
}

// ---- Report ----

std::string ReportItem::line() const {
    static const char* const tags[] = {"[later]", "[left out]", "[changed]", "[missing]"};
    std::string where = scene.empty() ? "project" : scene;
    if (!object.empty()) where += " / " + object;
    return std::string(tags[kind]) + " " + where + ": " + what;
}

int ImportReport::skipped() const {
    int n = 0;
    for (const ReportItem& it : items) n += it.kind != ReportItem::Changed;
    return n;
}

std::string ImportReport::summary() const {
    return "imported scenes=" + std::to_string(scenes.size()) + " objects=" + std::to_string(objects) +
           " meshes=" + std::to_string(meshes) + " scripts=" + std::to_string(scripts) +
           " textures=" + std::to_string(textures) + " skipped=" + std::to_string(skipped());
}

std::string ImportReport::text() const {
    std::string t = "Unity import report\n\n" + summary() + "\n";
    if (!error.empty()) t += "error: " + error + "\n";
    t += "\n[later]     a SplashEdit feature this import does not bring over yet\n"
         "[left out]  no psxsplash equivalent\n"
         "[changed]   brought over, but not exactly\n"
         "[missing]   a file the Unity project refers to is not there\n\n";
    for (const ReportItem& it : items) t += it.line() + "\n";
    return t;
}

}  // namespace splash::unity
