#include <algorithm>
#include <cmath>
#include <exception>
#include <functional>
#include <optional>
#include <system_error>
#include <unordered_set>

#include "audio.hh"
#include "editor/catalog.hh"
#include "editor/document.hh"
#include "editor/document/internal.hh"
#include "terrain.hh"
#include "texture.hh"

namespace fs = std::filesystem;

namespace editor {

using namespace document_detail;

// --- prefabs ---

bool Document::inInstance(const ObjectPath& path) const {
    for (size_t k = 1; k < path.size(); ++k) {
        const splash::Object* a = object(ObjectPath(path.begin(), path.begin() + static_cast<std::ptrdiff_t>(k)));
        if (a && !a->prefab.empty()) return true;
    }
    return false;
}

std::optional<ObjectPath> Document::instanceRoot(const ObjectPath& path) const {
    for (size_t k = 1; k <= path.size(); ++k) {
        const ObjectPath p(path.begin(), path.begin() + static_cast<std::ptrdiff_t>(k));
        const splash::Object* a = object(p);
        if (!a) return std::nullopt;
        if (!a->prefab.empty()) return p;
    }
    return std::nullopt;
}

namespace {

bool hasInstance(const std::vector<splash::Object>& objs) {
    for (const splash::Object& o : objs)
        if (!o.prefab.empty() || hasInstance(o.children)) return true;
    return false;
}

// Some instance in `o` (itself included) links to `key`.
bool usesPrefab(const splash::Object& o, const std::string& key) {
    if (!o.prefab.empty() && fs::path(o.prefab).lexically_normal() == fs::path(key).lexically_normal()) return true;
    for (const splash::Object& c : o.children)
        if (usesPrefab(c, key)) return true;
    return false;
}

// A file name made of `name`: characters a file name cannot hold become '_'.
std::string fileStem(const std::string& name) {
    std::string s;
    for (char c : name)
        s += std::string("/\\:*?\"<>|").find(c) != std::string::npos || static_cast<unsigned char>(c) < 32 ? '_' : c;
    while (!s.empty() && (s.back() == ' ' || s.back() == '.')) s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    return s.empty() ? std::string("Prefab") : s;
}

}  // namespace

void Document::refill() {
    if (hasInstance(m_scene.objects)) resolvePrefabs();
}

std::vector<std::string> Document::resolvePrefabs() {
    m_prefabErrors = splash::resolvePrefabs(m_scene, m_project);
    // Terrain grids the scene (or prefab content) brought in without them.
    m_terrainErrors = splash::loadTerrains(m_scene, m_project);
    // A selection inside content that changed shape moves to its instance.
    for (std::optional<ObjectPath> p : {m_selection, m_pinned}) {
        if (!p || object(*p)) continue;
        std::optional<ObjectPath> up = *p;
        while (up && !up->empty() && !object(*up)) up->pop_back();
        if (up && up->empty()) up.reset();
        if (p == m_selection) m_selection = up;
        if (p == m_pinned) m_pinned = up;
    }
    // The rest of the selection: what no longer resolves leaves it.
    if (!m_more.empty()) selectMany(m_selection, m_more);
    recount();
    for (const splash::Object& o : m_scene.objects) cacheAssets(o);
    ++m_revision;
    return m_prefabErrors;
}

std::string Document::createPrefab(const ObjectPath& path, std::string* error) {
    const splash::Object* o = object(path);
    auto failed = [&](const std::string& why) {
        if (error) *error = why;
        return std::string();
    };
    if (!o) return failed("there is no such object");
    if (inInstance(path)) return failed("it is part of a prefab: open that prefab to change it");
    if (!o->prefab.empty()) return failed("it is already an instance of " + o->prefab);
    if (m_project.empty()) return failed("the scene has no project folder");
    const std::string stem = fileStem(o->name);
    std::error_code ec;
    fs::create_directories(m_project / "prefabs", ec);
    std::string rel;
    for (int n = 1;; ++n) {
        rel = "prefabs/" + stem + (n == 1 ? std::string() : " (" + std::to_string(n) + ")") + ".prefab";
        if (!fs::exists(m_project / fs::path(rel), ec)) break;
    }
    // The root keeps where it is in the world: that is the frame its agent
    // waypoints (world positions) are in. Instances override it anyway.
    splash::Prefab p;
    p.root = *o;
    const World w = worldOf(*this, path);
    p.root.transform = {w.pos, w.rot, w.scale};
    try {
        splash::savePrefab(p, m_project / fs::path(rel));
    } catch (const std::exception& e) {
        return failed(e.what());
    }
    splash::Object inst = *o;
    inst.prefab = rel;
    inst.prefabResolved = true;
    replaceTrees({{path, std::move(inst)}});
    resolvePrefabs();
    return rel;
}

bool Document::insertPrefab(const ObjectPath& at, const std::string& prefab, splash::Vec3 position,
                            std::string* error) {
    auto failed = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    if (at.empty()) return failed("there is nowhere to put it");
    splash::Prefab p;
    try {
        p = splash::loadPrefab(m_project / fs::path(prefab));
    } catch (const std::exception& e) {
        return failed(e.what());
    }
    // In prefab mode, a prefab that holds the one being edited (or one
    // further out) would hold itself once saved.
    for (const Document* d = this; d && d->m_outer; d = d->m_outer.get()) {
        splash::Scene probe;
        probe.objects.push_back(p.root);
        probe.objects.back().prefab = prefab;
        splash::resolvePrefabs(probe, m_project);
        if (usesPrefab(probe.objects[0], d->m_prefabFile)) return failed("a prefab cannot contain itself");
    }
    ObjectPath to = at;
    if (prefabRootLevel({}) && to.size() == 1 && !m_scene.objects.empty())
        to = {0, static_cast<int>(m_scene.objects[0].children.size())};
    const ObjectPath parentPath(to.begin(), to.end() - 1);
    const std::vector<splash::Object>* siblings = childrenMut(parentPath);
    if (!siblings) return failed("there is nowhere to put it");
    splash::Object inst;
    inst.name = uniqueName(fs::path(prefab).stem().string(), *siblings);
    inst.prefab = prefab;
    inst.transform.position = position;
    if (!insertObject(to, std::move(inst))) return failed("a prefab's content cannot hold other objects");
    resolvePrefabs();
    return true;
}

bool Document::unpackPrefab(const ObjectPath& path) {
    const splash::Object* o = object(path);
    if (!o || o->prefab.empty() || !o->prefabResolved || inInstance(path)) return false;
    splash::Object plain = *o;
    plain.prefab.clear();
    plain.prefabResolved = false;
    // Its terrains become the scene's own: a file each, apart from the prefab's.
    // (The instance itself is still in the scene, so every one counts as shared.)
    std::vector<std::string> taken;
    giveTerrainsOwnFiles(plain, taken);
    return replaceTrees({{path, std::move(plain)}}) == 1;
}

std::optional<std::string> Document::openPrefab(const std::string& prefab) {
    for (const Document* d = this; d && d->m_outer; d = d->m_outer.get())
        if (fs::path(d->m_prefabFile).lexically_normal() == fs::path(prefab).lexically_normal())
            return std::string(prefab + " is already open");
    splash::Prefab p;
    try {
        p = splash::loadPrefab(m_project / fs::path(prefab));
    } catch (const std::exception& e) {
        return std::string(e.what());
    }
    auto outer = std::make_unique<Document>(std::move(*this));
    *this = Document();
    m_project = outer->m_project;
    m_importWarnings = outer->m_importWarnings;
    m_projectFiles = outer->m_projectFiles;
    m_sceneFile = fs::path(prefab);
    m_stem = m_sceneFile.stem().string();
    m_prefabFile = prefab;
    m_prefabExtra = p.extra;
    m_loadId = outer->m_loadId + 1;
    m_revision = outer->m_revision + 1;
    m_assetsId = outer->m_assetsId + 1;
    m_outer = std::move(outer);
    m_scene.objects.push_back(std::move(p.root));
    m_selection = ObjectPath{0};
    resolvePrefabs();
    return std::nullopt;
}

bool Document::closePrefab() {
    if (!m_outer) return false;
    const unsigned load = m_loadId, rev = m_revision, assets = m_assetsId;
    std::map<std::string, std::vector<std::string>> warnings = std::move(m_importWarnings);
    std::unique_ptr<Document> outer = std::move(m_outer);
    *this = std::move(*outer);
    m_importWarnings = std::move(warnings);
    m_loadId = std::max(load, m_loadId) + 1;
    m_revision = std::max(rev, m_revision) + 1;
    m_assetsId = std::max(assets, m_assetsId) + 1;
    // The cached asset facts may be stale (the prefab mode refreshed some).
    m_meshes.clear();
    m_textures.clear();
    m_audio.clear();
    m_files.clear();
    resolvePrefabs();
    return true;
}

}  // namespace editor
