#pragma once

// Helpers shared by the asset browser view files. Not part of the public API.

#include <filesystem>
#include <string>

#include "editor/asset_browser.hh"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui::assetview::detail {

constexpr float kHeaderH = 46, kTreeW = 196, kFooterH = 26, kTileW = 92, kTileH = 108, kThumb = 60, kGap = 6, kRowH = 24;

// Lucide glyphs the shared icon list does not carry.
constexpr const char* kImage = "\xee\x83\xb6";        // e0f6 image
constexpr const char* kFilm = "\xee\x83\x90";         // e0d0 film
constexpr const char* kShapes = "\xee\x92\xb3";       // e4b3 shapes
constexpr const char* kFile = "\xee\x83\x80";         // e0c0 file
constexpr const char* kType = "\xee\x86\x98";         // e198 type
constexpr const char* kList = "\xee\x84\x86";         // e106 list
constexpr const char* kLayoutGrid = "\xee\x83\xbf";   // e0ff layout-grid
constexpr const char* kClapper = "\xee\x8a\x9b";      // e29b clapperboard

const char* typeIcon(editor::AssetType t);
ImU32 typeColor(editor::AssetType t);
ImU32 withAlpha(ImU32 c, int a);
float centerY(ImFont* font, float size, float y0, float y1);
std::string fit(ImFont* font, float size, const std::string& s, float width);
std::string stemOf(const editor::AssetEntry& e);
std::string baseName(const std::string& path);
std::string parentOfPath(const std::string& path);
std::string updatedNote(const editor::AssetOp& op);
std::string projectName(const std::filesystem::path& project);
std::filesystem::path absPath(const std::filesystem::path& project, const std::string& rel);

}  // namespace ui::assetview::detail
