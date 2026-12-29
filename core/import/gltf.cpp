#include "import/internal.hh"

namespace splash::importimpl {

namespace {

const char* resultText(cgltf_result r) {
    switch (r) {
        case cgltf_result_data_too_short:
            return "the file is cut short";
        case cgltf_result_unknown_format:
            return "not a glTF file";
        case cgltf_result_invalid_json:
            return "the JSON is not valid";
        case cgltf_result_invalid_gltf:
            return "the glTF is not valid";
        case cgltf_result_file_not_found:
            return "a file it refers to is missing";
        case cgltf_result_io_error:
            return "it could not be read";
        case cgltf_result_out_of_memory:
            return "out of memory";
        default:
            return "it could not be read";
    }
}

// The encoded bytes of a glTF image: a buffer view (.glb), a data: URI or a
// file next to the model.
std::vector<unsigned char> imageBytes(const cgltf_options& opt, const cgltf_image& img, const fs::path& dir) {
    if (img.buffer_view) {
        const auto* p = static_cast<const unsigned char*>(cgltf_buffer_view_data(img.buffer_view));
        if (!p) fail("an embedded image has no data");
        return {p, p + img.buffer_view->size};
    }
    if (!img.uri) fail("an image has neither a URI nor embedded data");
    std::string uri = img.uri;
    if (uri.rfind("data:", 0) == 0) {
        size_t comma = uri.find(";base64,");
        if (comma == std::string::npos) fail("an image data URI is not base64");
        std::string b64 = uri.substr(comma + 8);
        size_t pad = b64.size() >= 2 && b64[b64.size() - 1] == '=' ? (b64[b64.size() - 2] == '=' ? 2 : 1) : 0;
        size_t size = b64.size() / 4 * 3 - pad;
        void* out = nullptr;
        if (cgltf_load_buffer_base64(&opt, size, b64.c_str(), &out) != cgltf_result_success)
            fail("an image data URI does not decode");
        std::vector<unsigned char> v(static_cast<unsigned char*>(out), static_cast<unsigned char*>(out) + size);
        std::free(out);
        return v;
    }
    std::vector<char> name(uri.begin(), uri.end());
    name.push_back(0);
    cgltf_decode_uri(name.data());
    fs::path file = dir / fs::path(reinterpret_cast<const char8_t*>(name.data()));
    std::ifstream in(file, std::ios::binary);
    if (!in) fail("missing texture " + projectPath(file.filename()));
    return {std::istreambuf_iterator<char>(in), {}};
}

struct Accessor {
    const cgltf_accessor* a = nullptr;
    int comps = 0;
    float at(size_t i, int c) const {
        float v[16] = {};
        cgltf_accessor_read_float(a, i, v, 16);
        return v[c];
    }
};

Accessor attribute(const cgltf_primitive& p, cgltf_attribute_type type, int index) {
    for (size_t i = 0; i < p.attributes_count; i++)
        if (p.attributes[i].type == type && p.attributes[i].index == index)
            return {p.attributes[i].data, int(cgltf_num_components(p.attributes[i].data->type))};
    return {};
}

void collectNodes(const cgltf_node* n, std::vector<const cgltf_node*>& out) {
    out.push_back(n);
    for (size_t i = 0; i < n->children_count; i++) collectNodes(n->children[i], out);
}

}  // namespace

ImportedModel importGltf(const fs::path& source, const fs::path& project, const ImportSettings& settings,
                         const std::string& stem) {
    const std::string what = projectPath(source.filename());
    cgltf_options opt{};
    cgltf_data* data = nullptr;
    std::u8string src8 = source.u8string();
    std::string src(src8.begin(), src8.end());
    cgltf_result r = cgltf_parse_file(&opt, src.c_str(), &data);
    if (r == cgltf_result_success) r = cgltf_load_buffers(&opt, data, src.c_str());
    if (r == cgltf_result_success) r = cgltf_validate(data);
    if (r != cgltf_result_success) {
        cgltf_free(data);
        fail(what + ": " + resultText(r));
    }
    std::unique_ptr<cgltf_data, void (*)(cgltf_data*)> guard(data, cgltf_free);
    checkpoint(0.15f);

    ImportedModel out;
    std::vector<const cgltf_node*> nodes;
    const cgltf_scene* scene = data->scene ? data->scene : data->scenes_count ? &data->scenes[0] : nullptr;
    if (scene)
        for (size_t i = 0; i < scene->nodes_count; i++) collectNodes(scene->nodes[i], nodes);
    else
        for (size_t i = 0; i < data->nodes_count; i++)
            if (!data->nodes[i].parent) collectNodes(&data->nodes[i], nodes);

    // The node tree, in the .mesh space.
    std::vector<NodeBuild> tree;
    std::map<const cgltf_node*, int> indexOf;
    for (const cgltf_node* n : nodes) {
        NodeBuild nb;
        nb.name = n->name ? n->name : "";
        auto pit = n->parent ? indexOf.find(n->parent) : indexOf.end();
        nb.parent = pit == indexOf.end() ? -1 : pit->second;
        float lm[16];
        cgltf_node_transform_local(n, lm);
        const double basis[3][3] = {{lm[0], lm[1], lm[2]}, {lm[4], lm[5], lm[6]}, {lm[8], lm[9], lm[10]}};
        const double t[3] = {lm[12], lm[13], lm[14]};
        nb.transform = mirroredTrs(basis, t);
        float wm[16];
        cgltf_node_transform_world(n, wm);
        nb.world = affOf(wm);
        if (n->parent) {
            cgltf_node_transform_world(n->parent, wm);
            nb.keySpace = affOf(wm);
        }
        indexOf[n] = int(tree.size());
        tree.push_back(std::move(nb));
    }

    // Skins used by the scene's meshes; their joints make the skeleton.
    RigSource rig;
    std::map<const cgltf_skin*, int> skinIndex;
    for (const cgltf_node* n : nodes) {
        if (!n->mesh || !n->skin || skinIndex.count(n->skin)) continue;
        const cgltf_skin* sk = n->skin;
        SkinSource src;
        bool inScene = true;
        for (size_t j = 0; j < sk->joints_count; j++) {
            auto it = indexOf.find(sk->joints[j]);
            if (it == indexOf.end()) {
                inScene = false;
                break;
            }
            Aff ib;
            if (sk->inverse_bind_matrices) {
                float m[16];
                cgltf_accessor_read_float(sk->inverse_bind_matrices, j, m, 16);
                ib = affOf(m);
            }
            src.inverseBind[it->second] = ib;
        }
        if (!inScene || sk->joints_count == 0) {
            out.warnings.push_back(
                "a skin whose joints are not all in the scene was left out, its mesh stays in its rest pose");
            skinIndex[sk] = -1;
            continue;
        }
        for (auto [node, ib] : src.inverseBind) tree[size_t(node)].joint = true;
        skinIndex[sk] = int(rig.skins.size());
        rig.skins.push_back(std::move(src));
    }
    clipJoints(tree, what);

    Sink baked;
    std::map<const cgltf_material*, int> materialIndex;
    std::vector<const cgltf_material*> materialOf;
    bool anyUv = false, anyColor = false, skipped = false;
    for (const cgltf_node* n : nodes)
        for (size_t pi = 0; n->mesh && pi < n->mesh->primitives_count; pi++) {
            const cgltf_primitive& p = n->mesh->primitives[pi];
            anyUv |= attribute(p, cgltf_attribute_type_texcoord, 0).a != nullptr;
            anyColor |= attribute(p, cgltf_attribute_type_color, 0).a != nullptr;
        }

    // Writes one primitive into `sink` through the column-major matrix `m`.
    // `skin` (index into rig.skins, -1 for none) moves the vertices of `node`.
    auto emitPrimitive = [&](Sink& sink, int material, const float* m, const cgltf_primitive& p,
                             const std::vector<int>& idx, const cgltf_node* node, int skin) {
        Mesh& mesh = sink.mesh;
        Emitter emit{mesh, sink.influences, anyUv, anyColor, {}};
        const Accessor joints[2] = {attribute(p, cgltf_attribute_type_joints, 0),
                                    attribute(p, cgltf_attribute_type_joints, 1)};
        const Accessor weights[2] = {attribute(p, cgltf_attribute_type_weights, 0),
                                     attribute(p, cgltf_attribute_type_weights, 1)};
        Accessor pos = attribute(p, cgltf_attribute_type_position, 0);
        Accessor nrm = attribute(p, cgltf_attribute_type_normal, 0);
        Accessor uv = attribute(p, cgltf_attribute_type_texcoord, 0);
        Accessor col = attribute(p, cgltf_attribute_type_color, 0);
        // Normals take the inverse transpose of the upper 3x3.
        float a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], k = m[10];
        float det = a * (e * k - f * h) - b * (d * k - f * g) + c * (d * h - e * g);
        float it[9] = {e * k - f * h, f * g - d * k, d * h - e * g, c * h - b * k, a * k - c * g,
                       b * g - a * h, b * f - c * e, c * d - a * f, a * e - b * d};  // cofactor matrix, rows
        std::vector<int>& sm = sink.submesh(material);

        // glTF (right-handed, +Z forward) to the .mesh space (left-handed):
        // mirror X, reverse the winding, and take V from a top-left origin
        // to the .mesh's bottom-left one.
        bool reverse = det >= 0;
        auto vertex = [&](size_t i, bool flat) {
            float x = pos.at(i, 0), y = pos.at(i, 1), z = pos.at(i, 2);
            Vec3 w{m[0] * x + m[4] * y + m[8] * z + m[12], m[1] * x + m[5] * y + m[9] * z + m[13],
                   m[2] * x + m[6] * y + m[10] * z + m[14]};
            Vec3 nn{};
            if (!flat) {
                float nx = nrm.at(i, 0), ny = nrm.at(i, 1), nz = nrm.at(i, 2);
                Vec3 t{it[0] * nx + it[1] * ny + it[2] * nz, it[3] * nx + it[4] * ny + it[5] * nz,
                       it[6] * nx + it[7] * ny + it[8] * nz};
                if (det < 0) t = {-t.x, -t.y, -t.z};
                nn = unit(t);
            }
            emit.influence.skin = skin;
            emit.influence.weights.clear();
            for (int set = 0; skin >= 0 && set < 2; set++) {
                if (!joints[set].a || !weights[set].a) continue;
                for (int k = 0; k < 4 && k < joints[set].comps; k++) {
                    const size_t jn = size_t(joints[set].at(i, k));
                    if (jn < node->skin->joints_count)
                        emit.influence.weights.push_back({indexOf[node->skin->joints[jn]], weights[set].at(i, k)});
                }
            }
            return emit.vertex(w, nn, uv.a ? Vec2{uv.at(i, 0), 1.0f - uv.at(i, 1)} : Vec2{0, 0},
                               col.a ? std::array<float, 4>{col.at(i, 0), col.at(i, 1), col.at(i, 2),
                                                            col.comps == 4 ? col.at(i, 3) : 1.0f}
                                     : std::array<float, 4>{1, 1, 1, 1});
        };
        if (nrm.a) {
            int base = int(mesh.positions.size());
            for (size_t i = 0; i < pos.a->count; i++) {
                if (i % kCheckEvery == 0) checkpoint();
                vertex(i, false);
            }
            for (size_t t = 0; t < idx.size(); t += 3) {
                if (t % (3 * kCheckEvery) == 0) checkpoint();
                addTriangle(sm, base + idx[t], base + idx[t + 1], base + idx[t + 2], reverse);
            }
        } else {
            // No normals: flat shading, each triangle gets its own corners.
            for (size_t t = 0; t < idx.size(); t += 3) {
                if (t % (3 * kCheckEvery) == 0) checkpoint();
                int c0 = vertex(size_t(idx[t]), true), c1 = vertex(size_t(idx[t + 1]), true),
                    c2 = vertex(size_t(idx[t + 2]), true);
                addFlatTriangle(mesh, sm, c0, c1, c2, reverse);
            }
        }
    };

