#include "lod.hh"

#include <limits>

namespace splash {

std::array<float, 3> averageColour(const Image& img) {
    std::array<double, 3> sum{};
    double weight = 0;
    for (const Image::Px& p : img.pixels) {
        if (p.a < 0.5f) continue;
        sum[0] += p.r, sum[1] += p.g, sum[2] += p.b;
        weight += 1;
    }
    if (weight == 0) return {1, 1, 1};
    // The GPU draws texel * colour / 128, an untextured triangle the colour itself.
    weight *= 128.0 / 255.0;
    return {float(sum[0] / weight), float(sum[1] / weight), float(sum[2] / weight)};
}

MeshComponent lodVersion(const MeshComponent& base, size_t level,
                         const std::function<std::array<float, 3>(const std::string&)>& average) {
    MeshComponent v = base;
    v.mesh = base.lods[level].mesh;
    v.paint.clear();
    v.shadow = ShadowMode::Off;
    v.lods.clear();
    v.lodHideFrom = 0;
    v.hidden = false;  // hidden with the object, by the engine
    v.lodLevel = int(level) + 1;
    if (!base.lods[level].untextured) return v;
    for (Material& m : v.materials) {
        if (m.texture.empty()) continue;
        const std::array<float, 3> a = average(m.texture);
        for (size_t c = 0; c < 3; c++) m.color[c] = a[c];
        m.texture.clear();
        m.shine = {};
    }
    return v;
}

std::vector<std::array<uint8_t, 3>> lodPaint(const std::vector<std::array<uint8_t, 3>>& paint, const Mesh& base,
                                             const Mesh& version) {
    std::vector<std::array<uint8_t, 3>> out;
    if (paint.empty() || paint.size() != base.positions.size()) return out;
    const bool normals =
        base.normals.size() == base.positions.size() && version.normals.size() == version.positions.size();
    out.reserve(version.positions.size());
    for (size_t i = 0; i < version.positions.size(); i++) {
        float best = std::numeric_limits<float>::max(), facing = -2;
        size_t at = 0;
        for (size_t j = 0; j < base.positions.size(); j++) {
            const float d = sqrMagnitude(base.positions[j] - version.positions[i]);
            if (d > best) continue;
            const float f = normals ? dot(base.normals[j], version.normals[i]) : 0;
            if (d == best && f <= facing) continue;
            best = d, facing = f, at = j;
        }
        out.push_back(paint[at]);
    }
    return out;
}

}  // namespace splash
