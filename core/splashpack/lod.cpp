#include "lod.hh"

#include <limits>

#include "splashpack/internal.hh"
#include "texture.hh"

namespace splash {

namespace splashpack_detail {

namespace {

bool hasFixedCamera(const std::vector<Object>& objects) {
    return std::any_of(objects.begin(), objects.end(),
                       [](const Object& o) { return o.active && (o.fixedCamera || hasFixedCamera(o.children)); });
}

int triangleCount(const Mesh& m) {
    size_t n = 0;
    for (const auto& s : m.submeshes) n += s.size() / 3;
    return int(n);
}
// More than any mesh when it cannot be read, which is reported where the object is.
int triangleCount(const fs::path& root, const std::string& mesh) {
    try {
        return triangleCount(loadMesh(root / mesh));
    } catch (const std::exception&) {
        return std::numeric_limits<int>::max();
    }
}

// `exported`: every parent of `o` is on. `farthest`: lodFarthest of the scene.
bool expand(Object& o, const fs::path& root, bool exported, bool leaveOut, float farthest, ExportResult& res) {
    exported &= o.active;
    bool any = false;
    // Before its versions are added: they have none of their own.
    for (Object& c : o.children) any |= expand(c, root, exported, leaveOut, farthest, res);
    if (!o.mesh || (o.mesh->lods.empty() && o.mesh->lodHideFrom <= 0)) return any;
    MeshComponent& mc = *o.mesh;
    const auto drop = [&] {
        mc.lods.clear();
        mc.lodHideFrom = 0;
    };
    if (!exported) {
        drop();
        return true;
    }
    if (o.skin || o.terrain || o.spawnPool > 0 || leaveOut) {
        res.warnings.push_back(
            o.name + (o.skin            ? ": a skinned mesh has no levels of detail; they are left out"
                      : o.terrain       ? ": a terrain has no levels of detail; they are left out"
                      : o.spawnPool > 0 ? ": a spawn pool has no levels of detail; they are left out"
                                        : ": a scene with Fixed cameras has no levels of detail; they are left out"));
        drop();
        return true;
    }
    if (mc.lods.size() > kMaxLodLevels)
        res.errors.push_back(o.name + ": at most 3 levels of detail besides the mesh itself");
    float last = 0;
    int triangles = triangleCount(root, mc.mesh);
    for (size_t i = 0; i < mc.lods.size(); i++) {
        const LodLevel& l = mc.lods[i];
        const std::string which = o.name + ": level of detail " + std::to_string(i + 1);
        if (l.mesh.empty()) res.errors.push_back(which + " has no mesh");
        if (!(l.from > last)) res.errors.push_back(which + " has to start farther away than the one before it");
        last = l.from;
        if (l.mesh.empty()) continue;
        Object v;
        v.name = o.name + " (level " + std::to_string(i + 1) + ")";
        v.startActive = o.startActive;
        try {
            const Mesh mesh = loadMesh(root / l.mesh);
            const int count = triangleCount(mesh);
            if (count > triangles)
                res.warnings.push_back(which + " has " + std::to_string(count) + " triangles, more than the " +
                                       std::to_string(triangles) + " drawn nearer");
            triangles = count;
            v.mesh = lodVersion(mc, i, [&](const std::string& t) { return averageColour(loadImage(root / t)); });
            if (mc.vertexColors == VertexColorMode::Painted)
                v.mesh->paint = lodPaint(mc.paint, loadMesh(root / mc.mesh), mesh);
        } catch (const std::exception& e) {
            res.errors.push_back(which + ": " + e.what());
            continue;
        }
        o.children.push_back(std::move(v));
    }
    if (mc.lodHideFrom > 0 && !(mc.lodHideFrom > last))
        res.errors.push_back(o.name + ": it disappears before its last level of detail starts");
    if (std::max(last, mc.lodHideFrom) > farthest)
        res.warnings.push_back(o.name + ": levels of detail reach " + std::to_string(int(farthest)) +
                               " m in this scene, 8 times its GTE scaling; its distances past that count as that");
    mc.lodLevel = -1;
    return true;
}

bool usesLods(const std::vector<Object>& objects) {
    return std::any_of(objects.begin(), objects.end(), [](const Object& o) {
        return (o.mesh && o.mesh->lodLevel == 0 && (!o.mesh->lods.empty() || o.mesh->lodHideFrom > 0)) ||
               usesLods(o.children);
    });
}

}  // namespace

std::optional<Scene> expandLods(const Scene& scene, const fs::path& root, ExportResult& res) {
    if (!usesLods(scene.objects)) return std::nullopt;
    Scene out = scene;
    const bool fixed = hasFixedCamera(out.objects);
    const float farthest = lodFarthest(scene.settings.gteScaling);
    for (Object& o : out.objects) expand(o, root, true, fixed, farthest, res);
    return out;
}

uint64_t sumDrawn(const std::vector<ExpObject>& objs, const std::function<uint64_t(size_t)>& cost) {
    std::map<const Object*, uint64_t> most;  // by the object whose versions they are
    std::map<const Object*, const Object*> base;
    for (const ExpObject& e : objs)
        for (const Object& c : e.obj->children)
            if (isLodVersion(c)) base[&c] = e.obj;
    for (size_t i = 0; i < objs.size(); i++) {
        const auto b = base.find(objs[i].obj);
        uint64_t& m = most[b == base.end() ? objs[i].obj : b->second];
        m = std::max(m, cost(i));
    }
    uint64_t sum = 0;
    for (const auto& [o, m] : most) sum += m;
    return sum;
}

}  // namespace splashpack_detail

}  // namespace splash
