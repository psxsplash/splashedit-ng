#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <set>
#include <system_error>

#include "audio.hh"
#include "disc.hh"
#include "unity_import_internal.h"

namespace splash::unity {

namespace detail {

std::string Importer::copyAsset(const fs::path& src, const std::string& folder, int* counter) {
    const std::string key = generic(src);
    if (auto it = m_copied.find(key); it != m_copied.end()) return it->second;
    std::error_code ec;
    fs::create_directories(m_dest / folder, ec);
    const std::string stem = safeStem(src.stem().string()), ext = lower(src.extension().string());
    std::string rel = folder + "/" + stem + ext;
    for (int n = 2; m_taken.count(rel); ++n) rel = folder + "/" + stem + "_" + std::to_string(n) + ext;
    if (!fs::copy_file(src, m_dest / fromUtf8(rel), fs::copy_options::overwrite_existing, ec)) return {};
    m_taken.insert(rel);
    m_copied[key] = rel;
    if (counter) ++*counter;
    return rel;
}

std::string Importer::luaOf(const YNode& refNode, const std::string& path, const std::string& field) {
    const Ref r = refOf(refNode);
    if (r.null()) return {};
    const fs::path f = m_index.file(r.guid);
    std::error_code ec;
    if (f.empty() || !fs::is_regular_file(f, ec)) {
        item(ReportItem::Missing, path, field + ": the Lua file (guid " + r.guid + ") is not in the project");
        return {};
    }
    const bool fresh = !m_copied.count(generic(f));
    std::string rel = copyAsset(f, "scripts", &m_report.scripts);
    if (fresh && !rel.empty()) m_luaFiles.push_back(rel);
    return rel;
}

// A texture's file when it is a PNG or JPEG in the project, else empty (and
// a report item unless `quiet`).
fs::path Importer::textureFile(const Ref& r, const std::string& path, bool quiet) {
    if (r.null() || r.guid.empty()) return {};
    const fs::path f = m_index.file(r.guid);
    std::error_code ec;
    if (f.empty() || !fs::is_regular_file(f, ec)) {
        if (!quiet) item(ReportItem::Missing, path, "texture (guid " + r.guid + ") is not in the project");
        return {};
    }
    const std::string ext = lower(f.extension().string());
    if (ext != ".png" && ext != ".jpg" && ext != ".jpeg") {
        if (!quiet)
            item(ReportItem::LeftOut, path,
                 "texture " + m_index.path(r.guid) + " is a " + ext + " file; save it as PNG to use it");
        return {};
    }
    return f;
}

std::string Importer::textureOf(const Ref& r, const std::string& path) {
    const fs::path f = textureFile(r, path);
    return f.empty() ? std::string() : copyAsset(f, "textures", &m_report.textures);
}

// The base texture with the material's detail maps baked in, written once
// per base and maps as textures/<base>_detail.png; empty when there is
// nothing to bake or the base cannot be read (textureOf then copies it).
std::string Importer::detailOf(const Ref& base, const DetailFiles& maps, const std::string& path) {
    const fs::path f = textureFile(base, path, true);
    if (f.empty() || (maps.normal.empty() && maps.occlusion.empty())) return {};
    const std::string key = generic(f) + "|" + generic(maps.normal) + "|" + generic(maps.occlusion) + "|" +
                            std::to_string(maps.normalScale) + "|" + std::to_string(maps.occlusionStrength);
    if (auto it = m_copied.find(key); it != m_copied.end()) return it->second;
    const std::string stem = "textures/" + safeStem(f.stem().string()) + "_detail";
    std::string rel = stem + ".png";
    for (int n = 2; m_taken.count(rel); ++n) rel = stem + "_" + std::to_string(n) + ".png";
    std::vector<std::string> warnings;
    std::error_code ec;
    fs::create_directories(m_dest / "textures", ec);
    try {
        bakeSurfaceDetailFile(f, maps, m_dest / fromUtf8(rel), warnings);
    } catch (const std::exception& e) {
        item(ReportItem::Changed, path, std::string(e.what()) + ": its detail maps are left out");
        return {};
    }
    for (const std::string& w : warnings) item(ReportItem::Changed, path, w);
    m_taken.insert(rel);
    ++m_report.textures;
    return m_copied[key] = rel;
}

Material Importer::materialOf(const Ref& r, const std::string& path) {
    Material mat;
    if (r.null() || r.guid.empty()) return mat;
    const fs::path f = m_index.file(r.guid);
    if (f.empty() || extOf(m_index.path(r.guid)) != ".mat") return mat;  // a built-in default material
    for (const YDoc& d : parsedFile(f)) {
        if (d.classId != 21) continue;
        const YNode& props = d.body["m_SavedProperties"];
        Ref tex;
        for (const char* want : {"_BaseMap", "_MainTex"}) {
            for (const YNode& e : props["m_TexEnvs"].seq)
                if (const YNode* t = e.find(want)) {
                    const Ref c = refOf((*t)["m_Texture"]);
                    if (!c.null() && tex.null()) tex = c;
                }
            if (!tex.null()) break;
        }
        bool haveColor = false;
        for (const char* want : {"_BaseColor", "_Color"}) {
            for (const YNode& e : props["m_Colors"].seq)
                if (const YNode* c = e.find(want); c && !haveColor) {
                    mat.color = colorOf(*c);
                    haveColor = true;
                }
        }
        // _BumpMap and _OcclusionMap (its green channel, as URP reads it).
        DetailFiles detail;
        detail.occlusionChannel = 1;
        if (m_bakeDetail) {
            for (const YNode& e : props["m_TexEnvs"].seq) {
                if (const YNode* t = e.find("_BumpMap")) detail.normal = textureFile(refOf((*t)["m_Texture"]), path);
                if (const YNode* t = e.find("_OcclusionMap"))
                    detail.occlusion = textureFile(refOf((*t)["m_Texture"]), path);
            }
            for (const YNode& e : props["m_Floats"].seq) {
                if (const YNode* v = e.find("_BumpScale")) detail.normalScale = float(v->num(1));
                if (const YNode* v = e.find("_OcclusionStrength")) detail.occlusionStrength = float(v->num(1));
            }
            mat.texture = detailOf(tex, detail, path);
        }
        if (mat.texture.empty()) mat.texture = textureOf(tex, path);
        break;
    }
    return mat;
}

ModelAsset* Importer::model(const std::string& guid, const std::string& path) {
    if (auto it = m_models.find(guid); it != m_models.end()) return it->second.get();
    auto ma = std::make_unique<ModelAsset>();
    const fs::path src = m_index.file(guid);
    try {
        std::string rel = copyAsset(src, "models", nullptr);
        if (rel.empty()) throw std::runtime_error("cannot copy " + generic(src));
        const fs::path copy = m_dest / fromUtf8(rel);
        ImportSettings s;
        s.source = generic(fs::absolute(src));
        s.outputs = freeImportOutputs(m_dest, copy);
        s.bakeDetail = m_bakeDetail;
        // Unity's model import scale and Convert Units, when the .meta sets them.
        for (const YDoc& d : parseYaml(readText(fs::path(src) += ".meta")))
            if (const YNode* mi = d.body.find("ModelImporter"))
                if (const YNode* meshes = mi->find("meshes")) {
                    s.scale = float((*meshes)["globalScale"].num(1));
                    s.convertUnits = (*meshes)["useFileScale"].flag(true);
                    ma->preserveHierarchy = (*meshes)["preserveHierarchy"].flag(false);
                }
        // The .meta's material remaps (the Materials tab's On Demand Remap,
        // or Search and Remap): a model material, by its name, drawn with a
        // project material instead.
        std::map<std::string, Ref> remap;
        for (const YDoc& d : parseYaml(readText(fs::path(src) += ".meta")))
            if (const YNode* mi = d.body.find("ModelImporter"))
                for (const YNode& e : (*mi)["externalObjects"].seq)
                    if (e["first"]["type"].str() == "UnityEngine:Material")
                        remap[e["first"]["name"].str()] = refOf(e["second"]);
        for (const YDoc& d : parseYaml(readText(fs::path(src) += ".meta")))
            if (const YNode* mi = d.body.find("ModelImporter"))
                if (const YNode* an = mi->find("animations"))
                    for (const YNode& c : (*an)["clipAnimations"].seq)
                        ma->clipSettings.push_back({c["internalID"].integer(0), c["name"].str(), c["takeName"].str(),
                                                    c["loopTime"].flag(false), c["firstFrame"].integer(0)});
        saveImportSettings(copy, s);
        ma->model = importModel(copy, m_dest, s);
        auto remapped = [&](std::vector<Material>& mats, const std::vector<std::string>& names) {
            for (size_t i = 0; i < mats.size() && i < names.size(); ++i)
                if (auto it = remap.find(names[i]); it != remap.end() && extOf(m_index.path(it->second.guid)) == ".mat")
                    mats[i] = materialOf(it->second, path);
        };
        remapped(ma->model.materials, ma->model.materialNames);
        for (ImportedNode& n : ma->model.nodes) remapped(n.materials, n.materialNames);
        ma->ids = metaIds(fs::path(src) += ".meta");
        ++m_report.meshes;
        m_report.textures += int(ma->model.textures.size());
        for (const std::string& w : ma->model.warnings) item(ReportItem::Changed, path, m_index.path(guid) + ": " + w);
    } catch (const std::exception& e) {
        ma->error = e.what();
        item(ReportItem::Missing, path, "model " + m_index.path(guid) + " could not be imported: " + e.what());
    }
    return (m_models[guid] = std::move(ma)).get();
}

std::string Importer::primitive(long long fileId, const std::string& path) {
    std::optional<Primitive> p = builtinMesh(fileId);
    if (!p) {
        item(ReportItem::LeftOut, path, "built-in mesh #" + std::to_string(fileId) + " is not one this import knows");
        return {};
    }
    if (!p->exact)
        item(ReportItem::Changed, path,
             "Unity's " + p->name + " is replaced by a lower-polygon " + p->name + " of the same size");
    auto it = m_primitives.find(p->name);
    if (it != m_primitives.end()) return it->second;
    std::error_code ec;
    fs::create_directories(m_dest / "meshes", ec);
    const std::string rel = "meshes/unity_" + p->name + ".mesh";
    saveMesh(p->mesh, m_dest / rel);
    m_taken.insert(rel);
    ++m_report.meshes;
    return m_primitives[p->name] = rel;
}

std::optional<MeshComponent> Importer::meshOf(const UObj& o, const UComp* mf, const UComp* mr,
                                              const std::string& path) {
    MeshComponent mc;
    std::vector<Material> modelMats;
    if (mf) {
        const Ref r = refOf((*mf->body)["m_Mesh"]);
        if (r.null()) return std::nullopt;
        if (r.guid == kBuiltinGuid) {
            mc.mesh = primitive(r.fileId, path);
        } else {
            const fs::path f = m_index.file(r.guid);
            if (f.empty()) {
                item(ReportItem::Missing, path, "mesh (guid " + r.guid + ") is not in the project");
                return std::nullopt;
            }
            if (!canImportModel(f)) {
                item(ReportItem::LeftOut, path,
                     "mesh " + m_index.path(r.guid) + " is not a model file (glTF, FBX, OBJ, .blend); not imported");
                return std::nullopt;
            }
            ModelAsset* ma = model(r.guid, path);
            if (!ma || !ma->error.empty()) return std::nullopt;
            const ImportedModel& im = ma->model;
            // The node whose mesh the MeshFilter names, by the .meta's name for its fileID.
            const ImportedNode* node = nullptr;
            if (auto it = ma->ids.find(r.fileId); it != ma->ids.end())
                for (const ImportedNode& n : im.nodes)
                    if (!n.mesh.empty() && n.name == it->second.second) node = &n;
            int withMesh = 0;
            for (const ImportedNode& n : im.nodes) withMesh += !n.mesh.empty();
            if (!node && withMesh == 1)
                for (const ImportedNode& n : im.nodes)
                    if (!n.mesh.empty()) node = &n;
            if (node) {
                mc.mesh = node->mesh;
                modelMats = node->materials;
            } else {
                mc.mesh = im.mesh;
                modelMats = im.materials;
                if (withMesh > 1)
                    item(ReportItem::Changed, path,
                         "the whole of " + m_index.path(r.guid) +
                             " is drawn; the one mesh it uses could not be told apart");
            }
        }
    } else if (!o.modelMesh.empty()) {
        mc.mesh = o.modelMesh;
        modelMats = o.modelMats;
    }
    if (mc.mesh.empty()) return std::nullopt;
    // One material per submesh: the renderer's, the model's own where it names an embedded one.
    size_t subs = 1;
    try {
        subs = std::max<size_t>(1, loadMesh(m_dest / fromUtf8(mc.mesh)).submeshes.size());
    } catch (const std::exception&) {
    }
    std::vector<YNode> mats;
    if (mr) mats = (*mr->body)["m_Materials"].seq;
    for (size_t k = 0; k < subs; ++k) {
        Ref r;
        if (k < mats.size()) r = refOf(mats[k]);
        // A placed model's renderer lives in the model, so a material set in
        // the scene is only an override; it beats the model's own.
        const auto ov = o.matOverrides.find(int(k));
        const bool overridden = ov != o.matOverrides.end();
        if (overridden) r = ov->second;
        const bool embedded = !r.guid.empty() && extOf(m_index.path(r.guid)) != ".mat";
        if ((!mr && !overridden && k < modelMats.size()) || (embedded && k < modelMats.size()))
            mc.materials.push_back(modelMats[k]);
        else
            mc.materials.push_back(materialOf(r, path));
    }
    return mc;
}

bool Importer::underSkinned(int idx) const {
    for (int i = idx; i >= 0; i = m_objs[size_t(i)].parent)
        for (const UComp& c : m_objs[size_t(i)].comps)
            if (c.classId == 114 && c.cls == "PSXSkinnedObjectExporter") return true;
    return false;
}

// The first `units` UTF-16 code units of `s`, as Unity's exporter cuts a clip
// name (String.Substring(0, 24)).
static std::string cutUtf16(const std::string& s, size_t units) {
    size_t i = 0, n = 0;
    while (i < s.size()) {
        const unsigned char c = uint8_t(s[i]);
        const size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4, u = len == 4 ? 2 : 1;
        if (n + u > units) break;
        n += u, i += len;
    }
    return s.substr(0, i);
}

// A clip name as a file name.
static std::string clipFileName(const std::string& name) {
    std::string s;
    for (unsigned char c : name) s += std::isalnum(c) || c == '-' || c == '_' ? char(c) : '_';
    return s.empty() ? std::string("clip") : s;
}

// The .anim a PSXSkinnedObjectExporter's clip `r` plays: the model's take it
// was cut from, under Unity's name and loop flag for the clip. A clip's
// fileID is the .meta's clipAnimations[k].internalID, else
// xxh64("Type:AnimationClip-><take><n>"), n counting earlier clips of that
// take; with no clipAnimations Unity makes one clip per take, named after it,
// that does not loop. Empty, reported, when it cannot be had.
std::string Importer::clipOf(const Ref& r, const std::string& path) {
    const std::string key = r.guid + ":" + std::to_string(r.fileId);
    if (auto it = m_clipFiles.find(key); it != m_clipFiles.end()) return it->second;
    const fs::path f = m_index.file(r.guid);
    if (f.empty()) {
        item(ReportItem::Missing, path, "animation clip (guid " + r.guid + ") is not in the project");
        return {};
    }
    if (!canImportModel(f)) {
        item(ReportItem::LeftOut, path,
             "animation clip " + m_index.path(r.guid) +
                 " is a Unity animation asset; only clips inside a model file (glTF, FBX, .blend) are imported");
        return {};
    }
    ModelAsset* ma = model(r.guid, path);
    if (!ma || !ma->error.empty()) return {};
    std::string name, take;
    bool loop = false, cut = false, found = false;
    std::map<std::string, int> perTake;
    for (const ModelAsset::Clip& c : ma->clipSettings) {
        const int n = perTake[c.take]++;
        if (found || (c.id ? c.id : modelObjectId("AnimationClip", c.take, n)) != r.fileId) continue;
        name = c.name, take = c.take, loop = c.loop, cut = c.firstFrame > 0, found = true;
    }
    if (found) cut |= perTake[take] > 1;
    if (!found && ma->clipSettings.empty())
        for (const std::string& t : ma->model.clipTakes)
            if (modelObjectId("AnimationClip", t, perTake[t]++) == r.fileId) {
                name = take = t, found = true;
                break;
            }
    // Before Unity 2019.3 the .meta names its IDs (class 74, AnimationClip).
    if (auto it = ma->ids.find(r.fileId); !found && it != ma->ids.end() && it->second.first == 74) {
        name = take = it->second.second, found = true;
        for (const ModelAsset::Clip& c : ma->clipSettings)
            if (c.name == name) take = c.take, loop = c.loop, cut = c.firstFrame > 0 || perTake[c.take] > 1;
    }
    const std::string model = m_index.path(r.guid);
    if (!found) {
        item(ReportItem::Missing, path,
             "animation clip #" + std::to_string(r.fileId) + " is not one of the clips of " + model);
        return {};
    }
    const auto& takes = ma->model.clipTakes;
    const size_t i = size_t(std::find(takes.begin(), takes.end(), take) - takes.begin());
    if (i >= takes.size() || i >= ma->model.clips.size()) {
        item(ReportItem::LeftOut, path,
             "animation clip '" + name + "' of " + model + " has no skeleton animation this import could bring over");
        return {};
    }
    if (cut)
        item(
            ReportItem::Changed, path,
            "animation clip '" + name + "' is a part of take '" + take + "' of " + model + "; it plays the whole take");
    const std::string& orig = ma->model.clips[i];
    AnimClip a;
    try {
        a = loadAnim(m_dest / fromUtf8(orig));
    } catch (const std::exception& e) {
        item(ReportItem::Missing, path, "animation clip '" + name + "': " + e.what());
        return {};
    }
    std::string want = cutUtf16(name, 24);
    if (want.empty()) want = cutUtf16(take, 24);
    if (a.name == want && a.loop == loop) return m_clipFiles[key] = orig;
    // Unity's name or loop flag differs from the model's own clip: a copy
    // outside the model's folder, which a reimport of the model clears.
    a.name = want;
    a.loop = loop;
    const std::string dir = "anims/" + safeStem(fs::path(fromUtf8(orig)).parent_path().filename().string());
    const std::string base = clipFileName(want);
    std::string rel = dir + "/" + base + ".anim";
    for (int n = 2; m_taken.count(rel); ++n) rel = dir + "/" + base + "_" + std::to_string(n) + ".anim";
    std::error_code ec;
    fs::create_directories(m_dest / fromUtf8(dir), ec);
    try {
        saveAnim(a, m_dest / fromUtf8(rel));
    } catch (const std::exception& e) {
        item(ReportItem::Missing, path, "animation clip '" + name + "': " + e.what());
        return {};
    }
    m_taken.insert(rel);
    return m_clipFiles[key] = rel;
}

// Unity's exporter draws the mesh of GetComponentInChildren<SkinnedMeshRenderer>()
// at the exporter's object and bakes the clips its AnimationClips lists
// (PSXSkinnedMeshExporter.CreateProxy, BakeSkinData).
void Importer::skinnedObject(int idx, const UComp& exp, const std::string& path, Object& o) {
    const YNode& b = *exp.body;
    o.startActive = b["IsActive"].flag(true);
    // The renderer on the object, else on its first active descendant, depth first.
    int at = -1;
    const UComp* smr = nullptr;
    std::function<void(int)> find = [&](int i) {
        const UObj& u = m_objs[size_t(i)];
        if (at >= 0 || (i != idx && !u.active)) return;
        for (const UComp& c : u.comps)
            if (c.classId == 137 && !refOf((*c.body)["m_Mesh"]).null()) {
                at = i, smr = &c;
                return;
            }
        if (u.modelSkinned) {
            at = i;
            return;
        }
        for (int ch : u.children) find(ch);
    };
    find(idx);
    if (at < 0) {
        item(
            ReportItem::LeftOut, path,
            "PSXSkinnedObjectExporter with no SkinnedMeshRenderer on or under it: Unity exports nothing for it either");
        return;
    }
    const UObj& su = m_objs[size_t(at)];
    std::optional<MeshComponent> mc = meshOf(su, smr, smr, path);
    if (mc) {
        const long long bpp = b["BitDepth"].integer(8);
        mc->bitDepth = bpp == 4 ? BitDepth::Bpp4 : bpp == 15 || bpp == 16 ? BitDepth::Bpp16 : BitDepth::Bpp8;
        const long long vc = b["ColorMode"].integer(0);
        mc->vertexColors = vc == 1 ? VertexColorMode::Flat : vc == 2 ? VertexColorMode::Mesh : VertexColorMode::Baked;
        const YNode& fc = b["FlatVertexColor"];
        if (!fc.isNull()) {
            const auto c = colorOf(fc, {128 / 255.f, 128 / 255.f, 128 / 255.f, 1});
            mc->flatColor = {uint8_t(std::lround(c[0] * 255)), uint8_t(std::lround(c[1] * 255)),
                             uint8_t(std::lround(c[2] * 255))};
        }
        mc->smoothNormals = b["SmoothNormals"].flag(true);
        o.mesh = std::move(mc);
    }
    const std::string lua = luaOf(b["LuaFile"], path, "script");
    if (!lua.empty()) o.script = ScriptComponent{lua, {}};
    if (!o.mesh) return;

    SkinComponent sk;
    sk.fps = std::clamp(int(b["TargetFPS"].integer(15)), 1, 30);
    for (const YNode& c : b["AnimationClips"].seq) {
        const Ref r = refOf(c);
        if (r.null()) continue;
        const std::string a = clipOf(r, path);
        if (!a.empty() && std::find(sk.clips.begin(), sk.clips.end(), a) == sk.clips.end()) sk.clips.push_back(a);
    }
    if (sk.clips.size() > size_t(kSkinMaxClips)) {
        item(ReportItem::Changed, path,
             std::to_string(sk.clips.size()) + " animation clips, a skin plays at most " +
                 std::to_string(kSkinMaxClips) + ": the first " + std::to_string(kSkinMaxClips) + " are kept");
        sk.clips.resize(size_t(kSkinMaxClips));
    }
    if (sk.clips.empty()) {
        // psxsplash draws no skinned mesh without a clip: the model's own stand in.
        const std::string guid = smr ? refOf((*smr->body)["m_Mesh"]).guid : su.modelGuid;
        ModelAsset* ma = guid.empty() ? nullptr : model(guid, path);
        if (ma && ma->error.empty())
            for (size_t k = 0; k < ma->model.clips.size() && k < size_t(kSkinMaxClips); ++k)
                sk.clips.push_back(ma->model.clips[k]);
        if (sk.clips.empty())
            item(ReportItem::LeftOut, path,
                 "no animation clip, and its model has none: psxsplash draws no skinned mesh without one, so it gets "
                 "no skin");
        else
            item(ReportItem::Changed, path,
                 "PSXSkinnedObjectExporter lists no animation clip this import could bring over; the skin plays its "
                 "model's " +
                     std::to_string(sk.clips.size()) +
                     " clips instead, as psxsplash draws no skinned mesh without one");
    }
    if (!sk.clips.empty()) o.skin = std::move(sk);
}

void Importer::reportAssetsIn(const YNode& body) {
    std::function<void(const YNode&)> walk = [&](const YNode& n) {
        if (n.kind == YNode::Map) {
            const Ref r = refOf(n);
            if (!r.guid.empty() && n.find("guid")) {
                const std::string p = m_index.path(r.guid);
                if (extOf(p) == ".asset" && !m_sceneAssetsReported.count(p)) {
                    m_sceneAssetsReported.insert(p);
                    std::string cls;
                    for (const YDoc& d : parsedFile(m_index.file(r.guid)))
                        if (d.classId == 114) {
                            cls = monoClass(d.body, m_index);
                            break;
                        }
                    if (cls.starts_with("PSX")) {
                        const std::string what = cls == "PSXFontAsset"     ? "font"
                                                 : cls == "PSXSpriteSheet" ? "sprite sheet"
                                                 : cls == "PSXTilemap"     ? "tilemap"
                                                                           : cls;
                        item(ReportItem::Later, "", what + " " + p + " not imported yet");
                    }
                }
                return;
            }
            for (const auto& kv : n.map) walk(kv.second);
        } else if (n.kind == YNode::Seq) {
            for (const YNode& e : n.seq) walk(e);
        }
    };
    walk(body);
}

bool Importer::activeInHierarchy(int idx) const {
    for (int i = idx; i >= 0; i = m_objs[size_t(i)].parent)
        if (!m_objs[size_t(i)].active) return false;
    return true;
}

// The body of the `cls` MonoBehaviour in the asset `r` names (a ScriptableObject .asset).
const YNode* Importer::assetBody(const Ref& r, const std::string& cls) {
    if (r.null() || r.guid.empty()) return nullptr;
    const fs::path f = m_index.file(r.guid);
    std::error_code ec;
    if (f.empty() || !fs::is_regular_file(f, ec)) return nullptr;
    for (const YDoc& d : parsedFile(f))
        if (d.classId == 114 && monoClass(d.body, m_index) == cls) return &d.body;
    return nullptr;
}

}  // namespace detail

}  // namespace splash::unity
