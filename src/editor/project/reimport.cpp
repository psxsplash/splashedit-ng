#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <exception>
#include <fstream>
#include <iterator>
#include <mutex>
#include <nlohmann/json.hpp>
#include <set>
#include <system_error>

#include "blocks.hh"
#include "editor/catalog.hh"
#include "editor/project.hh"
#include "editor/project/internal.hh"
#include "editor/skin_clips.hh"
#include "scene.hh"

namespace fs = std::filesystem;

namespace editor {

using namespace project_detail;

static bool sameMaterials(const std::vector<splash::Material>& a, const std::vector<splash::Material>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].texture != b[i].texture || a[i].color != b[i].color) return false;
    return true;
}
static bool sameTransform(const splash::Transform& a, const splash::Transform& b) {
    return a.position == b.position && a.scale == b.scale && a.rotation.x == b.rotation.x &&
           a.rotation.y == b.rotation.y && a.rotation.z == b.rotation.z && a.rotation.w == b.rotation.w;
}

namespace {

// Brings the scene's objects in line with a model imported again.
struct Resync {
    const splash::ImportedModel& model;
    const splash::ImportSettings& settings;
    std::string nodePrefix;  // the outputs' folder, ending in '/'
    fs::path project;        // set: skins' clip sources are imported again too
    std::vector<std::string> problems;
    std::vector<std::string> lodsGone;  // objects whose levels of detail had the old mesh's origin
    bool toMerged = false, toTree = false;
    std::map<std::string, size_t> nodeOfMesh;
    std::vector<std::vector<size_t>> childNodes;  // per node; the last entry holds the top-level nodes

    Resync(const splash::ImportedModel& m, const splash::ImportSettings& s, std::string prefix)
        : model(m), settings(s), nodePrefix(std::move(prefix)) {
        childNodes.assign(model.nodes.size() + 1, {});
        for (size_t i = 0; i < model.nodes.size(); ++i) {
            const int p = model.nodes[i].parent;
            childNodes[p < 0 ? model.nodes.size() : static_cast<size_t>(p)].push_back(i);
            if (!model.nodes[i].mesh.empty()) nodeOfMesh[model.nodes[i].mesh] = i;
        }
    }

