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

namespace project_detail {

// A mesh component for an object made from a model.
splash::MeshComponent modelMesh(const std::string& mesh, const std::vector<splash::Material>& materials,
                                const splash::ImportSettings& settings) {
    splash::MeshComponent m;
    m.mesh = mesh;
    m.materials = materials;
    m.bitDepth = settings.bitDepth;
    m.dynamicLighting = settings.lighting;
    return m;
}

// A skin component playing the model's clips, the first 32; none when the
// model has no clips, since psxsplash never draws a skinned mesh without one.
std::optional<splash::SkinComponent> modelSkin(const splash::ImportedModel& model) {
    if (model.clips.empty()) return std::nullopt;
    splash::SkinComponent s;
    s.clips.assign(model.clips.begin(), model.clips.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(
                                                                  model.clips.size(), size_t(splash::kSkinMaxClips))));
    return s;
}

// An object per node, each holding its children: the model's top-level nodes
// in file order.
std::vector<splash::Object> nodeObjects(const splash::ImportedModel& model, const splash::ImportSettings& settings) {
    std::vector<splash::Object> objs(model.nodes.size());
    for (size_t i = 0; i < objs.size(); ++i) {
        const splash::ImportedNode& n = model.nodes[i];
        objs[i].name = n.name;
        objs[i].transform = n.transform;
        if (!n.mesh.empty()) objs[i].mesh = modelMesh(n.mesh, n.materials, settings);
        if (!n.mesh.empty() && n.skinned) objs[i].skin = modelSkin(model);
    }
    // Parents come before their children, so walking backwards finishes every
    // object's subtree before it moves into its parent (at the front, which
    // keeps the file's order).
    for (size_t i = objs.size(); i-- > 0;) {
        const int p = model.nodes[i].parent;
        if (p >= 0 && static_cast<size_t>(p) < i)
            objs[static_cast<size_t>(p)].children.insert(objs[static_cast<size_t>(p)].children.begin(),
                                                         std::move(objs[i]));
    }
    std::vector<splash::Object> top;
    for (size_t i = 0; i < objs.size(); ++i) {
        const int p = model.nodes[i].parent;
        if (p < 0 || static_cast<size_t>(p) >= i) top.push_back(std::move(objs[i]));
    }
    return top;
}

// Transforms composed the way flatten() puts a child under its parent. That
// equals the product of their matrices, which is what the baked mesh holds,
// when the first's scale is uniform or the second is not turned; otherwise
// (shear) there is no transform for it and these give nothing.
static bool uniformScale(splash::Vec3 s) {
    const float hi = std::max({std::fabs(s.x), std::fabs(s.y), std::fabs(s.z)});
    return std::max({std::fabs(s.x - s.y), std::fabs(s.y - s.z), std::fabs(s.x - s.z)}) <= 1e-5f * hi;
}
static bool unturned(splash::Quat q) {
    return std::fabs(q.x) <= 1e-6f && std::fabs(q.y) <= 1e-6f && std::fabs(q.z) <= 1e-6f;
}
static splash::Quat mulQuat(splash::Quat a, splash::Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y + a.y * b.w + a.z * b.x - a.x * b.z,
            a.w * b.z + a.z * b.w + a.x * b.y - a.y * b.x, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
static bool noZeroScale(splash::Vec3 s) { return s.x != 0 && s.y != 0 && s.z != 0; }
// b under a: the transform of an object with b inside one with a.
std::optional<splash::Transform> composed(const splash::Transform& a, const splash::Transform& b) {
    if (!uniformScale(a.scale) && !unturned(b.rotation)) return std::nullopt;
    splash::Transform t;
    t.position = splash::Mat34::trs(a.position, a.rotation, a.scale).point(b.position);
    t.rotation = mulQuat(a.rotation, b.rotation);
    t.scale = splash::scale(a.scale, b.scale);
    return t;
}
// The transform x with composed(x, b) == a.
std::optional<splash::Transform> uncomposed(const splash::Transform& a, const splash::Transform& b) {
    if (!noZeroScale(b.scale)) return std::nullopt;
    splash::Transform x;
    x.scale = {a.scale.x / b.scale.x, a.scale.y / b.scale.y, a.scale.z / b.scale.z};
    if (!uniformScale(x.scale) && !unturned(b.rotation)) return std::nullopt;
    x.rotation = mulQuat(a.rotation, {-b.rotation.x, -b.rotation.y, -b.rotation.z, b.rotation.w});
    x.position = a.position - splash::rotate(x.rotation, splash::scale(x.scale, b.position));
    return x;
}
std::optional<splash::Transform> inverted(const splash::Transform& t) { return uncomposed(splash::Transform{}, t); }
static bool identity(const splash::Transform& t) {
    return t.position == splash::Vec3{} && unturned(t.rotation) && t.rotation.w > 0 && t.scale == splash::Vec3{1, 1, 1};
}

// The node an unmerged model of one node draws, so the object's pivot is the
// node's: its mesh in its own space and its transform. Only a mesh that is
// not skinned and is moved, turned or scaled; otherwise the baked mesh is the
// same thing.
const splash::ImportedNode* soleNode(const splash::ImportedModel& model) {
    if (model.nodes.size() != 1 || model.skinned) return nullptr;
    const splash::ImportedNode& n = model.nodes[0];
    if (n.mesh.empty() || n.skinned || identity(n.transform)) return nullptr;
    return &n;
}

}  // namespace project_detail

