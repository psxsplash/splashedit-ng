#include "scene/internal.hh"

namespace splash::sceneimpl {

Object readObject(const json& j) {
    Object o;
    o.name = j.at("name").get<std::string>();
    o.active = j.value("active", true);
    o.startActive = j.value("startActive", true);
    if (j.contains("spawnPool") && j["spawnPool"].is_object()) {
        const json& sp = j["spawnPool"];
        o.spawnPool = std::max(0, sp.value("count", 0));
        o.spawnPoolName = sp.value("name", std::string());
    }
    if (j.contains("transform")) {
        const json& t = j["transform"];
        if (t.contains("position")) o.transform.position = vec3(t["position"]);
        if (t.contains("rotation")) {
            const json& r = t["rotation"];
            o.transform.rotation = {f(r.at(0)), f(r.at(1)), f(r.at(2)), f(r.at(3))};
        }
        if (t.contains("scale")) o.transform.scale = vec3(t["scale"]);
    }
    for (const json& c : j.value("components", json::array())) {
        std::string type = c.at("type").get<std::string>();
        if (type == "mesh") {
            MeshComponent m;
            m.mesh = c.at("mesh").get<std::string>();
            for (const json& mj : c.value("materials", json::array())) {
                Material mat;
                if (mj.contains("texture") && !mj["texture"].is_null()) mat.texture = mj["texture"].get<std::string>();
                if (mj.contains("color"))
                    for (int i = 0; i < 4; i++) mat.color[i] = f(mj["color"].at(i));
                if (mj.contains("bitDepth")) {
                    int mbd = mj["bitDepth"].get<int>();
                    if (mbd != 4 && mbd != 8 && mbd != 16) fail("material bitDepth must be 4, 8 or 16");
                    mat.bitDepth = BitDepth(mbd);
                }
                if (mj.contains("paletteGroup")) mat.paletteGroup = mj["paletteGroup"].get<std::string>();
                if (mj.contains("blend")) mat.blend = enumFrom(mj["blend"], kBlends);
                if (mj.contains("shine") && mj["shine"].is_object()) {
                    const json& sj = mj["shine"];
                    if (sj.contains("texture") && !sj["texture"].is_null())
                        mat.shine.texture = sj["texture"].get<std::string>();
                    if (sj.contains("strength")) mat.shine.strength = std::clamp(f(sj["strength"]), 0.f, 1.f);
                    const std::string blend = sj.value("blend", "add");
                    if (blend != "add" && blend != "half") fail("shine blend must be add or half");
                    mat.shine.blend = blend == "half" ? ShineBlend::Half : ShineBlend::Add;
                }
                mat.extra = extrasOf(mj, writeMaterial(mat));
                m.materials.push_back(mat);
            }
            int bd = c.value("bitDepth", 8);
            if (bd != 4 && bd != 8 && bd != 16) fail("bitDepth must be 4, 8 or 16");
            m.bitDepth = BitDepth(bd);
            if (c.contains("vertexColors")) m.vertexColors = enumFrom(c["vertexColors"], kColorModes);
            if (c.contains("flatColor"))
                for (int i = 0; i < 3; i++) m.flatColor[i] = c["flatColor"].at(i).get<uint8_t>();
            m.smoothNormals = c.value("smoothNormals", true);
            m.uvOffsetMaterial = c.value("uvOffsetMaterial", 0);
            if (c.contains("dynamicLighting")) m.dynamicLighting = enumFrom(c["dynamicLighting"], kDynamicLighting);
            if (c.contains("shadow")) m.shadow = enumFrom(c["shadow"], kShadowModes);
            m.shadowSize = c.value("shadowSize", m.shadowSize);
            m.shadowDarkness = c.value("shadowDarkness", m.shadowDarkness);
            if (c.contains("paintColors")) {
                std::optional<std::vector<std::array<uint8_t, 3>>> p =
                    decodeVertexPaint(c["paintColors"].get<std::string>());
                if (!p) fail("paintColors must be rrggbb hex digits per vertex");
                m.paint = std::move(*p);
            }
            m.keep3dInFixedCameras = c.value("keep3dInFixedCameras", false);
            m.hidden = c.value("hidden", false);
            if (c.contains("facing")) m.facing = enumFrom(c["facing"], kFacings);
            if (c.contains("lods"))
                for (const json& lj : c["lods"]) {
                    LodLevel l;
                    l.mesh = lj.at("mesh").get<std::string>();
                    l.from = lj.value("from", l.from);
                    l.untextured = lj.value("untextured", false);
                    json known = {{"mesh", nullptr}, {"from", nullptr}, {"untextured", nullptr}};
                    l.extra = extrasOf(lj, known);
                    m.lods.push_back(std::move(l));
                }
            m.lodHideFrom = c.value("lodHideFrom", 0.f);
            {
                // The shadow keys are the mesh's own even when they hold the default;
                // keep3dInFixedCameras, hidden and facing are written only when on, so an explicit off is known too.
                json written = writeMesh(m);
                for (const char* k : {"shadow", "shadowSize", "shadowDarkness", "keep3dInFixedCameras", "hidden",
                                      "facing", "lods", "lodHideFrom"})
                    written[k] = nullptr;
                m.extra = extrasOf(c, written);
            }
            o.mesh = m;
        } else if (type == "collider") {
            ColliderComponent cc;
            if (c.contains("kind")) cc.kind = enumFrom(c["kind"], kColliderKinds);
            cc.platform = c.value("platform", false);
            cc.extra = extrasOf(c, writeCollider(cc));
            o.collider = cc;
        } else if (type == "script") {
            ScriptComponent sc{c.at("lua").get<std::string>(), {}};
            sc.extra = extrasOf(c, writeScript(sc));
            o.script = sc;
        } else if (type == "light") {
            LightComponent l;
            if (c.contains("kind")) l.kind = enumFrom(c["kind"], kLightKinds);
            if (c.contains("color"))
                for (int i = 0; i < 3; i++) l.color[i] = f(c["color"].at(i));
            l.intensity = c.value("intensity", 1.f);
            l.range = c.value("range", 10.f);
            l.spotAngle = c.value("spotAngle", 30.f);
            l.innerSpotAngle = c.value("innerSpotAngle", 0.f);
            l.enabled = c.value("enabled", true);
            l.runtime = c.value("runtime", false);
            if (l.runtime && l.kind != LightKind::Point) fail("only point lights can be runtime lights");
            l.extra = extrasOf(c, writeLight(l));
            o.light = l;
        } else if (type == "player") {
            PlayerComponent pc;
            pc.playerHeight = c.value("playerHeight", pc.playerHeight);
            pc.playerRadius = c.value("playerRadius", pc.playerRadius);
            pc.moveSpeed = c.value("moveSpeed", pc.moveSpeed);
            pc.sprintSpeed = c.value("sprintSpeed", pc.sprintSpeed);
            pc.turnSpeed = c.value("turnSpeed", pc.turnSpeed);
            pc.sprintToggle = c.value("sprintToggle", pc.sprintToggle);
            pc.stickThreshold = c.value("stickThreshold", pc.stickThreshold);
            readNav(c, pc.nav);
            pc.jumpHeight = c.value("jumpHeight", pc.jumpHeight);
            pc.gravity = c.value("gravity", pc.gravity);
            pc.extra = extrasOf(c, writePlayer(pc));
            o.player = pc;
        } else if (type == "navigation") {
            NavigationComponent nc;
            nc.agentHeight = c.value("agentHeight", nc.agentHeight);
            nc.agentRadius = c.value("agentRadius", nc.agentRadius);
            readNav(c, nc.nav);
            if (c.contains("spawnAnchor") && !c["spawnAnchor"].is_null())
                nc.spawnAnchor = c["spawnAnchor"].get<std::string>();
            nc.extra = extrasOf(c, writeNavigation(nc));
            o.navigation = nc;
        } else if (type == "trigger") {
            TriggerComponent t;
            if (c.contains("size")) t.size = vec3(c["size"]);
            if (c.contains("lua") && !c["lua"].is_null()) t.lua = c["lua"].get<std::string>();
            t.shape = readShape(c, "object '" + o.name + "': trigger");
            t.reverb = readReverb(c, "object '" + o.name + "': trigger");
            t.extra = extrasOf(c, writeTrigger(t));
            o.trigger = t;
        } else if (type == "hitbox") {
            HitBoxComponent h;
            const std::string where = "object '" + o.name + "': hitbox";
            if (c.contains("center")) h.center = vec3(c["center"]);
            if (c.contains("size")) h.size = vec3(c["size"]);
            h.shape = readShape(c, where);
            auto groups = [&](const char* key, int count) {
                uint8_t bits = 0;
                for (const json& g : c.value(key, json::array())) {
                    const std::string name = g.get<std::string>();
                    int k = 0;
                    while (k < count && name != kHitGroupNames[k]) k++;
                    if (k == count) fail(where + " " + key + ": no group '" + name + "'");
                    bits |= uint8_t(1 << k);
                }
                return bits;
            };
            h.groups = groups("groups", kHitGroups);
            h.hits = groups("hits", 8);
            h.extra = extrasOf(c, writeHitBox(h));
            o.hitBox = h;
        } else if (type == "room") {
            RoomComponent r;
            if (c.contains("size")) r.size = vec3(c["size"]);
            if (c.contains("offset")) r.offset = vec3(c["offset"]);
            r.reverb = readReverb(c, "object '" + o.name + "': room");
            json written = writeRoom(r);
            if (c.contains("start")) {
                const std::string start = c["start"].get<std::string>();
                size_t k = 0;
                while (k < 3 && start != kRoomStarts[k]) k++;
                if (k == 3)
                    fail("object '" + o.name + "': room start must be portals, hidden or always, not '" + start + "'");
                r.start = RoomStart(k);
                written["start"] = nullptr;
            }
            r.extra = extrasOf(c, written);
            o.room = r;
        } else if (type == "fixedCamera") {
            FixedCameraComponent fc;
            fc.h = c.value("h", fc.h);
            if (fc.h < 1 || fc.h > 1024) fail("object '" + o.name + "': fixed camera h must be 1..1024");
            fc.layers = c.value("layers", fc.layers);
            if (fc.layers < 0 || fc.layers > kFixedCameraMaxLayers)
                fail("object '" + o.name + "': fixed camera layers must be 0..8");
            int bd = c.value("bitDepth", 16);
            if (bd != 8 && bd != 16) fail("object '" + o.name + "': fixed camera bitDepth must be 8 or 16");
            fc.bitDepth = BitDepth(bd);
            fc.showAtStart = c.value("showAtStart", false);
            // A camera saved before the option has a bake made the PS1 way.
            const std::string q = c.value("bakeQuality", std::string("ps1"));
            if (q != "ps1" && q != "full")
                fail("object '" + o.name + "': fixed camera bakeQuality must be ps1 or full");
            fc.quality = q == "full" ? BakeQuality::Full : BakeQuality::Ps1;
            if (c.contains("bake") && !c["bake"].is_null()) fc.bake = c["bake"].get<std::string>();
            fc.extra = extrasOf(c, writeFixedCamera(fc));
            o.fixedCamera = fc;
        } else if (type == "walkoff") {
            WalkoffComponent w;
            if (c.contains("size")) w.size = vec3(c["size"]);
            w.extra = extrasOf(c, writeWalkoff(w));
            o.walkoff = w;
        } else if (type == "portal") {
            PortalComponent pc;
            pc.roomA = c.value("roomA", pc.roomA);
            pc.roomB = c.value("roomB", pc.roomB);
            pc.width = c.value("width", pc.width);
            pc.height = c.value("height", pc.height);
            pc.extra = extrasOf(c, writePortal(pc));
            o.portal = pc;
        } else if (type == "interactable") {
            InteractableComponent it;
            it.radius = c.value("radius", it.radius);
            if (c.contains("shape")) {
                const std::string shape = c["shape"].get<std::string>();
                if (shape != "box" && shape != "sphere")
                    fail("object '" + o.name + "': interactable shape must be sphere or box, not '" + shape + "'");
                it.box = shape == "box";
            }
            it.button = c.value("button", it.button);
            if (it.button < 0 || it.button > 15) fail("object '" + o.name + "': interactable button must be 0..15");
            it.repeatable = c.value("repeatable", it.repeatable);
            it.cooldownFrames = c.value("cooldownFrames", it.cooldownFrames);
            it.showPrompt = c.value("showPrompt", it.showPrompt);
            it.promptCanvas = c.value("promptCanvas", it.promptCanvas);
            it.lineOfSight = c.value("lineOfSight", it.lineOfSight);
            it.facingAngle = c.value("facingAngle", it.facingAngle);
            if (!(it.facingAngle >= 0 && it.facingAngle <= 180))
                fail("object '" + o.name + "': interactable facingAngle must be 0..180");
            it.extra = extrasOf(c, writeInteractable(it));
            o.interactable = it;
        } else if (type == "audio") {
            AudioComponent a;
            if (c.contains("clip") && !c["clip"].is_null()) a.clip = c["clip"].get<std::string>();
            a.clipName = c.value("clipName", a.clipName);
            a.sampleRate = c.value("sampleRate", a.sampleRate);
            if (a.sampleRate < 1 || a.sampleRate > 65535)
                fail("object '" + o.name + "': audio sampleRate must be 1..65535");
            a.loop = c.value("loop", a.loop);
            a.defaultVolume = c.value("defaultVolume", a.defaultVolume);
            a.trimLeadingSilence = c.value("trimLeadingSilence", a.trimLeadingSilence);
            a.reverbSend = c.value("reverbSend", true);
            a.playOnStart = c.value("playOnStart", false);
            a.nearDistance = c.value("nearDistance", a.nearDistance);
            a.farDistance = c.value("farDistance", a.farDistance);
            if (!(a.nearDistance >= 0)) fail("object '" + o.name + "': audio nearDistance must be 0 or more");
            if (!(a.farDistance > a.nearDistance))
                fail("object '" + o.name + "': audio farDistance must be more than nearDistance");
            a.extra = extrasOf(c, writeAudio(a));
            o.audio = a;
        } else if (type == "agent") {
            AgentComponent ag;
            const std::string where = "object '" + o.name + "': agent ";
            ag.startEnabled = c.value("startEnabled", ag.startEnabled);
            ag.moveSpeed = c.value("moveSpeed", ag.moveSpeed);
            ag.stopDistance = c.value("stopDistance", ag.stopDistance);
            ag.vision = c.value("vision", ag.vision);
            ag.visionRange = c.value("visionRange", ag.visionRange);
            ag.fov = c.value("fov", ag.fov);
            ag.visionRegionDepth = c.value("visionRegionDepth", ag.visionRegionDepth);
            ag.hearingRange = c.value("hearingRange", ag.hearingRange);
            ag.alertTimeout = c.value("alertTimeout", ag.alertTimeout);
            if (!(ag.moveSpeed >= 0) || !(ag.stopDistance >= 0) || !(ag.visionRange >= 0) || !(ag.hearingRange >= 0))
                fail(where + "speeds and ranges must be 0 or more");
            if (ag.visionRegionDepth < 0 || ag.visionRegionDepth > 8) fail(where + "visionRegionDepth must be 0..8");
            if (ag.alertTimeout < 0 || ag.alertTimeout > 65535) fail(where + "alertTimeout must be 0..65535");
            for (const json& wj : c.value("waypoints", json::array())) ag.waypoints.push_back(vec3(wj));
            if (c.contains("stateClips")) {
                const json& sc = c["stateClips"];
                if (!sc.is_object()) fail(where + "stateClips must be an object");
                for (auto it = sc.begin(); it != sc.end(); ++it) {
                    int k = -1;
                    for (int i = 0; i < kAgentStates; i++)
                        if (it.key() == kAgentStateNames[i]) k = i;
                    if (k < 0) fail(where + "unknown state '" + it.key() + "' in stateClips");
                    const int v = it.value().get<int>();
                    if (v < -1 || v >= kSkinMaxClips)
                        fail(where + "a state clip must be -1.." + std::to_string(kSkinMaxClips - 1));
                    ag.stateClips[size_t(k)] = v;
                }
            }
            ag.extra = extrasOf(c, writeAgent(ag));
            o.agent = ag;
        } else if (type == "terrain") {
            TerrainComponent t;
            t.data = c.value("data", t.data);
            t.sizeX = c.value("sizeX", t.sizeX);
            t.sizeZ = c.value("sizeZ", t.sizeZ);
            t.tileCells = c.value("tileCells", t.tileCells);
            t.detailCells = c.value("detailCells", t.detailCells);
            t.asMesh = c.value("asMesh", t.asMesh);
            if (!(t.sizeX > 0) || !(t.sizeZ > 0)) fail("object '" + o.name + "': terrain size must be above 0");
            if (t.tileCells < 1 || t.tileCells > 256) fail("object '" + o.name + "': terrain tileCells must be 1..256");
            json written = writeTerrain(t);
            written["detailCells"] = written["asMesh"] = nullptr;
            t.extra = extrasOf(c, written);
            o.terrain = t;
        } else if (type == "path") {
            PathComponent pc;
            for (const json& pj : c.value("points", json::array())) pc.points.push_back(vec3(pj));
            pc.closed = c.value("closed", pc.closed);
            pc.speed = c.value("speed", pc.speed);
            if (c.contains("mode")) pc.mode = enumFrom(c["mode"], kPathModes);
            pc.autostart = c.value("autostart", pc.autostart);
            if (!(pc.speed >= 0)) fail("object '" + o.name + "': path speed must be 0 or more");
            pc.extra = extrasOf(c, writePath(pc));
            o.path = pc;
        } else if (type == "particles") {
            ParticleEmitterComponent pe;
            pe.sheet = c.value("sheet", pe.sheet);
            pe.anim = c.value("anim", pe.anim);
            pe.cell = c.value("cell", pe.cell);
            pe.rate = c.value("rate", pe.rate);
            pe.burst = c.value("burst", pe.burst);
            pe.lifetime = c.value("lifetime", pe.lifetime);
            if (c.contains("velocity")) pe.velocity = vec3(c["velocity"]);
            if (c.contains("spread")) pe.spread = vec3(c["spread"]);
            pe.gravity = c.value("gravity", pe.gravity);
            for (const char* key : {"startColor", "endColor"})
                if (c.contains(key))
                    for (int i = 0; i < 3; i++)
                        (key[0] == 's' ? pe.startColor : pe.endColor)[size_t(i)] = f(c[key].at(size_t(i)));
            pe.size = c.value("size", pe.size);
            if (c.contains("endSize")) pe.endSize = f(c["endSize"]);
            if (c.contains("blend")) pe.blend = enumFrom(c["blend"], kBlends);
            pe.maxParticles = c.value("maxParticles", pe.maxParticles);
            pe.loop = c.value("loop", pe.loop);
            pe.autoplay = c.value("autoplay", pe.autoplay);
            pe.duration = c.value("duration", pe.duration);
            const std::string at = "object '" + o.name + "': particles ";
            if (!(pe.rate >= 0)) fail(at + "rate must be 0 or more");
            if (pe.burst < 0) fail(at + "burst must be 0 or more");
            if (!(pe.lifetime > 0)) fail(at + "lifetime must be more than 0");
            if (!(pe.size > 0)) fail(at + "size must be more than 0");
            if (pe.endSize && !(*pe.endSize >= 0)) fail(at + "endSize must be 0 or more");
            if (pe.maxParticles < 1) fail(at + "maxParticles must be 1 or more");
            if (pe.cell < 0) fail(at + "cell must be 0 or more");
            if (!(pe.duration >= 0)) fail(at + "duration must be 0 or more");
            pe.extra = extrasOf(c, writeParticles(pe));
            o.particles = pe;
        } else if (type == "followPath") {
            FollowPathComponent fp;
            fp.path = c.value("path", fp.path);
            fp.speed = c.value("speed", fp.speed);
            fp.startOffset = c.value("startOffset", fp.startOffset);
            fp.faceAlong = c.value("faceAlong", fp.faceAlong);
            if (!(fp.speed >= 0)) fail("object '" + o.name + "': follow path speed must be 0 or more");
            if (!(fp.startOffset >= 0 && fp.startOffset <= 1))
                fail("object '" + o.name + "': follow path startOffset must be 0..1");
            fp.extra = extrasOf(c, writeFollowPath(fp));
            o.followPath = fp;
        } else if (type == "decal") {
            DecalComponent d;
            if (c.contains("texture") && !c["texture"].is_null()) d.texture = c["texture"].get<std::string>();
            d.width = c.value("width", d.width);
            d.height = c.value("height", d.height);
            d.depth = c.value("depth", d.depth);
            if (!(d.width > 0) || !(d.height > 0) || !(d.depth > 0))
                fail("object '" + o.name + "': decal width, height and depth must be more than 0");
            if (c.contains("color")) {
                const json& cj = c["color"];
                if (!cj.is_array() || cj.size() != 3) fail("object '" + o.name + "': decal color must be [r, g, b]");
                for (size_t i = 0; i < 3; i++) d.color[i] = cj[i].get<float>();
            }
            d.extra = extrasOf(c, writeDecal(d));
            o.decal = d;
        } else if (type == "skin") {
            SkinComponent sk;
            for (const json& cj : c.value("clips", json::array())) sk.clips.push_back(cj.get<std::string>());
            for (const json& cj : c.value("clipSources", json::array()))
                sk.clipSources.push_back(cj.get<std::string>());
            sk.fps = c.value("fps", sk.fps);
            if (sk.fps < 1 || sk.fps > 30) fail("object '" + o.name + "': skin fps must be 1..30");
            sk.extra = extrasOf(c, writeSkin(sk));
            o.skin = sk;
        } else {
            o.unknownComponents.push_back(c.dump());
        }
    }
    for (const json& cj : j.value("children", json::array())) o.children.push_back(readObject(cj));
    if (j.contains("prefab") && !j["prefab"].is_null()) o.prefab = j["prefab"].get<std::string>();
    o.extra = extrasOf(j, json{{"name", 0},
                               {"active", 0},
                               {"startActive", 0},
                               {"spawnPool", 0},
                               {"transform", 0},
                               {"prefab", 0},
                               {"components", 0},
                               {"children", 0}});
    return o;
}

json writeObject(const Object& o) {
    json j;
    j["name"] = o.name;
    j["active"] = o.active;
    if (!o.startActive) j["startActive"] = false;
    if (o.spawnPool > 0 || !o.spawnPoolName.empty()) {
        json sp = {{"count", o.spawnPool}};
        if (!o.spawnPoolName.empty()) sp["name"] = o.spawnPoolName;
        j["spawnPool"] = sp;
    }
    j["transform"] = {{"position", vec3(o.transform.position)},
                      {"rotation", json::array({o.transform.rotation.x, o.transform.rotation.y, o.transform.rotation.z,
                                                o.transform.rotation.w})},
                      {"scale", vec3(o.transform.scale)}};
    // An instance is its link: the content comes from the prefab file.
    if (!o.prefab.empty()) {
        j["prefab"] = o.prefab;
        putExtras(j, o.extra);
        return j;
    }
    json comps = json::array();
    if (o.mesh) comps.push_back(writeMesh(*o.mesh));
    if (o.collider) comps.push_back(writeCollider(*o.collider));
    if (o.script) comps.push_back(writeScript(*o.script));
    if (o.light) comps.push_back(writeLight(*o.light));
    if (o.player) comps.push_back(writePlayer(*o.player));
    if (o.navigation) comps.push_back(writeNavigation(*o.navigation));
    if (o.trigger) comps.push_back(writeTrigger(*o.trigger));
    if (o.hitBox) comps.push_back(writeHitBox(*o.hitBox));
    if (o.room) comps.push_back(writeRoom(*o.room));
    if (o.walkoff) comps.push_back(writeWalkoff(*o.walkoff));
    if (o.portal) comps.push_back(writePortal(*o.portal));
    if (o.interactable) comps.push_back(writeInteractable(*o.interactable));
    if (o.audio) comps.push_back(writeAudio(*o.audio));
    if (o.skin) comps.push_back(writeSkin(*o.skin));
    if (o.agent) comps.push_back(writeAgent(*o.agent));
    if (o.terrain) comps.push_back(writeTerrain(*o.terrain));
    if (o.path) comps.push_back(writePath(*o.path));
    if (o.followPath) comps.push_back(writeFollowPath(*o.followPath));
    if (o.fixedCamera) comps.push_back(writeFixedCamera(*o.fixedCamera));
    if (o.particles) comps.push_back(writeParticles(*o.particles));
    if (o.decal) comps.push_back(writeDecal(*o.decal));
    for (const std::string& c : o.unknownComponents) comps.push_back(json::parse(c));
    j["components"] = comps;
    json kids = json::array();
    for (const Object& c : o.children) kids.push_back(writeObject(c));
    j["children"] = kids;
    putExtras(j, o.extra);
    return j;
}

}  // namespace splash::sceneimpl
