#include "project_file.hh"
#include "scene/internal.hh"

namespace splash {

using namespace sceneimpl;

const char* const kAgentStateNames[kAgentStates] = {"Idle",   "Patrol", "Seek",        "Flee",
                                                    "Attack", "Wander", "Investigate", "Custom"};

namespace {

void flattenInto(const Object& o, const FlatObject* parent, std::vector<FlatObject>& out) {
    FlatObject fo;
    fo.object = &o;
    const Transform& t = o.transform;
    if (!parent) {
        fo.worldPosition = t.position;
        fo.worldRotation = t.rotation;
        fo.lossyScale = t.scale;
        fo.activeInHierarchy = o.active;
    } else {
        // Nested transforms are not yet checked against Unity's composition.
        fo.worldPosition = parent->localToWorld.point(t.position);
        fo.worldRotation = mul(parent->worldRotation, t.rotation);
        fo.lossyScale = scale(parent->lossyScale, t.scale);
        fo.activeInHierarchy = parent->activeInHierarchy && o.active;
    }
    fo.localToWorld = Mat34::trs(fo.worldPosition, fo.worldRotation, fo.lossyScale);
    out.push_back(fo);
    FlatObject self = out.back();
    for (const Object& c : o.children) flattenInto(c, &self, out);
}
}  // namespace

void applyNavPreset(NavBakeSettings& n, NavPreset p) {
    struct V {
        float cs, ch;
        int minA, mergeA;
        float simp, edge;
        NavPartition part;
        float detDist, detErr, plane;
    };
    static const V kPresets[3] = {{0.05f, 0.025f, 8, 20, 1.3f, 12.f, NavPartition::Watershed, 6.f, 0.025f, 0.15f},
                                  {0.08f, 0.04f, 4, 6, 0.4f, 5.f, NavPartition::Monotone, 4.f, 0.02f, 0.1f},
                                  {0.05f, 0.02f, 6, 12, 0.8f, 8.f, NavPartition::Layer, 5.f, 0.02f, 0.12f}};
    const V& v = kPresets[int(p)];
    n.cellSize = v.cs;
    n.cellHeight = v.ch;
    n.minRegionArea = v.minA;
    n.mergeRegionArea = v.mergeA;
    n.maxSimplifyError = v.simp;
    n.maxEdgeLength = v.edge;
    n.partition = v.part;
    n.detailSampleDist = v.detDist;
    n.detailMaxError = v.detErr;
    n.maxPlaneError = v.plane;
}

int matchingNavPreset(const NavBakeSettings& n) {
    auto near = [](float a, float b) { return std::fabs(a - b) <= 1e-4f; };
    for (int i = 0; i < 3; i++) {
        NavBakeSettings p = n;
        applyNavPreset(p, NavPreset(i));
        if (near(n.cellSize, p.cellSize) && near(n.cellHeight, p.cellHeight) && n.minRegionArea == p.minRegionArea &&
            n.mergeRegionArea == p.mergeRegionArea && near(n.maxSimplifyError, p.maxSimplifyError) &&
            near(n.maxEdgeLength, p.maxEdgeLength) && n.partition == p.partition &&
            near(n.detailSampleDist, p.detailSampleDist) && near(n.detailMaxError, p.detailMaxError) &&
            near(n.maxPlaneError, p.maxPlaneError))
            return i;
    }
    return -1;
}

void Tilemap::resize(int w, int h) {
    w = std::clamp(w, 1, kMaxSide);
    h = std::clamp(h, 1, kMaxSide);
    std::vector<int> next(size_t(w * h), -1);
    for (int y = 0; y < std::min(h, height); y++)
        for (int x = 0; x < std::min(w, width); x++) next[size_t(y * w + x)] = at(x, y);
    cells = std::move(next);
    width = w;
    height = h;
}

std::string encodeVertexPaint(const std::vector<std::array<uint8_t, 3>>& paint) {
    static const char kHex[] = "0123456789abcdef";
    std::string s;
    s.reserve(paint.size() * 6);
    for (const std::array<uint8_t, 3>& c : paint)
        for (uint8_t v : c) s += kHex[v >> 4], s += kHex[v & 15];
    return s;
}

std::optional<std::vector<std::array<uint8_t, 3>>> decodeVertexPaint(const std::string& text) {
    if (text.size() % 6) return std::nullopt;
    auto nibble = [](char ch) {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    std::vector<std::array<uint8_t, 3>> out(text.size() / 6);
    for (size_t i = 0; i < text.size(); i += 2) {
        const int hi = nibble(text[i]), lo = nibble(text[i + 1]);
        if (hi < 0 || lo < 0) return std::nullopt;
        out[i / 6][(i / 2) % 3] = uint8_t(hi * 16 + lo);
    }
    return out;
}

int uvTextureSlot(const MeshComponent& mc, size_t mat) {
    if (mat >= mc.materials.size() || mc.materials[mat].texture.empty()) return -1;
    std::vector<const Material*> seen;
    for (size_t i = 0; i <= mat; i++) {
        const Material& t = mc.materials[i];
        if (t.texture.empty()) continue;
        auto it = std::find_if(seen.begin(), seen.end(), [&](const Material* s) {
            return s->texture == t.texture && materialDepth(mc, *s) == materialDepth(mc, t) &&
                   materialPaletteGroup(mc, *s) == materialPaletteGroup(mc, t);
        });
        if (i == mat) return int(it - seen.begin());
        if (it == seen.end()) seen.push_back(&t);
    }
    return -1;
}

std::vector<size_t> uvOffsetMaterials(const MeshComponent& mc, int index) {
    std::vector<size_t> out;
    for (size_t i = 0; i < mc.materials.size(); i++)
        if (index >= 0 && uvTextureSlot(mc, i) == index) out.push_back(i);
    return out;
}

std::vector<FlatObject> flatten(const Scene& scene) {
    std::vector<FlatObject> out;
    for (const Object& o : scene.objects) flattenInto(o, nullptr, out);
    return out;
}

Scene loadScene(const fs::path& file) {
    json j = readJson(file);
    if (j.value("format", "") != "splashedit-ng/scene") fail(file.string() + ": not a splashedit-ng scene");
    checkVersion(j, file);
    Scene s;
    if (j.contains("settings")) {
        const json& st = j["settings"];
        s.settings.gteScaling = st.value("gteScaling", 100.f);
        if (st.contains("sceneType")) s.settings.sceneType = enumFrom(st["sceneType"], kSceneTypes);
        if (st.contains("fog")) {
            const json& fg = st["fog"];
            s.settings.fog.enabled = fg.value("enabled", false);
            if (fg.contains("color"))
                for (int i = 0; i < 3; i++) s.settings.fog.color[i] = f(fg["color"].at(i));
            s.settings.fog.density = fg.value("density", 5);
            s.settings.fog.extra = extrasOf(fg, writeFog(s.settings.fog));
        }
        if (st.contains("ambient"))
            for (int i = 0; i < 3; i++) s.settings.ambient[i] = f(st["ambient"].at(i));
        s.settings.networkId = st.value("networkId", "");
        if (st.contains("script") && !st["script"].is_null()) s.settings.script = st["script"].get<std::string>();
        s.settings.orderingTableSize = st.value("orderingTableSize", 0);
        s.settings.bumpAllocatorSize = st.value("bumpAllocatorSize", 0);
        s.settings.streamWorld = st.value("streamWorld", false);
        s.settings.edgeFade = st.value("edgeFade", true);
        s.settings.projectionH = st.value("projectionH", kSceneDefaultH);
        s.settings.reverb = readReverb(st, "settings");
        s.settings.cdReverb = st.value("cdReverb", false);
        if (st.contains("videoMode")) s.settings.videoMode = enumFrom(st["videoMode"], kVideoModes);
        s.settings.loadingCanvas = st.value("loadingCanvas", "");
        if (st.contains("memCard")) s.settings.memCard = readMemCard(st["memCard"]);
        if (st.contains("stringPrefixes") && st["stringPrefixes"].is_array())
            for (const json& p : st["stringPrefixes"])
                if (p.is_string()) s.settings.stringPrefixes.push_back(p.get<std::string>());
        if (st.contains("preloadBanks") && st["preloadBanks"].is_array())
            for (const json& b : st["preloadBanks"])
                if (b.is_string()) s.settings.preloadBanks.push_back(b.get<std::string>());
        s.settings.extra = extrasOf(st, writeSettings(s.settings));
        // A memCard left at its defaults is not written back.
        std::erase_if(s.settings.extra, [](const auto& e) { return e.first == "memCard"; });
        // Nor is an explicit "edgeFade": true (the default).
        std::erase_if(s.settings.extra, [](const auto& e) { return e.first == "edgeFade"; });
        std::erase_if(s.settings.extra, [](const auto& e) { return e.first == "projectionH"; });
        // Nor an explicit black "ambient" (the default).
        std::erase_if(s.settings.extra, [](const auto& e) { return e.first == "ambient"; });
        // Nor are the defaults spelled out: "reverb": "off", "cdReverb": false.
        std::erase_if(s.settings.extra, [](const auto& e) { return e.first == "reverb" || e.first == "cdReverb"; });
    }
    for (const json& oj : j.value("objects", json::array())) s.objects.push_back(readObject(oj));
    for (const json& fj : j.value("fonts", json::array())) s.fonts.push_back(readFont(fj));
    for (const json& sj : j.value("spriteSheets", json::array())) s.spriteSheets.push_back(readSpriteSheet(sj));
    if (j.contains("tilemap") && !j["tilemap"].is_null()) s.tilemap = readTilemap(j["tilemap"]);
    for (const json& cj : j.value("canvases", json::array())) s.canvases.push_back(readCanvas(cj));
    for (const json& cj : j.value("cutscenes", json::array())) s.cutscenes.push_back(readCutscene(cj));
    for (const json& aj : j.value("animations", json::array())) s.animations.push_back(readAnimation(aj));
    for (const json& ej : j.value("timelineEvents", json::array())) s.timelineEvents.push_back(readTimelineEvent(ej));
    s.extra = extrasOf(j, json{{"format", 0},
                               {"version", 0},
                               {"settings", 0},
                               {"objects", 0},
                               {"fonts", 0},
                               {"spriteSheets", 0},
                               {"tilemap", 0},
                               {"canvases", 0},
                               {"cutscenes", 0},
                               {"animations", 0},
                               {"timelineEvents", 0}});
    // Fonts shared with the project: its definitions, not the copies here.
    if (std::any_of(s.fonts.begin(), s.fonts.end(), [](const UIFont& fo) { return fo.shared; }))
        useProjectFonts(s, projectRootOf(file));
    return s;
}

void saveScene(const Scene& s, const fs::path& file) {
    json j;
    j["format"] = "splashedit-ng/scene";
    j["version"] = kFormatVersion;
    j["settings"] = writeSettings(s.settings);
    json objs = json::array();
    for (const Object& o : s.objects) objs.push_back(writeObject(o));
    j["objects"] = objs;
    if (!s.fonts.empty()) {
        json fonts = json::array();
        for (const UIFont& fo : s.fonts) fonts.push_back(writeFont(fo));
        j["fonts"] = fonts;
    }
    if (!s.spriteSheets.empty()) {
        json sheets = json::array();
        for (const SpriteSheet& sh : s.spriteSheets) sheets.push_back(writeSpriteSheet(sh));
        j["spriteSheets"] = sheets;
    }
    if (s.tilemap) j["tilemap"] = writeTilemap(*s.tilemap);
    if (!s.canvases.empty()) {
        json cvs = json::array();
        for (const UICanvas& c : s.canvases) cvs.push_back(writeCanvas(c));
        j["canvases"] = cvs;
    }
    if (!s.cutscenes.empty()) {
        json cs = json::array();
        for (const Cutscene& c : s.cutscenes) cs.push_back(writeCutscene(c));
        j["cutscenes"] = cs;
    }
    if (!s.animations.empty()) {
        json as = json::array();
        for (const Animation& a : s.animations) as.push_back(writeAnimation(a));
        j["animations"] = as;
    }
    if (!s.timelineEvents.empty()) {
        json es = json::array();
        for (const TimelineEvent& e : s.timelineEvents) es.push_back(writeTimelineEvent(e));
        j["timelineEvents"] = es;
    }
    putExtras(j, s.extra);
    writeJson(j, file);
}

namespace {
constexpr const char* kObjectsMarker = "splashedit-objects";
constexpr int kObjectsVersion = 1;
}  // namespace

std::string writeObjectsText(const std::vector<Object>& objects) {
    json j;
    j[kObjectsMarker] = kObjectsVersion;
    json objs = json::array();
    for (const Object& o : objects) objs.push_back(writeObject(o));
    j["objects"] = objs;
    return j.dump(2);
}

std::optional<std::vector<Object>> readObjectsText(const std::string& text) {
    json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return std::nullopt;
    auto marker = j.find(kObjectsMarker);
    if (marker == j.end() || !marker->is_number_integer() || marker->get<std::int64_t>() != kObjectsVersion)
        return std::nullopt;
    auto objs = j.find("objects");
    if (objs == j.end() || !objs->is_array() || objs->empty()) return std::nullopt;
    std::vector<Object> out;
    try {
        for (const json& oj : *objs) out.push_back(readObject(oj));
    } catch (const std::exception&) {
        return std::nullopt;
    }
    return out;
}

// --- prefabs ---
}  // namespace splash
