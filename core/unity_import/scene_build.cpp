#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <system_error>

#include "disc.hh"
#include "unity_import_internal.h"

namespace splash::unity {

namespace detail {

// Unity component class IDs this import names in the report.
const char* builtinClassName(int id) {
    switch (id) {
        case 20:
            return "Camera";
        case 23:
            return "MeshRenderer";
        case 33:
            return "MeshFilter";
        case 54:
            return "Rigidbody";
        case 64:
            return "MeshCollider";
        case 65:
            return "BoxCollider";
        case 81:
            return "AudioListener";
        case 82:
            return "AudioSource";
        case 95:
            return "Animator";
        case 108:
            return "Light";
        case 111:
            return "Animation";
        case 114:
            return "MonoBehaviour";
        case 135:
            return "SphereCollider";
        case 136:
            return "CapsuleCollider";
        case 137:
            return "SkinnedMeshRenderer";
        case 143:
            return "CharacterController";
        case 198:
            return "ParticleSystem";
        case 199:
            return "ParticleSystemRenderer";
        case 212:
            return "SpriteRenderer";
        case 222:
            return "CanvasRenderer";
        case 223:
            return "Canvas";
        case 225:
            return "CanvasGroup";
        case 1660057539:
            return "SceneRoots";
        default:
            return nullptr;
    }
}

bool isUiClass(const std::string& c) {
    return c == "PSXUIText" || c == "PSXUIImage" || c == "PSXUIBox" || c == "PSXUIProgressBar" || c == "PSXUILine" ||
           c == "PSXUISprite";
}

// What one SplashEdit class becomes in a report line.
std::string laterWhat(const std::string& c) { return c + " not imported yet"; }

std::string safeStem(const std::string& s) {
    std::string out;
    for (unsigned char c : s) out += (std::isalnum(c) || c == '_' || c == '-' || c >= 0x80) ? char(c) : '_';
    return out.empty() ? std::string("unnamed") : out;
}

// The internal IDs of a model's .meta: internalIDToNameTable (Unity 2019.3+)
// or fileIDToRecycleName (older; class = fileID / 100000).
std::map<long long, std::pair<int, std::string>> metaIds(const fs::path& meta) {
    std::map<long long, std::pair<int, std::string>> out;
    for (const YDoc& d : parseYaml(readText(meta))) {
        std::function<void(const YNode&)> walk = [&](const YNode& n) {
            if (n.kind == YNode::Map) {
                for (const auto& [k, v] : n.map) {
                    if (k == "internalIDToNameTable")
                        for (const YNode& e : v.seq) {
                            const YNode& first = e["first"];
                            if (first.kind == YNode::Map && !first.map.empty())
                                out[first.map.front().second.integer()] = {std::atoi(first.map.front().first.c_str()),
                                                                           e["second"].str()};
                        }
                    else if (k == "fileIDToRecycleName" && v.kind == YNode::Map)
                        for (const auto& [id, name] : v.map) {
                            const long long f = std::atoll(id.c_str());
                            out[f] = {int(f / 100000), name.str()};
                        }
                    else
                        walk(v);
                }
            }
        };
        walk(d.body);
    }
    return out;
}

// Sets `path` (Unity's propertyPath: "m_LocalPosition.x",
// "m_Materials.Array.data[0]", "flatVertexColor.rgba") in `body`.
void applyProperty(YNode& body, const std::string& path, const YNode& value) {
    std::vector<std::string> parts;
    size_t a = 0;
    while (a <= path.size()) {
        size_t b = path.find('.', a);
        if (b == std::string::npos) b = path.size();
        parts.push_back(path.substr(a, b - a));
        a = b + 1;
    }
    YNode* cur = &body;
    for (size_t i = 0; i < parts.size(); ++i) {
        const std::string& p = parts[i];
        if (p == "Array" && i + 1 < parts.size()) {
            const std::string& next = parts[i + 1];
            if (cur->kind != YNode::Seq) {
                *cur = YNode();
                cur->kind = YNode::Seq;
            }
            if (next == "size") {
                cur->seq.resize(size_t(std::max(0LL, value.integer(0))));
                return;
            }
            if (next.starts_with("data[")) {
                const size_t idx = size_t(std::atoll(next.c_str() + 5));
                if (idx > 4096) return;
                if (cur->seq.size() <= idx) cur->seq.resize(idx + 1);
                cur = &cur->seq[idx];
                ++i;
                continue;
            }
            return;
        }
        YNode* n = cur->find(p);
        if (!n) n = &cur->set(p, YNode());
        cur = n;
    }
    *cur = value;
}

const std::vector<YDoc>& Importer::parsedFile(const fs::path& p) {
    const std::string key = generic(p);
    auto it = m_parsed.find(key);
    if (it == m_parsed.end()) it = m_parsed.emplace(key, parseYaml(readText(p))).first;
    return it->second;
}

Importer::Unit Importer::buildUnit(std::vector<YDoc>& docs, int depth) {
    Unit u;
    std::map<long long, YDoc*> byFid;
    for (YDoc& d : docs) byFid[d.fileId] = &d;
    std::map<long long, Unit> instances;
    std::vector<int> mine;  // objects made here and instance roots, for the root order

    // Objects.
    for (size_t k = 0; k < docs.size(); ++k) {
        YDoc& d = docs[k];
        if (d.classId != 1 || d.stripped) continue;
        UObj o;
        o.name = d.body["m_Name"].str();
        o.active = d.body["m_IsActive"].flag(true);
        o.order = (long long)k;
        m_objs.push_back(std::move(o));
        u.byFid[d.fileId] = int(m_objs.size()) - 1;
        mine.push_back(int(m_objs.size()) - 1);
    }
    // Prefab instances.
    for (size_t k = 0; k < docs.size(); ++k) {
        YDoc& d = docs[k];
        if (d.classId != 1001 || d.stripped) continue;
        Unit inst = depth < 8 ? instantiate(d, depth + 1) : Unit{};
        if (inst.roots.empty()) continue;
        m_objs[size_t(inst.roots[0])].order = (long long)k;
        mine.push_back(inst.roots[0]);
        instances[d.fileId] = std::move(inst);
    }
    // fileID -> object, through stripped stand-ins into instances.
    std::function<int(long long)> obj = [&](long long fid) -> int {
        if (fid == 0) return -1;
        if (auto it = u.byFid.find(fid); it != u.byFid.end()) return it->second;
        auto d = byFid.find(fid);
        if (d == byFid.end()) return -1;
        if (d->second->stripped) {
            auto in = instances.find(refOf(d->second->body["m_PrefabInstance"]).fileId);
            if (in == instances.end()) return -1;
            auto s = in->second.byFid.find(refOf(d->second->body["m_CorrespondingSourceObject"]).fileId);
            return s == in->second.byFid.end() ? -1 : s->second;
        }
        return -1;
    };
    // Transforms.
    std::vector<YDoc*> transforms;
    for (YDoc& d : docs) {
        if ((d.classId != 4 && d.classId != 224) || d.stripped) continue;
        const int o = obj(refOf(d.body["m_GameObject"]).fileId);
        if (o < 0) continue;
        Transform& t = m_objs[size_t(o)].t;
        const YNode &p = d.body["m_LocalPosition"], &r = d.body["m_LocalRotation"], &s = d.body["m_LocalScale"];
        t.position = {float(p["x"].num(0)), float(p["y"].num(0)), float(p["z"].num(0))};
        t.rotation = {float(r["x"].num(0)), float(r["y"].num(0)), float(r["z"].num(0)), float(r["w"].num(1))};
        t.scale = {float(s["x"].num(1)), float(s["y"].num(1)), float(s["z"].num(1))};
        m_objs[size_t(o)].rect = d.classId == 224 ? &d.body : nullptr;
        u.byFid[d.fileId] = o;
        transforms.push_back(&d);
    }
    // Components: each GameObject's m_Component list in order, then any
    // added to a prefab instance's object (their GameObject is stripped).
    std::set<long long> attached;
    for (YDoc& d : docs) {
        if (d.classId != 1 || d.stripped) continue;
        const int o = obj(d.fileId);
        for (const YNode& c : d.body["m_Component"].seq) {
            const long long cf = refOf(c["component"]).fileId;
            auto it = byFid.find(cf);
            if (it == byFid.end() || it->second->stripped) continue;
            const YDoc& cd = *it->second;
            if (cd.classId == 4 || cd.classId == 224) continue;
            attached.insert(cf);
            m_objs[size_t(o)].comps.push_back(
                {cd.classId, cd.classId == 114 ? monoClass(cd.body, m_index) : "", &cd.body});
        }
    }
    for (YDoc& d : docs) {
        if (d.stripped || d.classId == 1 || d.classId == 4 || d.classId == 224 || d.classId == 1001 ||
            attached.count(d.fileId))
            continue;
        const YNode* go = d.body.find("m_GameObject");
        if (!go) continue;
        const int o = obj(refOf(*go).fileId);
        if (o < 0) continue;
        m_objs[size_t(o)].comps.push_back({d.classId, d.classId == 114 ? monoClass(d.body, m_index) : "", &d.body});
    }
    // Hierarchy: each transform's m_Children in order, then children that
    // name a parent whose list does not hold them (a prefab instance's object).
    auto attach = [&](int child, int parent) {
        if (child < 0 || parent < 0 || child == parent || m_objs[size_t(child)].parent >= 0) return;
        for (int a = parent; a >= 0; a = m_objs[size_t(a)].parent)
            if (a == child) return;  // a cycle in a broken file
        m_objs[size_t(child)].parent = parent;
        m_objs[size_t(parent)].children.push_back(child);
    };
    for (YDoc* d : transforms) {
        const int p = obj(d->fileId);
        for (const YNode& c : d->body["m_Children"].seq) attach(obj(refOf(c).fileId), p);
    }
    for (YDoc* d : transforms) attach(obj(d->fileId), obj(refOf(d->body["m_Father"]).fileId));
    for (YDoc& d : docs)
        if (d.classId == 1001 && !d.stripped && instances.count(d.fileId))
            attach(instances[d.fileId].roots[0], obj(refOf(d.body["m_Modification"]["m_TransformParent"]).fileId));
    // Roots: SceneRoots' order when the file has one, then order of appearance.
    std::vector<int> roots;
    for (YDoc& d : docs)
        if (d.classId == 1660057539)
            for (const YNode& r : d.body["m_Roots"].seq) {
                const int o = obj(refOf(r).fileId);
                if (o >= 0 && m_objs[size_t(o)].parent < 0 && std::find(roots.begin(), roots.end(), o) == roots.end())
                    roots.push_back(o);
            }
    std::stable_sort(mine.begin(), mine.end(),
                     [&](int a, int b) { return m_objs[size_t(a)].order < m_objs[size_t(b)].order; });
    for (int o : mine)
        if (m_objs[size_t(o)].parent < 0 && std::find(roots.begin(), roots.end(), o) == roots.end()) roots.push_back(o);
    u.roots = std::move(roots);
    return u;
}

Importer::Unit Importer::instantiate(const YDoc& inst, int depth) {
    const YNode& mod = inst.body["m_Modification"];
    const Ref source = refOf(inst.body["m_SourcePrefab"]);
    const fs::path file = m_index.file(source.guid);
    const std::string ext = extOf(m_index.path(source.guid));
    // The name the instance has, for a missing source's stand-in.
    std::string name;
    for (const YNode& m : mod["m_Modifications"].seq)
        if (m["propertyPath"].str() == "m_Name") name = m["value"].str();
    if (ext != ".prefab") {
        if (!file.empty() && canImportModel(file)) return instantiateModel(source, mod);
        UObj o;
        o.name = name.empty() ? "Missing prefab" : name;
        m_objs.push_back(std::move(o));
        item(ReportItem::Missing, m_objs.back().name,
             "prefab " + (file.empty() ? "with guid " + source.guid : m_index.path(source.guid)) +
                 " not found; an empty object stands in");
        Unit u;
        u.roots.push_back(int(m_objs.size()) - 1);
        return u;
    }
    // A copy of the prefab's documents with the overrides applied.
    std::vector<YDoc>& docs = keep(parsedFile(file));
    std::map<long long, YDoc*> byFid;
    for (YDoc& d : docs) byFid[d.fileId] = &d;
    std::set<long long> removed;
    for (const YNode& r : mod["m_RemovedComponents"].seq) removed.insert(refOf(r).fileId);
    for (const YNode& r : mod["m_RemovedGameObjects"].seq) removed.insert(refOf(r).fileId);
    int lost = 0;
    for (const YNode& m : mod["m_Modifications"].seq) {
        const Ref target = refOf(m["target"]);
        const std::string& prop = m["propertyPath"].str();
        const Ref objRef = refOf(m["objectReference"]);
        YNode value = !objRef.null() ? m["objectReference"] : m["value"].isNull() ? YNode::scalarOf("") : m["value"];
        if (target.guid == source.guid || target.guid.empty()) {
            auto it = byFid.find(target.fileId);
            if (it != byFid.end()) {
                applyProperty(it->second->body, prop, value);
                continue;
            }
        }
        // A nested prefab's object: hand the override down to that instance.
        bool passed = false;
        for (YDoc& d : docs)
            if (d.classId == 1001 && refOf(d.body["m_SourcePrefab"]).guid == target.guid) {
                YNode& list = d.body.find("m_Modification") ? *d.body.find("m_Modification")
                                                            : d.body.set("m_Modification", YNode());
                YNode* mods = list.find("m_Modifications");
                if (!mods) mods = &list.set("m_Modifications", YNode());
                if (mods->kind != YNode::Seq) {
                    *mods = YNode();
                    mods->kind = YNode::Seq;
                }
                mods->seq.push_back(m);
                passed = true;
                break;
            }
        if (!passed) ++lost;
    }
    if (!removed.empty())
        docs.erase(std::remove_if(docs.begin(), docs.end(), [&](const YDoc& d) { return removed.count(d.fileId) > 0; }),
                   docs.end());
    Unit u = buildUnit(docs, depth);
    if (u.roots.empty()) {
        UObj o;
        o.name = name.empty() ? fs::path(file).stem().string() : name;
        m_objs.push_back(std::move(o));
        u.roots.push_back(int(m_objs.size()) - 1);
        item(ReportItem::Missing, m_objs.back().name, "prefab " + m_index.path(source.guid) + " holds no object");
    }
    if (u.roots.size() > 1) u.roots.resize(1);
    if (lost)
        item(ReportItem::Changed, m_objs[size_t(u.roots[0])].name,
             std::to_string(lost) + (lost == 1 ? " prefab override" : " prefab overrides") +
                 " could not be applied (nested prefab)");
    return u;
}

// A model file placed in the scene: an object per node of the model, named
// and placed as the model's nodes, each node with a mesh carrying it for a
// PSXObjectExporter added to it. Overrides of name, transform, active flag
// and materials apply.
Importer::Unit Importer::instantiateModel(const Ref& source, const YNode& mod) {
    Unit u;
    ModelAsset* ma = model(source.guid, "");
    const std::string stem = m_index.file(source.guid).stem().string();
    const int root = int(m_objs.size());
    m_objs.emplace_back();
    m_objs.back().name = stem;
    std::vector<int> nodeObj;
    if (ma && ma->error.empty()) {
        const ImportedModel& im = ma->model;
        // Unity makes a lone top-level node the prefab root.
        int tops = 0;
        for (const ImportedNode& n : im.nodes) tops += n.parent < 0;
        const bool single = tops == 1 && !ma->preserveHierarchy;
        for (size_t k = 0; k < im.nodes.size(); ++k) {
            const ImportedNode& n = im.nodes[k];
            int o = root;
            if (!single || n.parent >= 0) {
                o = int(m_objs.size());
                m_objs.emplace_back();
                m_objs.back().name = n.name;
                m_objs.back().t = n.transform;
                const int p = n.parent >= 0 ? nodeObj[size_t(n.parent)] : root;
                m_objs[size_t(o)].parent = p;
                m_objs[size_t(p)].children.push_back(o);
            } else {
                // The root takes the node's transform, so its scale (and a
                // 100 from Blender's FBX export) holds where no override sets it.
                m_objs[size_t(root)].t = n.transform;
            }
            if (!n.mesh.empty()) {
                m_objs[size_t(o)].modelMesh = n.mesh;
                m_objs[size_t(o)].modelMats = n.materials;
                m_objs[size_t(o)].modelSkinned = n.skinned;
                m_objs[size_t(o)].modelGuid = source.guid;
            }
            nodeObj.push_back(o);
        }
        if (im.nodes.empty() && !im.mesh.empty()) {
            m_objs[size_t(root)].modelMesh = im.mesh;
            m_objs[size_t(root)].modelMats = im.materials;
        }
        // The model's internal GameObject / Transform IDs, by name.
        for (const auto& [fid, cn] : ma->ids) {
            if (cn.first != 1 && cn.first != 4) continue;
            if (cn.second == stem || (single && !im.nodes.empty() && cn.second == im.nodes[0].name)) {
                u.byFid[fid] = root;
                continue;
            }
            for (size_t k = 0; k < im.nodes.size(); ++k)
                if (im.nodes[k].name == cn.second) {
                    u.byFid[fid] = nodeObj[k];
                    break;
                }
        }
        // Unity 2019.3+ leaves that table empty: the IDs are hashes of each
        // object's path in the model. Where the table names an ID, it wins.
        std::map<std::string, int> taken;
        auto hashed = [&](const std::string& path, int o) {
            for (const char* t : {"GameObject", "Transform", "MeshFilter", "MeshRenderer", "SkinnedMeshRenderer"}) {
                const std::string p = std::strcmp(t, "GameObject") == 0 ? path : path + "/" + t;
                u.byFid.emplace(modelObjectId(t, p, taken[std::string(t) + "->" + p]++), o);
            }
        };
        std::vector<std::string> paths(im.nodes.size());
        hashed("//RootNode/root", root);
        for (size_t k = 0; k < im.nodes.size(); ++k) {
            const ImportedNode& n = im.nodes[k];
            if (single && n.parent < 0) {
                paths[k] = "//RootNode/root";
                continue;
            }
            paths[k] = (n.parent >= 0 ? paths[size_t(n.parent)] : std::string("//RootNode/root")) + "/" + n.name;
            hashed(paths[k], nodeObj[k]);
        }
    }
    for (const YNode& m : mod["m_Modifications"].seq) {
        const Ref target = refOf(m["target"]);
        auto it = u.byFid.find(target.fileId);
        const int o = it != u.byFid.end() ? it->second : (target.guid == source.guid && u.byFid.empty() ? root : -1);
        if (o < 0) continue;
        UObj& ob = m_objs[size_t(o)];
        const std::string& p = m["propertyPath"].str();
        const YNode& v = m["value"];
        if (p == "m_Name")
            ob.name = v.str();
        else if (p == "m_IsActive")
            ob.active = v.flag(true);
        else if (p == "m_LocalPosition.x")
            ob.t.position.x = float(v.num());
        else if (p == "m_LocalPosition.y")
            ob.t.position.y = float(v.num());
        else if (p == "m_LocalPosition.z")
            ob.t.position.z = float(v.num());
        else if (p == "m_LocalRotation.x")
            ob.t.rotation.x = float(v.num());
        else if (p == "m_LocalRotation.y")
            ob.t.rotation.y = float(v.num());
        else if (p == "m_LocalRotation.z")
            ob.t.rotation.z = float(v.num());
        else if (p == "m_LocalRotation.w")
            ob.t.rotation.w = float(v.num(1));
        else if (p == "m_LocalScale.x")
            ob.t.scale.x = float(v.num(1));
        else if (p == "m_LocalScale.y")
            ob.t.scale.y = float(v.num(1));
        else if (p == "m_LocalScale.z")
            ob.t.scale.z = float(v.num(1));
        else if (p.starts_with("m_Materials.Array.data["))
            ob.matOverrides[std::atoi(p.c_str() + 23)] = refOf(m["objectReference"]);
    }
    u.roots.push_back(root);
    return u;
}

}  // namespace detail

}  // namespace splash::unity
