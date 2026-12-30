#include "import/internal.hh"

namespace splash::importimpl {

namespace {

fs::path pathFrom(std::string s) {
    std::replace(s.begin(), s.end(), '\\', '/');
    return fs::path(std::u8string(s.begin(), s.end()));
}

std::optional<std::vector<unsigned char>> readFile(const fs::path& file) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return std::nullopt;
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    return std::vector<unsigned char>(std::istreambuf_iterator<char>(in), {});
}

// Directories directly under `base` named like a Unity-style texture folder.
std::vector<fs::path> textureFolders(const fs::path& base) {
    static const char* const names[] = {"textures", "tex", "materials"};
    std::vector<fs::path> found;
    std::error_code ec;
    for (fs::directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_directory(ec)) continue;
        std::string n = lower(projectPath(it->path().filename()));
        for (const char* want : names)
            if (n == want) found.push_back(it->path());
    }
    return found;
}

// A file called `name` in `folder`, ignoring case.
std::optional<std::vector<unsigned char>> findByName(const fs::path& folder, const std::string& name) {
    std::string want = lower(name);
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        if (lower(projectPath(it->path().filename())) == want)
            if (auto bytes = readFile(it->path())) return bytes;
    return std::nullopt;
}

// The encoded bytes of an FBX/OBJ texture, searched the way Unity does:
// embedded data, the relative path from the model, the absolute path, and last
// the bare file name in the model's folder and in texture folders inside and
// beside it.
std::optional<std::vector<unsigned char>> textureBytes(const ufbx_texture& t, const fs::path& dir) {
    if (t.content.size) {
        const auto* p = static_cast<const unsigned char*>(t.content.data);
        return std::vector<unsigned char>(p, p + t.content.size);
    }
    std::string rel(t.relative_filename.data, t.relative_filename.length);
    std::string abs(t.absolute_filename.data, t.absolute_filename.length);
    if (!rel.empty())
        if (auto bytes = readFile(dir / pathFrom(rel))) return bytes;
    if (!abs.empty())
        if (auto bytes = readFile(pathFrom(abs))) return bytes;
    std::string bare = projectPath(pathFrom(rel.empty() ? abs : rel).filename());
    if (bare.empty()) return std::nullopt;
    std::vector<fs::path> folders{dir};
    for (const fs::path& f : textureFolders(dir)) folders.push_back(f);
    for (const fs::path& f : textureFolders(dir.parent_path())) folders.push_back(f);
    for (const fs::path& f : folders)
        if (auto bytes = findByName(f, bare)) return bytes;
    return std::nullopt;
}

}  // namespace