    // The children of `o` standing for `nodes`, matched by name in order;
    // nothing when one is missing.
    std::optional<std::vector<size_t>> match(const splash::Object& o, const std::vector<size_t>& nodes) const {
        std::vector<size_t> found;
        size_t from = 0;
        for (size_t n : nodes) {
            size_t k = from;
            while (k < o.children.size() && o.children[k].name != model.nodes[n].name) ++k;
            if (k == o.children.size()) return std::nullopt;
            found.push_back(k);
            from = k + 1;
        }
        return found;
    }
    bool drawsNodeMesh(const splash::Object& o) const {
        if (o.mesh && o.mesh->mesh != model.mesh && o.mesh->mesh.rfind(nodePrefix, 0) == 0) return true;
        for (const splash::Object& c : o.children)
            if (drawsNodeMesh(c)) return true;
        return false;
    }
    // The top object of an instance of the node tree: its children are the
    // model's top-level nodes and something below draws a node mesh.
    std::optional<std::vector<size_t>> instanceTop(const splash::Object& o) const {
        if (model.nodes.size() <= 1 || (o.mesh && o.mesh->mesh == model.mesh)) return std::nullopt;
        auto m = match(o, childNodes.back());
        if (!m) return std::nullopt;
        for (size_t k : *m)
            if (drawsNodeMesh(o.children[k])) return m;
        return std::nullopt;
    }
    bool setMaterials(splash::MeshComponent& m, const std::vector<splash::Material>& mats) {
        if (sameMaterials(m.materials, mats)) return false;
        // What the model has no word on stays as it was set here.
        std::vector<splash::Material> next = mats;
        for (size_t i = 0; i < std::min(next.size(), m.materials.size()); ++i) {
            const splash::Material& was = m.materials[i];
            next[i].shine = was.shine;
            next[i].bitDepth = was.bitDepth;
            next[i].paletteGroup = was.paletteGroup;
            next[i].blend = was.blend;
        }
        m.materials = std::move(next);
        return true;
    }
    // The skin of an object drawing a skinned mesh of the model: the model's
    // clips (those in its outputs' folder) swapped for the new ones, others
    // kept after them, and the clips of its clip sources (under
    // its clips/) imported again with the model's settings now.
    // An object without a skin is left without one, so a skin taken off stays
    // off and the mesh draws in its rest pose.
    bool syncSkin(splash::Object& o, bool skinned) {
        if (!skinned || !o.skin) return false;
        std::optional<splash::SkinComponent> fresh = modelSkin(model);
        if (!fresh) return false;
        splash::SkinComponent next = *o.skin;
        next.clips = fresh->clips;
        const std::string sourced = nodePrefix + "clips/";
        for (const std::string& c : o.skin->clips)
            if ((c.rfind(nodePrefix, 0) != 0 || c.rfind(sourced, 0) == 0) &&
                next.clips.size() < size_t(splash::kSkinMaxClips))
                next.clips.push_back(c);
        if (!project.empty() && o.mesh) refreshSkinSources(project, o.mesh->mesh, next, &problems);
        if (next.clips == o.skin->clips) return false;
        o.skin->clips = std::move(next.clips);
        return true;
    }
    // An object made from node `n`: transform, mesh and materials, then its
    // children by name.
    bool syncNode(splash::Object& o, size_t n) {
        const splash::ImportedNode& node = model.nodes[n];
        bool changed = false;
        if (!sameTransform(o.transform, node.transform)) o.transform = node.transform, changed = true;
        if (!node.mesh.empty()) {
            if (!o.mesh) o.mesh = modelMesh(node.mesh, node.materials, settings), changed = true;
            if (o.mesh->mesh != node.mesh) o.mesh->mesh = node.mesh, changed = true;
            changed |= setMaterials(*o.mesh, node.materials);
            changed |= syncSkin(o, node.skinned);
        }
        std::vector<bool> matched(o.children.size());
        if (auto m = match(o, childNodes[n]))
            for (size_t i = 0; i < m->size(); ++i) {
                changed |= syncNode(o.children[(*m)[i]], childNodes[n][i]);
                matched[(*m)[i]] = true;
            }
        for (size_t k = 0; k < o.children.size(); ++k)
            if (!matched[k]) changed |= walk(o.children[k]);
        return changed;
    }
    // An object of a model of one node (soleNode) swapped to the node's mesh
    // (`toNode`) or back to the baked mesh, its transform and its children's
    // changed so that nothing moves. False, the object untouched, when a
    // transform for that does not exist (a scale that would shear).
    // The node mesh's place in the baked mesh's space: the node's transform,
    // which carries the node mesh's pivot already, less the baked mesh's own
    // pivot (settings.pivots), which the import took off its positions.
    splash::Transform inBaked(const splash::ImportedNode& node) const {
        splash::Transform t = node.transform;
        auto it = settings.pivots.find(model.mesh);
        if (it != settings.pivots.end() && !model.skinned) t.position = t.position - it->second;
        return t;
    }
    bool repivot(splash::Object& o, const splash::ImportedNode& node, bool toNode) {
        const splash::Transform rel = inBaked(node);
        std::optional<splash::Transform> self = toNode ? composed(o.transform, rel) : uncomposed(o.transform, rel);
        if (!self) return false;
        // Children keep their places: the change undone under them.
        std::optional<splash::Transform> back;
        if (!o.children.empty()) back = toNode ? inverted(rel) : std::optional<splash::Transform>(rel);
        std::vector<splash::Transform> kids;
        for (const splash::Object& c : o.children) {
            std::optional<splash::Transform> t = back ? composed(*back, c.transform) : std::nullopt;
            if (!t) return false;
            kids.push_back(*t);
        }
        o.transform = *self;
        for (size_t i = 0; i < kids.size(); ++i) o.children[i].transform = kids[i];
        o.mesh->mesh = toNode ? node.mesh : model.mesh;
        if (!o.mesh->lods.empty()) {
            o.mesh->lods.clear();
            lodsGone.push_back(o.name);
        }
        setMaterials(*o.mesh, toNode ? node.materials : model.materials);
        return true;
    }
    bool walk(splash::Object& o) {
        bool changed = false;
        std::vector<bool> handled(o.children.size());
        if (auto top = instanceTop(o)) {
            if (toMerged) {
                for (auto k = top->rbegin(); k != top->rend(); ++k)
                    o.children.erase(o.children.begin() + static_cast<std::ptrdiff_t>(*k));
                o.mesh = modelMesh(model.mesh, model.materials, settings);
                if (model.skinned && !o.skin) o.skin = modelSkin(model);
                handled.assign(o.children.size(), false);
                changed = true;
            } else {
                for (size_t i = 0; i < top->size(); ++i) {
                    changed |= syncNode(o.children[(*top)[i]], childNodes.back()[i]);
                    handled[(*top)[i]] = true;
                }
            }
        } else if (o.mesh && o.mesh->mesh == model.mesh && toTree && soleNode(model) &&
                   repivot(o, *soleNode(model), true)) {
            changed = true;
        } else if (o.mesh && o.mesh->mesh == model.mesh) {
            if (toTree && model.nodes.size() > 1) {
                o.mesh.reset();
                o.skin.reset();  // a skin cannot exist without its mesh
                std::vector<splash::Object> made = nodeObjects(model, settings);
                o.children.insert(o.children.begin(), std::make_move_iterator(made.begin()),
                                  std::make_move_iterator(made.end()));
                handled.assign(o.children.size(), false);
                for (size_t i = 0; i < made.size(); ++i) handled[i] = true;
                changed = true;
            } else {
                changed |= setMaterials(*o.mesh, model.materials);
                changed |= syncSkin(o, model.skinned);
            }
        } else if (o.mesh && toMerged && soleNode(model) && o.mesh->mesh == soleNode(model)->mesh &&
                   repivot(o, *soleNode(model), false)) {
            changed = true;
        } else if (o.mesh) {
            auto it = nodeOfMesh.find(o.mesh->mesh);
            if (it != nodeOfMesh.end()) {
                changed |= setMaterials(*o.mesh, model.nodes[it->second].materials);
                changed |= syncSkin(o, model.nodes[it->second].skinned);
            }
        }
        for (size_t k = 0; k < o.children.size(); ++k)
            if (!handled[k]) changed |= walk(o.children[k]);
        return changed;
    }
};

}  // namespace