splash::Object modelObject(const splash::ImportedModel& model, const std::string& name,
                           const splash::ImportSettings& settings) {
    splash::Object root;
    root.name = name;
    if (const splash::ImportedNode* n = settings.mergeMeshes ? nullptr : soleNode(model)) {
        root.transform = n->transform;
        root.mesh = modelMesh(n->mesh, n->materials, settings);
        return root;
    }
    if (model.nodes.size() <= 1 || settings.mergeMeshes) {
        root.mesh = modelMesh(model.mesh, model.materials, settings);
        if (model.skinned) root.skin = modelSkin(model);
        return root;
    }
    root.children = nodeObjects(model, settings);
    return root;
}

namespace project_detail {

// Every file an import wrote, project-relative.
std::vector<std::string> writtenFiles(const splash::ImportedModel& m) {
    std::vector<std::string> written = m.textures;
    written.push_back(m.mesh);
    for (const splash::ImportedNode& n : m.nodes)
        if (!n.mesh.empty()) written.push_back(n.mesh);
    written.insert(written.end(), m.clips.begin(), m.clips.end());
    return written;
}

// Whether an import has written where importing `copy` with `settings` would:
// its baked mesh or its node folder is there.
static bool outputsAt(const fs::path& project, const fs::path& copy, const splash::ImportSettings& settings) {
    std::error_code ec;
    const splash::ImportOutputs o = splash::importOutputs(settings, copy);
    return fs::exists(project / fromUtf8(o.mesh), ec) ||
           fs::exists(project / fromUtf8(o.folder.substr(0, o.folder.size() - 1)), ec);
}

}  // namespace project_detail

StagedModel stagePlace(const Document& doc, const fs::path& file, const fs::path& converted) {
    StagedModel s;
    s.project = doc.projectRoot();
    s.file = file;
    s.read = converted.empty() ? file : converted;
    if (s.project.empty()) {
        s.error = "no project is open";
        return s;
    }
    if (!splash::canImportModel(file)) {
        s.error = utf8(file.filename()) + ": only .glb, .gltf, .fbx, .obj and .blend models can be imported";
        return s;
    }
    // Named after where the copy goes, but imported from where it was found,
    // so a .gltf's buffers and textures beside it are still at hand. The copy
    // is only made once the import worked, so a file that is not a model (or
    // an import cancelled) never lands in the project.
    const AdoptedAsset plan = adopt(s.project, file, "models", true);
    if (!plan.error.empty()) {
        s.error = plan.error;
        return s;
    }
    s.copy = s.project / fromUtf8(plan.path);
    s.adopt = plan.copied;
    std::error_code ec;
    s.inside = !s.adopt && fs::equivalent(file, s.copy, ec);
    s.hadSidecar = fs::exists(splash::importSettingsPath(s.copy), ec);
    try {
        s.settings = splash::loadImportSettings(s.copy);
    } catch (const std::exception& e) {
        s.error = e.what();
        return s;
    }
    // The first import picks its folders; one from before there were any keeps its place.
    s.firstImport = s.settings.outputs.empty() && (!s.hadSidecar || !outputsAt(s.project, s.copy, s.settings));
    if (s.firstImport) s.settings.outputs = splash::freeImportOutputs(s.project, s.copy);
    return s;
}

