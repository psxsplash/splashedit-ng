#pragma once

// Helpers shared by the Play files. Not part of the public API.

#include <filesystem>
#include <string>

namespace editor::play_detail {

std::string utf8(const std::filesystem::path& p);
std::filesystem::path fromUtf8(const std::string& s);

}  // namespace editor::play_detail
