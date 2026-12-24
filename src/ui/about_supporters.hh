// The About page's Supporters: the names (members of "The PlayStation"
// tier) and how many columns they take. Kept apart from the widgets (no
// ImGui) so editor_tests can check the column rule.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace ui {

// The Supporters list, in the order shown. Add a name here.
inline constexpr std::array kSupporters = {"Cheeba Digga", "Jakob Davinroy", "MiniStumpy"};

// One column per 170 px of `width` (the card's inside), 2 to 4.
inline int supporterColumns(float width) { return std::clamp(int(std::floor(width / 170.0f)), 2, 4); }

}  // namespace ui
