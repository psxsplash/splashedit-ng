#include "import/internal.hh"

namespace splash::importimpl {

void finishImport(ImportedModel& out, Sink& baked, std::vector<NodeBuild>& nodes,
                  const std::vector<SourceMaterial>& mats, const RigSource& rig, const fs::path& source,
                  const fs::path& project, const ImportSettings& settings, const std::string& stem) {
    const std::string what = projectPath(source.filename());
    checkpoint(0.55f);
    std::vector<AnimClip> clips = buildRig(out, baked, nodes, rig, settings);
    applySettings(baked, nodes, clips, settings);
    if (t_clips) {
        // importClips: the clips alone, into their folder.
        if (clips.empty()) fail(what + " has no animation that moves a joint of the skeleton");
        const fs::path dir = pathOf(t_clips->outputs + t_clips->folder);
        std::error_code ec;
        for (fs::directory_iterator it(project / dir, ec), end; !ec && it != end; it.increment(ec))
            if (it->path().extension() == ".anim") fs::remove(it->path(), ec);
        ec.clear();
        fs::create_directories(project / dir, ec);
        if (ec) fail("cannot create " + projectPath(dir) + ": " + ec.message());
        const auto names = nameClips(clips, settings, t_clips->folder + "/", t_clips->taken);
        for (size_t i = 0; i < clips.size(); i++) {
            out.clipTakes.push_back(clips[i].name);
            clips[i].name = names[i].second;
            const fs::path file = dir / (names[i].first + ".anim");
            saveAnim(clips[i], project / file);
            out.clips.push_back(projectPath(file));
        }
        return;
    }
    placeRootSpaceNodes(nodes);
    checkpoint(0.6f);
    out.sourceTriangles = baked.triangles();
    // bakeLost: the full mesh, for what simplifying takes away from it.
    const bool bakeLost = settings.bakeLost && settings.targetTriangles > 0;
    Mesh hi;
    if (bakeLost) {
        hi.positions = baked.mesh.positions;
        hi.normals = baked.mesh.normals;
        hi.uv = baked.mesh.uv;
        hi.submeshes = baked.mesh.submeshes;
    }
    reduce(out, baked, nodes, settings);
    checkpoint(0.65f);
    const Mesh& mesh = baked.mesh;
    out.triangles = baked.triangles();
    if (out.triangles == 0) fail(what + " has no triangles to import");

    const ImportOutputs to = importOutputs(settings, pathOf(stem));
    std::error_code ec;
    auto makeDir = [&](const fs::path& dir) {
        fs::create_directories(project / dir, ec);
        if (ec) fail("cannot create " + projectPath(project / dir) + ": " + ec.message());
    };

    // Textures: each image used as a base colour, written once (once per
    // pair of detail maps baked into it). With bakeLost the key says so: a
    // copy with lost detail baked in is never taken for the plain image. It
    // is baked from the triangles of every material sharing the key, which
    // all draw it.
    using TexKey = std::tuple<const void*, const void*, const void*, bool>;
    auto keyOf = [&](const SourceMaterial& m) {
        return settings.bakeDetail ? TexKey{m.image, m.normal, m.occlusion, bakeLost}
                                   : TexKey{m.image, nullptr, nullptr, bakeLost};
    };
    // The baked mesh's submeshes whose material draws `key`'s texture.
    auto submeshesOf = [&](const TexKey& key) {
        std::vector<int> sms;
        for (size_t k = 0; k < baked.materials.size(); k++) {
            const SourceMaterial& m = mats[size_t(baked.materials[k])];
            if (m.image && keyOf(m) == key) sms.push_back(int(k));
        }
        return sms;
    };
    std::map<TexKey, std::string> written;
    std::set<TexKey> tried;
    int imagesUsed = 0;
    for (const SourceMaterial& mat : mats)
        if (mat.image && !written.count(keyOf(mat))) written[keyOf(mat)] = {}, imagesUsed++;
    int n = 0;
    std::vector<Material> byIndex;  // per model material index
    for (const SourceMaterial& mat : mats) {
        checkpoint(0.65f + 0.15f * float(byIndex.size()) / float(mats.size()));
        Material outMat;
        outMat.color = mat.color;
        if (mat.image) {
            std::string& rel = written[keyOf(mat)];
            if (tried.insert(keyOf(mat)).second) {
                if (std::optional<std::vector<unsigned char>> bytes = mat.load()) {
                    Pixels px = decode(*bytes, what + " texture");
                    if (settings.bakeDetail) bakeMaterialDetail(px, mat, out.warnings);
                    const fs::path file =
                        pathOf(to.textures + (imagesUsed == 1 ? "" : "_" + std::to_string(n++)) + ".png");
                    makeDir(file.parent_path());
                    if (bakeLost) {
                        const LostDetailStats st = bakeLostDetail(px, hi, mesh, submeshesOf(keyOf(mat)));
                        if (st.overlapped * 20 > st.covered)
                            out.warnings.push_back(
                                projectPath(file) +
                                ": UVs overlap (mirrored or tiled), lost detail baked only where they do not");
                        if (st.skippedUv > 0)
                            out.warnings.push_back(projectPath(file) + ": " + std::to_string(st.skippedUv) +
                                                   (st.skippedUv == 1 ? " triangle has" : " triangles have") +
                                                   " UVs outside 0 to 1, lost detail is not baked on them");
                    }
                    if (fit(px))
                        out.warnings.push_back("a texture was scaled down to " + std::to_string(px.w) + " x " +
                                               std::to_string(px.h) + ", the most a PS1 texture can be");
                    if (!stbi_write_png(projectPath(project / file).c_str(), px.w, px.h, 4, px.rgba.data(), px.w * 4))
                        fail("cannot write " + projectPath(file));
                    rel = projectPath(file);
                    out.textures.push_back(rel);
                }
            }
            outMat.texture = rel;
        }
        byIndex.push_back(outMat);
    }
    for (int i : baked.materials) {
        out.materials.push_back(byIndex[size_t(i)]);
        out.materialNames.push_back(mats[size_t(i)].name);
    }

    checkpoint(0.8f);
    // An earlier import's meshes and clips go first.
    const fs::path nodeDir = pathOf(to.folder);
    for (fs::directory_iterator it(project / nodeDir, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".mesh" || it->path().extension() == ".anim") fs::remove(it->path(), ec);
    ec.clear();
    const fs::path meshFile = pathOf(to.mesh);
    makeDir(meshFile.parent_path());
    // A pivot set in the editor comes off the positions as they are written
    // (after the textures baked from them); a skinned mesh stays in root space.
    auto pivotOf = [&](const fs::path& file, const Mesh& m) -> std::optional<Vec3> {
        if (m.skin) return std::nullopt;
        auto it = settings.pivots.find(projectPath(file));
        if (it == settings.pivots.end() || it->second == Vec3{}) return std::nullopt;
        return it->second;
    };
    auto pivoted = [](const Mesh& m, Vec3 p) {
        Mesh moved = m;
        for (Vec3& v : moved.positions) v = v - p;
        return moved;
    };
    if (std::optional<Vec3> p = pivotOf(meshFile, mesh))
        saveMesh(pivoted(mesh, *p), project / meshFile);
    else
        saveMesh(mesh, project / meshFile);
    out.mesh = projectPath(meshFile);
    checkpoint(0.85f);

    // The tree: <node>.mesh, and the clips beside them as <clip>.anim.
    // Clip names: file-safe, unique, at most 24 characters (which psxsplash
    // keeps), or the ones given in the editor (see nameClips).
    const auto names = nameClips(clips, settings, "", {});
    for (size_t i = 0; i < clips.size(); i++) {
        out.clipTakes.push_back(clips[i].name);
        clips[i].name = names[i].second;
        makeDir(nodeDir);
        const fs::path file = nodeDir / (names[i].first + ".anim");
        saveAnim(clips[i], project / file);
        out.clips.push_back(projectPath(file));
    }
    std::set<std::string> taken;
    if (meshFile.parent_path() == nodeDir.parent_path()) taken.insert(lower(projectPath(meshFile.stem())));
    std::vector<Vec3> nodePivot(nodes.size());  // by node: the pivot taken off its mesh
    for (NodeBuild& nb : nodes) {
        checkpoint(0.85f + 0.15f * float(out.nodes.size()) / float(nodes.size()));
        ImportedNode node;
        node.name = nb.name.empty() ? std::string("Node") : nb.name;
        node.parent = nb.parent;
        node.transform = nb.transform;
        if (nb.local && nb.local->triangles() > 0) {
            makeDir(nodeDir);
            node.skinned = nb.local->mesh.skin.has_value();
            std::string base = safeName(nb.name), name = base;
            for (int k = 2; taken.count(lower(name)); k++) name = base + "_" + std::to_string(k);
            taken.insert(lower(name));
            fs::path file = nodeDir / (name + ".mesh");
            if (std::optional<Vec3> p = pivotOf(file, nb.local->mesh)) {
                // The node's origin moves to the pivot, so the mesh stays where it was.
                saveMesh(pivoted(nb.local->mesh, *p), project / file);
                node.transform.position =
                    node.transform.position + rotate(node.transform.rotation, scale(node.transform.scale, *p));
                nodePivot[out.nodes.size()] = *p;
            } else {
                saveMesh(nb.local->mesh, project / file);
            }
            node.mesh = projectPath(file);
            for (int i : nb.local->materials) {
                node.materials.push_back(byIndex[size_t(i)]);
                node.materialNames.push_back(mats[size_t(i)].name);
            }
        }
        out.nodes.push_back(std::move(node));
    }
    // A child of a node whose origin moved keeps its place.
    for (ImportedNode& node : out.nodes)
        if (node.parent >= 0) node.transform.position = node.transform.position - nodePivot[size_t(node.parent)];
}

// A UTF-8 string as a path, Windows separators turned into slashes.

}  // namespace splash::importimpl
