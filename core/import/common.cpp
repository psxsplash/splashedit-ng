#include "import/internal.hh"

namespace splash::importimpl {

[[noreturn]] void fail(const std::string& msg) { throw std::runtime_error(msg); }

// The running importModel's ImportProgress on this thread, null for none.
thread_local ImportProgress* t_progress = nullptr;

// A point where the import may stop: throws ImportCancelled once it is
// cancelled, else moves the fraction done up to `fraction` (none: unchanged).
void checkpoint(float fraction) {
    ImportProgress* p = t_progress;
    if (!p) return;
    if (p->cancel.load(std::memory_order_relaxed)) throw ImportCancelled();
    p->checks.fetch_add(1, std::memory_order_relaxed);
    if (fraction > p->fraction.load(std::memory_order_relaxed)) p->fraction.store(fraction, std::memory_order_relaxed);
}

// The running importClips' target on this thread, null for importModel, and
// the animated nodes it left out, by name.
thread_local const ClipTarget* t_clips = nullptr;
thread_local std::set<std::string>* t_dropped = nullptr;

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A file name stem safe on every platform the editor runs on.
std::string safeStem(const fs::path& p) {
    std::u8string u = p.stem().u8string();
    std::string s;
    for (char8_t c : u) s += std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' ? char(c) : '_';
    return s.empty() ? std::string("model") : s;
}

std::string projectPath(const fs::path& rel) {
    std::u8string u = rel.generic_u8string();
    return std::string(u.begin(), u.end());
}

Pixels decode(const std::vector<unsigned char>& bytes, const std::string& what) {
    std::optional<Pixels> px = decodeRgba(bytes);
    if (!px) fail(what + " is not a PNG or JPEG image (" + stbi_failure_reason() + ")");
    return std::move(*px);
}

// Scales the image down so neither side exceeds kMaxTextureSide.
bool fit(Pixels& px) {
    if (px.w <= kMaxTextureSide && px.h <= kMaxTextureSide) return false;
    float s = float(kMaxTextureSide) / float(std::max(px.w, px.h));
    int w = std::max(1, int(std::lround(px.w * s))), h = std::max(1, int(std::lround(px.h * s)));
    std::vector<unsigned char> out(size_t(w) * h * 4);
    stbir_resize_uint8_srgb(px.rgba.data(), px.w, px.h, 0, out.data(), w, h, 0, STBIR_RGBA);
    px.w = w;
    px.h = h;
    px.rgba = std::move(out);
    return true;
}

// Unit length; up for a degenerate vector, so a sliver triangle still lights.
Vec3 unit(Vec3 v) {
    float l = std::sqrt(dot(v, v));
    return l > 0 ? Vec3{v.x / l, v.y / l, v.z / l} : Vec3{0, 1, 0};
}

// Mirroring, and a node with a negative determinant, each flip which way a
// triangle faces, so the winding is reversed once for the mirror and again for
// each negative scale: `reverse` is true for a node with a non-negative one.
void addTriangle(std::vector<int>& sm, int i0, int i1, int i2, bool reverse) {
    if (reverse) std::swap(i1, i2);
    sm.insert(sm.end(), {i0, i1, i2});
}

// Flat shading for a triangle made of three fresh vertices: every corner gets
// the face normal.
void addFlatTriangle(Mesh& mesh, std::vector<int>& sm, int c0, int c1, int c2, bool reverse) {
    if (reverse) std::swap(c1, c2);
    const Vec3 &p0 = mesh.positions[size_t(c0)], &p1 = mesh.positions[size_t(c1)], &p2 = mesh.positions[size_t(c2)];
    Vec3 fn = unit(cross(p1 - p0, p2 - p0));
    for (int ci : {c0, c1, c2}) mesh.normals[size_t(ci)] = fn;
    sm.insert(sm.end(), {c0, c1, c2});
}

// `mat`'s normal and occlusion maps baked into its base image, at the base's
// full size. A map that cannot be read or decoded is left out with a warning.
void bakeMaterialDetail(Pixels& px, const SourceMaterial& mat, std::vector<std::string>& warnings) {
    auto read = [&](const auto& load, const char* kind) -> std::optional<RgbaImage> {
        if (!load) return std::nullopt;
        std::optional<RgbaImage> img;
        try {
            if (std::optional<std::vector<unsigned char>> bytes = load()) img = decodeRgba(*bytes);
        } catch (const std::runtime_error&) {
        }
        if (!img)
            warnings.push_back(std::string("the ") + kind + " map of material '" + mat.name +
                               "' is not a PNG or JPEG image that could be read, it is left out of the texture");
        return img;
    };
    std::optional<RgbaImage> normal = read(mat.loadNormal, "normal"), occlusion = read(mat.loadOcclusion, "occlusion");
    bakeSurfaceDetail(px, {normal ? &*normal : nullptr, mat.normalScale, occlusion ? &*occlusion : nullptr,
                           mat.occlusionChannel, mat.occlusionStrength});
}

Aff mul(const Aff& a, const Aff& b) {
    Aff r;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++)
            r.m[i][j] =
                a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + (j == 3 ? a.m[i][3] : 0.0);
    return r;
}

