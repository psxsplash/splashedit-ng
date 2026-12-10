#include "scene/internal.hh"

namespace splash {

using namespace sceneimpl;

Bounds Mesh::bounds() const {
    if (positions.empty()) return {};
    Vec3 mn = positions[0], mx = positions[0];
    for (const Vec3& p : positions) {
        mn = vmin(mn, p);
        mx = vmax(mx, p);
    }
    Bounds b;
    b.center = (mn + mx) * 0.5f;
    b.extents = (mx - mn) * 0.5f;
    return b;
}

Mesh loadMesh(const fs::path& file) {
    json j = readJson(file);
    if (j.value("format", "") != "splashedit-ng/mesh") fail(file.string() + ": not a splashedit-ng mesh");
    checkVersion(j, file);
    Mesh m;
    auto floats = [&](const char* key, size_t stride) {
        std::vector<float> v;
        if (j.contains(key))
            for (const json& x : j[key]) v.push_back(x.get<float>());
        if (v.size() % stride)
            fail(file.string() + ": \"" + key + "\" length is not a multiple of " + std::to_string(stride));
        return v;
    };
    auto p = floats("positions", 3), n = floats("normals", 3), uv = floats("uv", 2), c = floats("colors", 4);
    for (size_t i = 0; i + 2 < p.size(); i += 3) m.positions.push_back({p[i], p[i + 1], p[i + 2]});
    for (size_t i = 0; i + 2 < n.size(); i += 3) m.normals.push_back({n[i], n[i + 1], n[i + 2]});
    for (size_t i = 0; i + 1 < uv.size(); i += 2) m.uv.push_back({uv[i], uv[i + 1]});
    for (size_t i = 0; i + 3 < c.size(); i += 4) m.colors.push_back({c[i], c[i + 1], c[i + 2], c[i + 3]});
    for (const json& sm : j.value("submeshes", json::array())) m.submeshes.push_back(sm.get<std::vector<int>>());
    size_t nv = m.positions.size();
    if (!m.normals.empty() && m.normals.size() != nv) fail(file.string() + ": normals count mismatch");
    if (!m.uv.empty() && m.uv.size() != nv) fail(file.string() + ": uv count mismatch");
    if (!m.colors.empty() && m.colors.size() != nv) fail(file.string() + ": colors count mismatch");
    for (auto& sm : m.submeshes) {
        if (sm.size() % 3) fail(file.string() + ": submesh index count not a multiple of 3");
        for (int i : sm)
            if (i < 0 || size_t(i) >= nv) fail(file.string() + ": index out of range");
    }
    if (j.contains("skin")) {
        const json& sj = j["skin"];
        MeshSkin sk;
        for (const json& jj : sj.value("joints", json::array())) {
            Joint jt;
            jt.name = jj.at("name").get<std::string>();
            jt.parent = jj.value("parent", -1);
            if (jj.contains("position")) jt.position = vec3(jj["position"]);
            if (jj.contains("rotation")) {
                const json& r = jj["rotation"];
                jt.rotation = {f(r.at(0)), f(r.at(1)), f(r.at(2)), f(r.at(3))};
            }
            if (jj.contains("scale")) jt.scale = vec3(jj["scale"]);
            if (jt.parent < -1 || jt.parent >= int(sk.joints.size()))
                fail(file.string() + ": joint '" + jt.name + "' parent must be -1 or an earlier joint");
            sk.joints.push_back(std::move(jt));
        }
        size_t nj = sk.joints.size();
        if (nj == 0) fail(file.string() + ": skin has no joints");
        std::vector<float> ib;
        for (const json& x : sj.value("inverseBind", json::array())) ib.push_back(x.get<float>());
        if (!ib.empty()) {
            if (ib.size() != nj * 12) fail(file.string() + ": inverseBind needs 12 floats per joint");
            for (size_t i = 0; i < nj; i++) {
                std::array<float, 12> a;
                std::copy(ib.begin() + long(i * 12), ib.begin() + long(i * 12 + 12), a.begin());
                sk.inverseBind.push_back(a);
            }
        }
        std::vector<int> vj;
        std::vector<float> vw;
        for (const json& x : sj.value("vertexJoints", json::array())) vj.push_back(x.get<int>());
        for (const json& x : sj.value("vertexWeights", json::array())) vw.push_back(x.get<float>());
        if (vj.size() != nv * 4 || vw.size() != nv * 4)
            fail(file.string() + ": vertexJoints and vertexWeights need 4 values per vertex");
        for (size_t i = 0; i < nv; i++) {
            std::array<int, 4> a;
            std::array<float, 4> b;
            for (int k = 0; k < 4; k++) {
                a[k] = vj[i * 4 + size_t(k)];
                b[k] = vw[i * 4 + size_t(k)];
                if (a[k] < 0 || size_t(a[k]) >= nj) fail(file.string() + ": vertex joint index out of range");
            }
            sk.vertexJoints.push_back(a);
            sk.vertexWeights.push_back(b);
        }
        m.skin = std::move(sk);
    }
    return m;
}

void saveMesh(const Mesh& m, const fs::path& file) {
    json j;
    j["format"] = "splashedit-ng/mesh";
    j["version"] = kFormatVersion;
    json p = json::array(), n = json::array(), uv = json::array(), c = json::array();
    for (auto& v : m.positions) p.insert(p.end(), {v.x, v.y, v.z});
    for (auto& v : m.normals) n.insert(n.end(), {v.x, v.y, v.z});
    for (auto& v : m.uv) uv.insert(uv.end(), {v.x, v.y});
    for (auto& v : m.colors) c.insert(c.end(), {v[0], v[1], v[2], v[3]});
    j["positions"] = p;
    if (!m.normals.empty()) j["normals"] = n;
    if (!m.uv.empty()) j["uv"] = uv;
    if (!m.colors.empty()) j["colors"] = c;
    j["submeshes"] = m.submeshes;
    if (m.skin) {
        const MeshSkin& sk = *m.skin;
        json joints = json::array(), ib = json::array(), vj = json::array(), vw = json::array();
        for (const Joint& jt : sk.joints)
            joints.push_back({{"name", jt.name},
                              {"parent", jt.parent},
                              {"position", vec3(jt.position)},
                              {"rotation", json::array({jt.rotation.x, jt.rotation.y, jt.rotation.z, jt.rotation.w})},
                              {"scale", vec3(jt.scale)}});
        for (const auto& a : sk.inverseBind)
            for (float x : a) ib.push_back(x);
        for (const auto& a : sk.vertexJoints)
            for (int x : a) vj.push_back(x);
        for (const auto& a : sk.vertexWeights)
            for (float x : a) vw.push_back(x);
        json sj = {{"joints", joints}};
        if (!sk.inverseBind.empty()) sj["inverseBind"] = ib;
        sj["vertexJoints"] = vj;
        sj["vertexWeights"] = vw;
        j["skin"] = sj;
    }
    writeJson(j, file);
}
}  // namespace splash
