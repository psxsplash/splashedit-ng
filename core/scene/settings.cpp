#include "scene/internal.hh"

namespace splash::sceneimpl {

// settings.memCard: each key only when it differs from MemCardSettings'
// default, and no object at all for an untouched default.
json writeMemCard(const MemCardSettings& mc) {
    const MemCardSettings d;
    json j = json::object();
    if (mc.enabled != d.enabled) j["enabled"] = mc.enabled;
    if (mc.region != d.region) j["region"] = mc.region;
    if (mc.product != d.product) j["product"] = mc.product;
    if (mc.title != d.title) j["title"] = mc.title;
    if (!mc.icons.empty()) j["icons"] = mc.icons;
    putExtras(j, mc.extra);
    return j;
}

MemCardSettings readMemCard(const json& j) {
    MemCardSettings mc;
    mc.enabled = j.value("enabled", mc.enabled);
    mc.region = j.value("region", mc.region);
    mc.product = j.value("product", mc.product);
    mc.title = j.value("title", mc.title);
    if (j.contains("icons"))
        for (const json& p : j["icons"]) mc.icons.push_back(p.get<std::string>());
    // Against every known key: one holding its default is not written back.
    mc.extra = extrasOf(j, json{{"enabled", 0}, {"region", 0}, {"product", 0}, {"title", 0}, {"icons", 0}});
    return mc;
}

json writeFog(const FogSettings& fog) {
    json j = {{"enabled", fog.enabled},
              {"color", json::array({fog.color[0], fog.color[1], fog.color[2]})},
              {"density", fog.density}};
    putExtras(j, fog.extra);
    return j;
}

json writeSettings(const SceneSettings& st) {
    json j = {{"gteScaling", st.gteScaling},
              {"sceneType", enumTo(st.sceneType, kSceneTypes)},
              {"fog", writeFog(st.fog)},
              {"networkId", st.networkId},
              {"script", st.script.empty() ? json(nullptr) : json(st.script)}};
    if (st.orderingTableSize) j["orderingTableSize"] = st.orderingTableSize;
    if (st.bumpAllocatorSize) j["bumpAllocatorSize"] = st.bumpAllocatorSize;
    if (st.streamWorld) j["streamWorld"] = true;
    if (st.ambient != std::array<float, 3>{0.f, 0.f, 0.f})
        j["ambient"] = json::array({st.ambient[0], st.ambient[1], st.ambient[2]});
    if (!st.edgeFade) j["edgeFade"] = false;
    if (st.projectionH != kSceneDefaultH) j["projectionH"] = st.projectionH;
    putReverb(j, st.reverb);
    if (st.cdReverb) j["cdReverb"] = true;
    if (st.videoMode != VideoMode::W320x240) j["videoMode"] = enumTo(st.videoMode, kVideoModes);
    if (!st.loadingCanvas.empty()) j["loadingCanvas"] = st.loadingCanvas;
    if (json mc = writeMemCard(st.memCard); !mc.empty()) j["memCard"] = mc;
    if (!st.stringPrefixes.empty()) j["stringPrefixes"] = st.stringPrefixes;
    if (!st.preloadBanks.empty()) j["preloadBanks"] = st.preloadBanks;
    putExtras(j, st.extra);
    return j;
}

}  // namespace splash::sceneimpl
