#include "splashpack/baked/stages.hh"

namespace splash {

namespace splashpack_detail {

namespace baked_export {

void writeHeader(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& res = bk.res;
    const auto& gte = bk.gte;
    auto& runtimeLights = bk.runtimeLights;
    auto& exporters = bk.exporters;
    auto& skins = bk.skins;
    auto& canvases = bk.canvases;
    auto& fontSheets = bk.fontSheets;
    auto& backgrounds = bk.backgrounds;
    auto& vram = bk.vram;
    auto& luaFiles = bk.luaFiles;
    const auto& triggers = bk.triggers;
    auto& interactables = bk.interactables;
    auto& audioSources = bk.audioSources;
    auto& agents = bk.agents;
    auto& playerPos = bk.playerPos;
    auto& playerRot = bk.playerRot;
    auto& playerHeight = bk.playerHeight;
    auto& playerRadius = bk.playerRadius;
    auto& moveSpeed = bk.moveSpeed;
    auto& sprintSpeed = bk.sprintSpeed;
    auto& jumpHeight = bk.jumpHeight;
    auto& gravity = bk.gravity;
    auto& bvh = bk.bvh;
    auto& rooms = bk.rooms;
    auto& luaIndex = bk.luaIndex;
    const auto& clutCount = bk.clutCount;
    auto& colliderCount = bk.colliderCount;
    auto& nav = bk.nav;
    const auto& hasShadows = bk.hasShadows;
    const auto& hasShine = bk.hasShine;
    const auto& hasParticles = bk.hasParticles;
    auto& w = bk.w;
    auto& hasLights = bk.hasLights;
    auto& nameTableOffsetPos = bk.nameTableOffsetPos;
    auto& audioTableOffsetPos = bk.audioTableOffsetPos;
    auto& cutsceneTableOffsetPos = bk.cutsceneTableOffsetPos;
    auto& uiTableOffsetPos = bk.uiTableOffsetPos;
    auto& animationTableOffsetPos = bk.animationTableOffsetPos;
    auto& skinTableOffsetPos = bk.skinTableOffsetPos;
    auto& memcardTableOffsetPos = bk.memcardTableOffsetPos;
    auto& streamTableOffsetPos = bk.streamTableOffsetPos;
    auto& spriteTableOffsetPos = bk.spriteTableOffsetPos;
    auto& spriteAnimCount = bk.spriteAnimCount;
    auto& tilemapTableOffsetPos = bk.tilemapTableOffsetPos;
    auto& lightTableOffsetPos = bk.lightTableOffsetPos;
    auto& shadowTableOffsetPos = bk.shadowTableOffsetPos;
    auto& backgroundTableOffsetPos = bk.backgroundTableOffsetPos;
    auto& shineTableOffsetPos = bk.shineTableOffsetPos;
    auto& particleTableOffsetPos = bk.particleTableOffsetPos;
    ExportStats& st = res.stats;
    // ---- header (156 bytes, v27; 160 bytes, v28, with shadows; 164 bytes,
    // v29, with baked backgrounds; 168 bytes, v30, with shine; v31, the v30
    // header, only when a skin has more than 16 clips, which a pre-v31
    // psxsplash would cut off and then misread the skin after; 172 bytes, v32,
    // with particle emitters, which also covers a skin's 17..32 clips). A
    // scene with none of them exports exactly as before shadows existed.
    hasLights = !runtimeLights.empty();
    const bool manySkinClips = std::any_of(
        skins.begin(), skins.end(), [](const SkinOut& so) { return so.clips.size() > size_t(kSkinMaxClipsV28); });
    // v30's header (the shadow, background and shine words) is under v31 and v32 too.
    // v33 adds turn speed, sprint mode and the stick threshold (4 bytes at 172);
    // written only when one is not the engine default, so a default scene packs as before.
    const int turnRaw = int(std::clamp(std::lround(bk.turnSpeed / 180.f * 4096.f / 30.f), 0L, 65535L));
    const int threshRaw = int(std::clamp(std::lround(bk.stickThreshold * 127.f), 1L, 127L));
    const int sprintByte = bk.sprintToggle ? 1 : 0;
    // v34 changes no layout: v33's header, and Tri flag 0x10 with a blend mode
    // in the two bits above it, which an older psxsplash would draw opaque.
    const bool v34 = std::any_of(exporters.begin(), exporters.end(), [](const ExpObject& e) {
        return std::any_of(e.tris.begin(), e.tris.end(), [](const PsxTri& t) { return t.blend != Blend::Opaque; });
    });
    // v35 adds the spawn pool table offset (4 bytes at 176).
    // v36 adds the terrain table offset (4 bytes at 180).
    // v37 changes no layout: some meshes are compact (compactmesh.hh).
    // v38 adds the offset of the table of levels of detail (4 bytes at 184).
    bk.hasLods = std::any_of(exporters.begin(), exporters.end(),
                             [](const ExpObject& e) { return !e.mc->lods.empty() || hideFrom(e) > 0; });
    // v39 adds the offset of the table of sounds the scene starts with (4 bytes at 188).
    // v40 adds the offset of the table of platforms that move (4 bytes at 192).
    const bool v40 = !bk.movingPlatforms.empty();
    const bool v39 = v40 || !bk.startSounds.empty();
    const bool v38 = v39 || bk.hasLods;
    const bool v37 = st.compactMeshes > 0;
    const bool v36 = v38 || v37 || bk.hasHeightmaps;
    const bool v35 = v36 || !bk.pools.empty();
    const bool v33 = v35 || v34 || turnRaw != 80 || sprintByte != 0 || threshRaw != 64;
    const bool v30Header = hasShine || manySkinClips || hasParticles || v33;
    // What the pack's tables need of the engine; the scripts are in there already.
    if (!scene.cutscenes.empty() || !scene.animations.empty()) st.features |= kFeatureCutscene;
    if (!skins.empty()) st.features |= kFeatureSkin;
    if (!scene.spriteSheets.empty() || scene.tilemap) st.features |= kFeatureSprites;
    if (hasParticles) st.features |= kFeatureParticles | kFeatureSprites;
    if (hasShadows) st.features |= kFeatureShadows;
    if (bk.hasHeightmaps) st.features |= kFeatureTerrain;
    w.u8('S');
    w.u8('P');
    w.u16(v40                    ? 40
          : v39                  ? 39
          : v38                  ? 38
          : v37                  ? kCompactMeshVersion
          : v36                  ? 36
          : v35                  ? 35
          : v34                  ? 34
          : v33                  ? 33
          : hasParticles         ? particles::kSplashpackVersion
          : manySkinClips        ? 31
          : hasShine             ? 30
          : !backgrounds.empty() ? 29
          : hasShadows           ? 28
                                 : 27);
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
    res.stats.gteScaling = gte;
    res.stats.playerHeightPsx = toPsxCoord(playerHeight, gte);
    w.i16(scene.settings.script.empty() ? int16_t(-1) : luaIndex(scene.settings.script));
    w.u16(uint16_t(std::min<size_t>(bvh.nodes.size(), 65535)));
    res.stats.bvhTriangleRefs = uint32_t(std::min<size_t>(bvh.refs.size(), 65535));
    w.u16(uint16_t(res.stats.bvhTriangleRefs));
    const PackSpeed move = packSpeed(moveSpeed, gte), sprint = packSpeed(sprintSpeed, gte);
    w.u8(uint8_t(scene.settings.sceneType));
    w.u8(uint8_t((move.sixteenths & 15) | (sprint.sixteenths & 15) << 4));  // was the high byte of the scene type
    w.u16(uint16_t(triggers.size()));
    w.u16(0);  // world collision mesh count (removed)
    // The starting projection H, 0 = the engine's 120 (was worldCollisionTriCount).
    w.u16(scene.settings.projectionH == kSceneDefaultH ? 0 : uint16_t(scene.settings.projectionH));
    w.u16(uint16_t(nav.regions.size()));
    w.u16(uint16_t(nav.portals.size()));
    {
        w.u16(move.whole);
        w.u16(sprint.whole);
        float jumpVel = float(std::sqrt(double(2.f * gravity * jumpHeight))) / gte;
        w.u16(uint16_t(clampv(roundToInt(jumpVel * 4096.f), 0, 65535)));
        float grav = gravity / gte;
        w.u16(uint16_t(clampv(roundToInt(grav * 4096.f), 0, 65535)));
        w.u16(uint16_t(toPsxCoord(playerRadius, gte)));
        w.u16(uint16_t(std::max(vram.fogMaskClut4, 0)));  // was padding: 0 = no 4bpp fog mask
    }
    nameTableOffsetPos = w.pos();
    w.u32(0);
    w.u16(uint16_t(audioSources.size()));
    w.u16(uint16_t(std::max(vram.fogMaskClut8, 0)));  // was padding: 0 = no 8bpp fog mask
    audioTableOffsetPos = w.pos();
    w.u32(0);
    const FogSettings& fog = scene.settings.fog;
    w.u8(fog.enabled ? 1 : 0);
    for (float c : fog.color) w.u8(uint8_t(clampv(roundToInt(c * 255.f), 0, 255)));
    w.u8(uint8_t(clampv(fog.density, 1, 10)));
    w.u8(uint8_t((scene.settings.edgeFade ? kRenderFlagEdgeFade : 0) |
                 ((scene.settings.reverb << kRenderFlagReverbShift) & kRenderFlagReverbMask) |
                 (scene.settings.cdReverb ? kRenderFlagCdReverb : 0)));  // render flags, was padding
    w.u16(uint16_t(rooms.rooms.size()));                                 // real rooms + the catch-all, or 0
    w.u16(uint16_t(rooms.portals.size()));
    w.u16(uint16_t(rooms.refs.size()));
    w.u16(uint16_t(scene.cutscenes.size()));
    w.u16(uint16_t(rooms.cells.size()));
    cutsceneTableOffsetPos = w.pos();
    w.u32(0);
    w.u16(uint16_t(canvases.size()));
    w.u8(uint8_t(fontSheets.size()));
    w.u8(uint8_t(scene.settings.videoMode));  // was padding: 0 = 320x240
    uiTableOffsetPos = w.pos();
    w.u32(0);
    w.u32(0);  // unused features (kHeaderUnusedFeatures): exportBuild knows them once all scenes are written
    w.u16(uint16_t(scene.animations.size()));
    w.u16(uint16_t(rooms.portalRefs.size()));
    animationTableOffsetPos = w.pos();
    w.u32(0);
    w.u16(uint16_t(skins.size()));
    w.u16(uint16_t(agents.size()));
    skinTableOffsetPos = w.pos();
    w.u32(0);
    memcardTableOffsetPos = w.pos();
    w.u32(0);
    streamTableOffsetPos = w.pos();
    w.u32(0);
    spriteTableOffsetPos = w.pos();
    w.u32(0);  // sprite table offset, patched when the scene has sheets
    for (const SpriteSheet& s : scene.spriteSheets) spriteAnimCount += s.anims.size();
    w.u16(uint16_t(scene.spriteSheets.size()));
    w.u16(uint16_t(spriteAnimCount));
    w.u32(hashSceneId(scene.settings.networkId));
    tilemapTableOffsetPos = w.pos();
    w.u32(0);  // tilemap table offset, patched when the scene has a tilemap
    lightTableOffsetPos = w.pos();
    w.u32(0);
    w.u32(st.orderingTableSize);
    w.u32(st.bumpAllocatorSize);
    // v28+: the shadow table at byte 156, left 0 in a v29 pack without shadows.
    if (hasShadows || !backgrounds.empty() || v30Header) {
        shadowTableOffsetPos = w.pos();
        w.u32(0);  // patched when the scene has shadows
    }
    // v29: the baked background table at byte 160.
    if (!backgrounds.empty() || v30Header) {
        backgroundTableOffsetPos = w.pos();
        w.u32(0);  // patched when the scene has baked backgrounds
    }
    // v30+: the shine table at byte 164, left 0 in a v31 or v32 pack without shine.
    if (v30Header) {
        shineTableOffsetPos = w.pos();
        w.u32(0);  // patched when the scene has shine
    }
    // v32: the particle emitter table at byte 168.
    if (hasParticles || v33) {
        particleTableOffsetPos = w.pos();
        w.u32(0);
    }
    // v33: turn speed (fp12 pi-units per frame), sprint mode, stick threshold.
    if (v33) {
        w.u16(uint16_t(turnRaw));
        w.u8(uint8_t(sprintByte));
        w.u8(uint8_t(threshRaw));
    }
    if (v35) {
        bk.spawnPoolTableOffsetPos = w.pos();
        w.u32(0);
    }
    if (v36) {
        bk.terrainTableOffsetPos = w.pos();
        w.u32(0);
    }
    if (v38) {
        bk.lodTableOffsetPos = w.pos();
        w.u32(0);
    }
    if (v39) {
        bk.startSoundTableOffsetPos = w.pos();
        w.u32(0);
    }
    if (v40) {
        bk.movingPlatformTableOffsetPos = w.pos();
        w.u32(0);
    }
}

void writeLuaMetadata(BakedExport& bk) {
    auto& luaData = bk.luaData;
    auto& w = bk.w;
    auto& luaOffsetPos = bk.luaOffsetPos;
    // ---- Lua metadata
    for (const std::string& d : luaData) {
        luaOffsetPos.push_back(w.pos());
        w.u32(0);
        w.u32(uint32_t(d.size()));
    }
}

void writeGameObjects(BakedExport& bk) {
    const auto& gte = bk.gte;
    auto& exporters = bk.exporters;
    auto& interactables = bk.interactables;
    auto& streamed = bk.streamed;
    auto& luaIndex = bk.luaIndex;
    auto& w = bk.w;
    auto& hasLights = bk.hasLights;
    auto& meshOffsetPos = bk.meshOffsetPos;
    // ---- game objects (92 bytes)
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
        w.u32((e.obj->loadsActive() ? 1u : 0u) | (e.obj->skin ? 0x10u : 0u) |
              (e.obj->mesh && e.obj->mesh->hidden ? 0x40u : 0u) | (hasLights && e.dynamicLit ? 0x10000u : 0u) |
              (hasLights && e.dynamicLitSmooth ? 0x20000u : 0u) | (uint32_t(facingOf(*e.obj)) << 18) |
              (bk.compact[oi] ? kCompactMeshFlag : 0u));
        {
            auto it = std::find_if(interactables.begin(), interactables.end(),
                                   [&](const FlatObject* fo) { return fo->object == e.obj; });
            w.u16(it == interactables.end() ? 0xFFFF : uint16_t(it - interactables.begin()));
        }
        w.u16(0);  // uv offset (legacy)
        w.u32(0);  // event mask
        const auto [toWorld, bounds] = drawnBounds(e);
        writeWorldAabb(w, toWorld, bounds, gte);
    }
}

void writeColliders(BakedExport& bk) {
    const auto& gte = bk.gte;
    auto& exporters = bk.exporters;
    auto& w = bk.w;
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
    // ---- the sides of platforms that move
    for (const BakedExport::MovingPlatform& p : bk.movingPlatforms) {
        if (!p.hasSides) continue;
        writeWorldBox(w, p.sides.min(), p.sides.max(), gte);
        w.u8(1);
        w.u8(0xFF);
        w.u16(bk.exporterOf(p.object));
        w.u32(0);
    }
    // ---- and hit boxes, records of the same table with collisionType 0,
    // which an engine without them reads as colliders that do nothing
    for (size_t i = 0; i < exporters.size(); i++) {
        ExpObject& e = exporters[i];
        if (!e.obj->hitBox) continue;
        Vec3 mn, mx;
        hitBoxWorldBox(*e.flat, &mn, &mx);
        writeWorldBox(w, mn, mx, gte);
        w.u8(0);
        w.u8(e.obj->hitBox->groups);
        w.u16(uint16_t(i));
        w.u8(e.obj->hitBox->hits);
        w.u8(uint8_t(e.obj->hitBox->shape));
        w.u16(0);
    }
}

void writeTriggerBoxes(BakedExport& bk) {
    const auto& gte = bk.gte;
    auto& exporters = bk.exporters;
    const auto& triggers = bk.triggers;
    auto& streamed = bk.streamed;
    auto& luaIndex = bk.luaIndex;
    auto& w = bk.w;
    // ---- trigger boxes (32 bytes): world AABB of the transformed box
    for (const FlatObject* fo : triggers) {
        const TriggerComponent& t = *fo->object->trigger;
        Vec3 mn, mx;
        triggerWorldBox(*fo, &mn, &mx);
        writeWorldBox(w, mn, mx, gte);
        w.i16(t.lua.empty() ? int16_t(-1) : luaIndex(t.lua));
        w.u8(uint8_t(t.reverb));  // reverbPreset (was padding): 0 = not a reverb zone
        w.u8(uint8_t(t.shape));   // was padding: an engine without shapes tests the bounds
        // The game object the box moves with, index + 1; 0 = fixed in the world
        // (no game object, as with a bare trigger, or a streamed one, which
        // never moves). The bounds stay in world space.
        auto ex =
            std::find_if(exporters.begin(), exporters.end(), [&](const ExpObject& e) { return e.obj == fo->object; });
        const bool follows = ex != exporters.end() && !streamed[size_t(ex - exporters.begin())];
        w.u16(follows ? uint16_t(ex - exporters.begin() + 1) : 0);
        w.u16(0);
    }
}

void writeBvh(BakedExport& bk) {
    const auto& gte = bk.gte;
    auto& bvh = bk.bvh;
    auto& w = bk.w;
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
}

void writeInteractables(BakedExport& bk) {
    const auto& gte = bk.gte;
    auto& exporters = bk.exporters;
    auto& interactables = bk.interactables;
    auto& w = bk.w;
    // ---- interactables (32 bytes)
    w.align4();
    for (const FlatObject* fo : interactables) {
        const InteractableComponent& it = *fo->object->interactable;
        // 2.4.0 needs a PSXObjectExporter on the same object; without a mesh
        // here the index is 0xFFFF.
        auto ex =
            std::find_if(exporters.begin(), exporters.end(), [&](const ExpObject& e) { return e.obj == fo->object; });
        w.i32(toWorldFixed12(it.radius * it.radius / (gte * gte)));
        w.u8(uint8_t(it.button));
        w.u8(uint8_t((it.repeatable ? 1 : 0) | (it.showPrompt ? 2 : 0) | (it.lineOfSight ? 4 : 0) |
                     (it.box ? 0x40 : 0)));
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
}

void writeAgents(BakedExport& bk) {
    auto& res = bk.res;
    const auto& gte = bk.gte;
    auto& flat = bk.flat;
    auto& exporters = bk.exporters;
    auto& agents = bk.agents;
    auto& w = bk.w;
    ExportStats& st = res.stats;
    // ---- agents (28 bytes each, right after the interactables), then every
    // agent's waypoints in the same order
    {
        std::vector<AgentRecord> recs;
        for (const FlatObject* fo : agents) {
            auto ex = std::find_if(exporters.begin(), exporters.end(),
                                   [&](const ExpObject& e) { return e.obj == fo->object; });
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
}

void writeNavAndRooms(BakedExport& bk) {
    auto& res = bk.res;
    const auto& gte = bk.gte;
    auto& rooms = bk.rooms;
    auto& nav = bk.nav;
    auto& w = bk.w;
    ExportStats& st = res.stats;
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
}

void writeAtlasAndClutTables(BakedExport& bk) {
    auto& vram = bk.vram;
    auto& w = bk.w;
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
}

void writeLuaData(BakedExport& bk) {
    auto& luaData = bk.luaData;
    auto& w = bk.w;
    auto& luaOffsetPos = bk.luaOffsetPos;
    // ---- Lua data
    for (size_t i = 0; i < luaData.size(); i++) {
        w.align4();
        w.patchU32(luaOffsetPos[i], uint32_t(w.pos()));
        w.bytes(luaData[i]);
    }
}

}  // namespace baked_export

}  // namespace splashpack_detail

}  // namespace splash
