#pragma once

// Helpers shared by the texture preview view files. Not part of the public API.

#include <filesystem>

#include "editor/texture_preview_view.hh"

namespace editor {
class Document;
}

namespace ui::texpreview::detail {

void syncPalette(TexturePreviewView& tp, const editor::Document& doc, const std::filesystem::path& image);

}  // namespace ui::texpreview::detail
