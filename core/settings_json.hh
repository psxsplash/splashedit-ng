// The project settings as JSON objects: what disc.json, vram.json and
// player.json hold whole, and the project file (core/project_file.hh) holds
// under a key each. Reading takes anything: what is missing or of another
// type keeps its default.
#pragma once

#include <nlohmann/json.hpp>

#include "disc.hh"
#include "player.hh"
#include "scene.hh"

namespace splash {

DiscSettings discSettingsFromJson(const nlohmann::json& j);
nlohmann::json discSettingsToJson(const DiscSettings& s);
VramSettings vramSettingsFromJson(const nlohmann::json& j);
nlohmann::json vramSettingsToJson(const VramSettings& s);
PlayerSettings playerSettingsFromJson(const nlohmann::json& j);
nlohmann::json playerSettingsToJson(const PlayerSettings& s);

// `file` parsed: null when it is missing or not JSON.
nlohmann::json readSettingsJson(const std::filesystem::path& file);
bool writeSettingsJson(const std::filesystem::path& file, const nlohmann::json& j);

}  // namespace splash
