#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <exception>
#include <fstream>
#include <iterator>
#include <mutex>
#include <nlohmann/json.hpp>
#include <set>
#include <system_error>

#include "blocks.hh"
#include "editor/catalog.hh"
#include "editor/project.hh"
#include "editor/project/internal.hh"
#include "editor/skin_clips.hh"
#include "project_file.hh"
#include "scene.hh"

namespace fs = std::filesystem;

namespace editor {

namespace project_detail {

std::string utf8(const fs::path& p) {
    std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}
fs::path fromUtf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

}  // namespace project_detail

using namespace project_detail;

fs::path firstScene(const fs::path& project) {
    fs::path best;
    std::error_code ec;
    for (fs::directory_iterator it(project, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".scene" && (best.empty() || it->path().filename() < best))
            best = it->path().filename();
    return best;
}

std::vector<fs::path> loadBuildList(const fs::path& project) { return splash::readProjectScenes(project); }
bool saveBuildList(const fs::path& project, const std::vector<fs::path>& list) {
    return splash::writeProjectScenes(project, list);
}
splash::VramSettings loadVramSettings(const fs::path& project) { return splash::readProjectVram(project); }
bool saveVramSettings(const fs::path& project, const splash::VramSettings& vs) {
    return splash::writeProjectVram(project, vs);
}
splash::DiscSettings loadDiscSettings(const fs::path& project) { return splash::readProjectDisc(project); }
bool saveDiscSettings(const fs::path& project, const splash::DiscSettings& s) {
    return splash::writeProjectDisc(project, s);
}
splash::PlayerSettings loadPlayerSettings(const fs::path& project) { return splash::readProjectPlayer(project); }
bool savePlayerSettings(const fs::path& project, const splash::PlayerSettings& s) {
    return splash::writeProjectPlayer(project, s);
}

std::vector<fs::path> buildScenes(const fs::path& project, const fs::path& openScene) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (const fs::path& p : loadBuildList(project))
        if (fs::is_regular_file(project / p, ec)) out.push_back(p);
    if (out.empty()) out.push_back(openScene);
    return out;
}

}  // namespace editor
