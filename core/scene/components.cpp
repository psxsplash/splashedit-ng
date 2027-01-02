#include "scene/internal.hh"

namespace splash::sceneimpl {

json writeMaterial(const Material& mat) {
    json mj;
    mj["texture"] = mat.texture.empty() ? json(nullptr) : json(mat.texture);
    mj["color"] = json::array({mat.color[0], mat.color[1], mat.color[2], mat.color[3]});
    if (mat.bitDepth) mj["bitDepth"] = int(*mat.bitDepth);
    if (!mat.paletteGroup.empty()) mj["paletteGroup"] = mat.paletteGroup;
    if (mat.blend != Blend::Opaque) mj["blend"] = enumTo(mat.blend, kBlends);
    if (!mat.shine.texture.empty())
        mj["shine"] = {{"texture", mat.shine.texture},
                       {"strength", mat.shine.strength},
                       {"blend", mat.shine.blend == ShineBlend::Half ? "half" : "add"}};
    putExtras(mj, mat.extra);
    return mj;
}

json writeMesh(const MeshComponent& m) {
    json mats = json::array();
    for (const Material& mat : m.materials) mats.push_back(writeMaterial(mat));
    json j = {{"type", "mesh"},
              {"mesh", m.mesh},
              {"materials", mats},
              {"bitDepth", int(m.bitDepth)},
              {"vertexColors", enumTo(m.vertexColors, kColorModes)},
              {"flatColor", json::array({m.flatColor[0], m.flatColor[1], m.flatColor[2]})},
              {"smoothNormals", m.smoothNormals},
              {"uvOffsetMaterial", m.uvOffsetMaterial},
              {"dynamicLighting", enumTo(m.dynamicLighting, kDynamicLighting)}};
    // Written only when not the default, so scenes without shadows keep their bytes.
    const MeshComponent def;
    if (m.shadow != def.shadow) j["shadow"] = enumTo(m.shadow, kShadowModes);
    if (m.shadowSize != def.shadowSize) j["shadowSize"] = m.shadowSize;
    if (m.shadowDarkness != def.shadowDarkness) j["shadowDarkness"] = m.shadowDarkness;
    // The painted layer, rrggbb hex per vertex (encodeVertexPaint); only once painted.
    if (!m.paint.empty()) j["paintColors"] = encodeVertexPaint(m.paint);
    if (m.keep3dInFixedCameras) j["keep3dInFixedCameras"] = true;
    if (m.hidden) j["hidden"] = true;
    if (m.facing != Facing::None) j["facing"] = enumTo(m.facing, kFacings);
    if (!m.lods.empty()) {
        json levels = json::array();
        for (const LodLevel& l : m.lods) {
            json lj = {{"mesh", l.mesh}, {"from", l.from}};
            if (l.untextured) lj["untextured"] = true;
            putExtras(lj, l.extra);
            levels.push_back(lj);
        }
        j["lods"] = levels;
    }
    if (m.lodHideFrom > 0) j["lodHideFrom"] = m.lodHideFrom;
    putExtras(j, m.extra);
    return j;
}

json writeSkin(const SkinComponent& sk) {
    json j = {{"type", "skin"}, {"clips", sk.clips}, {"fps", sk.fps}};
    // Only when set, so scenes from before it keep their bytes.
    if (!sk.clipSources.empty()) j["clipSources"] = sk.clipSources;
    putExtras(j, sk.extra);
    return j;
}

json writeCollider(const ColliderComponent& c) {
    json j = {{"type", "collider"}, {"kind", enumTo(c.kind, kColliderKinds)}, {"platform", c.platform}};
    putExtras(j, c.extra);
    return j;
}

json writeScript(const ScriptComponent& sc) {
    json j = {{"type", "script"}, {"lua", sc.lua}};
    putExtras(j, sc.extra);
    return j;
}

json writeLight(const LightComponent& l) {
    json j = {{"type", "light"},
              {"kind", enumTo(l.kind, kLightKinds)},
              {"color", json::array({l.color[0], l.color[1], l.color[2]})},
              {"intensity", l.intensity},
              {"range", l.range},
              {"spotAngle", l.spotAngle},
              {"innerSpotAngle", l.innerSpotAngle},
              {"enabled", l.enabled},
              {"runtime", l.runtime}};
    putExtras(j, l.extra);
    return j;
}

json writePlayer(const PlayerComponent& pc) {
    json j = {{"type", "player"},
              {"playerHeight", pc.playerHeight},
              {"playerRadius", pc.playerRadius},
              {"moveSpeed", pc.moveSpeed},
              {"sprintSpeed", pc.sprintSpeed},
              {"turnSpeed", pc.turnSpeed},
              {"sprintToggle", pc.sprintToggle},
              {"stickThreshold", pc.stickThreshold}};
    writeNav(j, pc.nav);
    j["jumpHeight"] = pc.jumpHeight;
    j["gravity"] = pc.gravity;
    putExtras(j, pc.extra);
    return j;
}

json writeNavigation(const NavigationComponent& nc) {
    json j = {{"type", "navigation"}, {"agentHeight", nc.agentHeight}, {"agentRadius", nc.agentRadius}};
    writeNav(j, nc.nav);
    j["spawnAnchor"] = nc.spawnAnchor.empty() ? json(nullptr) : json(nc.spawnAnchor);
    putExtras(j, nc.extra);
    return j;
}

const char* const kTriggerShapes[3] = {"box", "sphere", "cylinder"};

TriggerShape readShape(const json& c, const std::string& where) {
    if (!c.contains("shape")) return TriggerShape::Box;
    const std::string shape = c["shape"].get<std::string>();
    size_t k = 0;
    while (k < 3 && shape != kTriggerShapes[k]) k++;
    if (k == 3) fail(where + " shape must be box, sphere or cylinder, not '" + shape + "'");
    return TriggerShape(k);
}

const char* const kHitGroupNames[8] = {"A", "B", "C", "D", "E", "F", "G", "player"};

json writeHitBox(const HitBoxComponent& h) {
    json j = {{"type", "hitbox"},
              {"center", vec3(h.center)},
              {"size", vec3(h.size)},
              {"groups", json::array()},
              {"hits", json::array()}};
    for (int i = 0; i < 8; i++) {
        if (i < kHitGroups && (h.groups >> i & 1)) j["groups"].push_back(kHitGroupNames[i]);
        if (h.hits >> i & 1) j["hits"].push_back(kHitGroupNames[i]);
    }
    if (h.shape != TriggerShape::Box) j["shape"] = kTriggerShapes[size_t(h.shape)];
    putExtras(j, h.extra);
    return j;
}

json writeTrigger(const TriggerComponent& t) {
    json j = {{"type", "trigger"}, {"size", vec3(t.size)}, {"lua", t.lua.empty() ? json(nullptr) : json(t.lua)}};
    if (t.shape != TriggerShape::Box) j["shape"] = kTriggerShapes[size_t(t.shape)];
    putReverb(j, t.reverb);
    putExtras(j, t.extra);
    return j;
}

const char* const kRoomStarts[3] = {"portals", "hidden", "always"};

json writeRoom(const RoomComponent& r) {
    json j = {{"type", "room"}, {"size", vec3(r.size)}, {"offset", vec3(r.offset)}};
    putReverb(j, r.reverb);
    if (r.start != RoomStart::Portals) j["start"] = kRoomStarts[size_t(r.start)];
    putExtras(j, r.extra);
    return j;
}

json writeWalkoff(const WalkoffComponent& w) {
    json j = {{"type", "walkoff"}, {"size", vec3(w.size)}};
    putExtras(j, w.extra);
    return j;
}

json writeFixedCamera(const FixedCameraComponent& fc) {
    json j = {{"type", "fixedCamera"},
              {"h", fc.h},
              {"layers", fc.layers},
              {"bitDepth", int(fc.bitDepth)},
              {"showAtStart", fc.showAtStart},
              {"bakeQuality", fc.quality == BakeQuality::Full ? "full" : "ps1"},
              {"bake", fc.bake.empty() ? json(nullptr) : json(fc.bake)}};
    putExtras(j, fc.extra);
    return j;
}

json writePortal(const PortalComponent& p) {
    json j = {{"type", "portal"}, {"roomA", p.roomA}, {"roomB", p.roomB}, {"width", p.width}, {"height", p.height}};
    putExtras(j, p.extra);
    return j;
}

json writeInteractable(const InteractableComponent& it) {
    json j = {{"type", "interactable"},
              {"radius", it.radius},
              {"button", it.button},
              {"repeatable", it.repeatable},
              {"cooldownFrames", it.cooldownFrames},
              {"showPrompt", it.showPrompt},
              {"promptCanvas", it.promptCanvas},
              {"lineOfSight", it.lineOfSight},
              {"facingAngle", it.facingAngle}};
    if (it.box) j["shape"] = "box";
    putExtras(j, it.extra);
    return j;
}

json writeAgent(const AgentComponent& ag) {
    json wps = json::array();
    for (const Vec3& p : ag.waypoints) wps.push_back(vec3(p));
    json clips = json::object();
    for (int i = 0; i < kAgentStates; i++)
        if (ag.stateClips[size_t(i)] >= 0) clips[kAgentStateNames[i]] = ag.stateClips[size_t(i)];
    json j = {{"type", "agent"},
              {"startEnabled", ag.startEnabled},
              {"moveSpeed", ag.moveSpeed},
              {"stopDistance", ag.stopDistance},
              {"vision", ag.vision},
              {"visionRange", ag.visionRange},
              {"fov", ag.fov},
              {"visionRegionDepth", ag.visionRegionDepth},
              {"hearingRange", ag.hearingRange},
              {"alertTimeout", ag.alertTimeout},
              {"waypoints", wps},
              {"stateClips", clips}};
    putExtras(j, ag.extra);
    return j;
}

json writePath(const PathComponent& p) {
    json pts = json::array();
    for (const Vec3& v : p.points) pts.push_back(vec3(v));
    json j = {{"type", "path"},
              {"points", pts},
              {"closed", p.closed},
              {"speed", p.speed},
              {"mode", enumTo(p.mode, kPathModes)},
              {"autostart", p.autostart}};
    putExtras(j, p.extra);
    return j;
}

json writeFollowPath(const FollowPathComponent& f) {
    json j = {{"type", "followPath"},
              {"path", f.path},
              {"speed", f.speed},
              {"startOffset", f.startOffset},
              {"faceAlong", f.faceAlong}};
    putExtras(j, f.extra);
    return j;
}

json writeParticles(const ParticleEmitterComponent& p) {
    json j = {{"type", "particles"},
              {"sheet", p.sheet},
              {"anim", p.anim},
              {"cell", p.cell},
              {"rate", p.rate},
              {"burst", p.burst},
              {"lifetime", p.lifetime},
              {"velocity", vec3(p.velocity)},
              {"spread", vec3(p.spread)},
              {"gravity", p.gravity},
              {"startColor", json::array({p.startColor[0], p.startColor[1], p.startColor[2]})},
              {"endColor", json::array({p.endColor[0], p.endColor[1], p.endColor[2]})},
              {"size", p.size},
              {"maxParticles", p.maxParticles},
              {"loop", p.loop},
              {"autoplay", p.autoplay},
              {"duration", p.duration}};
    if (p.endSize) j["endSize"] = *p.endSize;
    if (p.blend != Blend::Opaque) j["blend"] = enumTo(p.blend, kBlends);
    putExtras(j, p.extra);
    return j;
}

json writeTerrain(const TerrainComponent& t) {
    json j = {
        {"type", "terrain"}, {"data", t.data}, {"sizeX", t.sizeX}, {"sizeZ", t.sizeZ}, {"tileCells", t.tileCells}};
    if (t.detailCells != TerrainComponent{}.detailCells) j["detailCells"] = t.detailCells;
    if (t.asMesh) j["asMesh"] = true;
    putExtras(j, t.extra);
    return j;
}

json writeDecal(const DecalComponent& d) {
    json j = {{"type", "decal"},  {"texture", d.texture.empty() ? json(nullptr) : json(d.texture)},
              {"width", d.width}, {"height", d.height},
              {"depth", d.depth}, {"color", {d.color[0], d.color[1], d.color[2]}}};
    putExtras(j, d.extra);
    return j;
}

json writeAudio(const AudioComponent& a) {
    json j = {{"type", "audio"},
              {"clip", a.clip.empty() ? json(nullptr) : json(a.clip)},
              {"clipName", a.clipName},
              {"sampleRate", a.sampleRate},
              {"loop", a.loop},
              {"defaultVolume", a.defaultVolume},
              {"trimLeadingSilence", a.trimLeadingSilence}};
    if (!a.reverbSend) j["reverbSend"] = false;
    if (a.playOnStart) j["playOnStart"] = true;
    if (a.nearDistance != AudioComponent{}.nearDistance) j["nearDistance"] = a.nearDistance;
    if (a.farDistance != AudioComponent{}.farDistance) j["farDistance"] = a.farDistance;
    putExtras(j, a.extra);
    return j;
}

}  // namespace splash::sceneimpl