fs::path modelSource(const Document& doc, const fs::path& model) {
    const fs::path file = model.is_absolute() ? model : doc.projectRoot() / model;
    std::error_code ec;
    try {
        const splash::ImportSettings settings = splash::loadImportSettings(file);
        if (!settings.source.empty() && fs::is_regular_file(fromUtf8(settings.source), ec))
            return fromUtf8(settings.source);
    } catch (const std::exception&) {
    }
    return file;
}

Reimported applyReimport(Document& doc, StagedModel& s, std::optional<bool> wasMerged) {
    Reimported r;
    Discard discard{s};
    if (std::string e = stagedError(doc, s); !e.empty()) {
        r.error = e;
        return r;
    }
    if (std::string e = commitStaged(s); !e.empty()) {
        r.error = e;
        return r;
    }
    r.model = std::move(s.model);
    const fs::path& file = s.file;
    const splash::ImportSettings& settings = s.settings;
    doc.refreshAssets(writtenFiles(r.model));
    // The count before simplifying, for the inspector's Triangles row: into
    // the sidecar as it is now, unless its target changed while this ran.
    if (settings.targetTriangles > 0 && settings.sourceTriangles != r.model.sourceTriangles) {
        try {
            splash::ImportSettings now = splash::loadImportSettings(file);
            if (now.targetTriangles == settings.targetTriangles) {
                now.sourceTriangles = r.model.sourceTriangles;
                splash::saveImportSettings(file, now);
            }
        } catch (const std::exception& e) {
            r.model.warnings.push_back(std::string("the import settings were not saved: ") + e.what());
        }
    }

    Resync sync(r.model, settings, splash::importOutputs(settings, file).folder);
    sync.project = s.project;
    sync.toMerged = wasMerged && !*wasMerged && settings.mergeMeshes;
    sync.toTree = wasMerged && *wasMerged && !settings.mergeMeshes;
    std::vector<std::pair<ObjectPath, splash::Object>> trees;
    for (size_t i = 0; i < doc.scene().objects.size(); ++i) {
        splash::Object copy = doc.scene().objects[i];
        if (sync.walk(copy)) trees.push_back({ObjectPath{int(i)}, std::move(copy)});
    }
    r.objects = doc.replaceTrees(std::move(trees));
    for (const std::string& o : sync.lodsGone)
        r.model.warnings.push_back(
            o + ": its levels of detail were made for the mesh it had before and are removed: make them again");
    for (const std::string& p : sync.problems)
        r.model.warnings.push_back("clips from another file were not imported again: " + p);
    // Clip sources' clips rewritten in place: what shows them reads them again.
    std::vector<std::string> clips;
    for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
        if (fo.object->skin && !fo.object->skin->clipSources.empty())
            clips.insert(clips.end(), fo.object->skin->clips.begin(), fo.object->skin->clips.end());
    if (!clips.empty()) doc.refreshAssets(clips);
    doc.setImportWarnings(file, r.model.warnings);
    return r;
}

Reimported reimportModel(Document& doc, const fs::path& model, std::optional<bool> wasMerged,
                         const fs::path& converted) {
    StagedModel s = stageReimport(doc, model, converted);
    buildStaged(s);
    return applyReimport(doc, s, wasMerged);
}

}  // namespace editor
