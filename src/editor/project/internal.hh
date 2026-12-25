#pragma once

// Helpers shared by the project implementation files. Not part of the public API.

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "editor/project.hh"

namespace editor::project_detail {

std::string utf8(const std::filesystem::path& p);
std::filesystem::path fromUtf8(const std::string& s);

// assets.cpp
bool sameBytes(const std::filesystem::path& a, const std::filesystem::path& b);
std::string genericUtf8(const std::filesystem::path& p);
AdoptedAsset adopt(const std::filesystem::path& project, const std::filesystem::path& file, const std::string& folder,
                   bool dryRun);

// models.cpp
splash::MeshComponent modelMesh(const std::string& mesh, const std::vector<splash::Material>& materials,
                                const splash::ImportSettings& settings);
std::optional<splash::SkinComponent> modelSkin(const splash::ImportedModel& model);
std::vector<splash::Object> nodeObjects(const splash::ImportedModel& model, const splash::ImportSettings& settings);
std::optional<splash::Transform> composed(const splash::Transform& a, const splash::Transform& b);
std::optional<splash::Transform> uncomposed(const splash::Transform& a, const splash::Transform& b);
std::optional<splash::Transform> inverted(const splash::Transform& t);
const splash::ImportedNode* soleNode(const splash::ImportedModel& model);
std::vector<std::string> writtenFiles(const splash::ImportedModel& m);
std::string commitStaged(const StagedModel& s);
// Why a staged import can no longer be applied: it failed, or another project
// was opened while it ran. Empty when it can.
std::string stagedError(const Document& doc, const StagedModel& s);

// Removes the staging folder however applying ends.
struct Discard {
    StagedModel& s;
    ~Discard() { discardStaged(s); }
};

}  // namespace editor::project_detail
