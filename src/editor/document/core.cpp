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
#include "project_file.hh"
#include "terrain.hh"
#include "texture.hh"
#include "uvtile.hh"

namespace fs = std::filesystem;

namespace editor {

using namespace document_detail;

namespace {

int countObjects(const std::vector<splash::Object>& objs) {
    int n = 0;
    for (const splash::Object& o : objs) n += 1 + countObjects(o.children);
    return n;
}

bool findByName(const std::vector<splash::Object>& objs, const std::string& name, ObjectPath& path) {
    for (size_t i = 0; i < objs.size(); ++i) {
        path.push_back(static_cast<int>(i));
        if (objs[i].name == name || findByName(objs[i].children, name, path)) return true;
        path.pop_back();
    }
    return false;
}

bool isFile(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

int vramBytes(const splash::PsxTexture& t) {
    return static_cast<int>((t.imageData.size() + t.palette.size()) * sizeof(uint16_t));
}

TextureInfo analyseTexture(const fs::path& file) {
    TextureInfo info;
    if (!isFile(file)) return info;
    try {
        splash::Image img = splash::loadImage(file);
        info.width = img.width;
        info.height = img.height;
        std::unordered_set<uint32_t> colors;
        for (const splash::Image::Px& p : img.pixels) {
            if (p.a <= 0.0f) {
                colors.insert(0x10000u);  // all fully transparent texels count once
                continue;
            }
            auto c5 = [](float v) { return static_cast<uint32_t>(splash::clampv(v, 0.0f, 1.0f) * 31.0f + 0.5f); };
            colors.insert(c5(p.r) | c5(p.g) << 5 | c5(p.b) << 10);
        }
        info.colors15 = static_cast<int>(colors.size());
        if (info.colors15 <= 16) {
            info.colorSet.assign(colors.begin(), colors.end());
            std::sort(info.colorSet.begin(), info.colorSet.end());
        }
        info.holes = splash::hasCutoutTexels(img);
        const splash::PsxTexture t4 = splash::convertTexture(img, splash::BitDepth::Bpp4, info.holes);
        const splash::PsxTexture t8 = splash::convertTexture(img, splash::BitDepth::Bpp8, info.holes);
        info.vramBytes4 = vramBytes(t4);
        info.vramBytes8 = vramBytes(t8);
        info.clutBytes4 = static_cast<int>(t4.palette.size() * sizeof(uint16_t));
        info.clutBytes8 = static_cast<int>(t8.palette.size() * sizeof(uint16_t));
        info.vramBytes16 = vramBytes(splash::convertTexture(img, splash::BitDepth::Bpp16, info.holes));
        info.status = AssetStatus::Ok;
    } catch (const std::exception& e) {
        info.status = AssetStatus::Unreadable;
        info.error = e.what();
    }
    return info;
}

MeshInfo analyseMesh(const fs::path& file) {
    MeshInfo info;
    if (!isFile(file)) return info;
    try {
        splash::Mesh m = splash::loadMesh(file);
        size_t indices = 0;
        for (const auto& sm : m.submeshes) indices += sm.size();
        info.triangles = static_cast<int>(indices / 3);
        info.submeshes = static_cast<int>(m.submeshes.size());
        info.hasColors = !m.positions.empty() && m.colors.size() == m.positions.size();
        info.vertices = static_cast<int>(m.positions.size());
        for (const auto& sm : m.submeshes) {
            info.submeshTriangles.push_back(static_cast<int>(sm.size() / 3));
            info.submeshTextured.push_back(splash::tiledTriangleCount(m.positions, m.uv, sm));
        }
        info.status = AssetStatus::Ok;
    } catch (const std::exception& e) {
        info.status = AssetStatus::Unreadable;
        info.error = e.what();
    }
    return info;
}

AudioInfo analyseAudio(const fs::path& file) {
    AudioInfo info;
    if (!isFile(file)) return info;
    try {
        splash::AudioFileInfo w = splash::audioFileInfo(file);
        info.rate = w.rate;
        info.channels = w.channels;
        info.frames = w.frames;
        info.status = AssetStatus::Ok;
    } catch (const std::exception& e) {
        info.status = AssetStatus::Unreadable;
        info.error = e.what();
    }
    return info;
}

}  // namespace

std::optional<std::string> Document::load(const fs::path& project, const fs::path& scene) {
    if (project != m_project) m_importWarnings.clear();
    m_outer.reset();  // another scene leaves prefab mode
    m_prefabFile.clear();
    m_prefabExtra.clear();
    m_prefabErrors.clear();
    m_project = project;
    m_sceneFile = scene;
    m_stem = scene.stem().string();
    if (m_stem.empty()) m_stem = "untitled";
    m_scene = {};
    m_savedFonts.clear();
    clearHistory();
    ++m_loadId;
    m_selection.reset();
    m_more.clear();
    m_uiSelection = {};
    m_pinned.reset();
    m_collapsed.clear();
    m_meshes.clear();
    m_textures.clear();
    m_audio.clear();
    m_files.clear();
    m_objectCount = 0;
    m_projectFiles = 0;
    ++m_revision;

    std::error_code ec;
    for (fs::recursive_directory_iterator it(project, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec))
        if (it->is_regular_file(ec)) ++m_projectFiles;

    try {
        m_scene = splash::loadScene(project / scene);
        m_savedFonts = m_scene.fonts;
    } catch (const std::exception& e) {
        m_scene = {};
        return std::string(e.what());
    }
    resolvePrefabs();
    m_objectCount = countObjects(m_scene.objects);
    for (const splash::Object& o : m_scene.objects) cacheAssets(o);
    return std::nullopt;
}

void Document::reset(splash::Scene scene, const fs::path& project, const std::string& stem) {
    if (project != m_project) m_importWarnings.clear();
    m_outer.reset();
    m_prefabFile.clear();
    m_prefabExtra.clear();
    m_prefabErrors.clear();
    m_project = project;
    m_stem = stem;
    m_sceneFile = stem + ".scene";
    m_scene = std::move(scene);
    clearHistory();
    ++m_loadId;
    ++m_revision;
    m_selection.reset();
    m_more.clear();
    m_uiSelection = {};
    m_pinned.reset();
    m_collapsed.clear();
    m_meshes.clear();
    m_textures.clear();
    m_audio.clear();
    m_files.clear();
    m_projectFiles = 0;
    resolvePrefabs();
    recount();
    for (const splash::Object& o : m_scene.objects) cacheAssets(o);
}

void Document::refreshAssets(const std::vector<std::string>& projectPaths) {
    for (const std::string& p : projectPaths) {
        const fs::path ext = fs::path(p).extension();
        if (ext == ".mesh")
            m_meshes[p] = analyseMesh(resolve(p));
        else if (ext == ".lua" || ext == ".blocks" || ext == ".anim" || splash::isAudioFile(p)) {
            m_files[p] = isFile(resolve(p));
            if (splash::isAudioFile(p)) m_audio[p] = analyseAudio(resolve(p));
        } else
            m_textures[p] = analyseTexture(resolve(p));
    }
    ++m_assetsId;
    ++m_revision;
}

void Document::recount() { m_objectCount = countObjects(m_scene.objects); }

void Document::cacheAssets(const splash::Object& o) {
    if (o.mesh) {
        if (!o.mesh->mesh.empty() && !m_meshes.count(o.mesh->mesh))
            m_meshes[o.mesh->mesh] = analyseMesh(resolve(o.mesh->mesh));
        for (const splash::LodLevel& l : o.mesh->lods)
            if (!l.mesh.empty() && !m_meshes.count(l.mesh)) m_meshes[l.mesh] = analyseMesh(resolve(l.mesh));
        for (const splash::Material& mat : o.mesh->materials)
            for (const std::string* p : {&mat.texture, &mat.shine.texture})
                if (!p->empty() && !m_textures.count(*p)) m_textures[*p] = analyseTexture(resolve(*p));
    }
    if (o.decal && !o.decal->texture.empty() && !m_textures.count(o.decal->texture))
        m_textures[o.decal->texture] = analyseTexture(resolve(o.decal->texture));
    auto file = [&](const std::string& p) {
        if (!p.empty() && !m_files.count(p)) m_files[p] = isFile(resolve(p));
    };
    if (o.script) file(o.script->lua);
    if (o.trigger) file(o.trigger->lua);
    if (o.audio) {
        file(o.audio->clip);
        if (!o.audio->clip.empty() && !m_audio.count(o.audio->clip))
            m_audio[o.audio->clip] = analyseAudio(resolve(o.audio->clip));
    }
    if (o.skin)
        for (const std::string& c : o.skin->clips) file(c);
    for (const splash::Object& c : o.children) cacheAssets(c);
}

const splash::Object* Document::object(const ObjectPath& path) const {
    if (path.empty()) return nullptr;
    const std::vector<splash::Object>* level = &m_scene.objects;
    const splash::Object* o = nullptr;
    for (int i : path) {
        if (i < 0 || static_cast<size_t>(i) >= level->size()) return nullptr;
        o = &(*level)[static_cast<size_t>(i)];
        level = &o->children;
    }
    return o;
}

const splash::Object* Document::parent(const ObjectPath& path) const {
    if (path.size() < 2) return nullptr;
    return object(ObjectPath(path.begin(), path.end() - 1));
}

splash::Object* Document::objectMut(const ObjectPath& path) { return const_cast<splash::Object*>(object(path)); }

std::vector<splash::Object>* Document::childrenMut(const ObjectPath& parentPath) {
    if (parentPath.empty()) return &m_scene.objects;
    splash::Object* o = objectMut(parentPath);
    return o ? &o->children : nullptr;
}

std::vector<ObjectPath> Document::flatPaths() const {
    std::vector<ObjectPath> out;
    ObjectPath p;
    std::function<void(const std::vector<splash::Object>&)> walk = [&](const std::vector<splash::Object>& objs) {
        for (size_t i = 0; i < objs.size(); ++i) {
            p.push_back(static_cast<int>(i));
            out.push_back(p);
            walk(objs[i].children);
            p.pop_back();
        }
    };
    walk(m_scene.objects);
    return out;
}

bool Document::undo() {
    if (!canUndo()) return false;
    m_mergeOpen = false;
    m_history[--m_cursor]->revert(*this);
    refill();
    ++m_revision;
    return true;
}

bool Document::redo() {
    if (!canRedo()) return false;
    m_mergeOpen = false;
    m_history[m_cursor++]->apply(*this);
    refill();
    ++m_revision;
    return true;
}

std::optional<std::string> Document::save() {
    try {
        if (m_outer) {
            if (m_scene.objects.size() != 1) return std::string("a prefab holds exactly one top-level object");
            splash::savePrefab({m_scene.objects[0], m_prefabExtra}, scenePath());
        } else {
            splash::saveScene(m_scene, scenePath());
        }
        // Terrain grids live in their own files next to the scene's assets.
        std::vector<std::string> errs = splash::saveTerrains(m_scene, m_project);
        if (!errs.empty()) return errs.front();
        if (!m_outer) {
            if (!splash::shareSceneFonts(m_scene, m_savedFonts, m_project))
                return "all but the fonts shared with the project: " +
                       splash::findProjectFile(m_project).filename().string() + " cannot be read or written";
            m_savedFonts = m_scene.fonts;
        }
    } catch (const std::exception& e) {
        return std::string(e.what());
    }
    m_savedCursor = m_cursor;
    m_mergeOpen = false;  // an edit after saving starts a new step, so undo returns to the saved state
    return std::nullopt;
}

std::optional<std::string> Document::saveAs(const fs::path& scene) {
    if (m_outer) return std::string("a prefab is saved where it is: use Save, or go back to the scene first");
    const fs::path oldFile = m_sceneFile;
    const std::string oldStem = m_stem;
    m_sceneFile = scene;
    m_stem = scene.stem().string();
    if (m_stem.empty()) m_stem = "untitled";
    if (auto err = save()) {
        m_sceneFile = oldFile;
        m_stem = oldStem;
        return err;
    }
    return std::nullopt;
}

bool Document::selectByName(const std::string& name) {
    ObjectPath p;
    if (!findByName(m_scene.objects, name, p)) return false;
    select(p);
    return true;
}

std::vector<ObjectPath> Document::selectedPaths() const {
    std::vector<ObjectPath> v;
    if (!m_selection) return v;
    v = m_more;
    v.push_back(*m_selection);
    return v;
}

bool Document::isSelected(const ObjectPath& path) const {
    return (m_selection && *m_selection == path) || std::find(m_more.begin(), m_more.end(), path) != m_more.end();
}

void Document::selectMany(std::optional<ObjectPath> primary, const std::vector<ObjectPath>& more) {
    std::vector<ObjectPath> kept;
    if (primary && object(*primary))
        for (const ObjectPath& p : more)
            if (p != *primary && object(p) && std::find(kept.begin(), kept.end(), p) == kept.end()) kept.push_back(p);
    m_selection = std::move(primary);
    m_more = std::move(kept);
}

void Document::toggleSelected(const ObjectPath& path) {
    if (!object(path)) return;
    if (m_selection && *m_selection == path) {
        m_selection.reset();
        if (!m_more.empty()) {
            m_selection = m_more.back();
            m_more.pop_back();
        }
        return;
    }
    if (auto it = std::find(m_more.begin(), m_more.end(), path); it != m_more.end()) {
        m_more.erase(it);
        return;
    }
    if (m_selection) m_more.push_back(*m_selection);
    m_selection = path;
}

void Document::toggleExpanded(const ObjectPath& path) {
    if (!m_collapsed.erase(path)) m_collapsed.insert(path);
}

void Document::setAllExpanded(bool expanded) {
    const bool rootCollapsed = m_collapsed.count(ObjectPath{}) != 0;
    m_collapsed.clear();
    if (rootCollapsed) m_collapsed.insert(ObjectPath{});
    if (expanded) return;
    for (const ObjectPath& p : flatPaths())
        if (!object(p)->children.empty()) m_collapsed.insert(p);
}

const MeshInfo* Document::mesh(const std::string& projectPath) const {
    auto it = m_meshes.find(projectPath);
    return it == m_meshes.end() ? nullptr : &it->second;
}

const TextureInfo* Document::texture(const std::string& projectPath) const {
    auto it = m_textures.find(projectPath);
    return it == m_textures.end() ? nullptr : &it->second;
}

const AudioInfo* Document::audio(const std::string& projectPath) const {
    auto it = m_audio.find(projectPath);
    return it == m_audio.end() ? nullptr : &it->second;
}

bool Document::fileExists(const std::string& projectPath) const {
    auto it = m_files.find(projectPath);
    return it != m_files.end() && it->second;
}

bool Document::couldBe4bpp(const splash::MeshComponent& m) const {
    // Every textured material must fit 16 colours, and the mesh's textures
    // together must take less VRAM at 4 bpp than at their current depths.
    int textured = 0;
    for (const splash::Material& mat : m.materials) {
        if (mat.texture.empty()) continue;
        const TextureInfo* t = texture(mat.texture);
        if (!t || t->status != AssetStatus::Ok || t->colors15 > 16) return false;
        textured++;
    }
    // A palette group shares one CLUT at 4 bpp: its colours together must fit
    // 16, the mesh's members and those already in the group at 4 bpp.
    auto cutoutOf = [this](const std::string& p) -> std::optional<bool> {
        const TextureInfo* t = texture(p);
        if (!t || t->status != AssetStatus::Ok) return std::nullopt;
        return t->holes;
    };
    std::map<std::pair<std::string, bool>, std::set<uint32_t>> groups;
    for (const splash::Material& mat : m.materials) {
        if (mat.texture.empty() || mat.paletteGroup.empty()) continue;
        const TextureInfo* t = texture(mat.texture);
        auto [it, fresh] = groups.try_emplace({mat.paletteGroup, t->holes});
        it->second.insert(t->colorSet.begin(), t->colorSet.end());
        if (!fresh) continue;
        for (const std::string& p :
             splash::paletteGroupMembers(scene(), mat.paletteGroup, splash::BitDepth::Bpp4, t->holes, cutoutOf)) {
            const TextureInfo* member = texture(p);
            if (member->colorSet.empty()) return false;
            it->second.insert(member->colorSet.begin(), member->colorSet.end());
        }
    }
    for (const auto& [key, colors] : groups)
        if (colors.size() > 16) return false;
    return textured > 0 && meshTextureBytes(m, splash::BitDepth::Bpp4) < meshTextureBytes(m);
}

int Document::meshTextureBytes(const splash::MeshComponent& m, std::optional<splash::BitDepth> depth) const {
    // A group's shared CLUT holds the union of its members' colours, so it is
    // at least as large as the largest member's own: that size stands in for it.
    std::set<std::string> images;
    std::map<std::string, int> groupClut;
    int bytes = 0;
    for (const splash::Material& mat : m.materials) {
        const TextureInfo* t = mat.texture.empty() ? nullptr : texture(mat.texture);
        if (!t || t->status != AssetStatus::Ok) continue;
        const splash::BitDepth d = depth ? *depth : splash::materialDepth(m, mat);
        const std::string at = "#" + std::to_string(int(d));
        if (!images.insert(mat.texture + at).second) continue;
        const int clut = t->clutBytesAt(d);
        bytes += t->vramBytesAt(d) - clut;
        if (mat.paletteGroup.empty() || d == splash::BitDepth::Bpp16) {
            bytes += clut;
        } else {
            int& g = groupClut[mat.paletteGroup + at + (t->holes ? "#cutout" : "")];
            g = std::max(g, clut);
        }
    }
    for (const auto& [key, clut] : groupClut) bytes += clut;
    return bytes;
}

bool Document::missingMeshColors(const splash::MeshComponent& m) const {
    if (m.vertexColors != splash::VertexColorMode::Mesh) return false;
    const MeshInfo* mi = mesh(m.mesh);
    return mi && mi->status == AssetStatus::Ok && !mi->hasColors;
}

bool Document::paintMismatch(const splash::MeshComponent& m) const {
    if (m.vertexColors != splash::VertexColorMode::Painted) return false;
    const MeshInfo* mi = mesh(m.mesh);
    return mi && mi->status == AssetStatus::Ok && size_t(mi->vertices) != m.paint.size();
}

bool Document::hasWarning(const splash::Object& o) const {
    if (!o.prefab.empty() && !o.prefabResolved) return true;
    if (o.mesh) {
        // A terrain builds its mesh from its grid instead of a .mesh file.
        if (o.terrain) {
            if (!splash::terrainLoaded(*o.terrain)) return true;
        } else if (const MeshInfo* mi = mesh(o.mesh->mesh); !mi || mi->status != AssetStatus::Ok) {
            return true;
        }
        for (const splash::Material& mat : o.mesh->materials) {
            if (const TextureInfo* t = texture(mat.texture); t && t->status != AssetStatus::Ok) return true;
            if (const TextureInfo* t = texture(mat.shine.texture); t && t->status != AssetStatus::Ok) return true;
        }
        for (const splash::LodLevel& l : o.mesh->lods)
            if (const MeshInfo* mi = mesh(l.mesh); !mi || mi->status != AssetStatus::Ok) return true;
        if (couldBe4bpp(*o.mesh)) return true;
        if (missingMeshColors(*o.mesh)) return true;
        if (paintMismatch(*o.mesh)) return true;
    }
    if (o.script && !o.script->lua.empty() && !fileExists(o.script->lua)) return true;
    return false;
}

static std::string modelKey(const fs::path& project, const fs::path& model) {
    fs::path rel = model;
    if (model.is_absolute() && !project.empty()) {
        std::error_code ec;
        fs::path r = fs::relative(model, project, ec);
        if (!ec && !r.empty()) rel = r;
    }
    std::u8string u = rel.lexically_normal().generic_u8string();
    return std::string(u.begin(), u.end());
}

void Document::setImportWarnings(const fs::path& model, std::vector<std::string> warnings) {
    const std::string key = modelKey(m_project, model);
    if (warnings.empty())
        m_importWarnings.erase(key);
    else
        m_importWarnings[key] = std::move(warnings);
}

const std::vector<std::string>& Document::importWarnings(const fs::path& model) const {
    static const std::vector<std::string> none;
    auto it = m_importWarnings.find(modelKey(m_project, model));
    return it == m_importWarnings.end() ? none : it->second;
}

}  // namespace editor
