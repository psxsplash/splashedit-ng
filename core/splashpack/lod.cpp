#include "splashpack/internal.hh"

#include "texture.hh"

namespace splash {

namespace splashpack_detail {

namespace {

// The average of a texture's opaque texels, as a factor of the material's colour.
std::array<float, 3> averageColour(const Image& img) {
    std::array<double, 3> sum{};
    double weight = 0;
    for (const Image::Px& p : img.pixels) {
        if (p.a < 0.5f) continue;
        sum[0] += p.r, sum[1] += p.g, sum[2] += p.b;
        weight += 1;
    }
    if (weight == 0) return {1, 1, 1};
    return {float(sum[0] / weight), float(sum[1] / weight), float(sum[2] / weight)};
}

bool hasFixedCamera(const std::vector<Object>& objects) {
    return std::any_of(objects.begin(), objects.end(), [](const Object& o) { return o.fixedCamera || hasFixedCamera(o.children); });
}

bool expand(Object& o, const fs::path& root, bool leaveOut, ExportResult& res) {
    bool any = false;
    // Before its versions are added: they have none of their own.
    for (Object& c : o.children) any |= expand(c, root, leaveOut, res);
    if (!o.mesh || (o.mesh->lods.empty() && o.mesh->lodHideFrom <= 0)) return any;
    MeshComponent& mc = *o.mesh;
    const auto drop = [&] {
        mc.lods.clear();
        mc.lodHideFrom = 0;
    };
    if (!o.active) {
        drop();
        return any;
    }
    if (o.skin || leaveOut) {
        res.warnings.push_back(o.name + (o.skin ? ": a skinned mesh has no levels of detail; they are left out"
                                                : ": a scene with Fixed cameras has no levels of detail; they are left out"));
        drop();
        return any;
    }
    if (mc.lods.size() > kMaxLodLevels) res.errors.push_back(o.name + ": at most 3 levels of detail besides the mesh itself");
    float last = 0;
    for (size_t i = 0; i < mc.lods.size(); i++) {
        const LodLevel& l = mc.lods[i];
        const std::string which = o.name + ": level of detail " + std::to_string(i + 1);
        if (l.mesh.empty()) res.errors.push_back(which + " has no mesh");
        if (!(l.from > last)) res.errors.push_back(which + " has to start farther away than the one before it");
        last = l.from;
        Object v;
        v.startActive = o.startActive;
        v.mesh = mc;
        v.mesh->mesh = l.mesh;
        v.mesh->paint.clear();
        v.mesh->shadow = ShadowMode::Off;
        v.mesh->lods.clear();
        v.mesh->lodHideFrom = 0;
        v.mesh->lodLevel = int(i) + 1;
        if (l.untextured)
            for (Material& m : v.mesh->materials) {
                if (m.texture.empty()) continue;
                const std::array<float, 3> average = averageColour(loadImage(root / m.texture));
                for (size_t c = 0; c < 3; c++) m.color[c] *= average[c];
                m.texture.clear();
                m.shine = {};
            }
        o.children.push_back(std::move(v));
    }
    if (mc.lodHideFrom > 0 && !(mc.lodHideFrom > last))
        res.errors.push_back(o.name + ": it disappears before its last level of detail starts");
    mc.lodLevel = -1;
    return true;
}

bool usesLods(const std::vector<Object>& objects) {
    return std::any_of(objects.begin(), objects.end(), [](const Object& o) {
        return (o.mesh && o.mesh->lodLevel == 0 && (!o.mesh->lods.empty() || o.mesh->lodHideFrom > 0)) || usesLods(o.children);
    });
}

}  // namespace

std::optional<Scene> expandLods(const Scene& scene, const fs::path& root, ExportResult& res) {
    if (!usesLods(scene.objects)) return std::nullopt;
    Scene out = scene;
    const bool fixed = hasFixedCamera(out.objects);
    for (Object& o : out.objects) expand(o, root, fixed, res);
    return out;
}

}  // namespace splashpack_detail

}  // namespace splash