    static const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const size_t meshNodes =
        size_t(std::count_if(nodes.begin(), nodes.end(), [](const cgltf_node* n) { return n->mesh != nullptr; }));
    size_t meshesDone = 0;
    for (const cgltf_node* n : nodes) {
        if (!n->mesh) continue;
        checkpoint(0.15f + 0.35f * float(meshesDone++) / float(meshNodes));
        // A skinned node's transform is ignored (glTF 2.0, 3.7.3.3): the
        // joints place its vertices, which are in root space.
        const int skin = n->skin ? skinIndex[n->skin] : -1;
        float m[16];
        cgltf_node_transform_world(n, m);
        if (skin >= 0) std::copy(identity, identity + 16, m);
        NodeBuild& nb = tree[size_t(indexOf[n])];
        nb.rootSpace = skin >= 0;
        for (size_t pi = 0; pi < n->mesh->primitives_count; pi++) {
            const cgltf_primitive& p = n->mesh->primitives[pi];
            if (p.type != cgltf_primitive_type_triangles) {
                skipped = true;
                continue;
            }
            Accessor pos = attribute(p, cgltf_attribute_type_position, 0);
            if (!pos.a) continue;
            std::vector<int> idx;
            if (p.indices)
                for (size_t i = 0; i < p.indices->count; i++)
                    idx.push_back(int(cgltf_accessor_read_index(p.indices, i)));
            else
                for (size_t i = 0; i < pos.a->count; i++) idx.push_back(int(i));
            idx.resize(idx.size() / 3 * 3);

            auto mi = materialIndex.find(p.material);
            if (mi == materialIndex.end()) {
                mi = materialIndex.emplace(p.material, int(materialOf.size())).first;
                materialOf.push_back(p.material);
            }
            // Baked into root space, and again in the node's own space.
            emitPrimitive(baked, mi->second, m, p, idx, n, skin);
            if (!nb.local) nb.local.emplace();
            emitPrimitive(*nb.local, mi->second, identity, p, idx, n, skin);
        }
    }
    if (skipped) out.warnings.push_back("points and lines were left out, only triangles are imported");

