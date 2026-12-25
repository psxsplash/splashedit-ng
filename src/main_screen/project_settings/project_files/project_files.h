#pragma once

#include "main_screen/main_screen_internal.h"
#include "project_file.hh"

namespace mainscreen {

// The Project settings tab's locals and row helpers, as its sections (in
// project_settings/project_files/) read and advance them. Each member refers
// to projectSettings()'s own local or holds its lambda.
struct ProjectSettings {
    State& st;
    ImDrawList* dl;
    float& y;
    editor::Document& doc;
    Fonts& f;
    const float& x0;
    const float& x1;
    const std::optional<splash::ExportResult>& res;
    const splash::ExportStats*& stats;
    std::function<ImRect(const char*, const char*, const char*)> row;
    std::function<void(const std::string&, ImU32)> caption;
};

// project_files/project_file.cpp: why the project file cannot be read, over
// everything else; the fonts it holds; how to make one when there is none.
void projectFileProblem(ProjectSettings& cx);
void projectFontsSection(ProjectSettings& cx);
void makeProjectFile(ProjectSettings& cx);
// project_files/build_list_vram.cpp
void buildListSection(ProjectSettings& cx);
void vramLayoutSection(ProjectSettings& cx);
// project_files/disc.cpp
void discSettingsSection(ProjectSettings& cx);
// project_files/banks.cpp
void soundBanksSection(ProjectSettings& cx);
// project_files/standalone_player.cpp
void standalonePlayerSection(ProjectSettings& cx);

}  // namespace mainscreen
