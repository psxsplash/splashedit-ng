#include "facing.hh"

#include "scene/internal.hh"

namespace splash {

std::string facingProblem(const Object& o) {
    if (o.skin) return "a skinned mesh";
    if (o.terrain) return "a terrain";
    if (o.decal) return "a decal";
    return {};
}

Facing facingOf(const Object& o) {
    if (!o.mesh || o.mesh->facing == Facing::None || !facingProblem(o).empty()) return Facing::None;
    return o.mesh->facing;
}

Quat axesRotation(Vec3 r, Vec3 u, Vec3 f) {
    // Shepperd's method over the matrix with columns r, u, f.
    const float t[4] = {r.x + u.y + f.z, r.x - u.y - f.z, u.y - r.x - f.z, f.z - r.x - u.y};
    int k = 0;
    for (int i = 1; i < 4; i++)
        if (t[i] > t[k]) k = i;
    const float s = std::sqrt(std::max(0.f, t[k] + 1.f)) * 2.f;
    if (s <= 0) return {};
    switch (k) {
        case 0:
            return {(u.z - f.y) / s, (f.x - r.z) / s, (r.y - u.x) / s, s / 4.f};
        case 1:
            return {s / 4.f, (u.x + r.y) / s, (f.x + r.z) / s, (u.z - f.y) / s};
        case 2:
            return {(u.x + r.y) / s, s / 4.f, (f.y + u.z) / s, (f.x - r.z) / s};
        default:
            return {(f.x + r.z) / s, (f.y + u.z) / s, s / 4.f, (r.y - u.x) / s};
    }
}

namespace {

// The heading of a rotation, radians about Y, as psxsplash reads it.
float heading(Quat q) {
    Vec3 d = rotate(q, {0, 0, 1});
    if (std::fabs(d.y) > 4090.f / 4096.f) d = rotate(q, {0, 1, 0}) * (d.y < 0 ? 1.f : -1.f);
    return std::atan2(d.x, d.z);
}

Quat turnY(float radians) { return {0, std::sin(radians * 0.5f), 0, std::cos(radians * 0.5f)}; }

}  // namespace

Quat withoutHeading(Quat q) { return sceneimpl::mul(turnY(-heading(q)), q); }

FlatObject facedObject(const FlatObject& fo, Quat camera) {
    const Facing f = facingOf(*fo.object);
    if (f == Facing::None) return fo;
    constexpr float kPi = 3.14159265f;
    FlatObject out = fo;
    const Quat turn = f == Facing::Upright ? turnY(heading(camera) + kPi) : sceneimpl::mul(camera, turnY(kPi));
    out.worldRotation = sceneimpl::mul(turn, withoutHeading(fo.worldRotation));
    out.localToWorld = Mat34::trs(out.worldPosition, out.worldRotation, out.lossyScale);
    return out;
}

std::vector<FlatObject> facingTurns(const FlatObject& fo) {
    std::vector<FlatObject> out;
    if (facingOf(*fo.object) == Facing::None) return out;
    for (int k = 0; k < 8; k++) out.push_back(facedObject(fo, turnY(float(k) * (3.14159265f / 4.f))));
    return out;
}

Bounds facingBounds(Facing facing, const Mat34& m, const Vec3* points, size_t count) {
    const Vec3 at = m.position();
    float r2 = 0, lo = 0, hi = 0;
    for (size_t i = 0; i < count; i++) {
        const Vec3 p = m.point(points[i]) - at;
        r2 = std::max(r2, p.x * p.x + p.z * p.z + (facing == Facing::Full ? p.y * p.y : 0.f));
        lo = i ? std::min(lo, p.y) : p.y;
        hi = i ? std::max(hi, p.y) : p.y;
    }
    const float r = std::sqrt(r2);
    if (facing == Facing::Full) lo = -r, hi = r;
    Bounds b;
    b.setMinMax(at + Vec3{-r, lo, -r}, at + Vec3{r, hi, r});
    return b;
}

}  // namespace splash
