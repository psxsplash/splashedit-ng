#include "editor/song_sizes.hh"

#include <chrono>

#include "disc.hh"
#include "editor/project.hh"

namespace fs = std::filesystem;

namespace editor {

bool SongSizes::update(const fs::path& projectRoot) {
    if (m_job.valid()) {
        if (m_job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        std::vector<splash::SongSize> sizes = m_job.get();
        const bool changed = sizes != m_sizes;
        m_sizes = std::move(sizes);
        return changed;
    }
    Stamps stamps;
    if (!projectRoot.empty()) {
        stamps.push_back({projectRoot / "disc.json", fileStamp(projectRoot / "disc.json")});
        for (const std::string& s : loadDiscSettings(projectRoot).songs) {
            const fs::path p = projectRoot / fs::path(std::u8string(s.begin(), s.end()));
            stamps.push_back({p, fileStamp(p)});
        }
    }
    if (stamps == m_stamps) return false;
    m_stamps = std::move(stamps);
    m_job = std::async(std::launch::async, [projectRoot] {
        return projectRoot.empty() ? std::vector<splash::SongSize>{} : splash::songSizes(projectRoot, loadDiscSettings(projectRoot).songs);
    });
    return false;
}

void SongSizes::wait() {
    if (m_job.valid()) m_job.wait();
}

}  // namespace editor
