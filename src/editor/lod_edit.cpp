#include "editor/lod_edit.hh"

#include <algorithm>
#include <cmath>
#include <exception>
#include <fstream>
#include <iterator>
#include <system_error>

#include "editor/mesh_bounds.hh"
#include "import.hh"
#include "simplify.hh"

namespace fs = std::filesystem;

namespace editor {

namespace {

std::string utf8(const fs::path& p) {
    const std::u8string u = p.u8string();
    return {u.begin(), u.end()};
}
fs::path fromUtf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string contents(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

}  // namespace

SimplerMesh makeSimplerMesh(const fs::path& project, const std::string& path, int target) {
    SimplerMesh out;
    try {
        splash::Mesh mesh = splash::loadMesh(project / fromUtf8(path));
        const splash::SimplifyResult r = splash::simplifyToTriangles(mesh, std::max(target, 1));
        out.before = r.before, out.after = r.after;
        if (r.after == 0 || r.after * 10 > r.before * 9) {
            out.error = "Simplifying keeps " + std::to_string(r.after) + " of its " + std::to_string(r.before) +
                        " triangles: texture seams, material edges and open borders hold them. Model a simpler one and "
                        "pick it instead.";
            return out;
        }
        splash::recomputeNormals(mesh, 60);
        const std::string stem = "lods/" + utf8(fromUtf8(path).stem()) + "_" + std::to_string(r.after);
        const fs::path written = project / fromUtf8(stem + ".mesh.part");
        fs::create_directories(written.parent_path());
        splash::saveMesh(mesh, written);
        const std::string bytes = contents(written);
        for (int n = 1;; n++) {
            const std::string name = stem + (n > 1 ? "_" + std::to_string(n) : std::string()) + ".mesh";
            const fs::path file = project / fromUtf8(name);
            if (fs::exists(file)) {
                if (contents(file) != bytes) continue;
                fs::remove(written);
            } else {
                fs::rename(written, file);
            }
            out.mesh = name;
            break;
        }
    } catch (const std::exception& e) {
        out.error = e.what();
    }
    return out;
}

std::string lodBlocker(const Document& doc, const ObjectPath& path) {
    const splash::Object* o = doc.object(path);
    if (!o || !o->mesh) return "The object draws no mesh";
    if (o->terrain) return "A terrain has no levels of detail";
    if (o->skin) return "A skinned mesh has no levels of detail";
    if (o->mesh->lods.size() >= splash::kMaxLodLevels)
        return "At most " + std::to_string(splash::kMaxLodLevels) + " levels";
    const std::string& last = o->mesh->lods.empty() ? o->mesh->mesh : o->mesh->lods.back().mesh;
    const MeshInfo* mi = doc.mesh(last);
    if (!mi || mi->status != AssetStatus::Ok) return "Its mesh could not be read";
    if (mi->triangles < 4) return "It has too few triangles to simplify";
    return {};
}

float lodDistance(const Document& doc, const ObjectPath& path) {
    const splash::Object* o = doc.object(path);
    if (!o || !o->mesh) return 10;
    if (!o->mesh->lods.empty()) return o->mesh->lods.back().from * 2;
    MeshBoundsCache bounds;
    const std::optional<splash::Bounds>& b = bounds.local(doc, o->mesh->mesh);
    if (!b) return 10;
    float side = 0;
    for (const splash::FlatObject& fo : splash::flatten(doc.scene())) {
        if (fo.object != o) continue;
        splash::Vec3 lo, hi;
        worldBox(*b, fo.localToWorld, &lo, &hi);
        side = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z});
    }
    return std::max(10.f, std::round(side * 4));
}

std::string addSimplerLevel(Document& doc, const ObjectPath& path) {
    if (std::string why = lodBlocker(doc, path); !why.empty()) return why;
    if (doc.projectRoot().empty()) return "No project is open";
    const splash::MeshComponent& mc = *doc.object(path)->mesh;
    const std::string last = mc.lods.empty() ? mc.mesh : mc.lods.back().mesh;
    const SimplerMesh made = makeSimplerMesh(doc.projectRoot(), mc.mesh, doc.mesh(last)->triangles / 2);
    if (!made.error.empty()) return made.error;
    // Made from the mesh itself: a seam can hold it as large as the level there is.
    if (made.after >= doc.mesh(last)->triangles) return "Simplifying brings it no further than the last level";
    splash::LodLevel level;
    level.mesh = made.mesh;
    level.from = lodDistance(doc, path);
    doc.edit(path, [&](splash::Object& o) {
        o.mesh->lods.push_back(level);
        if (o.mesh->lodHideFrom > 0 && o.mesh->lodHideFrom <= level.from) o.mesh->lodHideFrom = level.from * 2;
    });
    doc.refreshAssets({made.mesh});
    return {};
}

}  // namespace editor
