#include "editor/project.hh"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstring>
#include <exception>
#include <fstream>
#include <iterator>
#include <mutex>
#include <set>
#include <system_error>

#include <nlohmann/json.hpp>

#include "blocks.hh"
#include "editor/catalog.hh"
#include "editor/project/internal.hh"
#include "editor/skin_clips.hh"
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

std::vector<fs::path> loadBuildList(const fs::path& project) {
    std::vector<fs::path> out;
    if (project.empty()) return out;
    std::ifstream in(project / "scenes.list", std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        if (!line.empty()) out.push_back(fromUtf8(line));
    }
    return out;
}

bool saveBuildList(const fs::path& project, const std::vector<fs::path>& list) {
    if (project.empty()) return false;
    std::ofstream out(project / "scenes.list", std::ios::binary | std::ios::trunc);
    for (const fs::path& p : list) {
        std::u8string u = p.generic_u8string();
        out << std::string(u.begin(), u.end()) << '\n';
    }
    out.close();
    return !out.fail();
}

splash::VramSettings loadVramSettings(const fs::path& project) {
    if (project.empty()) return {};
    return splash::readVramSettings(project / "vram.json");
}

bool saveVramSettings(const fs::path& project, const splash::VramSettings& vs) {
    if (project.empty()) return false;
    return splash::writeVramSettings(project / "vram.json", vs);
}

splash::DiscSettings loadDiscSettings(const fs::path& project) {
    if (project.empty()) return {};
    return splash::readDiscSettings(project / "disc.json");
}

bool saveDiscSettings(const fs::path& project, const splash::DiscSettings& s) {
    if (project.empty()) return false;
    return splash::writeDiscSettings(project / "disc.json", s);
}

splash::PlayerSettings loadPlayerSettings(const fs::path& project) {
    if (project.empty()) return {};
    return splash::readPlayerSettings(project / "player.json");
}

bool savePlayerSettings(const fs::path& project, const splash::PlayerSettings& s) {
    if (project.empty()) return false;
    return splash::writePlayerSettings(project / "player.json", s);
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