    checkpoint(0.5f);
    // Animations: the channels on joints. Cubic-spline samplers keep their
    // values (the middle of each in-tangent, value, out-tangent triple).
    bool cubic = false, morph = false;
    for (size_t a = 0; a < data->animations_count; a++) {
        const cgltf_animation& an = data->animations[a];
        ClipSource clip;
        clip.name = an.name && *an.name ? an.name : "Clip" + std::to_string(a + 1);
        for (size_t c = 0; c < an.channels_count; c++) {
            const cgltf_animation_channel& ch = an.channels[c];
            auto it = ch.target_node ? indexOf.find(ch.target_node) : indexOf.end();
            if (ch.target_path == cgltf_animation_path_type_weights) morph = true;
            if (it != indexOf.end() && !tree[size_t(it->second)].joint &&
                ch.target_path != cgltf_animation_path_type_weights)
                dropped(tree[size_t(it->second)].name);
            if (it == indexOf.end() || !tree[size_t(it->second)].joint || !ch.sampler) continue;
            ChannelSource src;
            src.node = it->second;
            AnimChannel& out_ = src.channel;
            if (ch.target_path == cgltf_animation_path_type_translation)
                out_.property = AnimProperty::Position;
            else if (ch.target_path == cgltf_animation_path_type_rotation)
                out_.property = AnimProperty::Rotation;
            else if (ch.target_path == cgltf_animation_path_type_scale)
                out_.property = AnimProperty::Scale;
            else
                continue;
            const cgltf_animation_sampler& sm = *ch.sampler;
            const bool spline = sm.interpolation == cgltf_interpolation_type_cubic_spline;
            cubic |= spline;
            out_.interp = sm.interpolation == cgltf_interpolation_type_step ? AnimInterp::Step : AnimInterp::Linear;
            const int stride = out_.property == AnimProperty::Rotation ? 4 : 3;
            const size_t keys = sm.input->count;
            if (sm.output->count < keys * (spline ? 3 : 1)) continue;
            for (size_t k = 0; k < keys; k++) {
                float t = 0, v[4] = {0, 0, 0, 1};
                cgltf_accessor_read_float(sm.input, k, &t, 1);
                cgltf_accessor_read_float(sm.output, spline ? k * 3 + 1 : k, v, size_t(stride));
                if (!out_.times.empty() && t < out_.times.back()) t = out_.times.back();
                out_.times.push_back(std::max(0.0f, t));
                out_.values.insert(out_.values.end(), v, v + stride);
            }
            if (!out_.times.empty()) clip.channels.push_back(std::move(src));
        }
        rig.clips.push_back(std::move(clip));
    }

