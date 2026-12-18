#pragma once

#include "main_screen/main_screen_internal.h"

namespace mainscreen {

// The scene inspector's locals and row helpers, as its settings sections
// (in inspector/scene_sections/) read and advance them. Each member refers
// to sceneInspector()'s own local or holds its lambda.
struct SceneInspector {
    State& st;
    ImDrawList* dl;
    float& y;
    editor::Document& doc;
    Fonts& f;
    const float& x0;
    const float& x1;
    const splash::SceneSettings& set;
    const splash::ExportStats*& stats;
    const float& lw;
    std::function<ImRect(const char*, const char*, const char*)> row;
    std::function<void(const std::string&, ImU32)> caption;
};

// scene_sections/script_fog_loading.cpp
void sceneScriptSection(SceneInspector& cx);
void sceneTimelinesSection(SceneInspector& cx);
void sceneFogSection(SceneInspector& cx);
void loadingScreenSection(SceneInspector& cx);
// scene_sections/sound_banks.cpp
void sceneSoundBanksSection(SceneInspector& cx);
// scene_sections/bvh_nav.cpp
void bvhSection(SceneInspector& cx);
void navBakeSection(SceneInspector& cx);
// scene_sections/memcard_network_controllers.cpp
void memoryCardSection(SceneInspector& cx);
void networkSection(SceneInspector& cx);
void controllersSection(SceneInspector& cx);

}  // namespace mainscreen
