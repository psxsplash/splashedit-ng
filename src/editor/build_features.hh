// What the build list's other scenes need of the engine (splash::kOptionalFeatures), for the RAM meter: a
// game gives the memory of a feature to the heap only when none of its scenes needs it. Read from the
// files' text, so it costs no export.
#pragma once

#include <cstdint>
#include <filesystem>
#include <utility>
#include <vector>

#include "editor/file_cache.hh"

namespace editor {

// What the scene or prefab `file` needs: for its components and tables, and what its scripts, blocks and
// prefabs name.
// Each file read is added to `read`, and one already there is not read again.
uint32_t fileFeatures(const std::filesystem::path& root, const std::filesystem::path& file,
                      std::vector<std::filesystem::path>& read);

class BuildFeatures {
  public:
    // Looks at the files and reads them again when one changed. Call it about once a second. True when
    // features() changed. `open` is the open scene, which the live export knows better.
    bool update(const std::filesystem::path& root, const std::filesystem::path& open);
    uint32_t features() const { return m_features; }

  private:
    std::vector<std::filesystem::path> m_scenes;
    std::vector<std::pair<std::filesystem::path, FileStamp>> m_stamps;
    uint32_t m_features = 0;
};

}  // namespace editor
