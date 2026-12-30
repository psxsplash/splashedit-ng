#include "splashpack/baked/stages.hh"
#include "splashpack/templates.hh"

namespace splash {

namespace splashpack_detail {

namespace baked_export {

std::optional<ExportResult> beginExport(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& projectOptions = bk.projectOptions;
    auto& options = bk.options;
    auto& res = bk.res;
    auto& gte = bk.gte;
    auto& flat = bk.flat;
    // The scene's own screen: the frame buffers, the UI layout and the VRAM
    // map all follow its video mode.
    options = projectOptions;
    options.vram = vramForScene(projectOptions.vram, scene.settings.videoMode);
    gte = scene.settings.gteScaling;
    flat = flatten(scene);

    // Prefab instances export their content, which resolvePrefabs fills in;
    // an instance without it would export as an empty object.
    for (const FlatObject& fo : flat)
        if (!fo.object->prefab.empty() && !fo.object->prefabResolved)
            res.errors.push_back(fo.object->name + ": prefab " + fo.object->prefab + " is not loaded");
    if (!res.errors.empty()) return res;
    for (std::string& w : prefabNameWarnings(scene)) res.warnings.push_back(std::move(w));
    return std::nullopt;
}

void setupLoaders(BakedExport& bk) {
    bk.meshFor = [&meshes = bk.meshes, &root = bk.root](const std::string& p) -> const Mesh* {
        auto it = meshes.find(p);
        if (it == meshes.end()) it = meshes.emplace(p, std::make_unique<Mesh>(loadMesh(root / p))).first;
        return it->second.get();
    };
    bk.imageFor = [&images = bk.images, &root = bk.root](const std::string& p) -> const Image& {
        auto it = images.find(p);
        if (it == images.end()) it = images.emplace(p, loadImage(root / p)).first;
        return it->second;
    };
}

void buildMemCard(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& res = bk.res;
    auto& imageFor = bk.imageFor;
    auto& memCard = bk.memCard;
    // Memory card table; its errors stop the export with the others below.
    if (scene.settings.memCard.enabled) memCard = memCardTable(scene.settings.memCard, imageFor, res);
}

void collectLights(BakedExport& bk) {
    auto& res = bk.res;
    auto& flat = bk.flat;
    auto& lights = bk.lights;
    auto& bakedOnlyLights = bk.bakedOnlyLights;
    auto& runtimeLights = bk.runtimeLights;
    // Every light bakes into meshes that are not lit at runtime; a runtime-lit
    // mesh bakes only the non-runtime ones, so nothing is counted twice.
    for (const FlatObject& fo : flat) {
        // Lights on an off object, or under an off parent, neither bake nor ship
        // (Unity's FindObjectsByType<Light> skips them).
        if (!fo.object->light || !fo.activeInHierarchy) continue;
        const LightComponent& l = *fo.object->light;
        // Disabled runtime lights on an active object are still exported so Lua
        // can switch them on.
        if (l.runtime) runtimeLights.push_back({&fo, &l});
        if (!l.enabled) continue;
        SceneLight sl = sceneLight(fo);
        lights.push_back(sl);
        if (!l.runtime) bakedOnlyLights.push_back(sl);
    }
    if (runtimeLights.size() > kMaxSceneLights) {
        std::string dropped;
        for (size_t i = kMaxSceneLights; i < runtimeLights.size(); i++)
            dropped += (dropped.empty() ? "" : ", ") + runtimeLights[i].flat->object->name;
        res.warnings.push_back("the scene has " + std::to_string(runtimeLights.size()) +
                               " runtime point lights and the PS1 holds " + std::to_string(kMaxSceneLights) +
                               "; left out: " + dropped);
        runtimeLights.resize(kMaxSceneLights);
    }
}

std::optional<ExportResult> collectExporters(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& root = bk.root;
    auto& res = bk.res;
    auto& flat = bk.flat;
    auto& terrainMeshes = bk.terrainMeshes;
    auto& textureStore = bk.textureStore;
    auto& meshFor = bk.meshFor;
    auto& imageFor = bk.imageFor;
    auto& exporters = bk.exporters;
    std::map<std::tuple<std::string, int, bool>, std::vector<uint16_t>> groupPalettes;  // (group, depth, cutout)
    std::map<std::string, PsxTexture*> shineCache;  // reflection textures by bit depth and path
    // What a semi-transparent material draws with gets STP on its texels: the
    // texture at that depth, or the whole palette group with its one CLUT, for
    // every material that uses it (an opaque one draws the same with it).
    std::set<std::string> blendedTextures;
    auto blendKey = [](const MeshComponent& mc, const Material& mat) {
        const std::string group = materialPaletteGroup(mc, mat), depth = std::to_string(int(materialDepth(mc, mat)));
        return group.empty() ? "t" + depth + mat.texture : "g" + depth + group;
    };
    for (const FlatObject& fo : flat)
        if (fo.activeInHierarchy && fo.object->mesh)
            for (const Material& mat : fo.object->mesh->materials)
                if (mat.blend != Blend::Opaque && !mat.texture.empty())
                    blendedTextures.insert(blendKey(*fo.object->mesh, mat));
    for (const FlatObject& fo : flat) {
        // An object that is off, or under an off parent, is not in the pack at
        // all (Unity's FindObjectsByType skips it), so its components are not
        // checked either.
        if (!fo.activeInHierarchy) continue;
        if (fo.object->terrain && !fo.object->mesh)
            res.errors.push_back(fo.object->name +
                                 ": a terrain needs a mesh component (its materials are the terrain layers)");
        if (fo.object->terrain && fo.object->skin)
            res.errors.push_back(fo.object->name + ": a terrain cannot have a skin");
        if (fo.object->skin && !fo.object->mesh)
            res.errors.push_back(fo.object->name + ": a skin component needs a mesh component");
        if (!fo.object->mesh) {
            // A script needs a game object to run on, and an agent is one (its
            // actor id is its game object index + 1). Without a mesh it ships as
            // one with no triangles, which the engine draws as nothing.
            // So does one others hit: what hits it is told which object it is.
            if (fo.object->script || fo.object->agent || fo.object->decal || fo.object->hitBox) {
                static const MeshComponent noMeshComponent = [] {
                    MeshComponent mc;
                    mc.dynamicLighting = DynamicLighting::Off;
                    return mc;
                }();
                static const Mesh noMesh{};
                exporters.push_back(ExpObject{&fo, fo.object, &noMeshComponent, &noMesh, {}, {}, {}, {}, {}, {}});
            }
            continue;
        }
        ExpObject e{&fo, fo.object, &*fo.object->mesh, nullptr, {}, {}, {}, {}, {}, {}};
        if (e.mc->facing != Facing::None && facingOf(*e.obj) == Facing::None)
            res.warnings.push_back(e.obj->name + ": " + facingProblem(*e.obj) +
                                   " does not turn to the camera on the console; its Face camera is left out");
        try {
            if (fo.object->terrain) {
                // A terrain's mesh comes from its grid (the editor's copy, or
                // the data file when the scene was loaded without it), one
                // submesh per material of its mesh component (the layers).
                TerrainComponent t = *fo.object->terrain;
                if (!terrainLoaded(t)) {
                    if (t.data.empty()) throw std::runtime_error(fo.object->name + ": terrain has no data file");
                    loadTerrainData(t, root / t.data);
                }
                if (e.mc->materials.size() > size_t(kTerrainMaxLayers))
                    res.warnings.push_back(fo.object->name + ": a terrain paints with at most " +
                                           std::to_string(kTerrainMaxLayers) +
                                           " layers; the materials past them are not used");
                terrainMeshes.push_back(buildTerrainMesh(t, int(e.mc->materials.size())));
                e.mesh = &terrainMeshes.back();
                bk.terrainGrids[fo.object] = std::move(t);
            } else {
                e.mesh = meshFor(e.mc->mesh);
            }
        } catch (const std::exception& ex) {
            res.errors.push_back(ex.what());
            continue;
        }
        // PSXObjectExporter.CreatePSXTextures2D: one texture per textured
        // material, reusing the object's own copy for a repeated source at
        // the same depth (a material may override the component's depth).
        // A material in a palette group converts onto the group's CLUT.
        std::map<std::string, PsxTexture*> cache;
        for (const Material& mat : e.mc->materials) {
            if (mat.texture.empty()) continue;
            const BitDepth depth = materialDepth(*e.mc, mat);
            const std::string group = materialPaletteGroup(*e.mc, mat);
            const std::string key = mat.texture + "#" + std::to_string(int(depth)) + (group.empty() ? "" : "#" + group);
            auto it = cache.find(key);
            if (it != cache.end()) {
                e.textures.push_back(it->second);
                continue;
            }
            try {
                // Texels under half alpha become word 0, which the GPU
                // skips; an image without any converts exactly as before.
                const Image& img = imageFor(mat.texture);
                const bool cutout = hasCutoutTexels(img);
                if (group.empty()) {
                    // A <texture>.palette.json beside it fixes, overrides or cycles its palette.
                    textureStore.push_back(convertTextureWithSidecar(img, depth, cutout, root / mat.texture));
                } else {
                    // The group's members share one CLUT, which a sidecar would change for all of them.
                    std::error_code sec;
                    if (std::filesystem::exists(paletteSidecarPath(root / mat.texture), sec))
                        res.warnings.push_back(fo.object->name + ": " + mat.texture + " is in palette group " + group +
                                               ", which shares one palette; its .palette.json is not used");
                    auto [g, fresh] = groupPalettes.try_emplace({group, int(depth), cutout});
                    if (fresh) g->second = paletteGroup(scene, group, depth, cutout, imageFor).palette;
                    textureStore.push_back(convertTexture(img, depth, cutout, g->second));
                }
            } catch (const std::exception& ex) {
                res.errors.push_back(ex.what());
                continue;
            }
            // A palette sidecar that sets STP itself picks the colours that blend.
            if (blendedTextures.count(blendKey(*e.mc, mat))) {
                PsxTexture& t = textureStore.back();
                if (hasStpColour(t))
                    unblendBlack(t);
                else
                    setSemiTransparent(t);
            }
            textureStore.back().source = mat.texture;
            textureStore.back().paletteGroup = group;
            cache[key] = &textureStore.back();
            e.textures.push_back(&textureStore.back());
        }
        // Shine: one reflection per object, its first shiny material's. Every
        // texel gets STP, which the GPU blends only where it is set.
        for (size_t mi = 0; mi < e.mc->materials.size(); mi++) {
            const Shine& sh = e.mc->materials[mi].shine;
            if (sh.texture.empty()) continue;
            if (!e.shine) {
                e.shine = &sh;
                continue;
            }
            if (sh.texture != e.shine->texture || sh.strength != e.shine->strength || sh.blend != e.shine->blend)
                res.warnings.push_back(
                    e.obj->name +
                    ": its materials shine differently; the console draws one reflection per "
                    "object, so every shiny material uses the first one's texture, strength and blend");
        }
        if (e.shine) {
            const std::string key = "shine:" + std::to_string(int(e.mc->bitDepth)) + ":" + e.shine->texture;
            auto it = shineCache.find(key);
            if (it != shineCache.end()) {
                e.shineTexture = it->second;
            } else {
                try {
                    const Image& img = imageFor(e.shine->texture);
                    textureStore.push_back(convertTexture(img, e.mc->bitDepth, hasCutoutTexels(img)));
                    PsxTexture& t = textureStore.back();
                    setAllStp(t);
                    t.source = key;
                    shineCache[key] = &t;
                    e.shineTexture = &t;
                } catch (const std::exception& ex) {
                    res.errors.push_back(ex.what());
                }
            }
        }
        exporters.push_back(std::move(e));
    }
    if (!res.ok()) return res;
    return std::nullopt;
}

// Spawn pools: an object with a pool exports as that many copies of itself,
// back to back, each an ordinary game object (its own triangles, collider, skin
// and BVH refs), so every count and meter sees them. The engine loads them
// inactive and Scene.Spawn hands them out.
std::optional<ExportResult> copySpawnPools(BakedExport& bk) {
    auto& res = bk.res;
    for (const FlatObject& fo : bk.flat) {
        const Object& o = *fo.object;
        if (!fo.activeInHierarchy || o.spawnPool <= 0) continue;
        const std::string where = o.name + ": ";
        if (o.spawnPool > kMaxSpawnPoolCopies)
            res.errors.push_back(where + "a spawn pool holds at most " + std::to_string(kMaxSpawnPoolCopies) +
                                 " copies, this one asks for " + std::to_string(o.spawnPool));
        if (!o.mesh && !o.script)
            res.errors.push_back(where +
                                 "a spawn pool's object needs a Mesh or a Script component, there is nothing to spawn");
        const char* comp = o.player         ? "Player"
                           : o.trigger      ? "Trigger"
                           : o.interactable ? "Interactable"
                           : o.agent        ? "Agent"
                           : o.navigation   ? "Navigation"
                           : o.room         ? "Room"
                           : o.portal       ? "Portal"
                           : o.walkoff      ? "Walk-off zone"
                           : o.path         ? "Path"
                           : o.followPath   ? "Follow path"
                           : o.fixedCamera  ? "Fixed camera"
                           : o.terrain      ? "Terrain"
                           : o.particles    ? "Particle Emitter"
                           : o.decal        ? "Decal"
                           : o.light        ? "Light"
                                            : nullptr;
        if (comp)
            res.errors.push_back(where + "a spawn pool's object cannot have a " + comp +
                                 " component: the copies would share it. Remove it or set Pool to Off");
        if (o.collider && o.collider->kind == ColliderKind::Static)
            res.warnings.push_back(
                where +
                "a Static collider only shapes the navigation, and a spawn pool's copies are not in it: "
                "set it to Dynamic to block the player");
        auto driven = [&](const CutsceneTrack& t) {
            return t.target == o.name &&
                   ((int(t.type) >= 2 && int(t.type) <= 4) || t.type == TrackType::ObjectUVOffset);
        };
        for (const Cutscene& c : bk.scene.cutscenes)
            if (std::any_of(c.tracks.begin(), c.tracks.end(), driven))
                res.warnings.push_back(where + "cutscene \"" + c.name +
                                       "\" has a track for it, which only moves the pool's first copy");
        for (const Animation& a : bk.scene.animations)
            if (std::any_of(a.tracks.begin(), a.tracks.end(), driven))
                res.warnings.push_back(where + "animation \"" + a.name +
                                       "\" has a track for it, which only moves the pool's first copy");
        if (!o.children.empty())
            res.warnings.push_back(where +
                                   "a spawn pool copies the object alone; its children are exported once "
                                   "and do not move with a spawned copy");
    }
    if (!res.ok()) return res;
    std::vector<ExpObject> out;
    out.reserve(bk.exporters.size());
    for (ExpObject& e : bk.exporters) {
        for (int c = 1; c < e.obj->spawnPool; c++) out.push_back(e);
        out.push_back(std::move(e));
    }
    bk.exporters = std::move(out);
    if (bk.exporters.size() > size_t(kMaxObjects))
        res.errors.push_back("the scene exports " + std::to_string(bk.exporters.size()) +
                             " objects (spawn pool copies included) and a splashpack holds " +
                             std::to_string(kMaxObjects) + ". Lower a Spawn pool or merge small props into one mesh");
    if (!res.ok()) return res;
    return std::nullopt;
}

// The runs of copies for the spawn pool table, in object order.
std::optional<ExportResult> listSpawnPools(BakedExport& bk) {
    auto& res = bk.res;
    const auto& ex = bk.exporters;
    for (size_t i = 0; i < ex.size();) {
        const Object& o = *ex[i].obj;
        size_t j = i + 1;
        while (j < ex.size() && ex[j].obj == &o) j++;
        if (o.spawnPool > 0) {
            const std::string name = o.spawnPoolName.empty() ? o.name : o.spawnPoolName;
            if (std::any_of(bk.pools.begin(), bk.pools.end(), [&](const PoolOut& p) { return p.name == name; }))
                res.errors.push_back(o.name + ": another spawn pool is already called \"" + name +
                                     "\"; Scene.Spawn would only find the first. Give each pool its own name");
            bk.pools.push_back({uint16_t(i), uint16_t(j - i), name});
        }
        i = j;
    }
    if (bk.pools.size() > size_t(kMaxSpawnPools))
        res.errors.push_back("the scene has " + std::to_string(bk.pools.size()) + " spawn pools and psxsplash holds " +
                             std::to_string(kMaxSpawnPools));
    if (!res.ok()) return res;
    res.stats.spawnPools = int(bk.pools.size());
    return std::nullopt;
}

// A pool's second and later copies: what is said about the object is said once.
bool laterCopy(const std::vector<ExpObject>& ex, size_t i) {
    return i > 0 && ex[i].obj->spawnPool > 0 && ex[i - 1].obj == ex[i].obj;
}

void orderExporters(BakedExport& bk) {
    auto& options = bk.options;
    auto& exporters = bk.exporters;
    if (!options.objectOrder.empty()) {
        auto rank = [&](const ExpObject& e) {
            auto it = std::find(options.objectOrder.begin(), options.objectOrder.end(), e.obj->name);
            return it - options.objectOrder.begin();
        };
        std::stable_sort(exporters.begin(), exporters.end(),
                         [&](const ExpObject& a, const ExpObject& b) { return rank(a) < rank(b); });
    }
}

std::optional<ExportResult> bakeSkins(BakedExport& bk) {
    auto& root = bk.root;
    auto& res = bk.res;
    const auto& gte = bk.gte;
    auto& exporters = bk.exporters;
    auto& skins = bk.skins;
    // Skinned meshes: validate, pick a bone per vertex, bake every clip.
    for (size_t i = 0; i < exporters.size(); i++) {
        ExpObject& e = exporters[i];
        if (!e.obj->skin) continue;
        const SkinComponent& sc = *e.obj->skin;
        std::string where = e.obj->name + ": ";
        if (!e.mesh->skin) {
            res.errors.push_back(where + "mesh " + e.mc->mesh + " has no skeleton");
            continue;
        }
        const MeshSkin& sk = *e.mesh->skin;
        if (sk.joints.size() > 64) {
            res.errors.push_back(where + std::to_string(sk.joints.size()) + " joints, psxsplash draws at most 64");
            continue;
        }
        if (sc.clips.empty()) {
            // psxsplash skips a skinned object with no clips in both render passes.
            res.errors.push_back(where + "a skinned mesh needs at least one clip, or it is never drawn");
            continue;
        }
        if (sc.clips.size() > size_t(kSkinMaxClips)) {
            res.errors.push_back(where + std::to_string(sc.clips.size()) + " clips, at most " +
                                 std::to_string(kSkinMaxClips));
            continue;
        }
        if (skins.size() == 16) {
            res.errors.push_back(where + "more than 16 skinned meshes in the scene (each copy of a spawn pool is one)");
            break;
        }
        SkinOut so{i, {}, sk.joints.size(), {}, {}};
        bool clamped = false;
        std::vector<std::string> names;
        for (const std::string& path : sc.clips) {
            AnimClip clip;
            try {
                clip = loadAnim(root / path);
            } catch (const std::exception& ex) {
                res.errors.push_back(ex.what());
                continue;
            }
            // The engine reads the name back for SkinnedAnim.Play; 2.4.0 cut it
            // at 24 characters, which made longer names unplayable.
            if (clip.name.empty() || truncateUtf16(clip.name, 24) != clip.name)
                res.errors.push_back(where + path + ": clip name must be 1..24 characters");
            if (std::find(names.begin(), names.end(), clip.name) != names.end())
                res.errors.push_back(where + "two clips are named '" + clip.name + "'");
            names.push_back(clip.name);
            std::vector<std::string> errs;
            BakedClip b = bakeClip(sk, clip, sc.fps, e.flat->lossyScale, gte, errs, clamped);
            for (auto& m : errs) res.errors.push_back(where + m);
            so.clips.push_back(std::move(b));
        }
        if (clamped && !laterCopy(exporters, i))
            res.warnings.push_back(where + "bone values outside the 4.12 range were clamped (bone moves more than " +
                                   std::to_string(int(8 * gte)) + " units from its bind position?)");
        {
            std::vector<std::string> errs;
            so.bind = bindPositions(sk, e.flat->lossyScale, gte, errs, clamped);
            for (auto& m : errs) res.errors.push_back(where + m);
            for (const Joint& j : sk.joints) so.names.push_back(truncateUtf16(j.name, 24));
        }
        e.vertexBone = dominantJoints(sk);
        skins.push_back(std::move(so));
    }
    if (!res.ok()) return res;
    return std::nullopt;
}

std::optional<ExportResult> buildTriangles(BakedExport& bk) {
    auto& res = bk.res;
    const auto& gte = bk.gte;
    auto& textureStore = bk.textureStore;
    auto& imageFor = bk.imageFor;
    auto& lights = bk.lights;
    auto& bakedOnlyLights = bk.bakedOnlyLights;
    auto& runtimeLights = bk.runtimeLights;
    auto& exporters = bk.exporters;
    for (ExpObject& e : exporters) {
        if (runtimeLights.empty() || e.obj->skin) continue;  // the engine does not light skinned meshes
        size_t reaching = 0;
        std::string names;
        const auto [toWorld, bounds] = drawnBounds(e);
        for (const RuntimeLight& rl : runtimeLights)
            if (lightReaches(rl, toWorld, bounds)) {
                reaching++;
                names += (names.empty() ? "" : ", ") + rl.flat->object->name;
            }
        switch (e.mc->dynamicLighting) {
            case DynamicLighting::On:
            case DynamicLighting::Smooth:
                e.dynamicLit = true;
                break;
            case DynamicLighting::Off:
                e.dynamicLit = false;
                break;
            case DynamicLighting::Auto:
                e.dynamicLit = reaching > 0;
                break;
        }
        e.dynamicLitSmooth = e.dynamicLit && e.mc->dynamicLighting == DynamicLighting::Smooth;
        if (e.dynamicLit && reaching > kMaxLightsPerMesh && !laterCopy(exporters, size_t(&e - exporters.data())))
            res.warnings.push_back(e.obj->name + ": " + std::to_string(reaching) +
                                   " runtime point lights reach it and the PS1 lights a mesh with " +
                                   std::to_string(kMaxLightsPerMesh) + " (the first in scene order): " + names);
    }
    const auto& a = bk.scene.settings.ambient;
    const Color ambient{a[0], a[1], a[2]};
    int heightmaps = 0;
    for (ExpObject& e : exporters) {
        if (auto grid = bk.terrainGrids.find(e.obj); grid != bk.terrainGrids.end()) {
            const bool asMesh = e.obj->terrain->asMesh;
            std::string problem = asMesh ? std::string() : heightmapProblem(e, grid->second, gte);
            if (problem.empty() && heightmaps >= kMaxSceneTerrains)
                problem = "the scene has " + std::to_string(kMaxSceneTerrains) +
                          " terrains before it, the most the console draws from their grids";
            if (!asMesh && problem.empty()) {
                buildHeightmap(e, grid->second, gte, meshColors(*e.flat, *e.mc, *e.mesh, lights, ambient));
                bk.hasHeightmaps = true;
                const auto [lo, hi] = std::minmax_element(grid->second.heights.begin(), grid->second.heights.end());
                if (const float most = std::max(-*lo, *hi) * e.flat->lossyScale.y; most > 8 * gte)
                    res.warnings.push_back(e.obj->name + ": its ground goes " + std::to_string(int(most)) +
                                           " m from the object's height, and is cut off flat at " +
                                           std::to_string(int(8 * gte)) + " m, the most at the scene's GTE scaling");
                heightmaps++;
                continue;
            }
            if (!asMesh) {
                res.warnings.push_back(e.obj->name +
                                       ": exported as a mesh, which costs far more RAM and time to draw: " + problem);
                res.stats.terrainMeshes.push_back({int(e.flat - bk.flat.data()), problem});
            }
            if (const int n = grid->second.resolution; n > kTerrainMaxMeshResolution)
                res.errors.push_back(e.obj->name + ": " + std::to_string(n) + " cells a side is too many for a mesh, " +
                                     std::to_string(kTerrainMaxMeshResolution) + " is the most: lower its resolution" +
                                     (asMesh ? ", or switch Export as a mesh off" : ""));
        }
        buildTris(e, gte, e.dynamicLit ? bakedOnlyLights : lights, ambient, res);
    }
    if (!res.ok()) return res;
    for (ExpObject& e : exporters)
        if (isLodVersion(*e.obj)) e.drawn.clear();  // a decal lies on the nearest version only
    addDecals(exporters, textureStore, imageFor, gte, res);
    if (!res.ok()) return res;
    return std::nullopt;
}

}  // namespace baked_export

}  // namespace splashpack_detail

}  // namespace splash
