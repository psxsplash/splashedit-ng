#include <algorithm>
#include <cctype>
#include <chrono>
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
#include "project_file.hh"

namespace editor {

namespace fs = std::filesystem;
using namespace assets::detail;

namespace {

// Calls fn(field, objectNames, objectPath, value) on every asset path field of
// `scene` (const or not), in a fixed order. The one list both the reference
// scan and the reference update walk, so neither misses a field.
template <class SceneT, class Fn>
void visitObjectPaths(SceneT& o, const std::string& names, std::vector<int>& path, Fn& fn) {
    // An instance refers to its prefab; what it shows is the prefab file's
    // own references (the prefab file is scanned as one).
    if (!o.prefab.empty()) {
        fn("Prefab", names, path, o.prefab);
        return;
    }
    if (o.mesh) {
        fn("Mesh", names, path, o.mesh->mesh);
        for (auto& m : o.mesh->materials) {
            fn("Texture", names, path, m.texture);
            fn("Shine", names, path, m.shine.texture);
        }
        for (auto& l : o.mesh->lods) fn("Level of detail", names, path, l.mesh);
    }
    if (o.skin) {
        for (auto& c : o.skin->clips) fn("Skin clip", names, path, c);
        for (auto& c : o.skin->clipSources) fn("Skin clip source", names, path, c);
    }
    if (o.script) fn("Script", names, path, o.script->lua);
    if (o.trigger) fn("Trigger script", names, path, o.trigger->lua);
    if (o.audio) fn("Audio clip", names, path, o.audio->clip);
    if (o.decal) fn("Decal texture", names, path, o.decal->texture);
    for (size_t i = 0; i < o.children.size(); ++i) {
        path.push_back(static_cast<int>(i));
        visitObjectPaths(o.children[i], names + "/" + o.children[i].name, path, fn);
        path.pop_back();
    }
}

template <class SceneT, class Fn>
void visitScenePaths(SceneT& scene, Fn fn) {
    std::vector<int> none;
    fn("Scene script", std::string(), none, scene.settings.script);
    for (auto& icon : scene.settings.memCard.icons) fn("Memory card icon", std::string(), none, icon);
    for (auto& f : scene.fonts) {
        fn("UI font", std::string(), none, f.source);
        fn("UI font", std::string(), none, f.bitmap);
    }
    for (auto& s : scene.spriteSheets) fn("Sprite sheet", s.name, none, s.texture);
    for (auto& c : scene.canvases)
        for (auto& e : c.elements) fn("UI image", c.name + "/" + e.name, none, e.texture);
    std::vector<int> path;
    for (size_t i = 0; i < scene.objects.size(); ++i) {
        path.assign(1, static_cast<int>(i));
        visitObjectPaths(scene.objects[i], scene.objects[i].name, path, fn);
    }
}

}  // namespace

namespace assets::detail {

// A file whose references are scanned and rewritten: a scene, or a prefab
// read as a scene holding its root alone.
bool refersToAssets(AssetType t) { return t == AssetType::Scene || t == AssetType::Prefab; }

splash::Scene loadReferrer(const fs::path& file, AssetType t, splash::ExtraKeys* prefabExtra) {
    if (t != AssetType::Prefab) return splash::loadScene(file);
    splash::Prefab p = splash::loadPrefab(file);
    if (prefabExtra) *prefabExtra = p.extra;
    splash::Scene s;
    s.objects.push_back(std::move(p.root));
    return s;
}

void saveReferrer(const splash::Scene& s, const fs::path& file, AssetType t, const splash::ExtraKeys& prefabExtra) {
    if (t != AssetType::Prefab) return splash::saveScene(s, file);
    splash::savePrefab({s.objects.at(0), prefabExtra}, file);
}

}  // namespace assets::detail

std::vector<AssetRef> sceneReferences(const splash::Scene& scene, const std::string& sceneFile) {
    std::vector<AssetRef> out;
    visitScenePaths(scene, [&](const char* field, const std::string& names, const std::vector<int>& path,
                               const std::string& asset) {
        if (!asset.empty()) out.push_back({sceneFile, names, field, normal(asset), path});
    });
    return out;
}

std::string movedPath(const std::string& p, const std::vector<std::pair<std::string, std::string>>& moves) {
    if (p.empty()) return p;
    const std::string n = normal(p);
    for (const auto& [from, to] : moves) {
        if (n == from) return to;
        if (startsWith(n, from + "/")) return to + n.substr(from.size());
    }
    return p;
}

int updateReferences(splash::Scene& scene, const std::vector<std::pair<std::string, std::string>>& moves,
                     std::vector<std::string>* changed) {
    int n = 0;
    visitScenePaths(scene, [&](const char*, const std::string&, const std::vector<int>&, std::string& asset) {
        const std::string to = movedPath(asset, moves);
        if (to == asset) return;
        if (changed) {
            changed->push_back(normal(asset));
            changed->push_back(to);
        }
        asset = to;
        ++n;
    });
    return n;
}

void AssetReferences::update(const AssetIndex& index, const splash::Scene& open, const std::string& openFile,
                             unsigned openRevision) {
    bool changed = false;
    const std::string of = normal(openFile);
    if (openRevision != m_openRevision || of != m_openFile) {
        m_open = sceneReferences(open, of);
        m_openRevision = openRevision;
        m_openFile = of;
        changed = true;
    }
    // The fonts the project shares, whether or not a scene has them: looked at
    // every second, read again when the project file changed.
    if (const auto now = std::chrono::steady_clock::now();
        index.project() != m_projectOf || now - m_projectAt > std::chrono::seconds(1)) {
        m_projectOf = index.project();
        m_projectAt = now;
        std::error_code ec;
        const fs::path file = splash::findProjectFile(m_projectOf);
        const std::string name = utf8(file.filename());
        Cached c;
        if (!file.empty()) c.mtime = fs::last_write_time(file, ec);
        auto it = m_other.find(m_projectName);
        if (name != m_projectName || (!name.empty() && (it == m_other.end() || it->second.mtime != c.mtime))) {
            if (it != m_other.end()) m_other.erase(it);
            m_projectName = name;
            if (!name.empty()) {
                splash::Scene fonts;
                fonts.fonts = splash::readProjectFonts(m_projectOf);
                c.refs = sceneReferences(fonts, name);
                m_other[name] = std::move(c);
            }
            changed = true;
        }
    }
    if (index.generation() != m_indexGeneration || changed) {
        m_indexGeneration = index.generation();
        std::set<std::string> seen;
        for (const AssetEntry& e : index.entries()) {
            if (!refersToAssets(e.type) || e.path == m_openFile) continue;
            seen.insert(e.path);
            auto it = m_other.find(e.path);
            if (it != m_other.end() && it->second.mtime == e.mtime) continue;
            Cached c;
            c.mtime = e.mtime;
            try {
                c.refs = sceneReferences(loadReferrer(index.project() / fromUtf8(e.path), e.type), e.path);
                m_unreadable.erase(e.path);
            } catch (const std::exception& ex) {
                m_unreadable[e.path] = ex.what();
            }
            m_other[e.path] = std::move(c);
            changed = true;
        }
        seen.insert(m_projectName);
        for (auto it = m_other.begin(); it != m_other.end();) {
            if (seen.count(it->first)) {
                ++it;
                continue;
            }
            m_unreadable.erase(it->first);
            it = m_other.erase(it);
            changed = true;
        }
    }
    if (!changed) return;
    m_byAsset.clear();
    for (const AssetRef& r : m_open) m_byAsset.emplace(r.asset, &r);
    for (const auto& [file, c] : m_other)
        for (const AssetRef& r : c.refs) m_byAsset.emplace(r.asset, &r);
}

std::vector<AssetRef> AssetReferences::to(const AssetIndex& index, const std::string& asset) const {
    std::vector<AssetRef> out;
    const AssetEntry* e = index.find(asset);
    auto exact = [&](const std::string& p) {
        auto [lo, hi] = m_byAsset.equal_range(p);
        for (auto it = lo; it != hi; ++it) out.push_back(*it->second);
    };
    if (e && e->type == AssetType::Folder) {
        for (auto it = m_byAsset.lower_bound(asset + "/"); it != m_byAsset.end() && startsWith(it->first, asset + "/");
             ++it)
            out.push_back(*it->second);
        return out;
    }
    exact(asset);
    if (e && e->type == AssetType::Model)
        for (const std::string& o : modelOutputs(index, asset)) exact(o);
    return out;
}

std::vector<std::string> modelOutputs(const AssetIndex& index, const std::string& model) {
    std::vector<std::string> out;
    for (const AssetEntry& e : index.entries())
        if (e.madeBy == model) out.push_back(e.path);
    return out;
}

}  // namespace editor
