// What the project's songs (its disc settings) take on the console, for the meters. Converting one takes a
// moment, so it runs beside the frame, and again only when the list or a song's file changes.
#pragma once

#include <filesystem>
#include <future>
#include <string>
#include <vector>

#include "editor/file_cache.hh"
#include "splashpack.hh"

namespace editor {

class SongSizes {
  public:
    // Looks at the files, starts a reading when they changed and takes in one that is done. Call it
    // about once a second. True when sizes() changed.
    bool update(const std::filesystem::path& projectRoot);
    // The songs that convert, in the list's order.
    const std::vector<splash::SongSize>& sizes() const { return m_sizes; }
    void wait();  // for a reading that runs (tests)

  private:
    using Stamps = std::vector<std::pair<std::filesystem::path, FileStamp>>;
    Stamps m_stamps;
    std::vector<splash::SongSize> m_sizes;
    std::future<std::vector<splash::SongSize>> m_job;
};

}  // namespace editor
