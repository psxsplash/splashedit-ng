#pragma once

// Helpers shared by the asset_browser model files. Not part of the public API.

#include <filesystem>
#include <string>

#include "editor/asset_browser.hh"
#include "scene.hh"

namespace editor::assets::detail {

std::string utf8(const std::filesystem::path& p);
std::filesystem::path fromUtf8(const std::string& s);
std::string lower(std::string s);
bool endsWith(const std::string& s, const std::string& tail);
bool startsWith(const std::string& s, const std::string& head);
std::string normal(const std::string& p);
std::string parentOf(const std::string& path);
std::string join(const std::string& folder, const std::string& name);
bool inside(const std::string& path, const std::string& folder);

extern const char* kSidecar;
extern const char* kTrash;

bool refersToAssets(AssetType t);
splash::Scene loadReferrer(const std::filesystem::path& file, AssetType t, splash::ExtraKeys* prefabExtra = nullptr);
void saveReferrer(const splash::Scene& s, const std::filesystem::path& file, AssetType t,
                  const splash::ExtraKeys& prefabExtra);
AssetPlan planTo(const AssetIndex& index, const AssetReferences& refs, const AssetEntry& e, const std::string& to,
                 const std::string& openScene);

}  // namespace editor::assets::detail
