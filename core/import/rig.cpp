#include "import/internal.hh"

namespace splash::importimpl {

// Turns what a reader found into the .mesh space, before the settings: the
// skeleton onto every sink whose vertices one skin moves, and the clips.
// Joints are the joint nodes in tree order, each parented to the nearest
// joint above it; a root joint's rest is its root-space transform. A joint's
// keys are in its node's parent's space, so they are taken through whatever
// lies between that and the parent joint (`prefix`).
std::vector<AnimClip> buildRig(ImportedModel& out, Sink& baked, std::vector<NodeBuild>& nodes, const RigSource& rig,
                               const ImportSettings& settings) {
    std::vector<int> jointOf(nodes.size(), -1), jointNodes;
    std::vector<Joint> joints;
    std::vector<Aff> prefix;
    std::set<std::string> names;
    for (size_t i = 0; i < nodes.size(); i++) {
        if (!nodes[i].joint) continue;
        int p = nodes[i].parent;
        while (p >= 0 && jointOf[size_t(p)] < 0) p = nodes[size_t(p)].parent;
        Joint j;
        const std::string base = nodes[i].name.empty() ? std::string("Joint") : nodes[i].name;
        j.name = base;
        for (int k = 2; names.count(j.name); k++) j.name = base + "_" + std::to_string(k);
        names.insert(j.name);
        j.parent = p < 0 ? -1 : jointOf[size_t(p)];
        const Aff toParent = p < 0 ? Aff{} : inverse(nodes[size_t(p)].world);
        const Transform t = trsOf(mul(toParent, nodes[i].world));
        j.position = t.position, j.rotation = t.rotation, j.scale = t.scale;
        prefix.push_back(mul(toParent, nodes[i].keySpace));
        jointOf[i] = int(joints.size());
        jointNodes.push_back(int(i));
        joints.push_back(std::move(j));
    }
    if (joints.empty()) return {};
    if (joints.size() > kMaxJoints)
        out.warnings.push_back("the skeleton has " + std::to_string(joints.size()) +
                               " joints, psxsplash draws at most " + std::to_string(kMaxJoints) +
                               ": delete helper bones (IK targets, poles, twist bones) in the modelling tool");

    // A sink takes the skeleton when one skin moves every vertex of it.
    int blended = 0, unweighted = 0;
    auto attach = [&](Sink& sink, bool count) {
        if (sink.influences.empty()) return false;
        const int s = sink.influences[0].skin;
        if (s < 0 || size_t(s) >= rig.skins.size()) return false;
        for (const Influence& inf : sink.influences)
            if (inf.skin != s) return false;
        MeshSkin sk;
        sk.joints = joints;
        for (int node : jointNodes) {
            auto it = rig.skins[size_t(s)].inverseBind.find(node);
            const Aff ib = mirrored(it != rig.skins[size_t(s)].inverseBind.end() ? it->second
                                                                                 : inverse(nodes[size_t(node)].world));
            std::array<float, 12> a;
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 4; c++) a[size_t(r * 4 + c)] = float(ib.m[r][c]) + 0.0f;
            sk.inverseBind.push_back(a);
        }
        for (const Influence& inf : sink.influences) {
            std::vector<std::pair<int, float>> w;  // (joint, weight), one entry per joint
            for (auto [node, weight] : inf.weights) {
                if (!(weight > 0) || node < 0 || size_t(node) >= nodes.size() || jointOf[size_t(node)] < 0) continue;
                const int j = jointOf[size_t(node)];
                auto it = std::find_if(w.begin(), w.end(), [&](const auto& e) { return e.first == j; });
                if (it != w.end())
                    it->second += weight;
                else
                    w.push_back({j, weight});
            }
            std::stable_sort(w.begin(), w.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
            if (w.size() > 4) w.resize(4);
            float sum = 0;
            for (const auto& e : w) sum += e.second;
            std::array<int, 4> vj{0, 0, 0, 0};
            std::array<float, 4> vw{0, 0, 0, 0};
            if (w.empty() || !(sum > 0)) {
                vw[0] = 1;
                unweighted += count;
            } else {
                for (size_t k = 0; k < w.size(); k++) vj[k] = w[k].first, vw[k] = w[k].second / sum;
                blended += count && vw[1] > 0.001f;
            }
            sk.vertexJoints.push_back(vj);
            sk.vertexWeights.push_back(vw);
        }
        sink.mesh.skin = std::move(sk);
        return true;
    };
    bool anySkinned = false;
    std::string loose;  // a mesh hanging off a joint that no skin moves
    for (NodeBuild& nb : nodes) {
        if (!nb.local) continue;
        if (attach(*nb.local, true)) {
            anySkinned = true;
            continue;
        }
        int p = nb.parent;
        while (p >= 0 && jointOf[size_t(p)] < 0) p = nodes[size_t(p)].parent;
        if (p >= 0 && loose.empty())
            loose = "'" + nb.name + "' hangs off joint '" + joints[size_t(jointOf[size_t(p)])].name + "'";
    }
    out.skinned = attach(baked, false);
    if (anySkinned && !out.skinned && settings.mergeMeshes)
        out.warnings.push_back(
            "the merged mesh mixes skinned and unskinned parts, so it has no skeleton: turn off Merge meshes to "
            "animate it");
    if (!loose.empty())
        out.warnings.push_back(loose +
                               " but no skin moves it, so it will not follow the animation: weight it to that joint");
    if (blended)
        out.warnings.push_back(
            std::to_string(blended) +
            " vertices are weighted to more than one joint; psxsplash skins rigidly, one bone per vertex: the heaviest "
            "joint wins; weight-paint to single bones for exact deformation");
    if (unweighted)
        out.warnings.push_back(std::to_string(unweighted) + " vertices have no bone weights and follow joint '" +
                               joints[0].name + "': weight them in the modelling tool");

    // Clips, keys mirrored and taken through the joint's prefix.
    std::vector<AnimClip> clips;
    bool uneven = false;
    for (const ClipSource& cs : rig.clips) {
        AnimClip c;
        c.name = cs.name;
        c.length = std::max(0.0f, cs.length);
        // Cycles by name (Walk, Idle, ...) loop; the inspector flips it.
        c.loop = defaultClipLoop(cs.name);
        for (const ChannelSource& src : cs.channels) {
            if (src.node < 0 || size_t(src.node) >= nodes.size() || jointOf[size_t(src.node)] < 0 ||
                src.channel.times.empty())
                continue;
            const size_t j = size_t(jointOf[size_t(src.node)]);
            AnimChannel ch = src.channel;
            ch.joint = joints[j].name;
            const bool through = !isIdentity(prefix[j]);
            const Aff x = mirrored(prefix[j]);
            const Transform xt = trsOf(prefix[j]);
            const float smin = std::min({std::fabs(xt.scale.x), std::fabs(xt.scale.y), std::fabs(xt.scale.z)});
            const float smax = std::max({std::fabs(xt.scale.x), std::fabs(xt.scale.y), std::fabs(xt.scale.z)});
            if (through && ch.property != AnimProperty::Position && smax - smin > 1e-4f * smax) uneven = true;
            const size_t stride = ch.property == AnimProperty::Rotation ? 4 : 3;
            for (size_t i = 0; i < ch.times.size(); i++) {
                float* v = &ch.values[i * stride];
                if (ch.property == AnimProperty::Position) {
                    const double p[3] = {-v[0], v[1], v[2]};
                    for (int r = 0; r < 3; r++)
                        v[r] =
                            float(through ? x.m[r][0] * p[0] + x.m[r][1] * p[1] + x.m[r][2] * p[2] + x.m[r][3] : p[r]) +
                            0.0f;
                } else if (ch.property == AnimProperty::Rotation) {
                    Quat q{v[0], -v[1] + 0.0f, -v[2] + 0.0f, v[3]};
                    if (through) q = mulQuat(xt.rotation, q);
                    v[0] = q.x, v[1] = q.y, v[2] = q.z, v[3] = q.w;
                } else if (through) {
                    v[0] *= xt.scale.x, v[1] *= xt.scale.y, v[2] *= xt.scale.z;
                }
            }
            c.length = std::max(c.length, ch.times.back());
            c.channels.push_back(std::move(ch));
        }
        if (c.channels.empty()) {
            out.warnings.push_back("animation '" + cs.name +
                                   "' moves no joint and was left out: only skeleton animation is imported");
            continue;
        }
        clips.push_back(std::move(c));
    }
    if (uneven)
        out.warnings.push_back(
            "a joint sits under a non-uniform scale its keys cannot carry exactly: apply the armature's scale in the "
            "modelling tool");
    if (!anySkinned && !out.skinned) return clips;
    if (clips.empty())
        out.warnings.push_back(
            "the file has no skeleton animation; psxsplash only draws a skinned mesh that has a clip, so the model "
            "gets no "
            "skin component and stays in its rest pose");
    else if (clips.size() > kMaxClips)
        out.warnings.push_back(std::to_string(clips.size()) + " animations, a skin plays at most " +
                               std::to_string(kMaxClips) + ": the first " + std::to_string(kMaxClips) +
                               " go on the skin component, swap in others by hand");
    return clips;
}

// A skinned node's mesh is in root space: its transform becomes the inverse of
// its parent's world, so it sits at the model's root, and each child keeps its
// world. Runs on the transforms after the settings.
void placeRootSpaceNodes(std::vector<NodeBuild>& nodes) {
    std::vector<Aff> world(nodes.size()), placed(nodes.size());
    for (size_t i = 0; i < nodes.size(); i++) {
        const int p = nodes[i].parent;
        const Aff local = affOf(nodes[i].transform);
        world[i] = p < 0 ? local : mul(world[size_t(p)], local);
        placed[i] = nodes[i].rootSpace ? Aff{} : world[i];
    }
    for (size_t i = 0; i < nodes.size(); i++) {
        const int p = nodes[i].parent;
        if (!nodes[i].rootSpace && (p < 0 || !nodes[size_t(p)].rootSpace)) continue;
        // In the .mesh space; trsOf takes a right-handed matrix.
        nodes[i].transform = trsOf(mirrored(mul(p < 0 ? Aff{} : inverse(placed[size_t(p)]), placed[i])));
    }
}

}  // namespace splash::importimpl