StagedModel stageReimport(const Document& doc, const fs::path& model, const fs::path& converted) {
    StagedModel s;
    s.reimport = true;
    s.project = doc.projectRoot();
    if (s.project.empty()) {
        s.error = "no project is open";
        return s;
    }
    s.file = s.copy = model.is_absolute() ? model : s.project / model;
    try {
        s.settings = splash::loadImportSettings(s.file);
        s.read = s.file;
        std::error_code ec;
        if (!s.settings.source.empty() && fs::is_regular_file(fromUtf8(s.settings.source), ec))
            s.read = fromUtf8(s.settings.source);
        if (!converted.empty()) s.read = converted;
    } catch (const std::exception& e) {
        s.error = e.what();
    }
    return s;
}

void buildStaged(StagedModel& s, splash::ImportProgress* progress) {
    if (!s.error.empty()) return;
    static std::atomic<unsigned> counter{0};
    std::error_code ec;
    const fs::path tmp = fs::temp_directory_path(ec);
    if (ec) {
        s.error = "no temporary folder: " + ec.message();
        return;
    }
    const auto now = static_cast<unsigned long long>(std::chrono::steady_clock::now().time_since_epoch().count());
    s.staging.reset(tmp / ("splashedit-import-" + std::to_string(now) + "-" + std::to_string(counter++)));
    fs::create_directories(s.staging.path(), ec);
    if (ec) {
        s.error = "could not create " + utf8(s.staging.path()) + ": " + ec.message();
        return;
    }
    try {
        s.model = splash::importModel(s.read, s.staging.path(), s.settings, s.copy, progress);
    } catch (const std::exception& e) {
        s.error = e.what();
    }
}

StagingFolder::StagingFolder(StagingFolder&& o) noexcept : m_path(std::move(o.m_path)) { o.m_path.clear(); }

StagingFolder& StagingFolder::operator=(StagingFolder&& o) noexcept {
    if (this != &o) {
        reset(std::move(o.m_path));
        o.m_path.clear();
    }
    return *this;
}

// The staging folders held in this process, which sweepStaleImportFolders leaves.
static std::mutex g_stagingMutex;
static std::set<fs::path> g_staging;

void StagingFolder::reset(fs::path p) {
    if (!m_path.empty()) {
        std::error_code ec;
        fs::remove_all(m_path, ec);
        std::lock_guard<std::mutex> lock(g_stagingMutex);
        g_staging.erase(m_path);
    }
    m_path = std::move(p);
    if (!m_path.empty()) {
        std::lock_guard<std::mutex> lock(g_stagingMutex);
        g_staging.insert(m_path);
    }
}