ImportedModel importUfbx(const fs::path& source, const fs::path& project, const ImportSettings& settings,
                         const std::string& stem) {
    const std::string what = projectPath(source.filename());
    ufbx_load_opts opts{};
    // Let ufbx turn the file's axes and units into glTF's: right-handed, +X
    // right, +Y up, +Z front, one unit a metre. From there on it is glTF. An
    // up axis set in the settings stands in for the file's: ufbx then only
    // converts units, the data is taken as Y up as it is, and Z up is turned
    // in applySettings like a glTF.
    if (settings.up == UpAxis::File) opts.target_axes = ufbx_axes_right_handed_y_up;
    // Units are not left to ufbx, which would put them in the root node's
    // scale: the file's unit goes into the import scale (see convertUnits).
    opts.load_external_files = true;  // the .mtl of an .obj
    opts.ignore_missing_external_files = true;
    opts.obj_search_mtl_by_filename = true;
    // Reading a large file is most of the time: ufbx reports how far it is
    // and stops when the import is cancelled.
    opts.progress_cb.fn = [](void*, const ufbx_progress* pr) -> ufbx_progress_result {
        ImportProgress* p = t_progress;
        if (!p) return UFBX_PROGRESS_CONTINUE;
        if (p->cancel.load(std::memory_order_relaxed)) return UFBX_PROGRESS_CANCEL;
        p->checks.fetch_add(1, std::memory_order_relaxed);
        if (pr->bytes_total > 0) {
            const float f = 0.15f * float(double(pr->bytes_read) / double(pr->bytes_total));
            if (f > p->fraction.load(std::memory_order_relaxed)) p->fraction.store(f, std::memory_order_relaxed);
        }
        return UFBX_PROGRESS_CONTINUE;
    };
    ufbx_error err;
    std::u8string src8 = source.u8string();
    std::string src(src8.begin(), src8.end());
    ufbx_scene* loaded = ufbx_load_file(src.c_str(), &opts, &err);
    if (!loaded && err.type == UFBX_ERROR_CANCELLED) throw ImportCancelled();
    if (!loaded) fail(what + ": " + std::string(err.description.data, err.description.length));
    checkpoint(0.15f);
    std::unique_ptr<ufbx_scene, void (*)(ufbx_scene*)> scene(loaded, ufbx_free_scene);
    // An .obj has no unit, read as 0.
    ImportSettings scaled = settings;
    if (settings.convertUnits && scene->settings.unit_meters > 0) scaled.scale *= float(scene->settings.unit_meters);

    ImportedModel out;
    Sink baked;
    std::map<const ufbx_material*, int> materialIndex;
    std::vector<const ufbx_material*> materialOf;
    bool anyUv = false, anyColor = false, skipped = false;
    for (const ufbx_node* n : scene->nodes)
        if (n->mesh) {
            anyUv |= n->mesh->vertex_uv.exists;
            anyColor |= n->mesh->vertex_color.exists;
        }

    // Writes the node's mesh into `sink` through `toSpace`. ufbx_matrix_for_normals
    // already flips normals under a negative determinant.
    std::vector<uint32_t> tri;
    // With `skin` (index into rig.skins) set, each vertex takes the weights of
    // the mesh's first skin deformer, joints by ufbx typed id.
    auto emitMesh = [&](Sink& sink, const ufbx_node* n, const ufbx_matrix& toSpace, int skin) {
        const ufbx_mesh* me = n->mesh;
        Mesh& mesh = sink.mesh;
        Emitter emit{mesh, sink.influences, anyUv, anyColor, {}};
        const ufbx_skin_deformer* deformer = skin >= 0 ? me->skin_deformers.data[0] : nullptr;
        ufbx_matrix forNormals = ufbx_matrix_for_normals(&toSpace);
        bool reverse = ufbx_matrix_determinant(&toSpace) >= 0;
        tri.resize(me->max_face_triangles * 3);
        for (size_t fi = 0; fi < me->faces.count; fi++) {
            if (fi % kCheckEvery == 0) checkpoint();
            ufbx_face face = me->faces.data[fi];
            if (face.num_indices < 3) {
                skipped = true;
                continue;
            }
            size_t slot = me->face_material.count ? me->face_material.data[fi] : 0;
            const ufbx_material* material = slot < n->materials.count    ? n->materials.data[slot]
                                            : slot < me->materials.count ? me->materials.data[slot]
                                                                         : nullptr;
            auto it = materialIndex.find(material);
            if (it == materialIndex.end()) {
                it = materialIndex.emplace(material, int(materialOf.size())).first;
                materialOf.push_back(material);
            }
            std::vector<int>& sm = sink.submesh(it->second);

            // Right-handed Y-up from here on, like glTF: mirror X and reverse
            // the winding. OBJ and FBX already put V at the bottom, which is
            // where the .mesh has it, so UVs are kept as they are.
            auto vertex = [&](uint32_t ix, bool flat) {
                Vec3 w = {}, nn = {};
                ufbx_vec3 p = ufbx_transform_position(
                    &toSpace, me->vertex_position.values.data[me->vertex_position.indices.data[ix]]);
                w = {float(p.x), float(p.y), float(p.z)};
                if (!flat) {
                    ufbx_vec3 q = ufbx_transform_direction(
                        &forNormals, me->vertex_normal.values.data[me->vertex_normal.indices.data[ix]]);
                    nn = unit({float(q.x), float(q.y), float(q.z)});
                }
                Vec2 uv{0, 0};
                if (me->vertex_uv.exists) {
                    ufbx_vec2 u = me->vertex_uv.values.data[me->vertex_uv.indices.data[ix]];
                    uv = {float(u.x), float(u.y)};
                }
                std::array<float, 4> col{1, 1, 1, 1};
                if (me->vertex_color.exists) {
                    ufbx_vec4 c = me->vertex_color.values.data[me->vertex_color.indices.data[ix]];
                    col = {float(c.x), float(c.y), float(c.z), float(c.w)};
                }
                emit.influence.skin = skin;
                emit.influence.weights.clear();
                const uint32_t vi = me->vertex_indices.data[ix];
                if (deformer && vi < deformer->vertices.count) {
                    const ufbx_skin_vertex& sv = deformer->vertices.data[vi];
                    for (uint32_t k = 0; k < sv.num_weights; k++) {
                        const ufbx_skin_weight& sw = deformer->weights.data[sv.weight_begin + k];
                        const ufbx_node* bone = deformer->clusters.data[sw.cluster_index]->bone_node;
                        if (bone) emit.influence.weights.push_back({int(bone->typed_id), float(sw.weight)});
                    }
                }
                return emit.vertex(w, nn, uv, col);
            };
            uint32_t count = ufbx_triangulate_face(tri.data(), tri.size(), me, face);
            for (uint32_t t = 0; t < count; t++) {
                uint32_t i0 = tri[t * 3], i1 = tri[t * 3 + 1], i2 = tri[t * 3 + 2];
                bool flat = !me->vertex_normal.exists;
                int c0 = vertex(i0, flat), c1 = vertex(i1, flat), c2 = vertex(i2, flat);
                if (flat)
                    addFlatTriangle(mesh, sm, c0, c1, c2, reverse);
                else
                    addTriangle(sm, c0, c1, c2, reverse);
            }
        }
    };

    // The tree below ufbx's root node, whose transform (the axis and unit
    // conversion) goes into each top-level node. Every instance is baked into
    // root space, and written again in its node's own space.
    std::vector<NodeBuild> tree;
    std::vector<int> treeOf(scene->nodes.count, -1);  // by typed id
    std::vector<const ufbx_node*> skinnedNodes;       // by skin index
    size_t meshNodes = 0, meshesDone = 0;
    for (const ufbx_node* n : scene->nodes) meshNodes += n->mesh != nullptr;
    std::function<void(const ufbx_node*, int)> walk = [&](const ufbx_node* n, int parent) {
        NodeBuild nb;
        nb.name.assign(n->name.data, n->name.length);
        nb.parent = parent;
        const ufbx_matrix& local = parent < 0 ? n->node_to_world : n->node_to_parent;
        double basis[3][3], t[3];
        for (int c = 0; c < 3; c++)
            for (int r = 0; r < 3; r++) basis[c][r] = local.cols[c].v[r];
        for (int r = 0; r < 3; r++) t[r] = local.cols[3].v[r];
        nb.transform = mirroredTrs(basis, t);
        nb.world = affOf(n->node_to_world);
        if (n->parent) nb.keySpace = affOf(n->parent->node_to_world);
        if (n->mesh) {
            // A skinned mesh stays in root space, where its bones put it.
            int skin = -1;
            if (n->mesh->skin_deformers.count > 0 && n->mesh->skin_deformers.data[0]->clusters.count > 0) {
                skin = int(skinnedNodes.size());
                skinnedNodes.push_back(n);
            }
            checkpoint(0.15f + 0.35f * float(meshesDone++) / float(meshNodes));
            emitMesh(baked, n, n->geometry_to_world, skin);
            nb.local.emplace();
            nb.rootSpace = skin >= 0;
            emitMesh(*nb.local, n, skin >= 0 ? n->geometry_to_world : n->geometry_to_node, skin);
        }
        int self = int(tree.size());
        treeOf[n->typed_id] = self;
        tree.push_back(std::move(nb));
        for (const ufbx_node* c : n->children) walk(c, self);
    };
    if (scene->root_node->mesh)
        walk(scene->root_node, -1);
    else
        for (const ufbx_node* c : scene->root_node->children) walk(c, -1);
    checkpoint(0.5f);
    if (skipped) out.warnings.push_back("points and lines were left out, only triangles are imported");

    // The skeleton: every bone a skin uses, and the bones above it. Each
    // skin binds root space through the mesh's geometry_to_world.
    RigSource rig;
    for (const ufbx_node* n : skinnedNodes) {
        SkinSource src;
        const Aff toGeometry = inverse(affOf(n->geometry_to_world));
        for (const ufbx_skin_cluster* c : n->mesh->skin_deformers.data[0]->clusters) {
            if (!c->bone_node || treeOf[c->bone_node->typed_id] < 0) continue;
            for (const ufbx_node* b = c->bone_node; b && treeOf[b->typed_id] >= 0 && (b == c->bone_node || b->bone);
                 b = b->parent)
                tree[size_t(treeOf[b->typed_id])].joint = true;
            src.inverseBind[treeOf[c->bone_node->typed_id]] = mul(affOf(c->geometry_to_bone), toGeometry);
        }
        rig.skins.push_back(std::move(src));
    }
    clipJoints(tree, what);
    auto remap = [&](Sink& sink) {
        for (Influence& inf : sink.influences)
            for (auto& w : inf.weights)
                w.first = w.first >= 0 && size_t(w.first) < treeOf.size() ? treeOf[size_t(w.first)] : -1;
    };
    remap(baked);
    for (NodeBuild& nb : tree)
        if (nb.local) remap(*nb.local);

    // Animation stacks, baked by ufbx to linear keys at 30 Hz or less.
    if (!skinnedNodes.empty() || t_clips)
        for (const ufbx_anim_stack* stack : scene->anim_stacks) {
            ufbx_bake_opts bo{};
            bo.resample_rate = 30;
            bo.trim_start_time = true;
            ufbx_error berr;
            ufbx_baked_anim* bakedAnim = ufbx_bake_anim(scene.get(), stack->anim, &bo, &berr);
            if (!bakedAnim) {
                out.warnings.push_back(
                    "animation '" + std::string(stack->name.data, stack->name.length) +
                    "' could not be read: " + std::string(berr.description.data, berr.description.length));
                continue;
            }
            std::unique_ptr<ufbx_baked_anim, void (*)(ufbx_baked_anim*)> guard(bakedAnim, ufbx_free_baked_anim);
            ClipSource clip;
            clip.name.assign(stack->name.data, stack->name.length);
            if (clip.name.empty()) clip.name = "Clip" + std::to_string(rig.clips.size() + 1);
            clip.length = float(std::max(0.0, bakedAnim->playback_duration));
            for (const ufbx_baked_node& bn : bakedAnim->nodes) {
                const int node = bn.typed_id < treeOf.size() ? treeOf[bn.typed_id] : -1;
                if (node >= 0 && !tree[size_t(node)].joint) dropped(tree[size_t(node)].name);
                if (node < 0 || !tree[size_t(node)].joint) continue;
                auto vec3s = [&](const ufbx_baked_vec3_list& keys, AnimProperty prop) {
                    ChannelSource src;
                    src.node = node;
                    src.channel.property = prop;
                    for (const ufbx_baked_vec3& k : keys) {
                        src.channel.times.push_back(float(std::max(0.0, k.time)));
                        src.channel.values.insert(src.channel.values.end(),
                                                  {float(k.value.x), float(k.value.y), float(k.value.z)});
                    }
                    if (!src.channel.times.empty()) clip.channels.push_back(std::move(src));
                };
                vec3s(bn.translation_keys, AnimProperty::Position);
                vec3s(bn.scale_keys, AnimProperty::Scale);
                ChannelSource rot;
                rot.node = node;
                rot.channel.property = AnimProperty::Rotation;
                for (const ufbx_baked_quat& k : bn.rotation_keys) {
                    rot.channel.times.push_back(float(std::max(0.0, k.time)));
                    rot.channel.values.insert(rot.channel.values.end(),
                                              {float(k.value.x), float(k.value.y), float(k.value.z), float(k.value.w)});
                }
                if (!rot.channel.times.empty()) clip.channels.push_back(std::move(rot));
            }
            rig.clips.push_back(std::move(clip));
        }

    std::vector<SourceMaterial> mats;
    for (const ufbx_material* mat : materialOf) {
        SourceMaterial sm;
        if (mat) {
            sm.name.assign(mat->name.data, mat->name.length);
            const ufbx_material_map& base = mat->pbr.base_color;
            if (base.has_value) {
                float f = mat->pbr.base_factor.has_value ? float(mat->pbr.base_factor.value_real) : 1.0f;
                sm.color = {float(base.value_vec4.x) * f, float(base.value_vec4.y) * f, float(base.value_vec4.z) * f,
                            base.value_components >= 4 ? float(base.value_vec4.w) : 1.0f};
            }
            const ufbx_texture* t = base.texture;
            if (t && t->type != UFBX_TEXTURE_FILE && t->file_textures.count) t = t->file_textures.data[0];
            if (t && t->type == UFBX_TEXTURE_FILE) {
                sm.image = t;
                sm.load = [t, dir = source.parent_path(),
                           &warnings = out.warnings]() -> std::optional<std::vector<unsigned char>> {
                    auto bytes = textureBytes(*t, dir);
                    if (!bytes) {
                        std::string rel(t->relative_filename.data, t->relative_filename.length);
                        if (rel.empty()) rel.assign(t->absolute_filename.data, t->absolute_filename.length);
                        warnings.push_back("texture " + projectPath(pathFrom(rel).filename()) +
                                           " was not found, the material is left untextured");
                    }
                    return bytes;
                };
            }
            auto detail = [&](const ufbx_material_map& m, const void*& id, auto& load) {
                const ufbx_texture* d = m.texture;
                if (d && d->type != UFBX_TEXTURE_FILE && d->file_textures.count) d = d->file_textures.data[0];
                if (!d || d->type != UFBX_TEXTURE_FILE) return false;
                id = d;
                load = [d, dir = source.parent_path()] { return textureBytes(*d, dir); };
                return true;
            };
            if (!detail(mat->pbr.normal_map, sm.normal, sm.loadNormal))
                detail(mat->fbx.normal_map, sm.normal, sm.loadNormal);
            detail(mat->pbr.ambient_occlusion, sm.occlusion, sm.loadOcclusion);
        }
        mats.push_back(std::move(sm));
    }
    finishImport(out, baked, tree, mats, rig, source, project, scaled, stem);
    return out;
}

}  // namespace splash::importimpl
