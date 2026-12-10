#include "splashpack/internal.hh"
#include "splashpack/templates.hh"

namespace splash {

namespace splashpack_detail {

ExportResult exportSplashpackBaked(const Scene& scene, const fs::path& root, const fs::path& out,
                                          const ExportOptions& projectOptions, const GeneratedLua* gen) {
    // The scene's own screen: the frame buffers, the UI layout and the VRAM
    // map all follow its video mode.
    ExportOptions options = projectOptions;
    options.vram = vramForScene(projectOptions.vram, scene.settings.videoMode);
    ExportResult res;
    const float gte = scene.settings.gteScaling;
    std::vector<FlatObject> flat = flatten(scene);

    // Prefab instances export their content, which resolvePrefabs fills in;
    // an instance without it would export as an empty object.
    for (const FlatObject& fo : flat)
        if (!fo.object->prefab.empty() && !fo.object->prefabResolved)
            res.errors.push_back(fo.object->name + ": prefab " + fo.object->prefab + " is not loaded");
    if (!res.errors.empty()) return res;
    for (std::string& w : prefabNameWarnings(scene)) res.warnings.push_back(std::move(w));

    std::map<std::string, std::unique_ptr<Mesh>> meshes;
    std::deque<Mesh> terrainMeshes;  // built from terrain grids, one per terrain object
    std::map<std::string, Image> images;
    std::deque<PsxTexture> textureStore;

    auto meshFor = [&](const std::string& p) -> const Mesh* {
        auto it = meshes.find(p);
        if (it == meshes.end()) it = meshes.emplace(p, std::make_unique<Mesh>(loadMesh(root / p))).first;
        return it->second.get();
    };
    auto imageFor = [&](const std::string& p) -> const Image& {
        auto it = images.find(p);
        if (it == images.end()) it = images.emplace(p, loadImage(root / p)).first;
        return it->second;
    };

    // Memory card table; its errors stop the export with the others below.
    std::vector<uint8_t> memCard;
    if (scene.settings.memCard.enabled) memCard = memCardTable(scene.settings.memCard, imageFor, res);

    // Every light bakes into meshes that are not lit at runtime; a runtime-lit
    // mesh bakes only the non-runtime ones, so nothing is counted twice.
    std::vector<SceneLight> lights, bakedOnlyLights;
    std::vector<RuntimeLight> runtimeLights;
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

    std::vector<ExpObject> exporters;
    std::map<std::tuple<std::string, int, bool>, std::vector<uint16_t>> groupPalettes;  // (group, depth, cutout)
    std::map<std::string, PsxTexture*> shineCache;  // reflection textures by bit depth and path
    for (const FlatObject& fo : flat) {
        // An object that is off, or under an off parent, is not in the pack at
        // all (Unity's FindObjectsByType skips it), so its components are not
        // checked either.
        if (!fo.activeInHierarchy) continue;
        if (fo.object->terrain && !fo.object->mesh)
            res.errors.push_back(fo.object->name + ": a terrain needs a mesh component (its materials are the terrain layers)");
        if (fo.object->terrain && fo.object->skin)
            res.errors.push_back(fo.object->name + ": a terrain cannot have a skin");
        if (fo.object->skin && !fo.object->mesh)
            res.errors.push_back(fo.object->name + ": a skin component needs a mesh component");
        if (!fo.object->mesh) {
            // A script needs a game object to run on, and an agent is one (its
            // actor id is its game object index + 1). Without a mesh it ships as
            // one with no triangles, which the engine draws as nothing.
            if (fo.object->script || fo.object->agent || fo.object->decal) {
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
                                           std::to_string(kTerrainMaxLayers) + " layers; the materials past them are not used");
                terrainMeshes.push_back(buildTerrainMesh(t, int(e.mc->materials.size())));
                e.mesh = &terrainMeshes.back();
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
                res.warnings.push_back(e.obj->name + ": its materials shine differently; the console draws one reflection per "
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

    if (!options.objectOrder.empty()) {
        auto rank = [&](const ExpObject& e) {
            auto it = std::find(options.objectOrder.begin(), options.objectOrder.end(), e.obj->name);
            return it - options.objectOrder.begin();
        };
        std::stable_sort(exporters.begin(), exporters.end(),
                         [&](const ExpObject& a, const ExpObject& b) { return rank(a) < rank(b); });
    }

    // Skinned meshes: validate, pick a bone per vertex, bake every clip.
    struct SkinOut {
        size_t exporter;
        std::vector<BakedClip> clips;
        size_t boneCount;
        std::vector<std::array<int16_t, 3>> bind;
        std::vector<std::string> names;
    };
    std::vector<SkinOut> skins;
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
            res.errors.push_back(where + std::to_string(sc.clips.size()) + " clips, at most " + std::to_string(kSkinMaxClips));
            continue;
        }
        if (skins.size() == 16) {
            res.errors.push_back(where + "more than 16 skinned meshes in the scene");
            continue;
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
        if (clamped)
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

    for (ExpObject& e : exporters) {
        if (runtimeLights.empty() || e.obj->skin) continue;  // the engine does not light skinned meshes
        size_t reaching = 0;
        std::string names;
        for (const RuntimeLight& rl : runtimeLights)
            if (lightReaches(rl, e.flat->localToWorld, e.mesh->bounds())) {
                reaching++;
                names += (names.empty() ? "" : ", ") + rl.flat->object->name;
            }
        switch (e.mc->dynamicLighting) {
            case DynamicLighting::On:
            case DynamicLighting::Smooth: e.dynamicLit = true; break;
            case DynamicLighting::Off: e.dynamicLit = false; break;
            case DynamicLighting::Auto: e.dynamicLit = reaching > 0; break;
        }
        e.dynamicLitSmooth = e.dynamicLit && e.mc->dynamicLighting == DynamicLighting::Smooth;
        if (e.dynamicLit && reaching > kMaxLightsPerMesh)
            res.warnings.push_back(e.obj->name + ": " + std::to_string(reaching) +
                                   " runtime point lights reach it and the PS1 lights a mesh with " +
                                   std::to_string(kMaxLightsPerMesh) + " (the first in scene order): " + names);
    }
    for (ExpObject& e : exporters) buildTris(e, gte, e.dynamicLit ? bakedOnlyLights : lights, res);
    if (!res.ok()) return res;
    addDecals(exporters, textureStore, imageFor, gte, lights, bakedOnlyLights, res);
    if (!res.ok()) return res;

    // UI: image textures (packed after the object textures, as 2.4.0 does),
    // font sheets, and the checks the loader would otherwise fail silently.
    // Elements of a type this build does not know are left out.
    // The loading canvas goes in the loader pack (exportLoaderPack) instead.
    std::vector<UICanvas> canvases = scene.canvases;
    if (const std::string& lc = scene.settings.loadingCanvas; !lc.empty()) {
        auto it = std::find_if(canvases.begin(), canvases.end(), [&](const UICanvas& c) { return c.name == lc; });
        if (it == canvases.end())
            res.errors.push_back("loading screen: no canvas named '" + lc + "'");
        else
            canvases.erase(it);
    }
    stripUnknownElements(canvases, res);
    std::vector<std::vector<PsxTexture*>> uiTextures(canvases.size());
    std::vector<std::vector<int>> uiSheets(canvases.size());  // sheet-backed images: the sprite sheet's index, else -1
    std::vector<FontSheet> fontSheets;
    std::vector<std::array<int, 2>> fontVram;
    std::map<std::string, int> fontIndex;  // name -> 1-based index (0 = system font)
    prepareUi(scene, canvases, root, options.vram, imageFor, textureStore, uiTextures, uiSheets, true, fontSheets, fontVram,
              fontIndex, res);
    for (size_t ci = 0; ci < canvases.size(); ci++)
        for (const UIElement& e : canvases[ci].elements)
            if (e.type == UIElementType::Image) res.stats.uiImages.push_back({canvases[ci].name, e.name, e.sheet, e.cell});
    // A sheet that a blended image shows a cell of gets STP on its texels, as
    // its own Semi-transparent option would: the image shares the sheet's
    // texture, and opaque sprites, tiles and images of it ignore STP.
    std::vector<bool> blendedSheet(scene.spriteSheets.size(), false);
    for (size_t ci = 0; ci < canvases.size(); ci++)
        for (size_t ei = 0; ei < uiSheets[ci].size() && ei < canvases[ci].elements.size(); ei++)
            if (const int si = uiSheets[ci][ei]; si >= 0 && size_t(si) < blendedSheet.size() &&
                                                 canvases[ci].elements[ei].blend != UIBlend::Opaque)
                blendedSheet[size_t(si)] = true;

    // Sprite sheets: checked, then each texture converted with cutout on (the
    // engine draws them as sprites over the scene), packed after the UI's.
    std::vector<PsxTexture*> spriteTextures(scene.spriteSheets.size(), nullptr);
    {
        auto sizeOf = [&](const SpriteSheet& s) -> SpriteTextureSize {
            try {
                const Image& img = imageFor(s.texture);
                return {img.width, img.height, {}};
            } catch (const std::exception& ex) {
                return {0, 0, ex.what()};
            }
        };
        const size_t before = res.errors.size();
        checkSpriteSheets(scene.spriteSheets, sizeOf, res.errors, res.warnings);
        if (scene.tilemap)
            checkTilemap(
                *scene.tilemap, scene.spriteSheets,
                [&](size_t i) {
                    const SpriteSheet& s = scene.spriteSheets[i];
                    const SpriteTextureSize sz = sizeOf(s);
                    if (!sz.error.empty() || s.cellW < 1 || s.cellH < 1) return -1;
                    return (sz.width / s.cellW) * (sz.height / s.cellH);
                },
                res.errors);
        if (res.errors.size() == before)
            for (size_t i = 0; i < scene.spriteSheets.size(); i++) {
                const SpriteSheet& s = scene.spriteSheets[i];
                try {
                    textureStore.push_back(convertTexture(imageFor(s.texture), s.bitDepth, true));
                } catch (const std::exception& ex) {
                    res.errors.push_back("sprite sheet '" + s.name + "': " + ex.what());
                    continue;
                }
                textureStore.back().source = s.texture;
                if (s.semiTransparent || blendedSheet[i]) setSemiTransparent(textureStore.back());
                spriteTextures[i] = &textureStore.back();
            }
    }
    if (!res.ok()) return res;

    // Baked backgrounds: each Fixed camera with a bake, its image as 256- and
    // 64-wide columns, and its layer tiles (16x16 cells split by depth, see
    // background.hh) packed into cutout sheets, all after the sprites. The
    // bake is checked against the scene as it is now.
    struct BgSprite {
        int x, y, w, h;
        int nearSZ;    // 0 for the image
        int sheet;     // index into sheets, -1 for the image's own texture
        int u, v;      // inside the sheet
        PsxTexture* tex;
    };
    struct BgOut {
        const FlatObject* flat;
        BgEngineCamera cam;
        bool showAtStart = false;
        std::vector<BgSprite> image, layers;
        std::vector<PsxTexture*> sheets;
    };
    std::vector<BgOut> backgrounds;
    auto fileHash = [&](const std::string& p) -> uint32_t {
        try {
            const std::string bytes = readFile(root / p);
            uint32_t h = 2166136261u;
            for (unsigned char c : bytes) h = (h ^ c) * 16777619u;
            return h;
        } catch (const std::exception&) {
            return 0;
        }
    };
    // Objects a script names stay 3D: the script may move or hide them.
    const ScriptNames scriptNamed = scriptNamedObjects(scene, flat, [&](const std::string& p) -> std::string {
        try {
            std::string src = readFile(root / p);
            return fs::path(p).extension() == ".blocks" ? blocksFileToLua(src, p) : src;
        } catch (const std::exception&) {
            return {};
        }
    });
    std::vector<std::pair<std::string, std::string>> keptForScripts;
    {
        const std::vector<bool> without = bakedObjects(scene, flat, {}), with = bakedObjects(scene, flat, scriptNamed);
        for (size_t i = 0; i < flat.size(); i++)
            if (without[i] && !with[i]) keptForScripts.push_back({flat[i].object->name, scriptNamed.at(flat[i].object->name)});
    }
    for (const FlatObject& fo : flat) {
        if (!fo.activeInHierarchy || !fo.object->fixedCamera) continue;
        const FixedCameraComponent& fc = *fo.object->fixedCamera;
        const std::string who = "Fixed camera '" + fo.object->name + "'";
        std::error_code ec;
        if (fc.bake.empty() || !fs::exists(root / fc.bake, ec)) {
            res.warnings.push_back(who + " is not baked" + (fc.bake.empty() ? std::string() : " (" + fc.bake + " is missing)") +
                                   ": select it and press Bake, or Background.Show cannot show it");
            continue;
        }
        BgBake bake;
        BgBakePixels px;
        try {
            bake = readBake(root / fc.bake);
            px = readBakePixels(root / fc.bake, bake);
        } catch (const std::exception& ex) {
            res.errors.push_back(who + ": its bake did not load: " + ex.what());
            continue;
        }
        if (bake.hash != hashHex(bakeHash(scene, flat, fo, scriptNamed, fileHash)))
            res.warnings.push_back(who + ": the scene changed since the bake (a baked object, a light, the fog or the camera); "
                                         "press Bake again or the background shows the old scene");
        BgOut b;
        b.flat = &fo;
        BgCamera cam = bgCamera(fo, gte);
        cam.h = float(bake.h);
        b.cam = bgEngineCamera(cam, fo.worldRotation);
        b.showAtStart = fc.showAtStart;
        const std::string id = fc.bake + "#";
        const std::vector<BgTileImage> tiles = backgroundTiles(px.image);
        for (size_t i = 0; i < tiles.size(); i++) {
            textureStore.push_back(convertTexture(tiles[i].image, fc.bitDepth, false));
            textureStore.back().source = id + "image" + std::to_string(i);
            b.image.push_back({tiles[i].x, tiles[i].y, tiles[i].image.width, tiles[i].image.height, 0, -1, 0, 0, &textureStore.back()});
        }
        std::vector<BgLayerTile> lt = cutLayerTiles(px.depth, fc.layers, layerSpanSZ(gte));
        ExportStats::BackgroundInfo info;
        info.object = fo.object->name;
        info.layerTiles = int(lt.size());
        info.keptForScripts = keptForScripts;
        if (int(lt.size()) > kBgMaxLayerTiles) {
            // Keep the tiles that cover the most.
            std::stable_sort(lt.begin(), lt.end(), [](const BgLayerTile& a, const BgLayerTile& c) { return a.pixels > c.pixels; });
            info.droppedTiles = int(lt.size()) - kBgMaxLayerTiles;
            lt.resize(size_t(kBgMaxLayerTiles));
            res.warnings.push_back(who + ": " + std::to_string(info.layerTiles) + " layer tiles, over the " + std::to_string(kBgMaxLayerTiles) +
                                   " a background draws; the " + std::to_string(info.droppedTiles) +
                                   " smallest are left out, so characters show through them. Lower Layers or move the camera.");
        }
        std::vector<BgSheetSpot> spots;
        const std::vector<Image> sheets = layerSheets(px.image, lt, &spots);
        for (size_t i = 0; i < sheets.size(); i++) {
            textureStore.push_back(convertTexture(sheets[i], fc.bitDepth, true));
            textureStore.back().source = id + "layers" + std::to_string(i);
            b.sheets.push_back(&textureStore.back());
        }
        for (size_t i = 0; i < lt.size(); i++)
            b.layers.push_back({lt[i].x, lt[i].y, kBgLayerTile, kBgLayerTile, lt[i].nearSZ, spots[i].sheet, spots[i].u, spots[i].v,
                                b.sheets[size_t(spots[i].sheet)]});
        res.stats.backgroundInfo.push_back(info);
        backgrounds.push_back(std::move(b));
    }

    // VRAM packing over every object's texture list in object order.
    std::vector<PsxTexture*> all;
    for (ExpObject& e : exporters) all.insert(all.end(), e.textures.begin(), e.textures.end());
    for (ExpObject& e : exporters)
        if (e.shineTexture) all.push_back(e.shineTexture);
    for (auto& cv : uiTextures)
        for (PsxTexture* t : cv)
            if (t) all.push_back(t);
    for (PsxTexture* t : spriteTextures) all.push_back(t);
    for (BgOut& b : backgrounds) {
        for (BgSprite& t : b.image) all.push_back(t.tex);
        for (PsxTexture* t : b.sheets) all.push_back(t);
    }
    // With fog or the edge fade on, psxsplash draws the fade over a 4bpp or
    // 8bpp cutout texture through a mask CLUT, so the texture's holes get none.
    bool fogMask4 = false, fogMask8 = false;
    if (scene.settings.fog.enabled || scene.settings.edgeFade)
        for (ExpObject& e : exporters)
            for (const PsxTexture* t : e.textures) {
                if (!t || !t->cutout || !t->hasPalette) continue;
                if (t->bitDepth == BitDepth::Bpp4) fogMask4 = true;
                if (t->bitDepth == BitDepth::Bpp8) fogMask8 = true;
            }
    const size_t errorsBeforePack = res.errors.size();
    VramLayout vram = packVram(all, options.vram, res.errors, fogMask4, fogMask8);
    if (scene.settings.videoMode == VideoMode::W640x480i && res.errors.size() > errorsBeforePack)
        res.errors.push_back(hiresVramProblem(all));
    // A texture that did not fit keeps page 0,0 (framebuffer 0), where
    // nothing is ever placed.
    // What a background takes is the 256-row atlases its textures sit in
    // (the packer allocates whole atlases, as --stats counts them) plus its
    // CLUTs, not its texels alone.
    for (size_t bi = 0; bi < backgrounds.size(); bi++) {
        const BgOut& b = backgrounds[bi];
        std::set<const PsxTexture*> mine;
        size_t clutWords = 0, unplaced = 0;
        auto count = [&](const PsxTexture* t) {
            mine.insert(t);
            clutWords += t->palette.size();
            if (t->texpageX == 0 && t->texpageY == 0) unplaced++;
        };
        for (const BgSprite& t : b.image) count(t.tex);
        for (const PsxTexture* t : b.sheets) count(t);
        size_t atlasWords = 0;
        for (const Atlas& a : vram.atlases)
            if (std::any_of(a.textures.begin(), a.textures.end(), [&](const PsxTexture* t) { return mine.count(t) > 0; }))
                atlasWords += size_t(a.width) * Atlas::kHeight;
        const size_t bytes = (atlasWords + clutWords) * 2;
        res.stats.backgroundInfo[bi].vramBytes = int(bytes);
        const std::string who = "Fixed camera '" + b.flat->object->name + "'";
        if (unplaced)
            res.errors.push_back(who + ": the baked background does not fit in VRAM; set its Bit depth to 8, lower Layers, or free VRAM");
        // Half is as much as 16 bpp atlases can take beside the framebuffers.
        else if (bytes * 2 >= size_t(kVramWidth) * kVramHeight * 2)
            res.warnings.push_back(who + ": the baked background takes " + std::to_string((bytes + 1023) / 1024) + " KB, " +
                                   std::to_string(bytes * 100 / (size_t(kVramWidth) * kVramHeight * 2)) +
                                   "% of VRAM" + (b.image.front().tex->bitDepth == BitDepth::Bpp16 ? "; Bit depth 8 takes about half" : "") +
                                   ", and lower Layers fewer tiles");
    }
    // psxsplash steps through a sheet's cells with 8-bit texture coordinates
    // from its top-left corner, so the whole grid must sit in one 256x256 page.
    const bool packed = res.ok();  // a texture that did not fit keeps 0,0: no page to check
    for (size_t i = 0; packed && i < spriteTextures.size(); i++) {
        const PsxTexture& t = *spriteTextures[i];
        const std::string e = spriteSheetPageError(scene.spriteSheets[i].name, t.packingX * (16 / int(t.bitDepth)),
                                                   t.packingY, t.width, t.height);
        if (!e.empty()) res.errors.push_back(e);
    }
    {
        using K = ExportStats::VramKind;
        auto& map = res.stats.vramMap;
        const VramSettings& vs = options.vram;
        const std::string size = "(" + std::to_string(vs.resolutionX) + "x" + std::to_string(vs.resolutionY) + ")";
        if (vs.resolutionY > 256 && !vs.dualBuffering)
            map.push_back({K::Framebuffer, 0, 0, vs.resolutionX, vs.resolutionY, "Framebuffer " + size + ", interlaced"});
        else {
            map.push_back({K::Framebuffer, 0, 0, vs.resolutionX, vs.resolutionY, "Framebuffer 0 " + size});
            if (vs.verticalBuffering)
                map.push_back({K::Framebuffer, 0, 256, vs.resolutionX, vs.resolutionY, "Framebuffer 1 " + size});
            else
                map.push_back({K::Framebuffer, vs.resolutionX, 0, vs.resolutionX, vs.resolutionY, "Framebuffer 1 " + size});
        }
        map.push_back({K::Reserved, 960, 0, 64, kVramHeight, "Font column (x 960, reserved)"});
        map.push_back({K::Reserved, 960, kScreenFxMaskY, 48, 8, "Screen effect dither masks (psxsplash)"});
        for (size_t i = 0; i < vs.prohibited.size(); i++) {
            const auto& a = vs.prohibited[i];
            map.push_back({K::Prohibited, a.x, a.y, a.w, a.h, "Prohibited area " + std::to_string(i + 1)});
        }
        for (const Atlas& a : vram.atlases) {
            K k = a.bitDepth == BitDepth::Bpp16 ? K::Atlas16 : a.bitDepth == BitDepth::Bpp8 ? K::Atlas8 : K::Atlas4;
            const char* bpp = a.bitDepth == BitDepth::Bpp16 ? "16" : a.bitDepth == BitDepth::Bpp8 ? "8" : "4";
            size_t n = a.textures.size();
            map.push_back({k, a.positionX, a.positionY, a.width, Atlas::kHeight,
                           std::string(bpp) + " bpp atlas, " + std::to_string(n) + (n == 1 ? " texture" : " textures")});
        }
        std::set<std::array<int, 3>> cluts;
        for (const Atlas& a : vram.atlases)
            for (const PsxTexture* t : a.textures) {
                if (!t->hasPalette || t->palette.empty()) continue;
                std::array<int, 3> key{t->clutPackingX * 16, int(t->clutPackingY), int(t->palette.size())};
                if (!cluts.insert(key).second) continue;
                // A CLUT that did not fit keeps (0,0), inside framebuffer 0.
                if (key[0] < vs.resolutionX && key[1] < vs.resolutionY) continue;
                map.push_back({K::Clut, key[0], key[1], key[2], 1, "CLUT of " + t->source});
            }
        if (vram.fogMaskClut4 >= 0)
            map.push_back({K::Clut, (vram.fogMaskClut4 & 63) * 16, vram.fogMaskClut4 >> 6, 16, 1, "Fog mask CLUT (4 bpp)"});
        if (vram.fogMaskClut8 >= 0)
            map.push_back({K::Clut, (vram.fogMaskClut8 & 63) * 16, vram.fogMaskClut8 >> 6, 256, 1, "Fog mask CLUT (8 bpp)"});
        std::vector<std::string> fontNames(fontSheets.size());
        for (const auto& [name, idx] : fontIndex)
            if (idx >= 1 && size_t(idx) <= fontNames.size()) fontNames[idx - 1] = name;
        for (size_t i = 0; i < fontSheets.size() && i < fontVram.size(); i++) {
            map.push_back({K::Font, fontVram[i][0], fontVram[i][1], 64, fontSheets[i].height,
                           "Font '" + fontNames[i] + "'"});
            if (fontSheets[i].grey)
                map.push_back({K::Clut, fontVram[i][0], fontVram[i][1] + fontSheets[i].height, 16, 1,
                               "Font '" + fontNames[i] + "' palette"});
        }
    }
    if (!res.ok()) return res;

    // Remap each object's texture list to the packed (deduplicated) textures.
    std::map<std::string, PsxTexture*> packedBySource;
    for (Atlas& a : vram.atlases)
        for (PsxTexture* t : a.textures) packedBySource[t->source + "#" + std::to_string(int(t->bitDepth)) + "#" + t->paletteGroup] = t;
    for (ExpObject& e : exporters) {
        std::vector<int> remap(e.textures.size(), -1);
        for (size_t i = 0; i < e.textures.size(); i++) {
            const PsxTexture* t = e.textures[i];
            auto it = packedBySource.find(t->source + "#" + std::to_string(int(t->bitDepth)) + "#" + t->paletteGroup);
            if (it == packedBySource.end()) continue;
            auto f = std::find(e.finalTextures.begin(), e.finalTextures.end(), it->second);
            if (f == e.finalTextures.end()) {
                e.finalTextures.push_back(it->second);
                f = e.finalTextures.end() - 1;
            }
            remap[i] = int(f - e.finalTextures.begin());
        }
        for (PsxTri& t : e.tris)
            if (t.textureIndex >= 0) t.textureIndex = remap[size_t(t.textureIndex)];
    }

    // Lua files: object scripts in object order, then the scene script.
    std::vector<std::string> luaFiles;
    auto addLua = [&](const std::string& p) {
        if (!p.empty() && std::find(luaFiles.begin(), luaFiles.end(), p) == luaFiles.end()) luaFiles.push_back(p);
    };
    if (gen && !gen->strings.empty()) addLua(gen->strings);
    // Trigger boxes and interactables: active objects only (FindObjectsByType
    // skips inactive ones), in canonical order. The trigger order is the
    // index the scripts get, which the inspector shows: exportedTriggers.
    const std::vector<const FlatObject*> triggers = exportedTriggers(flat);
    std::vector<const FlatObject*> interactables, audioSources, agents;
    for (const FlatObject& fo : flat) {
        if (!fo.activeInHierarchy || !fo.object->active) continue;
        if (fo.object->interactable) interactables.push_back(&fo);
        if (fo.object->agent) {
            agents.push_back(&fo);
            // The skin's clips as baked above, for the plays-once warning.
            std::vector<AgentClipLoop> loaded;
            for (const SkinOut& so : skins)
                if (exporters[so.exporter].obj == fo.object)
                    for (const BakedClip& c : so.clips) loaded.push_back({c.name, c.loop});
            for (std::string& wmsg : agentWarnings(*fo.object, loaded)) res.warnings.push_back(std::move(wmsg));
        }
        if (fo.object->audio) audioSources.push_back(&fo);
    }
    // Audio clips: SPU-ADPCM as `psxavenc -t spu -f <rate> [-L]` writes it.
    std::vector<std::vector<uint8_t>> audioData;
    for (const FlatObject* fo : audioSources) {
        const AudioComponent& a = *fo->object->audio;
        std::vector<uint8_t> data;
        if (!a.clip.empty()) {
            try {
                MonoAudio src = loadAudioMono(root / a.clip);
                if (a.trimLeadingSilence) trimLeadingSilence(src);
                data = encodeSpuAdpcm(toPcm16(resample(src, a.sampleRate).samples), a.loop);
            } catch (const std::exception& ex) {
                res.errors.push_back(ex.what());
            }
        }
        audioData.push_back(std::move(data));
    }
    for (ExpObject& e : exporters)
        if (e.obj->script) addLua(e.obj->script->lua);
    addLua(scene.settings.script);
    for (const FlatObject* t : triggers) addLua(t->object->trigger->lua);
    // The paths' library: loaded at boot like every Lua file, on no object.
    if (gen && !gen->library.empty()) addLua(gen->library);
    std::vector<std::string> luaData, luaSources;
    std::vector<std::string> sheetNames;
    for (const SpriteSheet& sh : scene.spriteSheets) sheetNames.push_back(sh.name);
    for (const std::string& p : luaFiles) {
        try {
            std::string src;
            auto g = gen ? gen->files.find(p) : std::map<std::string, std::string>::const_iterator{};
            if (gen && g != gen->files.end()) {
                // The host's own script, then the paths' tick (core/path.cpp).
                if (p == gen->host && !gen->hostUser.empty()) {
                    std::string user = readFile(root / gen->hostUser);
                    if (fs::path(gen->hostUser).extension() == ".blocks") user = blocksFileToLua(user, gen->hostUser);
                    src = "do " + user + "\nend\n";
                }
                src += g->second;
            } else {
                src = readFile(root / p);
                if (fs::path(p).extension() == ".blocks") src = blocksFileToLua(src, p);
            }
            // The bundled engines have no Lua compiler: text loaded at run time fails there.
            std::string runtime = runtimeLuaWarning(p, runtimeLuaUses(src));
            if (!runtime.empty()) res.warnings.push_back(std::move(runtime));
            // A literal sheet name the scene does not have: magenta or -1 on the console.
            for (std::string& w : spriteSheetRefWarnings(p, spriteSheetRefs(src), sheetNames)) res.warnings.push_back(std::move(w));
            luaSources.push_back(src);
            if (options.luaBytecode) {
                // A path's host runs its own script first, on the same lines,
                // so its breakpoints are set on that file's name.
                const std::string chunk = gen && p == gen->host && !gen->hostUser.empty() ? gen->hostUser : p;
                std::vector<uint8_t> bc = compileLua(src, chunk, options.luaDebugInfo);
                src.assign(bc.begin(), bc.end());
            }
            luaData.push_back(std::move(src));
        } catch (const std::exception& ex) {
            res.errors.push_back(ex.what());
        }
    }
    if (!res.ok()) return res;

    // PSXSceneExporter: the first active PSXPlayer and PSXNavigationSettings
    // (FindObjectsByType skips inactive objects), in canonical order.
    const FlatObject* playerObj = nullptr;
    const FlatObject* navObj = nullptr;
    for (const FlatObject& fo : flat) {
        if (!fo.activeInHierarchy || !fo.object->active) continue;
        if (fo.object->player && !playerObj) playerObj = &fo;
        if (fo.object->navigation && !navObj) navObj = &fo;
    }
    Vec3 navSpawn{};
    if (navObj) {
        navSpawn = navObj->worldPosition;
        const std::string& anchor = navObj->object->navigation->spawnAnchor;
        if (!anchor.empty()) {
            auto it = std::find_if(flat.begin(), flat.end(),
                                   [&](const FlatObject& fo) { return fo.object->name == anchor; });
            if (it == flat.end()) {
                res.errors.push_back(navObj->object->name + ": spawnAnchor '" + anchor + "' not found");
                return res;
            }
            navSpawn = it->worldPosition;
        }
    }
    Vec3 playerPos{};
    Quat playerRot{};
    float playerHeight = 1.8f, playerRadius = 0.5f, moveSpeed = 3.f, sprintSpeed = 8.f, jumpHeight = 2.f,
          gravity = 20.f;
    if (playerObj) {
        const PlayerComponent& pc = *playerObj->object->player;
        playerPos = findCamPoint(playerObj->worldPosition, pc.playerHeight, exporters);
        playerRot = playerObj->worldRotation;
        playerHeight = pc.playerHeight;
        playerRadius = pc.playerRadius;
        moveSpeed = pc.moveSpeed;
        sprintSpeed = pc.sprintSpeed;
        jumpHeight = pc.jumpHeight;
        gravity = pc.gravity;
    } else if (navObj) {
        playerPos = navSpawn;
        playerHeight = navObj->object->navigation->agentHeight;
        playerRadius = navObj->object->navigation->agentRadius;
    }

    // Render buffer sizes go first: with streaming on, the ordering table is
    // the draw distance, which sets how near a region has to be loaded.
    ExportStats& st = res.stats;
    // Where the camera can be: the player's camera point, and as high above
    // any floor as the player's eye (plus a jump), and every cutscene camera key.
    std::vector<Vec3> eyes;
    if (playerObj || navObj) eyes.push_back(playerPos);
    const float eyeAbove = playerObj ? playerHeight + std::max(0.f, playerObj->object->player->jumpHeight) : navObj ? playerHeight : 0.f;
    st.orderingTableNeed = orderingTableNeed(scene, exporters, gte, eyes, eyeAbove);
    st.orderingTableSize = scene.settings.orderingTableSize > 0
                               ? uint32_t(std::clamp(scene.settings.orderingTableSize, int(kOtMin), int(kOtMax)))
                               : st.orderingTableNeed;

    // World streaming: splits exporters, so it runs before anything indexes them.
    const size_t sceneObjects = exporters.size();  // streaming appends the cut parts after these
    std::vector<bool> streamed(exporters.size(), false);
    std::vector<StreamRegionOut> streamRegions;
    if (scene.settings.streamWorld)
        planStreaming(scene, exporters, streamed, streamRegions, luaSources, interactables, gte, res);

    // BVH over active objects' exported triangles.
    std::vector<BvhInputObject> bvhIn;
    for (ExpObject& e : exporters) {
        // Over the exported Tris, which the engine's TriangleRef indexes into.
        BvhInputObject b{e.obj->active, e.flat->localToWorld, &e.triPositions, {}};
        for (size_t i = 0; i < e.triPositions.size(); i++) b.triangles.push_back(int(i));
        bvhIn.push_back(std::move(b));
    }
    Bvh bvh = buildBvh(bvhIn);
    st.bvhBoxes.clear();
    st.bvhDepth = 0;
    st.bvhBoxes.resize(bvh.nodes.size());
    for (size_t i = 0; i < bvh.nodes.size(); i++) {
        const BvhNode& n = bvh.nodes[i];
        ExportStats::BvhBox& b = st.bvhBoxes[i];
        b.lo = n.bounds.min();
        b.hi = n.bounds.max();
        b.leaf = n.left < 0 && n.right < 0;
        b.tris = n.triangleCount;
        st.bvhDepth = std::max(st.bvhDepth, b.depth);
        // Children come after their parent, so their depth is set before they are visited.
        for (int c : {n.left, n.right})
            if (c > int(i) && size_t(c) < bvh.nodes.size()) st.bvhBoxes[size_t(c)].depth = b.depth + 1;
    }

    // Rooms and portals, over the same triangles as the BVH.
    RoomObjects roomObjs = collectRoomObjects(flat, res.errors);
    if (!roomObjs.rooms.empty() && scene.settings.streamWorld)
        res.errors.push_back("Rooms and world streaming cannot be used together: remove the Room objects or turn "
                             "streaming off");
    if (!res.ok()) return res;
    std::vector<RoomInputObject> roomIn;
    for (ExpObject& e : exporters) roomIn.push_back({e.obj->active, e.flat->localToWorld, &e.triPositions});
    RoomSet rooms = buildRooms(roomObjs, roomIn, res.errors);
    if (!res.ok()) return res;
    // Reverb: the preset with the largest work area anything in the scene
    // asks for. psxsplash keeps that much free at the top of SPU RAM.
    {
        auto use = [&](int id) {
            if (reverbWorkAreaBytes(id) > st.reverbBytes) st.reverbPreset = id, st.reverbBytes = reverbWorkAreaBytes(id);
        };
        use(scene.settings.reverb);
        for (const RoomOut& r : rooms.rooms) use(r.reverb);
        for (const FlatObject* t : triggers) use(t->object->trigger->reverb);
    }
    for (size_t r = 0; r < rooms.realRooms(); r++)
        st.rooms.push_back({rooms.rooms[r].name, int(rooms.rooms[r].triRefCount), int(rooms.rooms[r].cellCount),
                            int(rooms.rooms[r].portalRefCount)});
    if (!rooms.empty()) st.roomCatchAllTris = int(rooms.rooms.back().triRefCount);
    st.roomPortals = int(rooms.portals.size());

    auto luaIndex = [&](const std::string& p) -> int16_t {
        auto it = std::find(luaFiles.begin(), luaFiles.end(), p);
        return it == luaFiles.end() ? int16_t(-1) : int16_t(it - luaFiles.begin());
    };

    const int clutCount = int(vram.cluts.size());
    int colliderCount = 0;
    for (ExpObject& e : exporters)
        if (e.obj->collider && e.obj->collider->kind == ColliderKind::Dynamic) colliderCount++;


    // Nav regions. Agent size comes from the player (or its defaults); the
    // navigation settings override everything when present.
    NavBuildParams np;
    np.agentRadius = playerRadius;
    np.agentHeight = playerHeight;
    const NavBakeSettings* bake = nullptr;
    if (navObj) {
        np.agentRadius = navObj->object->navigation->agentRadius;
        np.agentHeight = navObj->object->navigation->agentHeight;
        bake = &navObj->object->navigation->nav;
    } else if (playerObj) {
        bake = &playerObj->object->player->nav;
    }
    if (bake) {
        np.maxStepHeight = bake->maxStepHeight;
        np.walkableSlopeAngle = bake->walkableSlopeAngle;
        np.cellSize = bake->cellSize;
        np.cellHeight = bake->cellHeight;
        np.minRegionArea = bake->minRegionArea;
        np.mergeRegionArea = bake->mergeRegionArea;
        np.maxSimplifyError = bake->maxSimplifyError;
        np.maxEdgeLength = bake->maxEdgeLength;
        np.partition = bake->partition;
        np.detailSampleDist = bake->detailSampleDist;
        np.detailMaxError = bake->detailMaxError;
        np.maxPlaneError = bake->maxPlaneError;
    }
    std::vector<NavInputObject> navIn;
    // Over the scene's objects; parts cut out for streaming share their mesh.
    for (size_t oi = 0; oi < sceneObjects; oi++) {
        const ExpObject& e = exporters[oi];
        NavInputObject n{e.obj->collider && e.obj->collider->kind == ColliderKind::Static,
                         e.obj->collider && e.obj->collider->platform,
                         e.flat->localToWorld,
                         &e.mesh->positions,
                         {},
                         e.mesh->bounds()};
        for (const auto& sm : e.mesh->submeshes) n.triangles.insert(n.triangles.end(), sm.begin(), sm.end());
        // Walkable terrain rolls inside one Recast region: split them to fit.
        if (n.walkable && e.obj->terrain) np.splitByPlaneError = true;
        navIn.push_back(std::move(n));
    }
    // Walk-off zones: active objects only, like trigger boxes.
    std::vector<Bounds> walkoffBoxes;
    for (size_t i = 0; i < flat.size(); i++) {
        const FlatObject& fo = flat[i];
        if (!fo.activeInHierarchy || !fo.object->active || !fo.object->walkoff) continue;
        Vec3 lo, hi;
        walkoffWorldBox(fo, &lo, &hi);
        Bounds b;
        b.setMinMax(lo, hi);
        walkoffBoxes.push_back(b);
        st.walkoffZones.push_back({fo.object->name, int(i), 0});
    }
    NavMesh nav = buildNavRegions(navIn, np, playerObj ? playerPos : navObj ? navSpawn : playerPos, res.errors,
                                  roomBoxes(roomObjs), walkoffBoxes);
    for (size_t z = 0; z < st.walkoffZones.size() && z < nav.walkoffEdgesPerZone.size(); z++)
        st.walkoffZones[z].edges = nav.walkoffEdgesPerZone[z];
    if (!res.ok()) return res;
    if (nav.regions.size() > 65535 || nav.portals.size() > 65535) {
        res.errors.push_back("too many nav regions or portals");
        return res;
    }
    st.navWanted = playerObj || navObj;
    st.navRegions = int(nav.regions.size());
    st.navCellSizeAsked = np.cellSize;
    st.navMaxPlaneError = np.maxPlaneError;
    st.navCellSize = nav.cellSize;
    st.navExtentX = nav.extentX;
    st.navExtentZ = nav.extentZ;
    for (const NavRegion& r : nav.regions) {
        std::vector<Vec3>& o = st.navOutlines.emplace_back();
        for (const Vec2& v : r.verts) o.push_back({v.x, r.planeA * v.x + r.planeB * v.y + r.planeD, v.y});
        ExportStats::NavRegionInfo& info = st.navInfo.emplace_back();
        float cx = 0, cz = 0;
        for (const Vec2& v : r.verts) {
            cx += v.x;
            cz += v.y;
        }
        if (!r.verts.empty()) {
            cx /= float(r.verts.size());
            cz /= float(r.verts.size());
        }
        info.centroid = {cx, r.planeA * cx + r.planeB * cz + r.planeD, cz};
        info.floorY = info.centroid.y;
        info.planeA = r.planeA;
        info.planeB = r.planeB;
        info.planeD = r.planeD;
        info.room = r.roomIndex == 0xFF ? -1 : int(r.roomIndex);
        info.surface = int(r.surfaceType);
        info.platform = (r.flags & 1) != 0;
        info.walkoffEdges = r.walkoffEdgeMask;
        info.planeDeviation = r.maxPlaneDeviation;
        for (int p = r.portalStart; p < r.portalStart + r.portalCount; p++) {
            const NavPortal& np2 = nav.portals[size_t(p)];
            info.portals.push_back({np2.neighborRegion, np2.heightDelta,
                                    {np2.a.x, r.planeA * np2.a.x + r.planeB * np2.a.y + r.planeD, np2.a.y},
                                    {np2.b.x, r.planeA * np2.b.x + r.planeB * np2.b.y + r.planeD, np2.b.y}});
        }
    }
    st.navPortals = int(nav.portals.size());
    st.navIslands = roomBoxes(roomObjs).empty();
    if (st.navWanted && nav.regions.empty())
        res.warnings.push_back(navEmptyWarning());
    if (!agents.empty() && nav.regions.empty())
        res.warnings.push_back(agentNoNavWarning(agents.size() == 1 ? agents[0]->object->name : std::string()));

    // Blob shadows (v28), in game object order. A streamed object cut into
    // parts keeps one blob, on its first part.
    struct ShadowOut {
        uint16_t object;
        uint8_t darkness;
        uint16_t size;
    };
    std::vector<ShadowOut> shadows;
    {
        std::set<const FlatObject*> seen;
        std::string dropped;
        for (size_t oi = 0; oi < exporters.size(); oi++) {
            const ExpObject& e = exporters[oi];
            if (e.mc->shadow != ShadowMode::Blob || !seen.insert(e.flat).second) continue;
            if (shadows.size() == size_t(shadow::kMaxSceneShadows)) {
                dropped += (dropped.empty() ? "" : ", ") + e.obj->name;
                continue;
            }
            const float size = std::clamp(e.mc->shadowSize, shadow::kMinSize, shadow::kMaxSize);
            shadows.push_back({uint16_t(oi), shadow::darknessByte(e.mc->shadowDarkness),
                               uint16_t(clampv(roundToInt(size / gte * 4096.f), 1, 65535))});
            // On a scene with nav, a blob off it lies flat under the object.
            // A static collider stands in a hole of the nav it cuts, on the
            // ground, where that is right.
            const bool staticProp = e.obj->collider && e.obj->collider->kind == ColliderKind::Static;
            if (!st.navOutlines.empty() && !staticProp) {
                const Bounds lb = e.pieceBounds ? *e.pieceBounds : e.mesh->bounds();
                float bottom = 0, top = 0;
                for (int c = 0; c < 8; c++) {
                    const float y = e.flat->localToWorld.point(lb.center + Vec3{c & 1 ? lb.extents.x : -lb.extents.x,
                                                                                c & 2 ? lb.extents.y : -lb.extents.y,
                                                                                c & 4 ? lb.extents.z : -lb.extents.z}).y;
                    bottom = c == 0 ? y : std::min(bottom, y);
                    top = c == 0 ? y : std::max(top, y);
                }
                if (shadow::blobFor(e.flat->localToWorld.position(), bottom, top, size, e.mc->shadowDarkness,
                                    st.navOutlines, st.navInfo).region < 0)
                    res.warnings.push_back(e.obj->name +
                                           ": its Blob shadow has no navigation floor under it where the scene starts, so "
                                           "it lies flat under the object's bounds until the object moves over the floor");
            }
        }
        if (!dropped.empty())
            res.warnings.push_back("the scene has more blob shadows than the PS1 draws (" +
                                   std::to_string(shadow::kMaxSceneShadows) + "); left out: " + dropped);
    }
    const bool hasShadows = !shadows.empty();
    st.shadows = int(shadows.size());

    // Shine (v30): the objects whose triangles shine, in game object order;
    // psxsplash keeps the first kMaxSceneShines (MAX_SCENE_SHINES).
    constexpr size_t kMaxSceneShines = 64;
    std::vector<size_t> shiny;
    {
        std::string dropped;
        for (size_t oi = 0; oi < exporters.size(); oi++) {
            ExpObject& e = exporters[oi];
            if (!e.shineTexture) continue;
            const bool any = std::any_of(e.tris.begin(), e.tris.end(), [](const PsxTri& t) { return t.shine; });
            if (!any) continue;
            if (shiny.size() == kMaxSceneShines) {
                dropped += (dropped.empty() ? "" : ", ") + e.obj->name;
                e.shineTexture = nullptr;
                continue;
            }
            shiny.push_back(oi);
        }
        if (!dropped.empty())
            res.warnings.push_back("the scene has more shiny objects than the PS1 draws (" + std::to_string(kMaxSceneShines) +
                                   "); left out: " + dropped);
    }
    const bool hasShine = !shiny.empty();
    st.shinyObjects = int(shiny.size());

    // Particle emitters (v32), active objects in flatten order. Each draws
    // from a sprite sheet, so they need the sprite table's indices; an
    // emitter on a mesh object follows its game object.
    std::vector<particles::Record> emitters;
    {
        auto gnum = [](float v) {
            char b[32];
            std::snprintf(b, sizeof b, "%g", double(v));
            return std::string(b);
        };
        std::set<std::string> names;
        for (const FlatObject& fo : flat) {
            if (!fo.activeInHierarchy || !fo.object->active || !fo.object->particles) continue;
            const ParticleEmitterComponent& pe = *fo.object->particles;
            const std::string where = fo.object->name + ": Particle Emitter";
            const auto& ss = scene.spriteSheets;
            const auto sit = std::find_if(ss.begin(), ss.end(), [&](const SpriteSheet& s) { return s.name == pe.sheet; });
            if (pe.sheet.empty()) {
                res.errors.push_back(where + " has no sprite sheet: pick the sheet its particles are cut from");
                continue;
            }
            if (sit == ss.end()) {
                res.errors.push_back(where + ": no sprite sheet named '" + pe.sheet + "'");
                continue;
            }
            const size_t si = size_t(sit - ss.begin());
            uint8_t anim = particles::kNoAnim;
            if (!pe.anim.empty()) {
                size_t global = 0;
                for (size_t i = 0; i < si; i++) global += ss[i].anims.size();
                const auto ait = std::find_if(sit->anims.begin(), sit->anims.end(), [&](const SpriteAnim& a) { return a.name == pe.anim; });
                if (ait == sit->anims.end()) {
                    res.errors.push_back(where + ": sprite sheet '" + pe.sheet + "' has no animation named '" + pe.anim + "'");
                    continue;
                }
                anim = uint8_t(global + size_t(ait - sit->anims.begin()));
            } else if (spriteTextures[si] && sit->cellW > 0 && sit->cellH > 0) {
                const int cells = (spriteTextures[si]->width / sit->cellW) * (spriteTextures[si]->height / sit->cellH);
                if (pe.cell >= cells)
                    res.errors.push_back(where + ": cell " + std::to_string(pe.cell) + " is outside sprite sheet '" + pe.sheet +
                                         "' (" + std::to_string(cells) + " cells)");
            }
            if (pe.maxParticles > particles::kMaxPerEmitter)
                res.errors.push_back(where + ": " + std::to_string(pe.maxParticles) + " particles, psxsplash holds at most " +
                                     std::to_string(particles::kMaxPerEmitter) + " per emitter");
            if (!names.insert(fo.object->name).second)
                res.warnings.push_back("two particle emitters are on objects named '" + fo.object->name +
                                       "': Particles.Find and the Blocks reach only the first");
            const auto ex = std::find_if(exporters.begin(), exporters.end(), [&](const ExpObject& e) { return e.obj == fo.object; });
            const uint16_t go = ex == exporters.end() ? particles::kNoObject : uint16_t(ex - exporters.begin());
            emitters.push_back(particles::particleRecord(fo.object->name, pe, fo.localToWorld, gte, uint8_t(si), anim, go));
            const particles::Record& r = emitters.back();
            if (double(pe.rate) * pe.lifetime > double(r.maxParticles) + 0.5 && pe.loop)
                res.warnings.push_back(where + ": " + gnum(pe.rate) + " a second for " + gnum(pe.lifetime) +
                                       " s needs " + std::to_string(int(std::ceil(double(pe.rate) * pe.lifetime))) +
                                       " particles but the pool holds " + std::to_string(r.maxParticles) +
                                       ": the rest are not spawned (raise Max particles)");
        }
        if (emitters.size() > size_t(particles::kMaxEmitters))
            res.errors.push_back(std::to_string(emitters.size()) + " particle emitters, psxsplash holds at most " +
                                 std::to_string(particles::kMaxEmitters) + ": remove some");
    }
    if (!res.ok()) return res;
    const bool hasParticles = !emitters.empty();
    st.particleEmitters = int(emitters.size());
    for (const particles::Record& r : emitters) st.particleMax += r.maxParticles;
    st.particlePoolBytes = particles::poolBytes(uint32_t(emitters.size()), uint32_t(st.particleMax));
    st.particleBumpBytes = uint32_t(st.particleMax) * particles::kBumpBytes;

    BinWriter w;
    st.bumpAllocatorNeed = bumpAllocatorNeed(scene, exporters, streamed, st.streamDrawTris, canvases, vram) +
                           uint32_t(shadows.size()) * shadow::kBumpBytes + st.particleBumpBytes + clutCycleBumpBytes(vram);
    {
        auto screenTrack = [](const std::vector<CutsceneTrack>& tracks) {
            return std::any_of(tracks.begin(), tracks.end(), [](const CutsceneTrack& t) {
                return t.type == TrackType::ScreenFade || t.type == TrackType::ScreenFadeColor ||
                       t.type == TrackType::Letterbox || t.type == TrackType::Shake || t.type == TrackType::Trail;
            });
        };
        bool screenTracks = false;
        for (const Cutscene& c : scene.cutscenes) screenTracks = screenTracks || screenTrack(c.tracks);
        for (const Animation& a : scene.animations) screenTracks = screenTracks || screenTrack(a.tracks);
        const bool lua = !luaFiles.empty();
        st.bumpAllocatorNeed += screenLayersBumpBytes(scene, lua, screenTracks);
        // Palette cycling's uploads sit between two MaskControls, the second only
        // while a trail forces the mask bit (psxsplash Renderer::emitPaletteUploads).
        if (clutCycleBumpBytes(vram) > 0) st.bumpAllocatorNeed += kFragMaskControl + (lua || screenTracks ? kFragMaskControl : 0);
    }
    // A background showing adds a sprite (20 bytes as a fragment) and a TPage
    // (8) per image column and layer tile, every frame.
    {
        size_t most = 0;
        for (const BgOut& b : backgrounds) most = std::max(most, b.image.size() + b.layers.size());
        st.bumpAllocatorNeed += uint32_t(most * 28);
    }
    st.trianglesInView = st.streamDrawTris;
    {
        uint64_t streamTotal = 0, streamShiny = 0;
        for (size_t i = 0; i < exporters.size(); i++) {
            uint64_t shiny = 0;
            if (exporters[i].shineTexture)
                for (const PsxTri& t : exporters[i].tris) shiny += t.shine;
            st.shineTriangles += shiny;
            if (streamed[i]) {
                streamTotal += exporters[i].tris.size();
                streamShiny += shiny;
            } else {
                st.trianglesInView += exporters[i].tris.size() + shiny;
            }
        }
        if (streamTotal > 0) st.trianglesInView += (st.streamDrawTris * streamShiny + streamTotal - 1) / streamTotal;
    }
    st.bumpAllocatorSize = scene.settings.bumpAllocatorSize > 0 ? (uint32_t(scene.settings.bumpAllocatorSize) + 3) & ~3u
                                                                 : st.bumpAllocatorNeed;

    // ---- header (156 bytes, v27; 160 bytes, v28, with shadows; 164 bytes,
    // v29, with baked backgrounds; 168 bytes, v30, with shine; v31, the v30
    // header, only when a skin has more than 16 clips, which a pre-v31
    // psxsplash would cut off and then misread the skin after; 172 bytes, v32,
    // with particle emitters, which also covers a skin's 17..32 clips). A
    // scene with none of them exports exactly as before shadows existed.
    bool hasLights = !runtimeLights.empty();
    const bool manySkinClips = std::any_of(skins.begin(), skins.end(),
                                           [](const SkinOut& so) { return so.clips.size() > size_t(kSkinMaxClipsV28); });
    // v30's header (the shadow, background and shine words) is under v31 and v32 too.
    const bool v30Header = hasShine || manySkinClips || hasParticles;
    w.u8('S');
    w.u8('P');
    w.u16(hasParticles ? particles::kSplashpackVersion : manySkinClips ? 31 : hasShine ? 30 : !backgrounds.empty() ? 29 : hasShadows ? 28 : 27);
    w.u16(uint16_t(luaFiles.size()));
    w.u16(uint16_t(exporters.size()));
    res.stats.gameObjects = int(exporters.size());
    w.u16(uint16_t(vram.atlases.size()));
    w.u16(uint16_t(clutCount));
    w.u16(uint16_t(colliderCount));
    w.u16(uint16_t(interactables.size()));
    w.i16(toPsxCoord(playerPos.x, gte));
    w.i16(toPsxCoord(-playerPos.y, gte));
    w.i16(toPsxCoord(playerPos.z, gte));
    // Euler angles in 4.12 units of pi: the engine casts these to psyqo::Angle.
    // (2.4.0 writes radians, so any start yaw other than 0 faces the wrong way.)
    Vec3 euler = eulerAngles(playerRot);
    w.i16(toFixed12(euler.x / 180.f));
    w.i16(toFixed12(euler.y / 180.f));
    w.i16(toFixed12(euler.z / 180.f));
    w.u16(uint16_t(toPsxCoord(playerHeight, gte)));
    w.i16(scene.settings.script.empty() ? int16_t(-1) : luaIndex(scene.settings.script));
    w.u16(uint16_t(std::min<size_t>(bvh.nodes.size(), 65535)));
    res.stats.bvhTriangleRefs = uint32_t(std::min<size_t>(bvh.refs.size(), 65535));
    w.u16(uint16_t(res.stats.bvhTriangleRefs));
    w.u16(uint16_t(scene.settings.sceneType));
    w.u16(uint16_t(triggers.size()));
    w.u16(0);  // world collision mesh count (removed)
    w.u16(0);  // world collision tri count (removed)
    w.u16(uint16_t(nav.regions.size()));
    w.u16(uint16_t(nav.portals.size()));
    {
        const float fps = 30.f;
        float movePerFrame = moveSpeed / fps / gte;
        float sprintPerFrame = sprintSpeed / fps / gte;
        w.u16(uint16_t(clampv(roundToInt(movePerFrame * 4096.f), 0, 65535)));
        w.u16(uint16_t(clampv(roundToInt(sprintPerFrame * 4096.f), 0, 65535)));
        float jumpVel = float(std::sqrt(double(2.f * gravity * jumpHeight))) / gte;
        w.u16(uint16_t(clampv(roundToInt(jumpVel * 4096.f), 0, 65535)));
        float grav = gravity / gte;
        w.u16(uint16_t(clampv(roundToInt(grav * 4096.f), 0, 65535)));
        w.u16(uint16_t(toPsxCoord(playerRadius, gte)));
        w.u16(uint16_t(std::max(vram.fogMaskClut4, 0)));  // was padding: 0 = no 4bpp fog mask
    }
    size_t nameTableOffsetPos = w.pos();
    w.u32(0);
    w.u16(uint16_t(audioSources.size()));
    w.u16(uint16_t(std::max(vram.fogMaskClut8, 0)));  // was padding: 0 = no 8bpp fog mask
    size_t audioTableOffsetPos = w.pos();
    w.u32(0);
    const FogSettings& fog = scene.settings.fog;
    w.u8(fog.enabled ? 1 : 0);
    for (float c : fog.color) w.u8(uint8_t(clampv(roundToInt(c * 255.f), 0, 255)));
    w.u8(uint8_t(clampv(fog.density, 1, 10)));
    w.u8(uint8_t((scene.settings.edgeFade ? kRenderFlagEdgeFade : 0) |
                 ((scene.settings.reverb << kRenderFlagReverbShift) & kRenderFlagReverbMask) |
                 (scene.settings.cdReverb ? kRenderFlagCdReverb : 0)));  // render flags, was padding
    w.u16(uint16_t(rooms.rooms.size()));  // real rooms + the catch-all, or 0
    w.u16(uint16_t(rooms.portals.size()));
    w.u16(uint16_t(rooms.refs.size()));
    w.u16(uint16_t(scene.cutscenes.size()));
    w.u16(uint16_t(rooms.cells.size()));
    size_t cutsceneTableOffsetPos = w.pos();
    w.u32(0);
    w.u16(uint16_t(canvases.size()));
    w.u8(uint8_t(fontSheets.size()));
    w.u8(uint8_t(scene.settings.videoMode));  // was padding: 0 = 320x240
    size_t uiTableOffsetPos = w.pos();
    w.u32(0);
    w.u32(0);  // pixel data offset
    w.u16(uint16_t(scene.animations.size()));
    w.u16(uint16_t(rooms.portalRefs.size()));
    size_t animationTableOffsetPos = w.pos();
    w.u32(0);
    w.u16(uint16_t(skins.size()));
    w.u16(uint16_t(agents.size()));
    size_t skinTableOffsetPos = w.pos();
    w.u32(0);
    size_t memcardTableOffsetPos = w.pos();
    w.u32(0);
    size_t streamTableOffsetPos = w.pos();
    w.u32(0);
    const size_t spriteTableOffsetPos = w.pos();
    w.u32(0);  // sprite table offset, patched when the scene has sheets
    size_t spriteAnimCount = 0;
    for (const SpriteSheet& s : scene.spriteSheets) spriteAnimCount += s.anims.size();
    w.u16(uint16_t(scene.spriteSheets.size()));
    w.u16(uint16_t(spriteAnimCount));
    w.u32(hashSceneId(scene.settings.networkId));
    const size_t tilemapTableOffsetPos = w.pos();
    w.u32(0);  // tilemap table offset, patched when the scene has a tilemap
    size_t lightTableOffsetPos = w.pos();
    w.u32(0);
    w.u32(st.orderingTableSize);
    w.u32(st.bumpAllocatorSize);
    // v28+: the shadow table at byte 156, left 0 in a v29 pack without shadows.
    size_t shadowTableOffsetPos = 0;
    if (hasShadows || !backgrounds.empty() || v30Header) {
        shadowTableOffsetPos = w.pos();
        w.u32(0);  // patched when the scene has shadows
    }
    // v29: the baked background table at byte 160.
    size_t backgroundTableOffsetPos = 0;
    if (!backgrounds.empty() || v30Header) {
        backgroundTableOffsetPos = w.pos();
        w.u32(0);  // patched when the scene has baked backgrounds
    }
    // v30+: the shine table at byte 164, left 0 in a v31 or v32 pack without shine.
    size_t shineTableOffsetPos = 0;
    if (v30Header) {
        shineTableOffsetPos = w.pos();
        w.u32(0);  // patched when the scene has shine
    }
    // v32: the particle emitter table at byte 168.
    size_t particleTableOffsetPos = 0;
    if (hasParticles) {
        particleTableOffsetPos = w.pos();
        w.u32(0);
    }

    // ---- Lua metadata
    std::vector<size_t> luaOffsetPos;
    for (const std::string& d : luaData) {
        luaOffsetPos.push_back(w.pos());
        w.u32(0);
        w.u32(uint32_t(d.size()));
    }

    // ---- game objects (92 bytes)
    std::vector<size_t> meshOffsetPos;
    for (size_t oi = 0; oi < exporters.size(); oi++) {
        ExpObject& e = exporters[oi];
        meshOffsetPos.push_back(w.pos());
        w.u32(0);
        Vec3 pos = e.flat->localToWorld.position();
        w.i32(toWorldFixed12(pos.x / gte));
        w.i32(toWorldFixed12(-pos.y / gte));
        w.i32(toWorldFixed12(pos.z / gte));
        writeRotation(w, e.flat->worldRotation);
        // A streamed object draws nothing until the stream table attaches its region.
        w.u16(streamed[oi] ? 0 : uint16_t(e.tris.size()));
        w.i16(e.obj->script ? luaIndex(e.obj->script->lua) : int16_t(-1));
        w.u32((e.obj->startActive ? 1u : 0u) | (e.obj->skin ? 0x10u : 0u) | (hasLights && e.dynamicLit ? 0x10000u : 0u) |
              (hasLights && e.dynamicLitSmooth ? 0x20000u : 0u));
        {
            auto it = std::find_if(interactables.begin(), interactables.end(),
                                   [&](const FlatObject* fo) { return fo->object == e.obj; });
            w.u16(it == interactables.end() ? 0xFFFF : uint16_t(it - interactables.begin()));
        }
        w.u16(0);       // uv offset (legacy)
        w.u32(0);       // event mask
        writeWorldAabb(w, e.flat->localToWorld, e.pieceBounds ? *e.pieceBounds : e.mesh->bounds(), gte);
    }

    // ---- colliders (32 bytes, dynamic only)
    for (size_t i = 0; i < exporters.size(); i++) {
        ExpObject& e = exporters[i];
        if (!e.obj->collider || e.obj->collider->kind != ColliderKind::Dynamic) continue;
        writeWorldAabb(w, e.flat->localToWorld, e.mesh->bounds(), gte);
        w.u8(1);
        w.u8(0xFF);
        w.u16(uint16_t(i));
        w.u32(0);
    }

    // ---- trigger boxes (32 bytes): world AABB of the transformed box
    for (const FlatObject* fo : triggers) {
        const TriggerComponent& t = *fo->object->trigger;
        Vec3 mn, mx;
        triggerWorldBox(*fo, &mn, &mx);
        w.i32(toWorldFixed12(mn.x / gte));
        w.i32(toWorldFixed12(-mx.y / gte));
        w.i32(toWorldFixed12(mn.z / gte));
        w.i32(toWorldFixed12(mx.x / gte));
        w.i32(toWorldFixed12(-mn.y / gte));
        w.i32(toWorldFixed12(mx.z / gte));
        w.i16(t.lua.empty() ? int16_t(-1) : luaIndex(t.lua));
        w.u8(uint8_t(t.reverb));  // reverbPreset (was padding): 0 = not a reverb zone
        w.u8(0);
        // The game object the box moves with, index + 1; 0 = fixed in the world
        // (no game object, as with a bare trigger, or a streamed one, which
        // never moves). The bounds stay in world space.
        auto ex = std::find_if(exporters.begin(), exporters.end(),
                               [&](const ExpObject& e) { return e.obj == fo->object; });
        const bool follows = ex != exporters.end() && !streamed[size_t(ex - exporters.begin())];
        w.u16(follows ? uint16_t(ex - exporters.begin() + 1) : 0);
        w.u16(0);
    }

    // ---- BVH
    w.align4();
    for (const BvhNode& n : bvh.nodes) {
        Vec3 mn = n.bounds.min(), mx = n.bounds.max();
        w.i32(toWorldFixed12(mn.x / gte));
        w.i32(toWorldFixed12(-mx.y / gte));
        w.i32(toWorldFixed12(mn.z / gte));
        w.i32(toWorldFixed12(mx.x / gte));
        w.i32(toWorldFixed12(-mn.y / gte));
        w.i32(toWorldFixed12(mx.z / gte));
        w.u16(n.left >= 0 ? uint16_t(n.left) : 0xFFFF);
        w.u16(n.right >= 0 ? uint16_t(n.right) : 0xFFFF);
        w.u16(n.firstTriangle >= 0 ? uint16_t(n.firstTriangle) : 0);
        w.u16(uint16_t(n.triangleCount));
    }
    for (const TriangleRef& r : bvh.refs) {
        w.u16(r.objectIndex);
        w.u16(r.triangleIndex);
    }

    // ---- interactables (32 bytes)
    w.align4();
    for (const FlatObject* fo : interactables) {
        const InteractableComponent& it = *fo->object->interactable;
        // 2.4.0 needs a PSXObjectExporter on the same object; without a mesh
        // here the index is 0xFFFF.
        auto ex = std::find_if(exporters.begin(), exporters.end(),
                               [&](const ExpObject& e) { return e.obj == fo->object; });
        w.i32(toWorldFixed12(it.radius * it.radius / (gte * gte)));
        w.u8(uint8_t(it.button));
        w.u8(uint8_t((it.repeatable ? 1 : 0) | (it.showPrompt ? 2 : 0) | (it.lineOfSight ? 4 : 0)));
        w.u16(it.cooldownFrames);
        w.u16(0);  // current cooldown (runtime)
        w.u16(ex == exporters.end() ? 0xFFFF : uint16_t(ex - exporters.begin()));
        char name[16] = {};
        std::memcpy(name, it.promptCanvas.data(), std::min<size_t>(it.promptCanvas.size(), 15));
        for (char ch : name) w.u8(uint8_t(ch));
        // v27: fp12 cosine of the facing half-angle, then 2 reserved bytes.
        float facing = clampv(it.facingAngle, 0.0f, 180.0f) * 3.14159265358979f / 180.0f;
        w.i16(int16_t(roundToInt(std::cos(facing) * 4096.0f)));
        w.u16(0);
    }

    // ---- agents (28 bytes each, right after the interactables), then every
    // agent's waypoints in the same order
    {
        std::vector<AgentRecord> recs;
        for (const FlatObject* fo : agents) {
            auto ex = std::find_if(exporters.begin(), exporters.end(), [&](const ExpObject& e) { return e.obj == fo->object; });
            const uint16_t go = uint16_t(ex - exporters.begin());
            const int clips = fo->object->skin ? int(fo->object->skin->clips.size()) : 0;
            recs.push_back(agentRecord(*fo->object->agent, go, clips, gte));
            w.bytes(recs.back().bytes.data(), recs.back().bytes.size());
            st.agents.push_back({fo->object->name, int(fo - flat.data()), int(go), int(recs.back().waypoints.size()),
                                 agentBytes(*fo->object->agent)});
            std::copy_n(recs.back().bytes.begin() + 16, kAgentStates, st.agents.back().clips.begin());
        }
        for (const AgentRecord& r : recs)
            for (const auto& p : r.waypoints)
                for (int32_t v : p) w.i32(v);
    }

    // ---- nav regions
    if (!nav.regions.empty()) {
        w.align4();
        writeNavRegions(w, nav, gte);
    }

    // ---- rooms and portals
    if (!rooms.empty()) {
        w.align4();
        st.roomBlockOffset = w.pos();
        writeRooms(w, rooms, gte);
    }

    // ---- atlas + CLUT metadata (the reader skips the contents)
    for (Atlas& a : vram.atlases) {
        w.u32(0);
        w.u16(uint16_t(a.width));
        w.u16(uint16_t(Atlas::kHeight));
        w.u16(uint16_t(a.positionX));
        w.u16(uint16_t(a.positionY));
    }
    // A CLUT with palette cycling sets pad bit 0 and points clutOffset at its record, right after
    // the table (psxsplash palettecycle.hh): ClutCycleHeader {u16 length, u8 rangeCount, u8 pad},
    // the CLUT's words padded to an even length, then {u8 first, u8 count, u16 period,
    // i8 direction, u8 pad} per range. Readers that predate it skip the table and see neither.
    std::vector<std::pair<size_t, const PsxTexture*>> cycleRecords;
    for (const PsxTexture* t : vram.cluts) {
        if (!t->cycles.empty()) cycleRecords.push_back({w.pos(), t});
        w.u32(0);
        w.u16(t->clutPackingX);
        w.u16(t->clutPackingY);
        w.u16(uint16_t(t->palette.size()));
        w.u16(t->cycles.empty() ? 0 : 1);
    }
    for (const auto& [at, t] : cycleRecords) {
        w.align4();
        w.patchU32(at, uint32_t(w.pos()));
        const size_t length = (t->palette.size() + 1) & ~size_t(1);
        w.u16(uint16_t(length));
        w.u8(uint8_t(t->cycles.size()));
        w.u8(0);
        for (size_t i = 0; i < length; i++) w.u16(i < t->palette.size() ? t->palette[i] : 0);
        for (const ClutCycle& c : t->cycles) {
            w.u8(c.first);
            w.u8(c.count);
            w.u16(c.period);
            w.u8(uint8_t(c.direction));
            w.u8(0);
        }
    }

    // ---- Lua data
    for (size_t i = 0; i < luaData.size(); i++) {
        w.align4();
        w.patchU32(luaOffsetPos[i], uint32_t(w.pos()));
        w.bytes(luaData[i]);
    }

    // ---- mesh data (52-byte Tri). Streamed objects' triangles go to the .geo
    // file instead and their offset stays 0.
    // Tri flag 0x2: a paletted cutout texture whose depth has a fog mask CLUT.
    auto writeTri = [&vram](BinWriter& w, const ExpObject& e, const PsxTri& t) {
        for (const PsxVert& v : t.v) {
            w.i16(v.vx);
            w.i16(v.vy);
            w.i16(v.vz);
        }
        w.i16(t.v[0].nx);
        w.i16(t.v[0].ny);
        w.i16(t.v[0].nz);
        for (const PsxVert& v : t.v) {
            w.u8(v.r);
            w.u8(v.g);
            w.u8(v.b);
            w.u8(0);
        }
        uint16_t flags = e.mc->uvOffsetMaterial == t.textureIndex && !t.decal ? 1 : 0;
        if (t.shine && e.shineTexture) flags |= 4;
        if (t.textureIndex < 0) {
            for (int i = 0; i < 6; i++) w.u8(0);
            w.u16(0);
            w.u16(0xFFFF);
            w.u16(0);
            w.u16(0);
            w.u16(flags);
        } else {
            const PsxTexture* tex = e.finalTextures[size_t(t.textureIndex)];
            int expander = tex->bitDepth == BitDepth::Bpp4 ? 4 : tex->bitDepth == BitDepth::Bpp8 ? 2 : 1;
            for (const PsxVert& v : t.v) {
                w.u8(uint8_t(v.u + tex->packingX * expander));
                w.u8(uint8_t(v.v + tex->packingY));
            }
            w.u16(0);
            uint16_t mode = tex->bitDepth == BitDepth::Bpp4 ? 0 : tex->bitDepth == BitDepth::Bpp8 ? 1 : 2;
            uint16_t tpage = uint16_t((tex->texpageX & 0xF) | ((tex->texpageY & 1) << 4) | (mode << 7) | 0x200);
            w.u16(tpage);
            w.u16(tex->clutPackingX);
            w.u16(tex->clutPackingY);
            if (tex->cutout && tex->hasPalette &&
                ((tex->bitDepth == BitDepth::Bpp4 && vram.fogMaskClut4 >= 0) ||
                 (tex->bitDepth == BitDepth::Bpp8 && vram.fogMaskClut8 >= 0)))
                flags |= 2;
            // Tri flag 0x8: a decal piece, drawn kDecalDepthBias buckets in front (psxsplash otdepth.hh).
            if (t.decal) flags |= 8;
            w.u16(flags);
        }
    };
    for (size_t oi = 0; oi < exporters.size(); oi++) {
        if (streamed[oi]) continue;
        w.align4();
        w.patchU32(meshOffsetPos[oi], uint32_t(w.pos()));
        for (const PsxTri& t : exporters[oi].tris) writeTri(w, exporters[oi], t);
    }

    // ---- object name table
    w.align4();
    w.patchU32(nameTableOffsetPos, uint32_t(w.pos()));
    for (ExpObject& e : exporters) {
        std::string n = truncateUtf16(e.obj->name, 24);
        w.u8(uint8_t(n.size()));
        w.bytes(n);
        w.u8(0);
    }

    // ---- audio clip table (16 bytes each, then the names). The ADPCM goes in
    // the .spu file, so dataOffset stays 0. Names are UTF-8 (2.4.0: ASCII).
    if (!audioSources.empty()) {
        w.align4();
        w.patchU32(audioTableOffsetPos, uint32_t(w.pos()));
        std::vector<std::string> names;
        std::vector<size_t> nameOffsetPos;
        for (size_t i = 0; i < audioSources.size(); i++) {
            const AudioComponent& a = *audioSources[i]->object->audio;
            std::string n = a.clipName;
            if (n.size() > 255) {
                size_t cut = 255;
                while (cut > 0 && (uint8_t(n[cut]) & 0xC0) == 0x80) cut--;
                n.resize(cut);
            }
            w.u32(0);
            w.u32(uint32_t(audioData[i].size()));
            w.u16(uint16_t(a.sampleRate));
            w.u8(a.loop ? 1 : 0);
            w.u8(uint8_t(n.size()));
            nameOffsetPos.push_back(w.pos());
            w.u32(0);
            names.push_back(std::move(n));
        }
        for (size_t i = 0; i < names.size(); i++) {
            w.patchU32(nameOffsetPos[i], uint32_t(w.pos()));
            w.bytes(names[i]);
            w.u8(0);
        }
    }

    if (!scene.cutscenes.empty() || !scene.animations.empty()) {
        std::vector<std::string> objectNames, clipNames;
        for (ExpObject& e : exporters) objectNames.push_back(truncateUtf16(e.obj->name, 24));
        std::set<std::string> offObjectNames;
        for (const FlatObject& fo : flat)
            if (!fo.activeInHierarchy) offObjectNames.insert(truncateUtf16(fo.object->name, 24));
        std::vector<std::string> lightNames;
        for (const RuntimeLight& rl : runtimeLights) lightNames.push_back(rl.flat->object->name);
        for (const FlatObject* fo : audioSources) clipNames.push_back(fo->object->audio->clipName);
        std::vector<SkinTarget> skinTargets;
        for (const SkinOut& so : skins) {
            SkinTarget t{exporters[so.exporter].obj->name, {}};
            for (const BakedClip& b : so.clips) t.clips.push_back(b.name);
            skinTargets.push_back(std::move(t));
        }
        std::vector<Sequence> cs, as;
        for (const Cutscene& c : scene.cutscenes)
            cs.push_back({c.name, c.durationFrames, c.tracks, &c.audioEvents, c.skinEvents});
        for (const Animation& a : scene.animations)
            as.push_back({a.name, a.durationFrames, a.tracks, nullptr, a.skinEvents});
        if (!cs.empty())
            writeSequences(w, cutsceneTableOffsetPos, cs, false, objectNames, offObjectNames, clipNames, skinTargets, canvases,
                           lightNames, options.vram, gte, res);
        if (res.ok() && !as.empty())
            writeSequences(w, animationTableOffsetPos, as, true, objectNames, offObjectNames, clipNames, skinTargets, canvases,
                           lightNames, options.vram, gte, res);
        if (!res.ok()) return res;
    }
    if (!skins.empty()) {
        // PSXSkinnedMeshExporter.ExportSkinData
        w.align4();
        w.patchU32(skinTableOffsetPos, uint32_t(w.pos()));
        std::vector<size_t> dataPos, namePos;
        for (size_t i = 0; i < skins.size(); i++) {
            dataPos.push_back(w.pos());
            w.u32(0);
            w.u8(uint8_t(truncateUtf16(exporters[skins[i].exporter].obj->name, 24).size()));
            w.u8(0);
            w.u16(0);
            namePos.push_back(w.pos());
            w.u32(0);
        }
        for (size_t i = 0; i < skins.size(); i++) {
            const SkinOut& so = skins[i];
            const ExpObject& e = exporters[so.exporter];
            ExportStats::SkinInfo& info = st.skins.emplace_back();
            info.object = e.obj->name;
            info.bones = int(so.boneCount);
            info.triangles = e.triBones.size() / 3;
            size_t blockStart = w.pos();
            w.align4();
            w.patchU32(dataPos[i], uint32_t(w.pos()));
            w.u16(uint16_t(so.exporter));
            w.u8(uint8_t(so.boneCount));
            w.u8(uint8_t(so.clips.size()));
            for (uint8_t b : e.triBones) w.u8(b);
            w.align4();
            for (const BakedClip& c : so.clips) {
                size_t clipStart = w.pos();
                w.u8(uint8_t(c.name.size()));
                w.bytes(c.name);
                w.u8(0);
                w.u8(c.loop ? 1 : 0);
                w.u8(uint8_t(c.fps));
                if (w.pos() & 1) w.u8(0);
                w.u16(uint16_t(c.frameCount));
                for (const BoneMatrix& m : c.frames)
                    for (int16_t v : m) w.i16(v);
                info.clips.push_back({c.name, c.fps, c.frameCount, w.pos() - clipStart, c.loop});
            }
            // v26: bind joint positions, then joint names.
            if (w.pos() & 1) w.u8(0);
            for (const auto& p : so.bind)
                for (int16_t v : p) w.i16(v);
            for (const std::string& n : so.names) {
                w.u8(uint8_t(n.size()));
                w.bytes(n);
                w.u8(0);
            }
            w.patchU32(namePos[i], uint32_t(w.pos()));
            w.bytes(truncateUtf16(e.obj->name, 24));
            w.u8(0);
            info.bytes = 12 + (w.pos() - blockStart);
        }
    }
    if (!canvases.empty() || !fontSheets.empty())
        writeUi(w, uiTableOffsetPos, canvases, uiTextures, fontSheets, fontVram, fontIndex, options.vram, uiSheets,
                scene.spriteSheets, spriteTextures);

    // ---- sprite sheets and animations (v22)
    if (!scene.spriteSheets.empty()) {
        res.stats.spriteTableBytes = writeSpriteTable(w, spriteTableOffsetPos, scene.spriteSheets, spriteTextures);
        res.stats.spriteAnims = int(spriteAnimCount);
        for (size_t i = 0; i < scene.spriteSheets.size(); i++) {
            const SpriteSheet& s = scene.spriteSheets[i];
            const PsxTexture& t = *spriteTextures[i];
            res.stats.spriteSheets.push_back(
                {s.name, int(s.bitDepth), s.cellW, s.cellH, t.width / s.cellW, t.height / s.cellH, int(s.anims.size())});
        }
    }

    // ---- tilemap (v23): the 20-byte header, then 2-byte cells, then 6-byte
    // objects. psxsplash points straight into these (u16 loads), so the chunk
    // starts 4-aligned; cells are an even count of bytes, which keeps the objects 2-aligned.
    if (scene.tilemap) {
        const Tilemap& tm = *scene.tilemap;
        const SpriteSheet& sheet = scene.spriteSheets[size_t(tilesetIndex(tm, scene.spriteSheets))];
        const FlatTilemap ft = flattenTilemap(tm);
        w.align4();
        const size_t start = w.pos();
        w.patchU32(tilemapTableOffsetPos, uint32_t(start));
        auto& info = res.stats.tilemap;
        info.width = tm.width;
        info.height = tm.height;
        info.tileW = std::clamp(sheet.cellW, 1, 255);
        info.tileH = std::clamp(sheet.cellH, 1, 255);
        info.sheet = tilesetIndex(tm, scene.spriteSheets);
        info.objects = int(ft.objects.size());
        w.u16(uint16_t(tm.width));
        w.u16(uint16_t(tm.height));
        w.u8(uint8_t(info.tileW));
        w.u8(uint8_t(info.tileH));
        w.u8(uint8_t(info.sheet));
        w.u8(0);
        w.u16(uint16_t(ft.objects.size()));
        w.u16(0);
        const size_t cellsPos = w.pos();
        w.u32(0);
        const size_t objectsPos = w.pos();
        w.u32(0);
        w.patchU32(cellsPos, uint32_t(w.pos()));
        w.bytes(ft.cells.data(), ft.cells.size());
        if (!ft.objects.empty()) w.patchU32(objectsPos, uint32_t(w.pos()));
        for (const TileObjectRecord& o : ft.objects) {
            w.u8(o.kind);
            w.u8(o.id);
            w.u16(o.x);
            w.u16(o.y);
        }
        info.bytes = w.pos() - start;
    }

    // ---- point lights (v24): {u16 count, u16 0}, 28-byte records, then names
    if (hasLights) {
        w.align4();
        w.patchU32(lightTableOffsetPos, uint32_t(w.pos()));
        w.u16(uint16_t(runtimeLights.size()));
        w.u16(0);
        std::vector<size_t> namePos;
        for (const RuntimeLight& rl : runtimeLights) {
            const LightComponent& l = *rl.light;
            Vec3 p = rl.flat->worldPosition;
            w.i32(toWorldFixed12(p.x / gte));
            w.i32(toWorldFixed12(-p.y / gte));
            w.i32(toWorldFixed12(p.z / gte));
            w.i32(toWorldFixed12(std::max(0.f, l.range) / gte));
            w.u16(uint16_t(clampv(roundToInt(l.intensity * 4096.f), 0, 65535)));
            for (int c = 0; c < 3; c++) w.u8(uint8_t(clampv(roundToInt(l.color[c] * 255.f), 0, 255)));
            w.u8(l.enabled ? 1 : 0);
            w.u16(0);
            namePos.push_back(w.pos());
            w.u32(0);
        }
        for (size_t i = 0; i < runtimeLights.size(); i++) {
            std::string name = truncateUtf16(runtimeLights[i].flat->object->name, 24);
            if (name.empty()) continue;
            w.patchU32(namePos[i], uint32_t(w.pos()));
            w.bytes(name.data(), name.size());
            w.u8(0);
        }
    }

    // ---- shadows (v28): {u16 count, u16 0}, then 8-byte records
    // {u16 object, u8 mode, u8 darkness, u16 size, u16 fade height}
    if (hasShadows) {
        w.align4();
        w.patchU32(shadowTableOffsetPos, uint32_t(w.pos()));
        w.u16(uint16_t(shadows.size()));
        w.u16(0);
        const uint16_t fade = uint16_t(clampv(roundToInt(shadow::kFadeHeight / gte * 4096.f), 1, 65535));
        for (const ShadowOut& so : shadows) {
            w.u16(so.object);
            w.u8(shadow::kModeBlob);
            w.u8(so.darkness);
            w.u16(so.size);
            w.u16(fade);
        }
    }

    // ---- baked backgrounds (v29): names, image tiles, layer tiles and hidden
    // object lists, then the table {u16 count, u16 0} and its 64-byte records
    // (psxsplash backgroundmath.hh).
    if (!backgrounds.empty()) {
        const std::vector<bool> baked = bakedObjects(scene, flat, scriptNamed);
        std::vector<uint16_t> hidden;
        for (size_t i = 0; i < exporters.size(); i++)
            if (baked[size_t(exporters[i].flat - flat.data())]) hidden.push_back(uint16_t(i));
        auto writeTiles = [&](const std::vector<BgSprite>& tiles) {
            w.align4();
            const uint32_t at = uint32_t(w.pos());
            for (const BgSprite& t : tiles) {
                const PsxTexture& x = *t.tex;
                w.i16(int16_t(t.x));
                w.i16(int16_t(t.y));
                w.u16(uint16_t(t.w));
                w.u16(uint16_t(t.h));
                w.u16(x.hasPalette ? x.clutPackingX : 0);
                w.u16(x.hasPalette ? x.clutPackingY : 0);
                w.u8(x.texpageX);
                w.u8(x.texpageY);
                w.u8(uint8_t(x.packingX * (16 / int(x.bitDepth)) + t.u));
                w.u8(uint8_t(x.packingY + t.v));
                w.u8(x.bitDepth == BitDepth::Bpp4 ? 0 : x.bitDepth == BitDepth::Bpp8 ? 1 : 2);
                w.u8(0);
                w.u16(uint16_t(clampv(t.nearSZ, 0, 65535)));
            }
            return at;
        };
        struct Offsets {
            uint32_t name = 0, tiles = 0, layers = 0, hiddenAt = 0;
        };
        std::vector<Offsets> offs(backgrounds.size());
        for (size_t bi = 0; bi < backgrounds.size(); bi++) {
            const BgOut& b = backgrounds[bi];
            Offsets& o = offs[bi];
            const std::string name = truncateBytes(b.flat->object->name, 31);
            o.name = uint32_t(w.pos());
            w.bytes(name.data(), name.size());
            w.u8(0);
            o.tiles = writeTiles(b.image);
            o.layers = writeTiles(b.layers);
            o.hiddenAt = uint32_t(w.pos());
            for (uint16_t h : hidden) w.u16(h);
        }
        w.align4();
        w.patchU32(backgroundTableOffsetPos, uint32_t(w.pos()));
        w.u16(uint16_t(backgrounds.size()));
        w.u16(0);
        for (size_t bi = 0; bi < backgrounds.size(); bi++) {
            const BgOut& b = backgrounds[bi];
            const Offsets& o = offs[bi];
            w.u32(o.name);
            for (int32_t v : b.cam.position) w.i32(v);
            for (int16_t v : b.cam.rotation) w.i16(v);
            for (int16_t v : b.cam.angles) w.i16(v);
            w.u16(b.cam.h);
            w.u16(uint16_t(b.image.size()));
            w.u16(uint16_t(b.layers.size()));
            w.u16(uint16_t(hidden.size()));
            w.u16(b.showAtStart ? 1 : 0);
            w.u16(0);
            w.u32(o.tiles);
            w.u32(b.layers.empty() ? 0 : o.layers);
            w.u32(hidden.empty() ? 0 : o.hiddenAt);
        }
        res.stats.backgrounds = int(backgrounds.size());
    }

    // ---- shine (v30, psxsplash shinemath.hh): {u16 count, u16 0}, then per
    // shiny object a 16-byte record {u16 object, u16 tris, u16 tpage, u16 clut
    // x / 16, u16 clut y, u8 u0, v0, w - 1, h - 1, strength 0..128, blend}
    // and its vertex normals, 3 x (x, y, z) 4.12 for every triangle in Tri
    // order (the dull ones too).
    if (hasShine) {
        w.align4();
        w.patchU32(shineTableOffsetPos, uint32_t(w.pos()));
        w.u16(uint16_t(shiny.size()));
        w.u16(0);
        for (size_t oi : shiny) {
            const ExpObject& e = exporters[oi];
            const PsxTexture* tex = e.shineTexture;
            const int expander = tex->bitDepth == BitDepth::Bpp4 ? 4 : tex->bitDepth == BitDepth::Bpp8 ? 2 : 1;
            const uint16_t mode = tex->bitDepth == BitDepth::Bpp4 ? 0 : tex->bitDepth == BitDepth::Bpp8 ? 1 : 2;
            w.u16(uint16_t(oi));
            w.u16(uint16_t(e.tris.size()));
            w.u16(uint16_t((tex->texpageX & 0xF) | ((tex->texpageY & 1) << 4) | (mode << 7) | 0x200));
            w.u16(tex->clutPackingX);
            w.u16(tex->clutPackingY);
            w.u8(uint8_t(tex->packingX * expander));
            w.u8(tex->packingY);
            w.u8(uint8_t(std::clamp(tex->width, 1, 256) - 1));
            w.u8(uint8_t(std::clamp(tex->height, 1, 256) - 1));
            w.u8(shineStrengthByte(e.shine->strength));
            w.u8(e.shine->blend == ShineBlend::Half ? 1 : 0);
            for (const PsxTri& t : e.tris)
                for (const PsxVert& v : t.v) {
                    w.i16(v.snx);
                    w.i16(v.sny);
                    w.i16(v.snz);
                }
        }
    }

    // ---- particle emitters (v32): {u16 count, u16 0}, then 76-byte records
    // (psxsplash particlemath.hh ParticleEmitterRecord), then their names
    if (hasParticles) {
        w.align4();
        w.patchU32(particleTableOffsetPos, uint32_t(w.pos()));
        w.u16(uint16_t(emitters.size()));
        w.u16(0);
        std::vector<size_t> namePos;
        for (const particles::Record& r : emitters) {
            namePos.push_back(w.pos());
            w.u32(0);
            for (int32_t v : r.pos) w.i32(v);
            for (int32_t v : r.vel) w.i32(v);
            for (int32_t v : r.spread) w.i32(v);
            w.i32(r.gravity);
            w.u32(r.rate);
            w.u16(r.lifetime);
            w.u16(r.maxParticles);
            w.u16(r.burst);
            w.u16(r.duration);
            w.u16(r.gameObject);
            w.u16(r.size);
            w.u8(r.sheet);
            w.u8(r.anim);
            w.u8(r.cell);
            w.u8(r.flags);
            for (uint8_t c : r.startColor) w.u8(c);
            for (uint8_t c : r.endColor) w.u8(c);
            w.u16(0);
            w.u32(r.seed);
        }
        for (size_t i = 0; i < emitters.size(); i++) {
            const std::string name = truncateUtf16(emitters[i].name, 24);
            if (name.empty()) continue;
            w.patchU32(namePos[i], uint32_t(w.pos()));
            w.bytes(name.data(), name.size());
            w.u8(0);
        }
    }

    // ---- memory card (v21): one 464-byte record, 0 in the header when off
    if (!memCard.empty()) {
        w.align4();
        w.patchU32(memcardTableOffsetPos, uint32_t(w.pos()));
        w.bytes(memCard.data(), memCard.size());
    }

    // ---- stream table (psxsplash streamplanner.hh): header, regions, object refs
    if (!streamRegions.empty()) {
        w.align4();
        w.patchU32(streamTableOffsetPos, uint32_t(w.pos()));
        uint16_t refs = 0;
        for (const StreamRegionOut& r : streamRegions) refs = uint16_t(refs + r.objects.size());
        w.u16(uint16_t(streamRegions.size()));
        w.u16(refs);
        w.u16(uint16_t(st.streamSlots));
        w.u16(0);
        w.u32(st.streamSlotBytes);
        w.i32(st.streamLoadRadius);
        w.i32(int32_t(std::min<int64_t>(int64_t(st.streamLoadRadius) * 3 / 2, INT32_MAX)));
        uint16_t first = 0;
        for (const StreamRegionOut& r : streamRegions) {
            w.i32(r.bounds.minX);
            w.i32(r.bounds.minZ);
            w.i32(r.bounds.maxX);
            w.i32(r.bounds.maxZ);
            w.u32(r.firstSector);
            w.u32(r.byteSize);
            w.u16(first);
            w.u16(uint16_t(r.objects.size()));
            w.u32(0);
            first = uint16_t(first + r.objects.size());
        }
        for (const StreamRegionOut& r : streamRegions) {
            uint32_t offset = 0;
            for (auto [object, tris] : r.objects) {
                w.u16(object);
                w.u16(tris);
                w.u32(offset);
                offset += uint32_t(tris) * stream::kBytesPerTri;
            }
        }
    }

    fs::path outPath = out;
    if (!options.dryRun) w.save(outPath);
    res.stats.splashpackBytes = w.pos();

    // ---- .geo: each region's triangles back to back, padded to a sector. A
    // scene that does not stream removes it, so a stale one is not shipped.
    {
        const fs::path geoPath = fs::path(outPath).replace_extension(".geo");
        if (!streamRegions.empty()) {
            BinWriter g;
            for (const StreamRegionOut& r : streamRegions) {
                const size_t start = g.pos();
                for (auto [object, tris] : r.objects)
                    for (const PsxTri& t : exporters[object].tris) writeTri(g, exporters[object], t);
                while (g.pos() < start + r.byteSize) g.u8(0);
            }
            if (!options.dryRun) g.save(geoPath);
            st.geoFileBytes = g.pos();
        } else if (!options.dryRun) {
            std::error_code ec;
            fs::remove(geoPath, ec);
        }
    }

    // ---- .vram
    BinWriter v;
    v.u8('V');
    v.u8('R');
    v.u16(uint16_t(vram.atlases.size()));
    v.u16(uint16_t(clutCount + (vram.fogMaskClut4 >= 0) + (vram.fogMaskClut8 >= 0)));
    v.u8(uint8_t(fontSheets.size()));
    v.u8(0);
    for (Atlas& a : vram.atlases) {
        v.u16(uint16_t(a.positionX));
        v.u16(uint16_t(a.positionY));
        v.u16(uint16_t(a.width));
        v.u16(uint16_t(Atlas::kHeight));
        for (uint16_t px : a.pixels) v.u16(px);
        v.align4();
    }
    for (const PsxTexture* t : vram.cluts) {
        v.u16(t->clutPackingX);
        v.u16(t->clutPackingY);
        v.u16(uint16_t(t->palette.size()));
        v.u16(0);
        for (uint16_t c : t->palette) v.u16(c);
        v.align4();
    }
    // Fog masks: entry 0 transparent, every other entry white with STP set.
    for (auto [id, length] : {std::pair{vram.fogMaskClut4, 16}, std::pair{vram.fogMaskClut8, 256}}) {
        if (id < 0) continue;
        v.u16(uint16_t(id & 63));
        v.u16(uint16_t(id >> 6));
        v.u16(uint16_t(length));
        v.u16(0);
        v.u16(0x0000);
        for (int i = 1; i < length; i++) v.u16(0xFFFF);
        v.align4();
    }
    for (size_t i = 0; i < fontSheets.size(); i++) {
        std::vector<uint8_t> px = fontSheets[i].vramBytes();
        v.u8(uint8_t(fontSheets[i].glyphWidth));
        v.u8(uint8_t(fontSheets[i].glyphHeight));
        v.u16(uint16_t(fontVram[i][0]));
        v.u16(uint16_t(fontVram[i][1]));
        v.u16(uint16_t(fontSheets[i].height));
        v.u32(uint32_t(px.size()));
        v.bytes(px.data(), px.size());
        v.align4();
    }
    if (!options.dryRun) v.save(fs::path(outPath).replace_extension(".vram"));
    res.stats.vramFileBytes = v.pos();

    // ---- .spu
    BinWriter s;
    s.u8('S');
    s.u8('A');
    s.u16(uint16_t(audioSources.size()));
    for (size_t i = 0; i < audioSources.size(); i++) {
        const AudioComponent& a = *audioSources[i]->object->audio;
        s.u32(uint32_t(audioData[i].size()));
        s.u16(uint16_t(a.sampleRate));
        s.u8(a.loop ? 1 : 0);
        s.u8(uint8_t((a.reverbSend ? kClipReverbSend : 0) | (st.reverbPreset << kClipReserveShift)));
        for (uint8_t b : audioData[i]) s.u8(b);
        s.align4();
    }
    if (!options.dryRun) s.save(fs::path(outPath).replace_extension(".spu"));
    res.stats.spuFileBytes = s.pos();

    const VramSettings& vs = options.vram;
    st.framebufferBytes = size_t(vs.resolutionX) * size_t(vs.resolutionY) * 2 * (vs.dualBuffering ? 2 : 1);
    for (const Atlas& a : vram.atlases) {
        st.atlasBytes += size_t(a.width) * Atlas::kHeight * 2;
        for (const PsxTexture* t : a.textures)
            st.textures.push_back({t->source, int(t->bitDepth), t->cutout, t->width, t->height, a.positionX + t->packingX,
                                   a.positionY + t->packingY, t->clutPackingX * 16, t->clutPackingY,
                                   t->hasPalette ? int(t->palette.size()) : 0});
    }
    for (const PsxTexture* t : vram.cluts) st.clutBytes += t->palette.size() * 2;
    for (const FontSheet& f : fontSheets) st.fontBytes += f.vramBytes().size();
    st.spuEnd = kSpuStart;
    for (const std::vector<uint8_t>& d : audioData) st.spuEnd = ((st.spuEnd + 15) & ~size_t(15)) + ((d.size() + 15) & ~size_t(15));
    for (const ExpObject& e : exporters) st.triangles += int(e.tris.size());
    if (objectsBindRam(st)) res.warnings.push_back(objectRamWarning(st));
    if (reverbOverflowsSpu(st)) res.warnings.push_back(reverbSpuWarning(st));
    return res;
}

}  // namespace splashpack_detail

}  // namespace splash
