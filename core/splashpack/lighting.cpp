#include "splashpack/internal.hh"

namespace splash {

namespace splashpack_detail {

// PSXLightingBaker.ComputeLighting
// The sum starts at the scene's ambient colour, then is clamped like the
// lights alone were.
Color bake(Vec3 vertex, Vec3 normal, const std::vector<SceneLight>& lights, Color ambient) {
    Color fin = ambient;
    for (const SceneLight& l : lights) {
        Color c;
        auto lit = [&](float k) {
            // light.color * light.intensity * ... evaluated left to right
            c = {l.r * l.intensity, l.g * l.intensity, l.b * l.intensity};
            return k;
        };
        if (l.kind == LightKind::Directional) {
            Vec3 dir = l.forward * -1.f;
            float ndl = mfMax(0.f, dot(normal, dir));
            lit(0);
            c = {c.r * ndl, c.g * ndl, c.b * ndl};
        } else if (l.kind == LightKind::Point) {
            Vec3 dir = l.position - vertex;
            float dist = magnitude(dir);
            dir = normalized(dir);
            float ndl = mfMax(0.f, dot(normal, dir));
            float att = 1.0f / mfMax(dist * dist, 0.0001f);
            lit(0);
            c = {c.r * ndl, c.g * ndl, c.b * ndl};
            c = {c.r * att, c.g * att, c.b * att};
        } else {
            Vec3 L = l.position - vertex;
            float dist = magnitude(L);
            L = L / dist;
            float ndl = mfMax(0.f, dot(normal, L));
            float att = 1.0f / mfMax(dist * dist, 0.0001f);
            constexpr float deg2rad = 0.0174532924f;  // Mathf.Deg2Rad
            float outer = (l.spotAngle * 0.5f) * deg2rad;
            float inner = outer * 0.8f;
            if (l.innerSpotAngle > 0) inner = (l.innerSpotAngle * 0.5f) * deg2rad;
            float cosOuter = float(std::cos(double(outer)));
            float cosInner = float(std::cos(double(inner)));
            float cosAngle = dot(L, l.forward * -1.f);
            if (cosAngle >= cosOuter) {
                float sf = clampv((cosAngle - cosOuter) / (cosInner - cosOuter), 0.f, 1.f);
                sf = float(std::pow(double(sf), 4.0));
                lit(0);
                c = {c.r * ndl, c.g * ndl, c.b * ndl};
                c = {c.r * att, c.g * att, c.b * att};
                c = {c.r * sf, c.g * sf, c.b * sf};
            }
        }
        fin.r += c.r;
        fin.g += c.g;
        fin.b += c.b;
    }
    fin.r = clampv(fin.r, 0.f, 0.8f);
    fin.g = clampv(fin.g, 0.f, 0.8f);
    fin.b = clampv(fin.b, 0.f, 0.8f);
    return fin;
}

}  // namespace splashpack_detail

// PSXMesh.RecalculateSmoothNormals: average over vertices with identical
// positions (exact float equality, as Dictionary<Vector3> keys).
std::vector<Vec3> smoothNormals(const Mesh& m) {
    struct K {
        float x, y, z;
        bool operator<(const K& o) const {
            if (x != o.x) return x < o.x;
            if (y != o.y) return y < o.y;
            return z < o.z;
        }
    };
    std::map<K, std::vector<size_t>> groups;
    for (size_t i = 0; i < m.positions.size(); i++)
        groups[{m.positions[i].x, m.positions[i].y, m.positions[i].z}].push_back(i);
    std::vector<Vec3> out(m.positions.size());
    for (auto& [k, idx] : groups) {
        Vec3 s{};
        for (size_t i : idx) s = s + m.normals[i];
        s = normalized(s);
        for (size_t i : idx) out[i] = s;
    }
    return out;
}

namespace splashpack_detail {

SceneLight sceneLight(const FlatObject& fo) {
    const LightComponent& l = *fo.object->light;
    return {l.kind,       fo.worldPosition, rotate(fo.worldRotation, {0, 0, 1}), l.color[0], l.color[1], l.color[2],
            l.intensity, l.spotAngle,      l.innerSpotAngle};
}

static constexpr int kFacingBakes = 8;

// World-space positions and lighting normals, then one colour per vertex as
// the mesh component's colour mode picks it.
std::vector<Color> meshColors(const FlatObject& fo, const MeshComponent& mc, const Mesh& m,
                              const std::vector<SceneLight>& lights, Color ambient) {
    std::vector<Color> out(m.positions.size());
    bool hasColors = mc.vertexColors == VertexColorMode::Mesh && m.colors.size() == m.positions.size();
    // A painted layer that does not fit the mesh (the model was reimported
    // with other vertices) is not used: the mesh exports baked lighting and
    // the editor warns. A byte is taken as the middle of its step, (byte +
    // 0.5) / 255, which colorToPsx truncates back to the byte: a layer taken
    // from another mode's export gives every vertex the bytes that mode did.
    // Corners made where a face is cut at a texture repeat interpolate the
    // colour, and there the 8-bit layer can land one step off the float one.
    VertexColorMode mode = mc.vertexColors;
    if (mode == VertexColorMode::Painted && mc.paint.size() != m.positions.size()) mode = VertexColorMode::Baked;
    std::vector<Vec3> lightNormals;
    if (mode == VertexColorMode::Baked) lightNormals = mc.smoothNormals ? smoothNormals(m) : m.normals;
    // A mesh that faces the camera has no heading of its own: baked as the
    // average of eight round the circle, so its light does not depend on where
    // it was placed pointing.
    std::vector<FlatObject> turns;
    if (mode == VertexColorMode::Baked && facingOf(*fo.object) != Facing::None)
        for (int k = 0; k < kFacingBakes; k++) {
            const float a = float(k) * (3.14159265f / float(kFacingBakes));  // half the angle
            turns.push_back(facedObject(fo, {0, std::sin(a), 0, std::cos(a)}));
        }
    for (size_t i = 0; i < m.positions.size(); i++) {
        switch (mode) {
            case VertexColorMode::Painted:
                out[i] = {(mc.paint[i][0] + 0.5f) / 255.f, (mc.paint[i][1] + 0.5f) / 255.f, (mc.paint[i][2] + 0.5f) / 255.f};
                break;
            case VertexColorMode::Flat:
                out[i] = {mc.flatColor[0] / 255.f, mc.flatColor[1] / 255.f, mc.flatColor[2] / 255.f};
                break;
            case VertexColorMode::Mesh:
                out[i] = hasColors ? Color{m.colors[i][0], m.colors[i][1], m.colors[i][2]} : Color{0.5f, 0.5f, 0.5f};
                break;
            default:
                if (!turns.empty()) {
                    Color sum;
                    for (const FlatObject& t : turns) {
                        const Color c = bake(t.localToWorld.point(m.positions[i]), normalized(rotate(t.worldRotation, lightNormals[i])),
                                             lights, ambient);
                        sum = {sum.r + c.r, sum.g + c.g, sum.b + c.b};
                    }
                    out[i] = {sum.r / kFacingBakes, sum.g / kFacingBakes, sum.b / kFacingBakes};
                    break;
                }
                out[i] = bake(fo.localToWorld.point(m.positions[i]),
                              normalized(rotate(fo.worldRotation, lightNormals[i])), lights, ambient);
                break;
        }
    }
    return out;
}

}  // namespace splashpack_detail

std::vector<Vec3> exportVertexColors(const std::vector<FlatObject>& flat, const FlatObject& object,
                                     const Mesh& mesh, const std::array<float, 3>& ambient) {
    std::vector<Vec3> out;
    if (!object.object->mesh || mesh.normals.size() != mesh.positions.size()) return out;
    std::vector<SceneLight> lights;
    for (const FlatObject& fo : flat)
        if (fo.activeInHierarchy && fo.object->light && fo.object->light->enabled) lights.push_back(sceneLight(fo));
    for (const Color& c : meshColors(object, *object.object->mesh, mesh, lights, {ambient[0], ambient[1], ambient[2]})) out.push_back({c.r, c.g, c.b});
    return out;
}

}  // namespace splash
