#include "scene/internal.hh"
#include "settings_json.hh"

namespace splash {

using namespace sceneimpl;

VramSettings::Area clampVramArea(VramSettings::Area a) {
    a.x = std::clamp(a.x, 0, kVramWidth - 1);
    a.y = std::clamp(a.y, 0, kVramHeight - 1);
    a.w = std::clamp(a.w, 1, kVramWidth - a.x);
    a.h = std::clamp(a.h, 1, kVramHeight - a.y);
    return a;
}

VramSettings vramForScene(const VramSettings& project, VideoMode mode) {
    VramSettings vs = project;
    if (mode == VideoMode::W640x480i) {
        vs.resolutionX = 640;
        vs.resolutionY = 480;
        vs.dualBuffering = false;
    }
    return vs;
}

VramSettings readVramSettings(const fs::path& file) { return vramSettingsFromJson(readSettingsJson(file)); }
bool writeVramSettings(const fs::path& file, const VramSettings& vs) {
    return writeSettingsJson(file, vramSettingsToJson(vs));
}

VramSettings vramSettingsFromJson(const nlohmann::json& j) {
    VramSettings vs;
    if (!j.is_object() || !j.contains("prohibited") || !j["prohibited"].is_array()) return vs;
    for (const nlohmann::json& e : j["prohibited"]) {
        if (!e.is_object()) continue;
        bool ok = true;
        int v[4] = {};
        const char* keys[4] = {"x", "y", "w", "h"};
        for (int i = 0; i < 4 && ok; i++) {
            auto it = e.find(keys[i]);
            if (it == e.end() || !it->is_number()) {
                ok = false;
                break;
            }
            double d = it->get<double>();
            if (!(d > -1e6 && d < 1e6))
                ok = false;
            else
                v[i] = int(d);
        }
        if (ok) vs.prohibited.push_back(clampVramArea({v[0], v[1], v[2], v[3]}));
    }
    return vs;
}

nlohmann::json vramSettingsToJson(const VramSettings& vs) {
    nlohmann::json areas = nlohmann::json::array();
    for (const VramSettings::Area& a : vs.prohibited) {
        nlohmann::json e = nlohmann::json::object();
        e["x"] = a.x;
        e["y"] = a.y;
        e["w"] = a.w;
        e["h"] = a.h;
        areas.push_back(e);
    }
    nlohmann::json j = nlohmann::json::object();
    j["prohibited"] = areas;
    return j;
}
}  // namespace splash
