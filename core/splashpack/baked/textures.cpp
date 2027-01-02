#include "splashpack/baked/stages.hh"
#include "splashpack/templates.hh"

namespace splash {

namespace splashpack_detail {

namespace baked_export {

void prepareCanvases(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& root = bk.root;
    auto& options = bk.options;
    auto& res = bk.res;
    auto& textureStore = bk.textureStore;
    auto& imageFor = bk.imageFor;
    auto& canvases = bk.canvases;
    auto& uiTextures = bk.uiTextures;
    auto& uiSheets = bk.uiSheets;
    auto& fontSheets = bk.fontSheets;
    auto& fontVram = bk.fontVram;
    auto& fontIndex = bk.fontIndex;
    auto& blendedSheet = bk.blendedSheet;
    // UI: image textures (packed after the object textures, as 2.4.0 does),
    // font sheets, and the checks the loader would otherwise fail silently.
    // Elements of a type this build does not know are left out.
    // The loading canvas goes in the loader pack (exportLoaderPack) instead.
    canvases = scene.canvases;
    if (const std::string& lc = scene.settings.loadingCanvas; !lc.empty()) {
        auto it = std::find_if(canvases.begin(), canvases.end(), [&](const UICanvas& c) { return c.name == lc; });
        if (it == canvases.end())
            res.errors.push_back("loading screen: no canvas named '" + lc + "'");
        else
            canvases.erase(it);
    }
    stripUnknownElements(canvases, res);
    uiTextures.resize(canvases.size());
    uiSheets.resize(canvases.size());  // sheet-backed images: the sprite sheet's index, else -1
    prepareUi(scene, canvases, root, options.vram, imageFor, textureStore, uiTextures, uiSheets, true, fontSheets,
              fontVram, fontIndex, res);
    for (size_t ci = 0; ci < canvases.size(); ci++)
        for (const UIElement& e : canvases[ci].elements)
            if (const bool tri = e.type == UIElementType::Triangle;
                e.type == UIElementType::Image || (tri && !(e.texture.empty() && e.sheet.empty())))
                res.stats.uiImages.push_back({canvases[ci].name, e.name, e.sheet, e.cell, tri});
    // A sheet that a blended image or particle shows a cell of gets STP on its texels, as
    // its own Semi-transparent option would: the image shares the sheet's
    // texture, and opaque sprites, tiles and images of it ignore STP.
    blendedSheet.assign(scene.spriteSheets.size(), false);
    for (size_t ci = 0; ci < canvases.size(); ci++)
        for (size_t ei = 0; ei < uiSheets[ci].size() && ei < canvases[ci].elements.size(); ei++)
            if (const int si = uiSheets[ci][ei];
                si >= 0 && size_t(si) < blendedSheet.size() && canvases[ci].elements[ei].blend != UIBlend::Opaque)
                blendedSheet[size_t(si)] = true;
    for (const FlatObject& fo : bk.flat) {
        if (!fo.activeInHierarchy || !fo.object->active || !fo.object->particles) continue;
        if (fo.object->particles->blend == Blend::Opaque) continue;
        for (size_t i = 0; i < scene.spriteSheets.size(); i++)
            if (scene.spriteSheets[i].name == fo.object->particles->sheet) blendedSheet[i] = true;
    }
}

std::optional<ExportResult> convertSpriteSheets(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& res = bk.res;
    auto& textureStore = bk.textureStore;
    auto& imageFor = bk.imageFor;
    auto& blendedSheet = bk.blendedSheet;
    auto& spriteTextures = bk.spriteTextures;
    // Sprite sheets: checked, then each texture converted with cutout on (the
    // engine draws them as sprites over the scene), packed after the UI's.
    spriteTextures.assign(scene.spriteSheets.size(), nullptr);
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
    return std::nullopt;
}

void bakeBackgrounds(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& root = bk.root;
    auto& res = bk.res;
    const auto& gte = bk.gte;
    auto& flat = bk.flat;
    auto& textureStore = bk.textureStore;
    auto& backgrounds = bk.backgrounds;
    auto& scriptNamed = bk.scriptNamed;
    // Baked backgrounds: each Fixed camera with a bake, its image as 256- and
    // 64-wide columns, and its layer tiles (16x16 cells split by depth, see
    // background.hh) packed into cutout sheets, all after the sprites. The
    // bake is checked against the scene as it is now.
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
    scriptNamed = scriptNamedObjects(scene, flat, [&](const std::string& p) -> std::string {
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
            if (without[i] && !with[i])
                keptForScripts.push_back({flat[i].object->name, scriptNamed.at(flat[i].object->name)});
    }
    std::vector<bool> standable;  // per nav region, once a bake wants it
    for (const FlatObject& fo : flat) {
        if (!fo.activeInHierarchy || !fo.object->fixedCamera) continue;
        const FixedCameraComponent& fc = *fo.object->fixedCamera;
        const std::string who = "Fixed camera '" + fo.object->name + "'";
        std::error_code ec;
        if (fc.bake.empty() || !fs::exists(root / fc.bake, ec)) {
            res.warnings.push_back(who + " is not baked" +
                                   (fc.bake.empty() ? std::string() : " (" + fc.bake + " is missing)") +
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
            res.warnings.push_back(who +
                                   ": the scene changed since the bake (a baked object, a light, the fog, the ambient "
                                   "colour or the camera); "
                                   "press Bake again or the background shows the old scene");
        BgOut b;
        b.flat = &fo;
        BgCamera cam = bgCamera(fo, gte);
        cam.h = float(bake.h);
        b.cam = bgEngineCamera(cam, fo.worldRotation);
        b.showAtStart = fc.showAtStart;
        const std::string id = fc.bake + "#";
        const std::vector<uint16_t> palette = quantizeBackground(&px.image, fc.bitDepth);
        auto convert = [&](const Image& img, bool cutout) {
            return palette.empty() ? convertTexture(img, fc.bitDepth, cutout)
                                   : convertTexture(img, fc.bitDepth, cutout, palette);
        };
        const std::vector<BgTileImage> tiles = backgroundTiles(px.image);
        for (size_t i = 0; i < tiles.size(); i++) {
            textureStore.push_back(convert(tiles[i].image, false));
            textureStore.back().source = id + "image" + std::to_string(i);
            b.image.push_back({tiles[i].x, tiles[i].y, tiles[i].image.width, tiles[i].image.height, 0, -1, 0, 0,
                               &textureStore.back()});
        }
        if (!px.tops.empty()) {
            if (standable.empty()) standable = standableRegions(bk.nav, bk.navStarts, bk.mover);
            addTops(&px.depth, px.tops, bgCameraAsEngine(cam, fo.worldRotation), bk.nav, standable,
                    bk.mover.stepHeight);
        } else if (!bake.tops.empty()) {
            res.warnings.push_back(who + ": " + bake.tops +
                                   " is missing, so the tops of tables hide nobody; press Bake again");
        }
        std::vector<BgLayerTile> lt = cutLayerTiles(px.depth, fc.layers, layerSpanSZ(gte));
        ExportStats::BackgroundInfo info;
        info.object = fo.object->name;
        info.layerTiles = int(lt.size());
        info.keptForScripts = keptForScripts;
        if (int(lt.size()) > kBgMaxLayerTiles) {
            // Keep the tiles that cover the most.
            std::stable_sort(lt.begin(), lt.end(),
                             [](const BgLayerTile& a, const BgLayerTile& c) { return a.pixels > c.pixels; });
            info.droppedTiles = int(lt.size()) - kBgMaxLayerTiles;
            lt.resize(size_t(kBgMaxLayerTiles));
            res.warnings.push_back(
                who + ": " + std::to_string(info.layerTiles) + " layer tiles, over the " +
                std::to_string(kBgMaxLayerTiles) + " a background draws; the " + std::to_string(info.droppedTiles) +
                " smallest are left out, so characters show through them. Lower Layers or move the camera.");
        }
        std::vector<BgSheetSpot> spots;
        const std::vector<Image> sheets = layerSheets(px.image, lt, &spots);
        for (size_t i = 0; i < sheets.size(); i++) {
            textureStore.push_back(convert(sheets[i], true));
            textureStore.back().source = id + "layers" + std::to_string(i);
            b.sheets.push_back(&textureStore.back());
        }
        for (size_t i = 0; i < lt.size(); i++)
            b.layers.push_back({lt[i].x, lt[i].y, kBgLayerTile, kBgLayerTile, lt[i].nearSZ, spots[i].sheet, spots[i].u,
                                spots[i].v, b.sheets[size_t(spots[i].sheet)]});
        res.stats.backgroundInfo.push_back(info);
        backgrounds.push_back(std::move(b));
    }
}

void packTextures(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& options = bk.options;
    auto& res = bk.res;
    auto& exporters = bk.exporters;
    auto& uiTextures = bk.uiTextures;
    auto& spriteTextures = bk.spriteTextures;
    auto& backgrounds = bk.backgrounds;
    auto& vram = bk.vram;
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
    // A silhouette shadow is drawn through it too.
    bool fogMask4 = false, fogMask8 = false;
    const bool fades = scene.settings.fog.enabled || scene.settings.edgeFade;
    for (ExpObject& e : exporters) {
        if (!fades && e.mc->shadow != ShadowMode::Silhouette) continue;
        for (const PsxTexture* t : e.textures) {
            if (!t || !t->cutout || !t->hasPalette) continue;
            if (t->bitDepth == BitDepth::Bpp4) fogMask4 = true;
            if (t->bitDepth == BitDepth::Bpp8) fogMask8 = true;
        }
    }
    const size_t errorsBeforePack = res.errors.size();
    vram = packVram(all, options.vram, res.errors, fogMask4, fogMask8);
    if (scene.settings.videoMode == VideoMode::W640x480i && res.errors.size() > errorsBeforePack)
        res.errors.push_back(hiresVramProblem(all));
}

void checkBackgroundVram(BakedExport& bk) {
    auto& res = bk.res;
    auto& backgrounds = bk.backgrounds;
    auto& vram = bk.vram;
    // A texture that did not fit keeps page 0,0 (framebuffer 0), where
    // nothing is ever placed.
    // What a background takes is the 256-row atlases its textures sit in
    // (the packer allocates whole atlases, as --stats counts them) plus its
    // CLUTs, not its texels alone.
    for (size_t bi = 0; bi < backgrounds.size(); bi++) {
        const BgOut& b = backgrounds[bi];
        std::set<const PsxTexture*> mine;
        std::set<std::pair<uint16_t, uint16_t>> cluts;  // the pieces share one
        size_t clutWords = 0, unplaced = 0;
        auto count = [&](const PsxTexture* t) {
            mine.insert(t);
            if (cluts.insert({t->clutPackingX, t->clutPackingY}).second) clutWords += t->palette.size();
            if (t->texpageX == 0 && t->texpageY == 0) unplaced++;
        };
        for (const BgSprite& t : b.image) count(t.tex);
        for (const PsxTexture* t : b.sheets) count(t);
        size_t atlasWords = 0;
        for (const Atlas& a : vram.atlases)
            if (std::any_of(a.textures.begin(), a.textures.end(),
                            [&](const PsxTexture* t) { return mine.count(t) > 0; }))
                atlasWords += size_t(a.width) * Atlas::kHeight;
        const size_t bytes = (atlasWords + clutWords) * 2;
        res.stats.backgroundInfo[bi].vramBytes = int(bytes);
        const std::string who = "Fixed camera '" + b.flat->object->name + "'";
        if (unplaced)
            res.errors.push_back(
                who +
                ": the baked background does not fit in VRAM; set its Bit depth to 8, lower Layers, or free VRAM");
        // Half is as much as 16 bpp atlases can take beside the framebuffers.
        else if (bytes * 2 >= size_t(kVramWidth) * kVramHeight * 2)
            res.warnings.push_back(
                who + ": the baked background takes " + std::to_string((bytes + 1023) / 1024) + " KB, " +
                std::to_string(bytes * 100 / (size_t(kVramWidth) * kVramHeight * 2)) + "% of VRAM" +
                (b.image.front().tex->bitDepth == BitDepth::Bpp16 ? "; Bit depth 8 takes about half" : "") +
                ", and lower Layers fewer tiles");
    }
}

void checkSpriteSheetPages(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& res = bk.res;
    auto& spriteTextures = bk.spriteTextures;
    // psxsplash steps through a sheet's cells with 8-bit texture coordinates
    // from its top-left corner, so the whole grid must sit in one 256x256 page.
    const bool packed = res.ok();  // a texture that did not fit keeps 0,0: no page to check
    for (size_t i = 0; packed && i < spriteTextures.size(); i++) {
        const PsxTexture& t = *spriteTextures[i];
        const std::string e = spriteSheetPageError(scene.spriteSheets[i].name, t.packingX * (16 / int(t.bitDepth)),
                                                   t.packingY, t.width, t.height);
        if (!e.empty()) res.errors.push_back(e);
    }
}

std::optional<ExportResult> buildVramMap(BakedExport& bk) {
    auto& options = bk.options;
    auto& res = bk.res;
    auto& fontSheets = bk.fontSheets;
    auto& fontVram = bk.fontVram;
    auto& fontIndex = bk.fontIndex;
    auto& vram = bk.vram;
    {
        using K = ExportStats::VramKind;
        auto& map = res.stats.vramMap;
        const VramSettings& vs = options.vram;
        const std::string size = "(" + std::to_string(vs.resolutionX) + "x" + std::to_string(vs.resolutionY) + ")";
        if (vs.resolutionY > 256 && !vs.dualBuffering)
            map.push_back(
                {K::Framebuffer, 0, 0, vs.resolutionX, vs.resolutionY, "Framebuffer " + size + ", interlaced"});
        else {
            map.push_back({K::Framebuffer, 0, 0, vs.resolutionX, vs.resolutionY, "Framebuffer 0 " + size});
            if (vs.verticalBuffering)
                map.push_back({K::Framebuffer, 0, 256, vs.resolutionX, vs.resolutionY, "Framebuffer 1 " + size});
            else
                map.push_back(
                    {K::Framebuffer, vs.resolutionX, 0, vs.resolutionX, vs.resolutionY, "Framebuffer 1 " + size});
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
            map.push_back(
                {k, a.positionX, a.positionY, a.width, Atlas::kHeight,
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
            map.push_back(
                {K::Clut, (vram.fogMaskClut4 & 63) * 16, vram.fogMaskClut4 >> 6, 16, 1, "Fog mask CLUT (4 bpp)"});
        if (vram.fogMaskClut8 >= 0)
            map.push_back(
                {K::Clut, (vram.fogMaskClut8 & 63) * 16, vram.fogMaskClut8 >> 6, 256, 1, "Fog mask CLUT (8 bpp)"});
        std::vector<std::string> fontNames(fontSheets.size());
        for (const auto& [name, idx] : fontIndex)
            if (idx >= 1 && size_t(idx) <= fontNames.size()) fontNames[idx - 1] = name;
        for (size_t i = 0; i < fontSheets.size() && i < fontVram.size(); i++) {
            map.push_back(
                {K::Font, fontVram[i][0], fontVram[i][1], 64, fontSheets[i].height, "Font '" + fontNames[i] + "'"});
            if (fontSheets[i].ownClut())
                map.push_back({K::Clut, fontVram[i][0], fontVram[i][1] + fontSheets[i].height, 16, 1,
                               "Font '" + fontNames[i] + "' palette"});
        }
    }
    if (!res.ok()) return res;
    return std::nullopt;
}

void remapTextures(BakedExport& bk) {
    auto& exporters = bk.exporters;
    auto& vram = bk.vram;
    // Remap each object's texture list to the packed (deduplicated) textures.
    std::map<std::string, PsxTexture*> packedBySource;
    auto keyOf = [](const PsxTexture& t) {
        return t.source + "#" + std::to_string(int(t.bitDepth)) + "#" + t.paletteGroup +
               (t.semiTransparent ? "#stp" : "");
    };
    for (Atlas& a : vram.atlases)
        for (PsxTexture* t : a.textures) packedBySource[keyOf(*t)] = t;
    for (ExpObject& e : exporters) {
        std::vector<int> remap(e.textures.size(), -1);
        for (size_t i = 0; i < e.textures.size(); i++) {
            const PsxTexture* t = e.textures[i];
            auto it = packedBySource.find(keyOf(*t));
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
        if (e.heightmap)
            for (HeightmapOut::Layer& l : e.heightmap->layer)
                if (l.texture >= 0) l.texture = remap[size_t(l.texture)];
    }
}

}  // namespace baked_export

}  // namespace splashpack_detail

}  // namespace splash
