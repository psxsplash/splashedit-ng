#pragma once
// Internals shared by the player translation units (launch files, exe resources).
#include <cstdint>
#include <filesystem>
#include <string>

#include "player.hh"

namespace splash {
namespace player_detail {

std::string utf8(const std::filesystem::path& p);
uint32_t iconTexel(const ExeIcon& ic, int n, int x, int y);

}  // namespace player_detail
}  // namespace splash