// The inverse; identity for a singular matrix.
Aff inverse(const Aff& a) {
    const auto& m = a.m;
    double c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2],
           c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    double det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    Aff out;
    if (std::fabs(det) < 1e-300) return out;
    double id = 1.0 / det;
    double r[3][3] = {
        {c00 * id, (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * id, (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * id},
        {c01 * id, (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * id, (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * id},
        {c02 * id, (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * id, (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * id}};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) out.m[i][j] = r[i][j];
        out.m[i][3] = -(r[i][0] * m[0][3] + r[i][1] * m[1][3] + r[i][2] * m[2][3]);
    }
    return out;
}

// From a column-major 4x4 (glTF, cgltf).
Aff affOf(const float* c) {
    Aff a;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++) a.m[i][j] = c[j * 4 + i];
    return a;
}

Aff affOf(const ufbx_matrix& u) {
    Aff a;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++) a.m[i][j] = u.cols[j].v[i];
    return a;
}

// Translation, rotation, scale composed, as Matrix4x4.TRS.
Aff affOf(const Transform& t) {
    double x = t.rotation.x, y = t.rotation.y, z = t.rotation.z, w = t.rotation.w;
    double n = std::sqrt(x * x + y * y + z * z + w * w);
    if (n > 0) x /= n, y /= n, z /= n, w /= n;
    const double R[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)},
                            {2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)},
                            {2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)}};
    const double s[3] = {t.scale.x, t.scale.y, t.scale.z}, p[3] = {t.position.x, t.position.y, t.position.z};
    Aff a;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) a.m[i][j] = R[i][j] * s[j];
        a.m[i][3] = p[i];
    }
    return a;
}

// S M S, S the X mirror: right-handed to the .mesh space and back.
Aff mirrored(const Aff& a) {
    Aff r = a;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++)
            if ((i == 0) != (j == 0)) r.m[i][j] = -r.m[i][j];
    return r;
}

bool isIdentity(const Aff& a) {
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++)
            if (std::fabs(a.m[i][j] - (i == j ? 1.0 : 0.0)) > 1e-9) return false;
    return true;
}

