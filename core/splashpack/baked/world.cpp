#include "splashpack/baked/stages.hh"
#include "timelineevents.hh"
#include "triggernames.hh"

namespace splash {

namespace splashpack_detail {

namespace baked_export {

std::optional<ExportResult> loadScriptsAndAudio(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& root = bk.root;
    auto& gen = bk.gen;
    auto& options = bk.options;
    auto& res = bk.res;
    auto& flat = bk.flat;
    auto& exporters = bk.exporters;
    auto& skins = bk.skins;
    auto& luaFiles = bk.luaFiles;
    auto& triggers = bk.triggers;
    auto& interactables = bk.interactables;
    auto& audioSources = bk.audioSources;
    auto& agents = bk.agents;
    auto& audioData = bk.audioData;
    auto& luaData = bk.luaData;
    auto& luaSources = bk.luaSources;
    // Lua files: object scripts in object order, then the scene script.
    auto addLua = [&](const std::string& p) {
        if (!p.empty() && std::find(luaFiles.begin(), luaFiles.end(), p) == luaFiles.end()) luaFiles.push_back(p);
    };
    if (gen && !gen->strings.empty()) addLua(gen->strings);
    if (gen && !gen->events.empty()) addLua(gen->events);
    // Trigger boxes and interactables: active objects only (FindObjectsByType
    // skips inactive ones), in canonical order. The trigger order is the
    // index the scripts get, which the inspector shows: exportedTriggers.
    triggers = exportedTriggers(flat);
    for (const FlatObject& fo : flat) {
        if (!fo.activeInHierarchy || !fo.object->active) continue;
        if (fo.object->interactable) interactables.push_back(&fo);
        if (fo.object->agent) {
            agents.push_back(&fo);
            res.stats.features |= kFeatureAgents;
            // The skin's clips as baked above, for the plays-once warning.
            std::vector<AgentClipLoop> loaded;
            for (const SkinOut& so : skins)
                if (exporters[so.exporter].obj == fo.object)
                    for (const BakedClip& c : so.clips) loaded.push_back({c.name, c.loop});
            for (std::string& wmsg : agentWarnings(*fo.object, loaded)) res.warnings.push_back(std::move(wmsg));
        }
        if (fo.object->audio) audioSources.push_back(&fo);
    }
    // Audio clips: SPU-ADPCM, laid out as core/audio.hh's encodeSpuAdpcm writes it.
    for (const FlatObject* fo : audioSources) {
        const AudioComponent& a = *fo->object->audio;
        const float most = maxSoundDistance(scene.settings.gteScaling);
        // An untouched Far is cut to that at a small scaling.
        const AudioComponent untouched;
        if (a.farDistance > most &&
            (a.farDistance != untouched.farDistance || a.nearDistance != untouched.nearDistance))
            res.errors.push_back("object '" + fo->object->name + "': its sound is heard up to " +
                                 std::to_string(std::lround(a.farDistance)) +
                                 " m, at this GTE scaling Far can be at most " + std::to_string(int(most)) + " m");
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
        if (a.playOnStart && data.empty())
            res.warnings.push_back("object '" + fo->object->name +
                                   "': Play on start is on, but it has no clip to play");
        else if (a.playOnStart && fo->object->spawnPool > 0)
            res.warnings.push_back("object '" + fo->object->name +
                                   "': a spawn pool's copies are off when the scene starts, so Play on start does "
                                   "nothing; play the sound in onEnable with Audio.PlayAt");
        else if (a.playOnStart)
            bk.startSounds.push_back(audioData.size());
        audioData.push_back(std::move(data));
    }
    for (ExpObject& e : exporters)
        if (e.obj->script) addLua(e.obj->script->lua);
    addLua(scene.settings.script);
    for (const FlatObject* t : triggers) addLua(t->object->trigger->lua);
    // The paths' library: loaded at boot like every Lua file, on no object.
    if (gen && !gen->library.empty()) addLua(gen->library);
    // A script's Lua, by its path.
    std::string boxes;  // the Trigger boxes' names (core/triggernames.hh)
    auto source = [&](const std::string& p) {
        if (p == kTriggerBoxesPath) return boxes;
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
        return src;
    };
    // The names cost Lua heap, so only a scene whose scripts use them has them.
    // Loaded first: every script sees _G.TriggerBoxes when it runs.
    const bool namesBoxes = std::any_of(luaFiles.begin(), luaFiles.end(), [&](const std::string& p) {
        try {
            return !tableRefs(source(p), "TriggerBoxes").empty();
        } catch (const std::exception&) {
            return false;  // reported below
        }
    });
    if (namesBoxes) {
        boxes = triggerBoxesLua(triggers);
        luaFiles.insert(luaFiles.begin(), kTriggerBoxesPath);
    }
    std::vector<std::string> sheetNames;
    for (const SpriteSheet& sh : scene.spriteSheets) sheetNames.push_back(sh.name);
    for (const std::string& p : luaFiles) {
        try {
            std::string src = source(p);
            // The bundled engines have no Lua compiler: text loaded at run time fails there.
            std::string runtime = runtimeLuaWarning(p, runtimeLuaUses(src));
            if (!runtime.empty()) res.warnings.push_back(std::move(runtime));
            // The first save or load makes psxsplash allocate its card buffer (budget.hh).
            if (res.stats.memCardUse.empty())
                for (const MemCardUse& u : memCardUses(src)) {
                    res.stats.memCardUse = p + " line " + std::to_string(u.line) + ": " + u.call;
                    break;
                }
            if (res.stats.musicPlay.empty())
                for (const TableRef& m : tableRefs(src, "Music")) {
                    if (m.name != "Play") continue;
                    res.stats.musicPlay = p + " line " + std::to_string(m.line);
                    break;
                }
            // A literal sheet name the scene does not have: magenta or -1 on the console.
            for (std::string& w : spriteSheetRefWarnings(p, spriteSheetRefs(src), sheetNames))
                res.warnings.push_back(std::move(w));
            if (p != kTriggerBoxesPath)
                for (std::string& w : triggerBoxRefWarnings(p, tableRefs(src, "TriggerBoxes"), triggers))
                    res.warnings.push_back(std::move(w));
            if (p != kTimelineEventsPath)
                for (std::string& w :
                     timelineEventRefWarnings(p, tableRefs(src, "TimelineEvents"), scene.timelineEvents))
                    res.warnings.push_back(std::move(w));
            res.stats.features |= luaFeatures(src);
            luaSources.push_back(src);
            if (options.luaBytecode) {
                // A path's host runs its own script first, on the same lines,
                // so its breakpoints are set on that file's name.
                const std::string chunk = gen && p == gen->host && !gen->hostUser.empty() ? gen->hostUser : p;
                bool decimals = false;
                std::vector<uint8_t> bc = compileLua(src, chunk, options.luaDebugInfo, &decimals);
                if (decimals && res.stats.luaDecimals.empty()) res.stats.luaDecimals = p;
                src.assign(bc.begin(), bc.end());
            }
            luaData.push_back(std::move(src));
        } catch (const std::exception& ex) {
            res.errors.push_back(ex.what());
        }
    }
    if (!res.ok()) return res;
    return std::nullopt;
}

std::optional<ExportResult> findPlayer(BakedExport& bk) {
    auto& res = bk.res;
    auto& flat = bk.flat;
    auto& exporters = bk.exporters;
    auto& playerObj = bk.playerObj;
    auto& navObj = bk.navObj;
    auto& navSpawn = bk.navSpawn;
    auto& playerPos = bk.playerPos;
    auto& playerRot = bk.playerRot;
    auto& playerHeight = bk.playerHeight;
    auto& playerRadius = bk.playerRadius;
    auto& moveSpeed = bk.moveSpeed;
    auto& sprintSpeed = bk.sprintSpeed;
    auto& turnSpeed = bk.turnSpeed;
    auto& sprintToggle = bk.sprintToggle;
    auto& stickThreshold = bk.stickThreshold;
    auto& jumpHeight = bk.jumpHeight;
    auto& gravity = bk.gravity;
    // PSXSceneExporter: the first active PSXPlayer and PSXNavigationSettings
    // (FindObjectsByType skips inactive objects), in canonical order.
    for (const FlatObject& fo : flat) {
        if (!fo.activeInHierarchy || !fo.object->active) continue;
        if (fo.object->player && !playerObj) playerObj = &fo;
        if (fo.object->navigation && !navObj) navObj = &fo;
    }
    if (navObj) {
        navSpawn = navObj->worldPosition;
        const std::string& anchor = navObj->object->navigation->spawnAnchor;
        if (!anchor.empty()) {
            auto it =
                std::find_if(flat.begin(), flat.end(), [&](const FlatObject& fo) { return fo.object->name == anchor; });
            if (it == flat.end()) {
                res.errors.push_back(navObj->object->name + ": spawnAnchor '" + anchor + "' not found");
                return res;
            }
            navSpawn = it->worldPosition;
        }
    }
    if (playerObj) {
        const PlayerComponent& pc = *playerObj->object->player;
        playerPos = findCamPoint(playerObj->worldPosition, pc.playerHeight, exporters);
        playerRot = playerObj->worldRotation;
        playerHeight = pc.playerHeight;
        playerRadius = pc.playerRadius;
        moveSpeed = pc.moveSpeed;
        sprintSpeed = pc.sprintSpeed;
        turnSpeed = pc.turnSpeed;
        sprintToggle = pc.sprintToggle;
        stickThreshold = pc.stickThreshold;
        jumpHeight = pc.jumpHeight;
        gravity = pc.gravity;
    } else if (navObj) {
        playerPos = navSpawn;
        playerHeight = navObj->object->navigation->agentHeight;
        playerRadius = navObj->object->navigation->agentRadius;
    }
    return std::nullopt;
}

void sizeOrderingTable(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& res = bk.res;
    const auto& gte = bk.gte;
    auto& exporters = bk.exporters;
    auto& playerObj = bk.playerObj;
    auto& navObj = bk.navObj;
    auto& playerPos = bk.playerPos;
    auto& playerHeight = bk.playerHeight;
    // Render buffer sizes go first: with streaming on, the ordering table is
    // the draw distance, which sets how near a region has to be loaded.
    ExportStats& st = res.stats;
    // Where the camera can be: the player's camera point, and as high above
    // any floor as the player's eye (plus a jump), and every cutscene camera key.
    std::vector<Vec3> eyes;
    if (playerObj || navObj) eyes.push_back(playerPos);
    const float eyeAbove = playerObj ? playerHeight + std::max(0.f, playerObj->object->player->jumpHeight)
                           : navObj  ? playerHeight
                                     : 0.f;
    st.orderingTableNeed = orderingTableNeed(scene, exporters, gte, eyes, eyeAbove);
    st.orderingTableSize = scene.settings.orderingTableSize > 0
                               ? uint32_t(std::clamp(scene.settings.orderingTableSize, int(kOtMin), int(kOtMax)))
                               : st.orderingTableNeed;
}

void planWorldStreaming(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& res = bk.res;
    const auto& gte = bk.gte;
    auto& exporters = bk.exporters;
    auto& interactables = bk.interactables;
    auto& luaSources = bk.luaSources;
    auto& streamed = bk.streamed;
    auto& streamRegions = bk.streamRegions;
    // World streaming: splits exporters, so it runs before anything indexes them.
    streamed.assign(exporters.size(), false);
    if (scene.settings.streamWorld)
        planStreaming(scene, exporters, streamed, streamRegions, luaSources, interactables, gte, res);
}

void buildSceneBvh(BakedExport& bk) {
    auto& res = bk.res;
    auto& exporters = bk.exporters;
    auto& bvh = bk.bvh;
    ExportStats& st = res.stats;
    // BVH over active objects' exported triangles.
    std::vector<BvhInputObject> bvhIn;
    std::deque<std::vector<Vec3>> store;
    for (ExpObject& e : exporters) {
        // Over the exported Tris, which the engine's TriangleRef indexes into.
        // A pool's copies always move before they are seen: the engine draws
        // moved objects without the BVH. So it does objects with levels of
        // detail, of which most triangles are not drawn at any one time.
        const CullPoints cp = cullPoints(e, store);
        BvhInputObject b{e.obj->active && e.obj->spawnPool <= 0 && !hasLods(e), cp.toWorld, cp.points, {}};
        for (size_t i = 0; i < e.triPositions.size(); i++) b.triangles.push_back(int(i));
        bvhIn.push_back(std::move(b));
    }
    bvh = buildBvh(bvhIn);
    if (bvh.refs.size() > 65535)
        res.errors.push_back("the scene has " + std::to_string(bvh.refs.size()) +
                             " triangles that stand still and a splashpack holds 65535: "
                             "turn world streaming on, or split the scene");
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
}

std::optional<ExportResult> buildRoomsAndReverb(BakedExport& bk) {
    auto& scene = bk.scene;
    auto& res = bk.res;
    auto& flat = bk.flat;
    auto& exporters = bk.exporters;
    const auto& triggers = bk.triggers;
    auto& roomObjs = bk.roomObjs;
    auto& rooms = bk.rooms;
    ExportStats& st = res.stats;
    // Rooms and portals, over the same triangles as the BVH.
    roomObjs = collectRoomObjects(flat, res.errors);
    if (!roomObjs.rooms.empty() && scene.settings.streamWorld)
        res.errors.push_back(
            "Rooms and world streaming cannot be used together: remove the Room objects or turn "
            "streaming off");
    if (!res.ok()) return res;
    std::vector<RoomInputObject> roomIn;
    std::deque<std::vector<Vec3>> store;
    for (ExpObject& e : exporters) {
        const CullPoints cp = cullPoints(e, store);
        roomIn.push_back({e.obj->active && e.obj->spawnPool <= 0, cp.toWorld, cp.points});
        if (facingOf(*e.obj) != Facing::None) roomIn.back().stands = e.flat->worldPosition;
    }
    rooms = buildRooms(roomObjs, roomIn, res.errors);
    if (!res.ok()) return res;
    // Reverb: the preset with the largest work area anything in the scene
    // asks for. psxsplash keeps that much free at the top of SPU RAM.
    {
        auto use = [&](int id) {
            if (reverbWorkAreaBytes(id) > st.reverbBytes)
                st.reverbPreset = id, st.reverbBytes = reverbWorkAreaBytes(id);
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
    return std::nullopt;
}

void prepareTableCounts(BakedExport& bk) {
    auto& exporters = bk.exporters;
    auto& vram = bk.vram;
    auto& clutCount = bk.clutCount;
    auto& colliderCount = bk.colliderCount;
    bk.luaIndex = [&luaFiles = bk.luaFiles](const std::string& p) -> int16_t {
        auto it = std::find(luaFiles.begin(), luaFiles.end(), p);
        return it == luaFiles.end() ? int16_t(-1) : int16_t(it - luaFiles.begin());
    };

    clutCount = int(vram.cluts.size());
    int hitBoxes = 0;
    for (ExpObject& e : exporters) {
        if (e.obj->collider && e.obj->collider->kind == ColliderKind::Dynamic) colliderCount++;
        if (e.obj->hitBox) hitBoxes++;
    }
    for (const BakedExport::MovingPlatform& p : bk.movingPlatforms) colliderCount += p.hasSides;
    // What psxsplash sizes the scene's UI and collision blocks by (budget.hh).
    ExportStats& st = bk.res.stats;
    st.colliders = colliderCount;
    if (colliderCount > kEngineColliders)
        bk.res.warnings.push_back("the scene has " + std::to_string(colliderCount) +
                                  " dynamic colliders (spawn pool copies included) and "
                                  "psxsplash holds " +
                                  std::to_string(kEngineColliders) + ": the player walks through the ones after that");
    st.hitBoxes = hitBoxes;
    if (hitBoxes > kEngineHitBoxes)
        bk.res.warnings.push_back("the scene has " + std::to_string(hitBoxes) +
                                  " hit boxes (spawn pool copies included) and psxsplash holds " +
                                  std::to_string(kEngineHitBoxes) +
                                  ": the ones after that, in tree order, touch nothing");
    colliderCount += hitBoxes;  // records of the same table
    st.triggerBoxes = int(bk.triggers.size());
    st.uiCanvases = int(bk.canvases.size());
    st.uiElements = 0;
    for (const UICanvas& cv : bk.canvases) st.uiElements += int(cv.elements.size());
}

}  // namespace baked_export

}  // namespace splashpack_detail

}  // namespace splash
