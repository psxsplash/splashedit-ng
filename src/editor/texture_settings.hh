// An image's texture settings (<image>.texture.json, core/texture.hh) as the editor reads and
// edits them: each change is one undo step, after which everything showing the image loads it again.
#pragma once

#include <optional>
#include <string>

#include "texture.hh"

namespace editor {

class Document;

struct TextureSettingsState {
    bool exists = false;               // the file is there
    splash::TextureSettings settings;  // the defaults when absent or broken
    std::string error;                 // why the file does not parse
    std::string text;                  // its bytes, which tell one version from another
};
// The settings of a project image, read again after every document revision. UI thread only; the
// reference holds until the next call.
const TextureSettingsState& textureSettings(const Document& doc, const std::string& texPath);

// Sets the image's transparent colour as one undo step; nullopt removes the file, a broken one too.
// False, with `error`, when the file cannot be written.
bool setTextureKey(Document& doc, const std::string& texPath, const std::optional<splash::TextureKey>& key,
                   std::string* error = nullptr);

}  // namespace editor
