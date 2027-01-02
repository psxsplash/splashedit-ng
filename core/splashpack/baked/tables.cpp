#include "splashpack/baked/stages.hh"

namespace splash {

namespace splashpack_detail {

namespace baked_export {

void packMeshes(BakedExport& bk) {
    auto& exporters = bk.exporters;
    auto& writeTri = bk.writeTri;
    ExportStats& st = bk.res.stats;
    // ---- mesh data: an array of 52-byte Tri, or a compact mesh. Streamed
    // objects' triangles go to the .geo file, always as Tri.
    // Tri flag 0x2: a paletted cutout texture whose depth has a fog mask CLUT.
    writeTri = [&vram = bk.vram](BinWriter& w, const ExpObject& e, const PsxTri& t) {
        for (const PsxVert& v : t.v) {
            w.i16(v.vx);
            w.i16(v.vy);
            w.i16(v.vz);
        }
        w.i16(t.v[0].nx);
        w.i16(t.v[0].ny);
        w.i16(t.v[0].nz);
        // The spare bytes hold v1's and v2's normals (psxsplash vertexnormal.hh).
        const uint64_t normals12 = t.normals12[0] | uint64_t(t.normals12[1]) << 20;
        for (int i = 0; i < 3; i++) {
            const PsxVert& v = t.v[i];
            w.u8(v.r);
            w.u8(v.g);
            w.u8(v.b);
            w.u8(uint8_t(normals12 >> (8 * i)));
        }
        uint16_t flags = e.mc->uvOffsetMaterial == t.textureIndex && !t.decal ? 1 : 0;
        if (t.shine && e.shineTexture) flags |= 4;
        if (t.blend != Blend::Opaque) flags |= uint16_t(0x10 | (int(t.blend) - 1) << 5);
        // 0x80: some of its texels do not blend (a palette sidecar's choice), so it fogs as an opaque one.
        if (t.blend != Blend::Opaque && t.textureIndex >= 0 &&
            !e.finalTextures[size_t(t.textureIndex)]->semiTransparent)
            flags |= 0x80;
        if (t.textureIndex < 0) {
            for (int i = 0; i < 6; i++) w.u8(0);
            w.u16(uint16_t(normals12 >> 24));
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
            w.u16(uint16_t(normals12 >> 24));
            uint16_t mode = tex->bitDepth == BitDepth::Bpp4 ? 0 : tex->bitDepth == BitDepth::Bpp8 ? 1 : 2;
            uint16_t tpage = uint16_t((tex->texpageX & 0xF) | ((tex->texpageY & 1) << 4) | (mode << 7) | 0x200);
            w.u16(tpage);
            w.u16(tex->clutPackingX);
            w.u16(tex->clutPackingY);
            if (foggedByMask(*tex, vram)) flags |= 2;
            // Tri flag 0x8: a decal piece, drawn kDecalDepthBias buckets in front (psxsplash otdepth.hh).
            if (t.decal) flags |= 8;
            w.u16(flags);
        }
    };
    bk.meshData.resize(exporters.size());
    bk.compact.assign(exporters.size(), 0);
    size_t bytes = 0;
    for (size_t oi = 0; oi < exporters.size(); oi++) {
        if (bk.streamed[oi]) continue;
        BinWriter tris;
        for (const PsxTri& t : exporters[oi].tris) writeTri(tris, exporters[oi], t);
        bk.meshData[oi] = tris.data();
        bytes += bk.meshData[oi].size();
    }
    st.triBytes = st.meshBytes = bytes;
    if (bytes <= kCompactAboveBytes) return;
    for (size_t oi = 0; oi < exporters.size(); oi++) {
        const ExpObject& e = exporters[oi];
        // The skin pass and the shine read the Tri records.
        if (bk.streamed[oi] || e.obj->skin || (e.shine && e.shineTexture)) continue;
        std::vector<uint8_t> small = compactMesh(bk.meshData[oi].data(), e.tris.size(), e.dynamicLit);
        if (small.empty()) continue;
        st.meshBytes -= bk.meshData[oi].size() - small.size();
        st.compactMeshes++;
        bk.meshData[oi] = std::move(small);
        bk.compact[oi] = 1;
    }
}

void writeMeshData(BakedExport& bk) {
    auto& w = bk.w;
    for (size_t oi = 0; oi < bk.meshData.size(); oi++) {
        if (bk.streamed[oi]) continue;
        w.align4();
        w.patchU32(bk.meshOffsetPos[oi], uint32_t(w.pos()));
        w.bytes(bk.meshData[oi].data(), bk.meshData[oi].size());
    }
}

void writeObjectNames(BakedExport& bk) {
    auto& exporters = bk.exporters;
    auto& w = bk.w;
    auto& nameTableOffsetPos = bk.nameTableOffsetPos;
    // ---- object name table
    w.align4();
    w.patchU32(nameTableOffsetPos, uint32_t(w.pos()));
    for (ExpObject& e : exporters) {
        std::string n = truncateUtf16(e.obj->name, 24);
        w.u8(uint8_t(n.size()));
        w.bytes(n);
        w.u8(0);
    }
}

// A clip's near and far distance, unsigned 4.12 in PS1 units. 0, 0 stands for the
// engine's own 82, 492, which are 2 m and 12 m at a GTE scaling of 100.
static std::array<uint16_t, 2> clipDistances(const AudioComponent& a, float gte) {
    const int farRaw = std::clamp(roundToInt(a.farDistance / gte * 4096.0f), 1, 0xffff);
    const int nearRaw = std::min(roundToInt(a.nearDistance / gte * 4096.0f), farRaw - 1);
    if (nearRaw == 82 && farRaw == 492) return {0, 0};
    return {uint16_t(nearRaw), uint16_t(farRaw)};
}

void writeAudioTable(BakedExport& bk) {
    auto& audioSources = bk.audioSources;
    auto& audioData = bk.audioData;
    auto& w = bk.w;
    auto& audioTableOffsetPos = bk.audioTableOffsetPos;
    // ---- audio clip table (16 bytes each, then the names). The ADPCM goes in
    // the .spu file. Names are UTF-8 (2.4.0: ASCII).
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
            for (const uint16_t d : clipDistances(a, bk.gte)) w.u16(d);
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
}

std::optional<ExportResult> writeSequenceTables(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& options = bk.options;
    auto& res = bk.res;
    const auto& gte = bk.gte;
    auto& flat = bk.flat;
    auto& runtimeLights = bk.runtimeLights;
    auto& exporters = bk.exporters;
    auto& skins = bk.skins;
    auto& canvases = bk.canvases;
    auto& audioSources = bk.audioSources;
    auto& w = bk.w;
    auto& cutsceneTableOffsetPos = bk.cutsceneTableOffsetPos;
    auto& animationTableOffsetPos = bk.animationTableOffsetPos;
    if (!scene.cutscenes.empty() || !scene.animations.empty()) {
        std::vector<std::string> objectNames, clipNames;
        for (ExpObject& e : exporters) objectNames.push_back(truncateUtf16(e.obj->name, 24));
        std::set<std::string> offObjectNames;
        for (const FlatObject& fo : flat)
            if (!fo.activeInHierarchy) offObjectNames.insert(truncateUtf16(fo.object->name, 24));
        std::vector<std::string> lightNames;
        for (const RuntimeLight& rl : runtimeLights) lightNames.push_back(rl.flat->object->name);
        // collectParticles ran first: bk.emitters is the particle table in write order.
        std::vector<std::string> particleNames;
        for (const particles::Record& r : bk.emitters) particleNames.push_back(r.name);
        // buildRoomsAndReverb ran first: the real rooms, as Room.SetVisible numbers them.
        const int roomCount = int(bk.rooms.realRooms());
        for (const FlatObject* fo : audioSources) clipNames.push_back(fo->object->audio->clipName);
        std::vector<SkinTarget> skinTargets;
        for (const SkinOut& so : skins) {
            SkinTarget t{exporters[so.exporter].obj->name, {}};
            for (const BakedClip& b : so.clips) t.clips.push_back(b.name);
            skinTargets.push_back(std::move(t));
        }
        // Object rotation tracks with axes left alone or offset keys, worked out from the scene.
        std::deque<std::vector<CutsceneTrack>> baked;
        auto tracksOf = [&](const std::vector<CutsceneTrack>& tracks) -> const std::vector<CutsceneTrack>& {
            std::vector<CutsceneTrack>& out = baked.emplace_back(tracks);
            for (CutsceneTrack& t : out) {
                if (t.type != TrackType::ObjectRotation || (!t.keepAxes && !t.relative)) continue;
                for (const ExpObject& e : exporters)
                    if (e.obj->name == t.target) {
                        const Vec3 r = eulerAngles(e.flat->worldRotation);
                        t = bakeRotationAxes(t, {r.x, r.y, r.z});
                        break;
                    }
            }
            return out;
        };
        std::vector<Sequence> cs, as;
        for (const Cutscene& c : scene.cutscenes)
            cs.push_back({c.name, c.durationFrames, tracksOf(c.tracks), &c.audioEvents, c.skinEvents});
        for (const Animation& a : scene.animations)
            as.push_back({a.name, a.durationFrames, tracksOf(a.tracks), nullptr, a.skinEvents});
        if (!cs.empty())
            writeSequences(w, cutsceneTableOffsetPos, cs, false, objectNames, offObjectNames, clipNames, skinTargets,
                           canvases, lightNames, particleNames, roomCount, scene.timelineEvents, options.vram, gte,
                           res);
        if (res.ok() && !as.empty())
            writeSequences(w, animationTableOffsetPos, as, true, objectNames, offObjectNames, clipNames, skinTargets,
                           canvases, lightNames, particleNames, roomCount, scene.timelineEvents, options.vram, gte,
                           res);
        if (!res.ok()) return res;
    }
    return std::nullopt;
}

void writeSkins(BakedExport& bk) {
    auto& res = bk.res;
    auto& exporters = bk.exporters;
    auto& skins = bk.skins;
    auto& w = bk.w;
    auto& skinTableOffsetPos = bk.skinTableOffsetPos;
    ExportStats& st = res.stats;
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
}

void writeUiAndSprites(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& options = bk.options;
    auto& res = bk.res;
    auto& canvases = bk.canvases;
    auto& uiTextures = bk.uiTextures;
    auto& uiSheets = bk.uiSheets;
    auto& fontSheets = bk.fontSheets;
    auto& fontVram = bk.fontVram;
    auto& fontIndex = bk.fontIndex;
    auto& spriteTextures = bk.spriteTextures;
    auto& w = bk.w;
    auto& uiTableOffsetPos = bk.uiTableOffsetPos;
    const auto& spriteTableOffsetPos = bk.spriteTableOffsetPos;
    auto& spriteAnimCount = bk.spriteAnimCount;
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
            res.stats.spriteSheets.push_back({s.name, int(s.bitDepth), s.cellW, s.cellH, t.width / s.cellW,
                                              t.height / s.cellH, int(s.anims.size())});
        }
    }
}

void writeTilemapTable(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& res = bk.res;
    auto& w = bk.w;
    const auto& tilemapTableOffsetPos = bk.tilemapTableOffsetPos;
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
}

void writeLights(BakedExport& bk) {
    const auto& gte = bk.gte;
    auto& runtimeLights = bk.runtimeLights;
    auto& w = bk.w;
    auto& hasLights = bk.hasLights;
    auto& lightTableOffsetPos = bk.lightTableOffsetPos;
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
}

void writeShadows(BakedExport& bk) {
    const auto& gte = bk.gte;
    auto& shadows = bk.shadows;
    const auto& hasShadows = bk.hasShadows;
    auto& w = bk.w;
    auto& shadowTableOffsetPos = bk.shadowTableOffsetPos;
    // ---- shadows (v28): {u16 count, i8 sun slope X, i8 sun slope Z}, then 8-byte records
    // {u16 object, u8 mode, u8 darkness, u16 size, u16 fade height}
    if (hasShadows) {
        w.align4();
        w.patchU32(shadowTableOffsetPos, uint32_t(w.pos()));
        w.u16(uint16_t(shadows.size()));
        const bool silhouettes = std::any_of(shadows.begin(), shadows.end(),
                                             [](const ShadowOut& so) { return so.mode != shadow::kModeBlob; });
        w.u16(silhouettes ? shadow::sunWord(shadow::sunSlopes(bk.flat)) : uint16_t(0));
        const uint16_t fade = uint16_t(clampv(roundToInt(shadow::kFadeHeight / gte * 4096.f), 1, 65535));
        for (const ShadowOut& so : shadows) {
            w.u16(so.object);
            w.u8(so.mode);
            w.u8(so.darkness);
            w.u16(so.size);
            w.u16(fade);
        }
    }
}

void writeBackgrounds(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& res = bk.res;
    auto& flat = bk.flat;
    auto& exporters = bk.exporters;
    auto& backgrounds = bk.backgrounds;
    const auto& scriptNamed = bk.scriptNamed;
    auto& w = bk.w;
    auto& backgroundTableOffsetPos = bk.backgroundTableOffsetPos;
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
}

void writeShine(BakedExport& bk) {
    auto& exporters = bk.exporters;
    auto& shiny = bk.shiny;
    const auto& hasShine = bk.hasShine;
    auto& w = bk.w;
    auto& shineTableOffsetPos = bk.shineTableOffsetPos;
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
}

void writeLodTable(BakedExport& bk) {
    if (!bk.hasLods) return;
    // ---- levels of detail (v38): {u16 count, u16 0}, then 24-byte records
    // (psxsplash lodmath.hh LodRecord).
    auto& w = bk.w;
    std::map<const Object*, uint16_t> index;
    std::vector<size_t> bases;
    for (size_t i = 0; i < bk.exporters.size(); i++) {
        index[bk.exporters[i].obj] = uint16_t(i);
        if (!bk.exporters[i].mc->lods.empty() || hideFrom(bk.exporters[i]) > 0) bases.push_back(i);
    }
    w.align4();
    w.patchU32(bk.lodTableOffsetPos, uint32_t(w.pos()));
    w.u16(uint16_t(bases.size()));
    w.u16(0);
    const auto distance = [&](float metres) {
        return uint16_t(std::clamp(std::lround(metres / bk.gte * 4096.f), 1L, 0x7fffL));
    };
    for (size_t b : bases) {
        const MeshComponent& mc = *bk.exporters[b].mc;
        const float hide = hideFrom(bk.exporters[b]);
        std::array<uint16_t, 4> objects{uint16_t(b), 0, 0, 0}, distances{};
        size_t n = 1;
        for (const Object& c : bk.exporters[b].obj->children)
            if (isLodVersion(c) && index.count(&c)) {
                distances[n - 1] = distance(mc.lods[size_t(c.mesh->lodLevel) - 1].from);
                objects[n++] = index[&c];
            }
        distances[n - 1] = hide > 0 ? distance(hide) : uint16_t(0);
        for (uint16_t o : objects) w.u16(o);
        w.u8(uint8_t(n));
        w.u8(hide > 0);
        w.u16(0);
        for (uint16_t d : distances) w.u16(d);
        w.u32(0);
    }
}

void writeStartSounds(BakedExport& bk) {
    if (bk.startSounds.empty()) return;
    // ---- sounds the scene starts with (v39): {u16 count, u16 0}, then 20-byte
    // records (psxsplash startsound.hh).
    auto& w = bk.w;
    w.align4();
    w.patchU32(bk.startSoundTableOffsetPos, uint32_t(w.pos()));
    w.u16(uint16_t(bk.startSounds.size()));
    w.u16(0);
    for (const size_t clip : bk.startSounds) {
        const FlatObject& fo = *bk.audioSources[clip];
        const auto ex = std::find_if(bk.exporters.begin(), bk.exporters.end(),
                                     [&](const ExpObject& e) { return e.obj == fo.object; });
        w.u16(uint16_t(clip));
        w.u16(ex == bk.exporters.end() ? 0xFFFF : uint16_t(ex - bk.exporters.begin()));
        w.i32(toWorldFixed12(fo.worldPosition.x / bk.gte));
        w.i32(toWorldFixed12(-fo.worldPosition.y / bk.gte));
        w.i32(toWorldFixed12(fo.worldPosition.z / bk.gte));
        w.u8(uint8_t(std::clamp(fo.object->audio->defaultVolume, 0, 128)));
        for (int i = 0; i < 3; i++) w.u8(0);
    }
}

void writeMovingPlatforms(BakedExport& bk) {
    if (bk.movingPlatforms.empty()) return;
    // ---- platforms that move (v40): {u16 count, u16 0}, then {u16 object,
    // u16 first region, u16 regions, u16 0} (psxsplash movingplatform.hh).
    auto& w = bk.w;
    w.align4();
    w.patchU32(bk.movingPlatformTableOffsetPos, uint32_t(w.pos()));
    w.u16(uint16_t(bk.movingPlatforms.size()));
    w.u16(0);
    for (const BakedExport::MovingPlatform& p : bk.movingPlatforms) {
        const auto ex = std::find_if(bk.exporters.begin(), bk.exporters.end(),
                                     [&](const ExpObject& e) { return e.obj == p.object; });
        w.u16(ex == bk.exporters.end() ? 0xFFFF : uint16_t(ex - bk.exporters.begin()));
        w.u16(uint16_t(p.firstRegion));
        w.u16(uint16_t(p.regionCount));
        w.u16(0);
    }
}

void writeParticleTable(BakedExport& bk) {
    auto& emitters = bk.emitters;
    const auto& hasParticles = bk.hasParticles;
    auto& w = bk.w;
    auto& particleTableOffsetPos = bk.particleTableOffsetPos;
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
}

void writeMemCardRecord(BakedExport& bk) {
    auto& memCard = bk.memCard;
    auto& w = bk.w;
    auto& memcardTableOffsetPos = bk.memcardTableOffsetPos;
    // ---- memory card (v21): one 464-byte record, 0 in the header when off
    if (!memCard.empty()) {
        w.align4();
        w.patchU32(memcardTableOffsetPos, uint32_t(w.pos()));
        w.bytes(memCard.data(), memCard.size());
    }
}

// The spawn pools (v35, psxsplash spawnpool.hh): {u16 count, u16 0}, 8-byte
// records {u16 first object, u16 count, u32 name offset}, then the
// NUL-terminated names the offsets point at.
void writeSpawnPools(BakedExport& bk) {
    auto& w = bk.w;
    if (bk.pools.empty()) return;
    w.align4();
    const size_t start = w.pos();
    w.patchU32(bk.spawnPoolTableOffsetPos, uint32_t(start));
    w.u16(uint16_t(bk.pools.size()));
    w.u16(0);
    std::vector<size_t> namePos;
    for (const PoolOut& p : bk.pools) {
        w.u16(p.first);
        w.u16(p.count);
        namePos.push_back(w.pos());
        w.u32(0);
    }
    for (size_t i = 0; i < bk.pools.size(); i++) {
        w.patchU32(namePos[i], uint32_t(w.pos()));
        w.bytes(bk.pools[i].name);
        w.u8(0);
    }
    bk.res.stats.spawnPoolTableBytes = uint32_t(w.pos() - start);
}

void writeStreamTable(BakedExport& bk) {
    auto& res = bk.res;
    auto& streamRegions = bk.streamRegions;
    auto& w = bk.w;
    auto& streamTableOffsetPos = bk.streamTableOffsetPos;
    ExportStats& st = res.stats;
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
}

}  // namespace baked_export

}  // namespace splashpack_detail

}  // namespace splash
