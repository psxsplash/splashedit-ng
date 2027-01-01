#pragma once

// Shared internals of the model importer (core/import/*.cpp). Not public API.

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <tuple>

#include "blend.hh"
#include "cgltf.h"
#include "import.hh"
#include "simplify.hh"
#include "stb_image.h"
#include "stb_image_resize2.h"
#include "stb_image_write.h"
#include "ufbx.h"
#include "unitymath.hh"

namespace fs = std::filesystem;

namespace splash::importimpl {

constexpr int kMaxTextureSide = 256;  // PS1 UVs are 8 bits

[[noreturn]] void fail(const std::string& msg);

// The running importModel's ImportProgress on this thread, null for none.
extern thread_local ImportProgress* t_progress;

// Every this many triangles of one mesh, the import checks for a cancel.
constexpr size_t kCheckEvery = 8192;

// The reverse of projectPath.
inline fs::path pathOf(const std::string& utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }

extern thread_local const ClipTarget* t_clips;
extern thread_local std::set<std::string>* t_dropped;

using Pixels = RgbaImage;

// The bones moving one vertex as the file gives them: (joint node, weight),
// any number, not normalised. `skin` is -1 for a vertex no skin moves. The
// joint is the node's index in the tree (for FBX first its ufbx typed id).
struct Influence {
    int skin = -1;
    std::vector<std::pair<int, float>> weights;
};

// Builds the .mesh vertices every format ends up in. Callers pass right-handed,
// Y-up, +Z-front world space values (what glTF gives, and what ufbx gives when
// told to convert) with UVs already in the .mesh's bottom-left origin; X is
// mirrored here. Each vertex takes `influence` along.
struct Emitter {
    Mesh& mesh;
    std::vector<Influence>& influences;
    bool anyUv, anyColor;
    Influence influence;
    int vertex(Vec3 w, Vec3 n, Vec2 uv, std::array<float, 4> color) {
        mesh.positions.push_back({-w.x, w.y, w.z});
        mesh.normals.push_back({-n.x, n.y, n.z});
        if (anyUv) mesh.uv.push_back(uv);
        if (anyColor) mesh.colors.push_back(color);
        influences.push_back(influence);
        return int(mesh.positions.size() - 1);
    }
};

// One submesh's material as a format reader found it. `image` identifies the
// texture so an image shared by several materials is written once; `load`
// returns its encoded bytes, or nothing when the file cannot be found.
struct SourceMaterial {
    std::string name;  // as the file names it
    std::array<float, 4> color{1, 1, 1, 1};
    const void* image = nullptr;
    std::function<std::optional<std::vector<unsigned char>>()> load;
    // Baked into the base colour with ImportSettings::bakeDetail, like `image`/`load`.
    const void* normal = nullptr;
    std::function<std::optional<std::vector<unsigned char>>()> loadNormal;
    float normalScale = 1;
    const void* occlusion = nullptr;
    std::function<std::optional<std::vector<unsigned char>>()> loadOcclusion;
    int occlusionChannel = 0;
    float occlusionStrength = 1;
};

// A mesh being built in one space. Its submeshes are keyed by the model's
// material index (the order materials are first met in the whole file).
struct Sink {
    Mesh mesh;
    std::vector<Influence> influences;  // one per vertex
    std::vector<int> materials;         // model material index of each submesh
    std::vector<int>& submesh(int material) {
        for (size_t i = 0; i < materials.size(); i++)
            if (materials[i] == material) return mesh.submeshes[i];
        materials.push_back(material);
        mesh.submeshes.emplace_back();
        return mesh.submeshes.back();
    }
    int triangles() const {
        int t = 0;
        for (const auto& sm : mesh.submeshes) t += int(sm.size() / 3);
        return t;
    }
};

// Affine 3x4, row-major, in double: skeleton matrices compose down whole joint
// chains before they are written.
struct Aff {
    double m[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
};

// A node of the tree while the file is read: its transform in the .mesh space
// and, when it has geometry, that geometry in the node's own space.
struct NodeBuild {
    std::string name;
    int parent = -1;
    Transform transform;
    std::optional<Sink> local;
    // For skins, right-handed in root space (the file's, before the mirror):
    // the node's rest transform, and the space its own animation keys are in
    // (its parent's world; for FBX's top-level nodes, ufbx's root).
    Aff world, keySpace;
    bool joint = false;      // a joint of the skeleton
    bool rootSpace = false;  // skinned: `local` is in root space, like the baked mesh
};

// One skin: per joint node (tree index), root space to joint space at bind,
// right-handed. A joint it does not list binds at its rest transform.
struct SkinSource {
    std::map<int, Aff> inverseBind;
};

// An animation as the file has it: channels on joint nodes, keys in the
// node's local space, right-handed.
struct ChannelSource {
    int node;
    AnimChannel channel;  // `joint` unused
};
struct ClipSource {
    std::string name;
    float length = 0;
    std::vector<ChannelSource> channels;
};

struct RigSource {
    std::vector<SkinSource> skins;
    std::vector<ClipSource> clips;
};

// For importClips: the joints are the nodes named like a joint of the
// target skeleton, whatever skins the file has, so keys go into the same
// joint spaces as the skeleton's own clips. Fails when there is none.
template <class Nodes>
void clipJoints(Nodes& tree, const std::string& what) {
    if (!t_clips) return;
    const std::set<std::string> names(t_clips->joints.begin(), t_clips->joints.end());
    bool any = false;
    for (auto& nb : tree) any |= nb.joint = names.count(nb.name) > 0;
    if (!any)
        fail(what + " shares no joint with the skeleton" +
             (t_clips->joints.empty() ? std::string()
                                      : " (its joints are named like '" + t_clips->joints.front() + "')") +
             ": only animations made for the same rig, with the same joint names, can be added");
}

constexpr size_t kMaxJoints = 64;            // SKINMESH_MAX_BONES in psxsplash skinmesh.hh
constexpr size_t kMaxClips = kSkinMaxClips;  // SKINMESH_MAX_CLIPS

void checkpoint(float fraction = -1);
std::string lower(std::string s);
std::string safeStem(const fs::path& p);
std::string projectPath(const fs::path& rel);
Pixels decode(const std::vector<unsigned char>& bytes, const std::string& what);
bool fit(Pixels& px);
Vec3 unit(Vec3 v);
void addTriangle(std::vector<int>& sm, int i0, int i1, int i2, bool reverse);
void addFlatTriangle(Mesh& mesh, std::vector<int>& sm, int c0, int c1, int c2, bool reverse);
void bakeMaterialDetail(Pixels& px, const SourceMaterial& mat, std::vector<std::string>& warnings);
Aff mul(const Aff& a, const Aff& b);
Aff inverse(const Aff& a);
Aff affOf(const float* c);
Aff affOf(const ufbx_matrix& u);
Aff affOf(const Transform& t);
Aff mirrored(const Aff& a);
bool isIdentity(const Aff& a);
Transform mirroredTrs(const double c[3][3], const double t[3]);
std::string safeName(const std::string& name);
std::string uniqueClipName(const std::string& want, std::set<std::string>& taken);
std::vector<std::pair<std::string, std::string>> nameClips(const std::vector<AnimClip>& clips,
                                                           const ImportSettings& settings, const std::string& prefix,
                                                           std::set<std::string> taken);
void dropped(const std::string& node);
Quat mulQuat(Quat a, Quat b);
Transform trsOf(const Aff& a);
void applySettings(Sink& baked, std::vector<NodeBuild>& nodes, std::vector<AnimClip>& clips, const ImportSettings& s);
void reduce(ImportedModel& out, Sink& baked, std::vector<NodeBuild>& nodes, const ImportSettings& s);
std::vector<AnimClip> buildRig(ImportedModel& out, Sink& baked, std::vector<NodeBuild>& nodes, const RigSource& rig,
                               const ImportSettings& settings);
void placeRootSpaceNodes(std::vector<NodeBuild>& nodes);
void finishImport(ImportedModel& out, Sink& baked, std::vector<NodeBuild>& nodes,
                  const std::vector<SourceMaterial>& mats, const RigSource& rig, const fs::path& source,
                  const fs::path& project, const ImportSettings& settings, const std::string& stem);
ImportedModel importGltf(const fs::path& source, const fs::path& project, const ImportSettings& settings,
                         const std::string& stem);
ImportedModel importUfbx(const fs::path& source, const fs::path& project, const ImportSettings& settings,
                         const std::string& stem);
ImportedModel importBlend(const fs::path& source, const fs::path& project, const ImportSettings& settings,
                          const std::string& stem);

}  // namespace splash::importimpl
