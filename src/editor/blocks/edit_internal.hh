#pragma once

// Helpers shared by the block editor's model files. Not part of the public API.

#include <vector>

#include "editor/blocks_edit.hh"

namespace editor::blk::detail {

const std::vector<Block>* listAt(const BlockScript& s, int stack, const std::vector<Step>& steps, size_t count);
std::vector<Block>* listOf(BlockScript& s, const Path& p);

}  // namespace editor::blk::detail