// Splits a right-handed affine matrix, basis columns c[0..2] and translation
// t, into translation, rotation and scale (a negative determinant goes to the
// X scale; shear is dropped), then takes it to the .mesh space. With S the X
// mirror, the node's matrix there is S M S: the translation's X negated, the
// scale unchanged, and the rotation S R S, which is the quaternion
// (x, -y, -z, w).
Transform mirroredTrs(const double c[3][3], const double t[3]) {
    auto dot3 = [](const double* a, const double* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    auto len = [&](const double* a) { return std::sqrt(dot3(a, a)); };
    double cr[3] = {c[1][1] * c[2][2] - c[1][2] * c[2][1], c[1][2] * c[2][0] - c[1][0] * c[2][2],
                    c[1][0] * c[2][1] - c[1][1] * c[2][0]};
    double det = dot3(c[0], cr);
    double sx = len(c[0]);
    if (det < 0) sx = -sx;
    double r0[3] = {1, 0, 0}, r1[3] = {0, 1, 0}, r2[3];
    if (sx != 0)
        for (int k = 0; k < 3; k++) r0[k] = c[0][k] / sx;
    double p = dot3(c[1], r0);
    double u[3] = {c[1][0] - p * r0[0], c[1][1] - p * r0[1], c[1][2] - p * r0[2]};
    double sy = len(u);
    if (sy > 0)
        for (int k = 0; k < 3; k++) r1[k] = u[k] / sy;
    r2[0] = r0[1] * r1[2] - r0[2] * r1[1];
    r2[1] = r0[2] * r1[0] - r0[0] * r1[2];
    r2[2] = r0[0] * r1[1] - r0[1] * r1[0];
    double sz = dot3(c[2], r2);
    // R[row][col], the columns r0 r1 r2; then the quaternion of R.
    double R[3][3] = {{r0[0], r1[0], r2[0]}, {r0[1], r1[1], r2[1]}, {r0[2], r1[2], r2[2]}};
    double qx, qy, qz, qw, tr = R[0][0] + R[1][1] + R[2][2];
    if (tr > 0) {
        double s = std::sqrt(tr + 1.0) * 2;
        qw = 0.25 * s, qx = (R[2][1] - R[1][2]) / s, qy = (R[0][2] - R[2][0]) / s, qz = (R[1][0] - R[0][1]) / s;
    } else if (R[0][0] > R[1][1] && R[0][0] > R[2][2]) {
        double s = std::sqrt(1.0 + R[0][0] - R[1][1] - R[2][2]) * 2;
        qw = (R[2][1] - R[1][2]) / s, qx = 0.25 * s, qy = (R[0][1] + R[1][0]) / s, qz = (R[0][2] + R[2][0]) / s;
    } else if (R[1][1] > R[2][2]) {
        double s = std::sqrt(1.0 + R[1][1] - R[0][0] - R[2][2]) * 2;
        qw = (R[0][2] - R[2][0]) / s, qx = (R[0][1] + R[1][0]) / s, qy = 0.25 * s, qz = (R[1][2] + R[2][1]) / s;
    } else {
        double s = std::sqrt(1.0 + R[2][2] - R[0][0] - R[1][1]) * 2;
        qw = (R[1][0] - R[0][1]) / s, qx = (R[0][2] + R[2][0]) / s, qy = (R[1][2] + R[2][1]) / s, qz = 0.25 * s;
    }
    double ql = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
    if (qw < 0) ql = -ql;  // one sign for the same rotation, w >= 0
    Transform out;
    out.position = {float(-t[0]) + 0.0f, float(t[1]), float(t[2])};  // + 0 turns -0 into 0
    out.rotation = {float(qx / ql), float(-qy / ql) + 0.0f, float(-qz / ql) + 0.0f, float(qw / ql)};
    out.scale = {float(sx), float(sy), float(sz)};
    return out;
}

// A node name as a file name: letters, digits, '-' and '_' kept, the rest '_'.
std::string safeName(const std::string& name) {
    std::string s;
    for (char c : name) s += std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' ? c : '_';
    return s.empty() ? std::string("node") : s;
}

// `want` cut to the 24 characters psxsplash keeps, then numbered (_2, _3,
// still at most 24) until no name in `taken` (lower case) matches it in any
// case; the result goes into `taken`.
std::string uniqueClipName(const std::string& want, std::set<std::string>& taken) {
    const std::string base = want.substr(0, 24);
    std::string name = base;
    for (int k = 2; taken.count(lower(name)); k++) {
        const std::string suffix = "_" + std::to_string(k);
        name = base.substr(0, 24 - suffix.size()) + suffix;
    }
    taken.insert(lower(name));
    return name;
}

// Each clip's file stem and name, in order. Clip names are what
// SkinnedAnim.Play takes. The stem is the take made file-safe and unique
// (in any case) among the clips; the name is the one settings.clipNames
// gives "<prefix><stem>", else the stem numbered away from those names and
// from `taken`, so two clips never share a name.
std::vector<std::pair<std::string, std::string>> nameClips(const std::vector<AnimClip>& clips,
                                                           const ImportSettings& settings, const std::string& prefix,
                                                           std::set<std::string> taken) {
    std::vector<std::pair<std::string, std::string>> out;
    std::set<std::string> stems;
    for (const AnimClip& c : clips) out.push_back({uniqueClipName(safeName(c.name), stems), {}});
    for (auto& [stem, name] : out) {
        auto it = settings.clipNames.find(prefix + stem);
        if (it != settings.clipNames.end()) taken.insert(lower(name = it->second));
    }
    for (auto& [stem, name] : out)
        if (name.empty()) name = uniqueClipName(stem, taken);
    return out;
}

// For importClips: an animated node that is not a joint, left out.
void dropped(const std::string& node) {
    if (t_dropped) t_dropped->insert(node);
}

// Quaternion product a * b: b's rotation, then a's.
Quat mulQuat(Quat a, Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

// Applies the settings, counts triangles, then writes the textures, the baked
// .mesh and one .mesh per node with geometry, all named after `stem`.
// A right-handed matrix as a .mesh space transform.
Transform trsOf(const Aff& a) {
    double c[3][3], t[3];
    for (int k = 0; k < 3; k++) {
        for (int r = 0; r < 3; r++) c[k][r] = a.m[r][k];
        t[k] = a.m[k][3];
    }
    return mirroredTrs(c, t);
}

}  // namespace splash::importimpl