    std::vector<SourceMaterial> mats;
    for (const cgltf_material* mat : materialOf) {
        SourceMaterial sm;
        if (mat && mat->name) sm.name = mat->name;
        const cgltf_texture* t = nullptr;
        if (mat && mat->has_pbr_metallic_roughness) {
            const float* c = mat->pbr_metallic_roughness.base_color_factor;
            sm.color = {c[0], c[1], c[2], c[3]};
            t = mat->pbr_metallic_roughness.base_color_texture.texture;
        } else if (mat && mat->has_pbr_specular_glossiness) {
            const float* c = mat->pbr_specular_glossiness.diffuse_factor;
            sm.color = {c[0], c[1], c[2], c[3]};
            t = mat->pbr_specular_glossiness.diffuse_texture.texture;
        }
        if (t && t->image) {
            const cgltf_image* image = t->image;
            sm.image = image;
            sm.load = [&opt, image, dir = source.parent_path()] {
                return std::make_optional(imageBytes(opt, *image, dir));
            };
        }
        auto detail = [&](const cgltf_texture_view& v, const void*& id, auto& load) {
            if (!v.texture || !v.texture->image) return;
            const cgltf_image* image = v.texture->image;
            id = image;
            load = [&opt, image, dir = source.parent_path()] {
                return std::make_optional(imageBytes(opt, *image, dir));
            };
        };
        if (mat) {
            detail(mat->normal_texture, sm.normal, sm.loadNormal);
            sm.normalScale = mat->normal_texture.texture ? mat->normal_texture.scale : 1.0f;
            detail(mat->occlusion_texture, sm.occlusion, sm.loadOcclusion);
            sm.occlusionStrength =
                mat->occlusion_texture.texture ? mat->occlusion_texture.scale : 1.0f;  // cgltf keeps strength as scale
        }
        mats.push_back(std::move(sm));
    }
    finishImport(out, baked, tree, mats, rig, source, project, settings, stem);
    // After the skeleton's warnings, which matter more.
    if (cubic)
        out.warnings.push_back(
            "cubic-spline keys were read by their values only and play linearly: bake the animation to linear keys for "
            "its exact curve");
    if (morph)
        out.warnings.push_back("morph target (shape key) animation was left out, psxsplash has no morph targets");
    return out;
}

// Blender exports the .blend as a GLB into a fresh temporary folder, removed
// again whatever happens, and that is imported under the .blend's name.
ImportedModel importBlend(const fs::path& source, const fs::path& project, const ImportSettings& settings,
                          const std::string& stem) {
    BlendExport blender(source);
    return importGltf(blender.get(), project, settings, stem);
}

}  // namespace splash::importimpl