int sweepStaleImportFolders(std::chrono::seconds age, const fs::path& dir) {
    std::error_code ec;
    const fs::path tmp = dir.empty() ? fs::temp_directory_path(ec) : dir;
    if (ec || tmp.empty()) return 0;
    const auto before = fs::file_time_type::clock::now() - age;
    std::vector<fs::path> stale;
    for (fs::directory_iterator it(tmp, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e;
        const std::u8string name = it->path().filename().u8string();
        const std::u8string prefix = u8"splashedit-import-";
        if (name.size() <= prefix.size() || name.compare(0, prefix.size(), prefix) != 0) continue;
        // Only a real folder: not a file, not a link to somewhere else.
        if (it->is_symlink(e) || !it->is_directory(e)) continue;
        const fs::file_time_type written = fs::last_write_time(it->path(), e);
        if (e || written > before) continue;
        stale.push_back(it->path());
    }
    int removed = 0;
    std::lock_guard<std::mutex> lock(g_stagingMutex);
    for (const fs::path& p : stale) {
        if (g_staging.count(p)) continue;
        std::error_code e;
        if (fs::remove_all(p, e) > 0 && !e) ++removed;
    }
    return removed;
}

void discardStaged(StagedModel& s) { s.staging.reset(); }

namespace project_detail {

// Moves a built import's outputs into the project, replacing an earlier
// import's: the node folder is cleared of its meshes and clips first, as
// importModel does when it writes into the project itself.
std::string commitStaged(const StagedModel& s) {
    std::error_code ec;
    const fs::path nodeDir = s.project / fromUtf8(splash::importOutputs(s.settings, s.copy).folder);
    for (fs::directory_iterator it(nodeDir, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".mesh" || it->path().extension() == ".anim") fs::remove(it->path(), ec);
    for (const std::string& rel : writtenFiles(s.model)) {
        ec.clear();
        const fs::path from = s.staging.path() / fromUtf8(rel), to = s.project / fromUtf8(rel);
        fs::create_directories(to.parent_path(), ec);
        ec.clear();
        fs::rename(from, to, ec);
        if (!ec) continue;
        ec.clear();
        fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
        if (ec) return "could not write " + rel + ": " + ec.message();
    }
    return {};
}

std::string stagedError(const Document& doc, const StagedModel& s) {
    if (!s.error.empty()) return s.error;
    if (doc.projectRoot() != s.project) return "another project was opened";
    return {};
}

}  // namespace project_detail

// The outputs staged moved to where `outputs` (settings.outputs) puts them:
// the files in the staging folder and the paths in the model.
static std::string restage(StagedModel& s, const std::string& outputs) {
    const splash::ImportOutputs from = splash::importOutputs(s.settings, s.copy);
    s.settings.outputs = outputs;
    const splash::ImportOutputs to = splash::importOutputs(s.settings, s.copy);
    auto renamed = [&](std::string& rel) {
        if (!splash::isImportOutput(from, rel)) return;
        if (rel == from.mesh)
            rel = to.mesh;
        else if (rel.starts_with(from.folder))
            rel = to.folder + rel.substr(from.folder.size());
        else
            rel = to.textures + rel.substr(from.textures.size());
    };
    std::error_code ec;
    for (const std::string& rel : writtenFiles(s.model)) {
        std::string next = rel;
        renamed(next);
        const fs::path a = s.staging.path() / fromUtf8(rel), b = s.staging.path() / fromUtf8(next);
        fs::create_directories(b.parent_path(), ec);
        ec.clear();
        fs::rename(a, b, ec);
        if (ec) return "could not rename " + rel + ": " + ec.message();
    }
    splash::ImportedModel& m = s.model;
    renamed(m.mesh);
    for (std::string& t : m.textures) renamed(t);
    for (std::string& c : m.clips) renamed(c);
    for (splash::Material& mat : m.materials) renamed(mat.texture);
    for (splash::ImportedNode& n : m.nodes) {
        if (!n.mesh.empty()) renamed(n.mesh);
        for (splash::Material& mat : n.materials) renamed(mat.texture);
    }
    return {};
}

// For a placed model whose name was taken in models/ while it imported: the
// next free name, as adoptAsset picks one, with the file copied there.
// Returns the error, empty when it worked or there was no need.
static std::string takeFreeName(StagedModel& s, std::string& renamed) {
    std::error_code ec;
    if (!fs::exists(s.copy, ec) || sameBytes(s.file, s.copy)) return {};
    const fs::path dir = s.copy.parent_path();
    const std::string stem = utf8(s.file.stem()), ext = utf8(s.file.extension());
    fs::path copy;
    for (int n = 2;; ++n) {
        copy = dir / fromUtf8(stem + "_" + std::to_string(n) + ext);
        if (!fs::exists(copy, ec) && !fs::exists(splash::importSettingsPath(copy), ec)) break;
    }
    fs::copy_file(s.file, copy, ec);
    if (ec) return "could not copy " + utf8(s.file.filename()) + ": " + ec.message();
    s.copy = copy;
    s.adopt = false;
    s.hadSidecar = false;
    renamed = genericUtf8(copy.lexically_relative(s.project));
    return {};
}

PlacedModel applyPlace(Document& doc, StagedModel& s, const std::optional<ObjectPath>& replace, const ObjectPath& at,
                       splash::Vec3 position) {
    PlacedModel r;
    Discard discard{s};
    if (std::string e = stagedError(doc, s); !e.empty()) {
        r.error = e;
        return r;
    }
    if (s.adopt) {
        if (std::string e = takeFreeName(s, r.renamed); !e.empty()) {
            r.error = e;
            return r;
        }
    }
    if (s.adopt) {
        const AdoptedAsset adopted = adoptAsset(s.project, s.file, "models");
        if (!adopted.error.empty()) {
            r.error = adopted.error;
            return r;
        }
        if (s.project / fromUtf8(adopted.path) != s.copy) {
            std::error_code ec;
            if (adopted.copied) fs::remove(s.project / fromUtf8(adopted.path), ec);
            r.error = utf8(s.file.filename()) + ": the models folder changed while it was importing, import it again";
            return r;
        }
    }
    // Its folders were picked when it was staged: named after the file as it
    // is called now, and not ones another import has written to since.
    if (s.firstImport)
        if (const std::string free = splash::freeImportOutputs(s.project, s.copy); free != s.settings.outputs)
            if (std::string e = restage(s, free); !e.empty()) {
                r.error = e;
                return r;
            }
    if (std::string e = commitStaged(s); !e.empty()) {
        r.error = e;
        return r;
    }
    r.model = std::move(s.model);
    const fs::path& copy = s.copy;
    const fs::path& file = s.file;
    splash::ImportSettings& settings = s.settings;
    std::error_code ec;
    const std::string source = s.inside ? std::string() : utf8(fs::absolute(file, ec));
    const bool newSource = settings.targetTriangles > 0 && settings.sourceTriangles != r.model.sourceTriangles;
    if (!s.hadSidecar || s.firstImport || (!s.inside && settings.source != source) || newSource) {
        settings.source = source;
        settings.sourceTriangles = r.model.sourceTriangles;
        try {
            splash::saveImportSettings(copy, settings);
        } catch (const std::exception& e) {
            r.model.warnings.push_back(std::string("the import settings were not saved: ") + e.what());
        }
    }
    doc.setImportWarnings(copy, r.model.warnings);
    doc.refreshAssets(writtenFiles(r.model));

    const splash::Object* target = replace ? doc.object(*replace) : nullptr;
    if (target && target->mesh) {
        doc.edit(*replace, [&](splash::Object& o) {
            if (o.mesh->mesh != r.model.mesh) o.mesh->lods.clear();  // versions of the mesh before
            o.mesh->mesh = r.model.mesh;
            o.mesh->materials = r.model.materials;
            if (r.model.skinned && !o.skin) o.skin = modelSkin(r.model);
        });
        doc.endMerge();
        r.path = *replace;
        return r;
    }
    const ObjectPath parentPath = at.empty() ? ObjectPath{} : ObjectPath(at.begin(), at.end() - 1);
    const splash::Object* parent = doc.object(parentPath);
    if (at.empty() || (!parentPath.empty() && !parent)) {
        r.error = "there is no object to put it in";
        return r;
    }
    splash::Object obj =
        modelObject(r.model, uniqueName(utf8(file.stem()), parent ? parent->children : doc.scene().objects), settings);
    // At `position`: a node's transform the object carries goes on top of it.
    obj.transform.position = obj.transform.position + position;
    doc.insertObject(at, std::move(obj));
    r.path = at;
    return r;
}

PlacedModel placeModel(Document& doc, const fs::path& file, const std::optional<ObjectPath>& replace,
                       const ObjectPath& at, splash::Vec3 position, const fs::path& converted) {
    StagedModel s = stagePlace(doc, file, converted);
    buildStaged(s);
    return applyPlace(doc, s, replace, at, position);
}

std::vector<fs::path> importedModels(const fs::path& project) {
    std::vector<fs::path> out;
    if (project.empty()) return out;
    std::error_code ec;
    fs::recursive_directory_iterator d(project / "models", ec), end;
    for (; !ec && d != end; d.increment(ec)) {
        std::error_code sec;
        if (splash::canImportModel(d->path()) && d->is_regular_file(sec) &&
            fs::exists(splash::importSettingsPath(d->path()), sec))
            out.push_back(d->path());
    }
    // The shallow ones first: what modelOfMesh answers for two that share outputs.
    std::sort(out.begin(), out.end(), [](const fs::path& a, const fs::path& b) {
        const auto depth = [](const fs::path& p) { return std::distance(p.begin(), p.end()); };
        return std::pair(depth(a), a) < std::pair(depth(b), b);
    });
    return out;
}

splash::ImportOutputs outputsOfModel(const fs::path& model) {
    splash::ImportSettings settings;
    try {
        settings = splash::loadImportSettings(model);
    } catch (const std::exception&) {
    }
    return splash::importOutputs(settings, model);
}

fs::path modelOfMesh(const fs::path& project, const std::string& mesh) {
    if (!mesh.ends_with(".mesh") || !(mesh.starts_with("models/") || mesh.starts_with("meshes/"))) return {};
    for (const fs::path& model : importedModels(project)) {
        const splash::ImportOutputs o = outputsOfModel(model);
        // A node mesh lies right in the folder; below it another model's may.
        if (mesh == o.mesh || (mesh.starts_with(o.folder) && mesh.find('/', o.folder.size()) == std::string::npos))
            return model;
    }
    return {};
}

}  // namespace editor
