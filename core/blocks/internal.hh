#pragma once

// Tables shared by the block script files. Not part of the public API.

#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "blocks.hh"

namespace splash::blocks_detail {

extern const std::vector<BlockSpec> kCatalogue;
extern const std::vector<std::string_view> kCategories;
extern const std::vector<std::string_view> kButtons;
// The pad's buttons come first in kButtons; these share R1's and L1's bits.
constexpr size_t kPadButtons = 16;

extern const std::vector<std::string_view> kDevices;
extern const std::vector<std::string_view> kSticks;

struct Hat {
    std::string_view op, name, params;
    bool self;
};
extern const Hat kHats[13];
extern const std::set<std::string, std::less<>> kReserved;

// s as a quoted Lua string literal.
std::string luaString(const std::string& s);

}  // namespace splash::blocks_detail
