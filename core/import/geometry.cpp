#include "import/internal.hh"

namespace splash {

using namespace importimpl;

// Normals from the faces: each corner gets the sum of the face normals at its
// position that are within `degrees` of its own face's, each weighted by the
// angle its triangle makes there, so a cube corner takes its three sides
// evenly. Corners holding the same vertex and normal share one vertex.
void recomputeNormals(Mesh& mesh, float degrees) {
    std::vector<std::array<int, 3>> tris;
    for (const std::vector<int>& sm : mesh.submeshes)
        for (size_t i = 0; i + 2 < sm.size(); i += 3) tris.push_back({sm[i], sm[i + 1], sm[i + 2]});
    std::vector<Vec3> face(tris.size());
    std::vector<std::array<float, 3>> angle(tris.size());
    std::map<std::array<float, 3>, std::vector<std::pair<size_t, int>>> around;  // position -> (triangle, corner)
    auto key = [&](int v) {
        const Vec3& p = mesh.positions[size_t(v)];
        return std::array<float, 3>{p.x + 0.0f, p.y + 0.0f, p.z + 0.0f};  // + 0 turns -0 into 0
    };
    for (size_t t = 0; t < tris.size(); t++) {
        const Vec3 p[3] = {mesh.positions[size_t(tris[t][0])], mesh.positions[size_t(tris[t][1])],
                           mesh.positions[size_t(tris[t][2])]};
        // A sliver (three corners on a line) has no direction of its own: a
        // zero face normal, so it neither shades its neighbours nor takes a
        // made-up one (unit() of a zero vector is +Y).
        face[t] = degenerateTriangle(p[0], p[1], p[2]) ? Vec3{} : unit(cross(p[1] - p[0], p[2] - p[0]));
        for (int c = 0; c < 3; c++) {
            Vec3 a = p[(c + 1) % 3] - p[c], b = p[(c + 2) % 3] - p[c];
            float la = magnitude(a), lb = magnitude(b);
            angle[t][size_t(c)] = la > 0 && lb > 0 ? std::acos(std::clamp(dot(a, b) / (la * lb), -1.0f, 1.0f)) : 0.0f;
            around[key(tris[t][size_t(c)])].push_back({t, c});
        }
    }
    const float limit = float(std::cos(double(degrees) * 3.14159265358979 / 180.0)) - 1e-5f;
    Mesh out;
    out.skin = mesh.skin;
    if (out.skin) out.skin->vertexJoints.clear(), out.skin->vertexWeights.clear();
    std::map<std::tuple<int, float, float, float>, int> made;  // (vertex, normal) -> new vertex
    size_t t = 0;
    for (std::vector<int>& sm : mesh.submeshes) {
        std::vector<int> outSm;
        for (size_t i = 0; i + 2 < sm.size(); i += 3, t++)
            for (int c = 0; c < 3; c++) {
                const int v = tris[t][size_t(c)];
                Vec3 sum{};
                const bool sliver = sqrMagnitude(face[t]) == 0;  // takes the faces around it, any angle
                for (auto [u, cu] : around[key(v)])
                    if (sliver || dot(face[u], face[t]) >= limit) sum = sum + face[u] * angle[u][size_t(cu)];
                // A sliver corner with no face of its own around it (a vertex
                // only the sliver uses) takes the faces around the sliver's other corners.
                if (sliver && sqrMagnitude(sum) == 0)
                    for (int k = 1; k < 3; k++)
                        for (auto [u, cu] : around[key(tris[t][size_t((c + k) % 3)])])
                            sum = sum + face[u] * angle[u][size_t(cu)];
                Vec3 n = face[t];
                if (sqrMagnitude(sum) > 0)
                    n = unit(sum);
                else if (sliver)
                    n = size_t(v) < mesh.normals.size() ? mesh.normals[size_t(v)] : Vec3{0, 1, 0};
                auto [it, fresh] = made.try_emplace({v, n.x, n.y, n.z}, int(out.positions.size()));
                if (fresh) {
                    out.positions.push_back(mesh.positions[size_t(v)]);
                    out.normals.push_back(n);
                    if (!mesh.uv.empty()) out.uv.push_back(mesh.uv[size_t(v)]);
                    if (!mesh.colors.empty()) out.colors.push_back(mesh.colors[size_t(v)]);
                    if (out.skin) {
                        out.skin->vertexJoints.push_back(mesh.skin->vertexJoints[size_t(v)]);
                        out.skin->vertexWeights.push_back(mesh.skin->vertexWeights[size_t(v)]);
                    }
                }
                outSm.push_back(it->second);
            }
        out.submeshes.push_back(std::move(outSm));
    }
    mesh = std::move(out);
}

namespace importimpl {

// The settings that change geometry, in the .mesh space. Z up turns the model
// -90 degrees about X, (x, y, z) -> (x, z, -y), which the X mirror leaves as
// it is: the baked mesh and the top-level nodes turn. The scale multiplies the
// baked mesh, every node translation and every node mesh, which scales the
// composed tree by the same amount. A root-space node mesh turns with the
// baked one. Skeletons and clips live in that space too: with A the turn and
// scale, every joint's rest and keys become A L A^-1 and every inverse bind
// A M A^-1, which skins A v the way the file skinned v.
void applySettings(Sink& baked, std::vector<NodeBuild>& nodes, std::vector<AnimClip>& clips, const ImportSettings& s) {
    const bool turn = s.up == UpAxis::ZUp;
    const float k = s.scale;
    auto turned = [&](Vec3 v) { return turn ? Vec3{v.x, v.z, -v.y + 0.0f} : v; };
    const float h = std::sqrt(0.5f);
    auto turnedQuat = [&](Quat q) { return turn ? mulQuat(mulQuat({-h, 0, 0, h}, q), {h, 0, 0, h}) : q; };
    auto turnedScale = [&](Vec3 v) { return turn ? Vec3{v.x, v.z, v.y} : v; };
    auto skin = [&](Mesh& mesh) {
        if (!mesh.skin) return;
        for (Joint& j : mesh.skin->joints) {
            j.position = turned(j.position) * k;
            j.rotation = turnedQuat(j.rotation);
            j.scale = turnedScale(j.scale);
        }
        // T = rows (1 0 0) (0 0 1) (0 -1 0): T L T^T, then k T t.
        for (std::array<float, 12>& m : mesh.skin->inverseBind) {
            if (turn) {
                const int src[3] = {0, 2, 1};
                const float sign[3] = {1, 1, -1};
                std::array<float, 12> r = m;
                for (int i = 0; i < 3; i++) {
                    for (int j = 0; j < 3; j++)
                        r[size_t(i * 4 + j)] = sign[i] * sign[j] * m[size_t(src[i] * 4 + src[j])] + 0.0f;
                    r[size_t(i * 4 + 3)] = sign[i] * m[size_t(src[i] * 4 + 3)] + 0.0f;
                }
                m = r;
            }
            for (int i = 0; i < 3; i++) m[size_t(i * 4 + 3)] *= k;
        }
    };
    for (Vec3& p : baked.mesh.positions) p = turned(p) * k;
    for (Vec3& n : baked.mesh.normals) n = turned(n);
    skin(baked.mesh);
    for (NodeBuild& nb : nodes) {
        if (nb.parent < 0 && turn) {
            nb.transform.position = turned(nb.transform.position);
            nb.transform.rotation = mulQuat({-h, 0, 0, h}, nb.transform.rotation);
        }
        nb.transform.position = nb.transform.position * k;
        if (!nb.local) continue;
        for (Vec3& p : nb.local->mesh.positions) p = (nb.rootSpace ? turned(p) : p) * k;
        if (nb.rootSpace)
            for (Vec3& n : nb.local->mesh.normals) n = turned(n);
        skin(nb.local->mesh);
    }
    for (AnimClip& c : clips)
        for (AnimChannel& ch : c.channels)
            for (size_t i = 0; i < ch.times.size(); i++) {
                float* v = &ch.values[i * (ch.property == AnimProperty::Rotation ? 4 : 3)];
                if (ch.property == AnimProperty::Rotation) {
                    Quat q = turnedQuat({v[0], v[1], v[2], v[3]});
                    v[0] = q.x, v[1] = q.y, v[2] = q.z, v[3] = q.w;
                } else {
                    Vec3 p = ch.property == AnimProperty::Position ? turned({v[0], v[1], v[2]}) * k
                                                                   : turnedScale({v[0], v[1], v[2]});
                    v[0] = p.x, v[1] = p.y, v[2] = p.z;
                }
            }
    if (s.normals == Normals::Recompute) {
        recomputeNormals(baked.mesh, s.smoothingAngle);
        for (NodeBuild& nb : nodes)
            if (nb.local) recomputeNormals(nb.local->mesh, s.smoothingAngle);
    }
}

// targetTriangles: the baked mesh is simplified toward the whole target, each
// node mesh toward its share of it, in proportion to its triangles (at least
// 4, at most all it has). A simplified mesh gets its normals recomputed: the
// file's are per corner and do not survive vertices moving away.
void reduce(ImportedModel& out, Sink& baked, std::vector<NodeBuild>& nodes, const ImportSettings& s) {
    const int target = s.targetTriangles, total = baked.triangles();
    if (target <= 0 || target >= total) return;
    bool any = false;
    auto simplify = [&](Mesh& mesh, int t) {
        checkpoint();
        const SimplifyResult r = simplifyToTriangles(mesh, t);
        if (r.after == r.before) return r;
        recomputeNormals(mesh, s.smoothingAngle);
        any = true;
        return r;
    };
    const SimplifyResult r = simplify(baked.mesh, target);
    long long nodeTotal = 0;
    for (const NodeBuild& nb : nodes)
        if (nb.local) nodeTotal += nb.local->triangles();
    for (NodeBuild& nb : nodes) {
        if (!nb.local || nodeTotal <= 0) continue;
        const int own = nb.local->triangles();
        const int share = int((long long)target * own / nodeTotal);
        simplify(nb.local->mesh, std::clamp(share, std::min(own, 4), own));
    }
    if (r.after > target)
        out.warnings.push_back("simplified to " + std::to_string(r.after) + " triangles, not the target " +
                               std::to_string(target) + ": UV seams, material edges and open borders keep the rest");
    if (r.partsRemoved > 0)
        out.warnings.push_back(std::to_string(r.partsRemoved) +
                               (r.partsRemoved == 1 ? " small part was" : " small parts were") +
                               " removed whole by simplifying: raise the target triangles to keep them");
    if (any && s.normals == Normals::Import)
        out.warnings.push_back("the simplified meshes have recomputed normals (smoothing angle " +
                               std::to_string(int(std::lround(s.smoothingAngle))) + "), not the file's");
}

}  // namespace importimpl

}  // namespace splash
