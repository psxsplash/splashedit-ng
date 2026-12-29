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
#include "scene.hh"

namespace fs = std::filesystem;

namespace editor {

using namespace project_detail;

ImportWarning explainImportWarning(const std::string& warning) {
    // `sep`: the importer already ends the warning with its fix after the
    // last `sep`. `fix`: the fix to show (instead of that tail, when both).
    struct Rule {
        const char* needle;
        const char* sep;
        const char* fix;
    };
    static const Rule rules[] = {
        {" joints, psxsplash draws at most ", ": ",
         "Delete helper bones (IK targets, poles, twist bones) in the modelling tool so the skeleton has at most 64 "
         "joints, then "
         "export again"},
        {"mixes skinned and unskinned parts", ": ", nullptr},
        {" but no skin moves it", ": ", nullptr},
        {" weighted to more than one joint", "; ", nullptr},
        {" have no bone weights", ": ", nullptr},
        {"a non-uniform scale", ": ", nullptr},
        {"cubic-spline keys", ": ", nullptr},
        {" animations, a skin plays at most ", ": ",
         "Keep at most 32 animations in the file (delete unused actions before exporting); the first 32 are on the "
         "Skin component, "
         "swap others in by hand"},
        {"' moves no joint and was left out", nullptr,
         "Key the armature's bones instead of the object, or delete the animation in the modelling tool"},
        {"has no skeleton animation", nullptr,
         "Add an animation (action) to the armature in the modelling tool and export it with the model"},
        {"' could not be read: ", nullptr, "Bake the animation in the exporter (Bake Animation) and export again"},
        {"a texture was scaled down to ", nullptr,
         "Resize the texture to at most 256 x 256 in an image editor to choose how it is scaled"},
        {" was not found, the material is left untextured", nullptr,
         "Put the texture beside the model or in a textures/ folder next to it, then reimport"},
        {"a skin whose joints are not all in the scene", nullptr, "Export the whole armature together with the mesh"},
        {"points and lines were left out", nullptr,
         "Turn them into faces in the modelling tool if they should be drawn"},
        {"morph target (shape key) animation", nullptr, "Drive the motion with bones instead of shape keys"},
        {"the import settings were not saved", nullptr,
         "Make the models/ folder writable, then change a setting to save it again"},
        {" triangles, not the target ", nullptr,
         "Raise the Triangles target, or join UV islands and materials in the modelling tool so fewer seams hold it"},
        {"removed whole by simplifying", ": ", nullptr},
        {"have recomputed normals", nullptr,
         "Change the smoothing angle to choose which edges stay hard, or set Triangles to All to keep the file's "
         "normals"},
    };
    ImportWarning w{warning, {}};
    for (const Rule& r : rules) {
        if (warning.find(r.needle) == std::string::npos) continue;
        if (r.sep) {
            const size_t at = warning.rfind(r.sep);
            if (at != std::string::npos && at > warning.find(r.needle)) {
                w.problem = warning.substr(0, at);
                w.fix = warning.substr(at + std::string(r.sep).size());
            }
        }
        if (r.fix) w.fix = r.fix;
        if (!w.fix.empty() && w.fix[0] >= 'a' && w.fix[0] <= 'z') w.fix[0] = char(w.fix[0] - 'a' + 'A');
        break;
    }
    return w;
}

std::vector<fs::path> ModelWatcher::poll(const fs::path& project) {
    if (project != m_project) {
        m_seen.clear();
        m_project = project;
    }
    std::vector<fs::path> changed;
    if (project.empty()) return changed;
    std::set<fs::path> present;
    std::error_code ec;
    for (fs::directory_iterator d(project / "models", ec), end; !ec && d != end; d.increment(ec)) {
        const fs::path p = d->path();
        std::error_code sec;
        if (!splash::canImportModel(p) || !d->is_regular_file(sec)) continue;
        const fs::file_time_type sidecar = fs::last_write_time(splash::importSettingsPath(p), sec);
        if (sec) continue;  // no sidecar, not an imported model
        present.insert(p);
        const bool first = !m_seen.count(p);
        Seen& seen = m_seen[p];
        if (first || sidecar != seen.sidecar) {
            seen.sidecar = sidecar;
            std::string source;
            try {
                source = splash::loadImportSettings(p).source;
            } catch (const std::exception&) {
                source = seen.sourcePath;  // a sidecar being written; read it next time
            }
            if (source != seen.sourcePath) {
                seen.sourcePath = source;
                seen.source = source.empty() ? fs::file_time_type{} : fs::last_write_time(fromUtf8(source), sec);
            }
        }
        bool report = false;
        if (!seen.sourcePath.empty()) {
            const fs::file_time_type t = fs::last_write_time(fromUtf8(seen.sourcePath), sec);
            if (!sec && t != seen.source) {
                seen.source = t;
                std::error_code cec;
                if (!first) fs::copy_file(fromUtf8(seen.sourcePath), p, fs::copy_options::overwrite_existing, cec);
                report = !first && !cec;
            }
        }
        const fs::file_time_type t = fs::last_write_time(p, sec);
        if (!sec && t != seen.model) {
            report |= !first;
            seen.model = t;
        }
        if (report) changed.push_back(p);
    }
    for (auto it = m_seen.begin(); it != m_seen.end();)
        it = present.count(it->first) ? std::next(it) : m_seen.erase(it);
    return changed;
}

void RecentScenes::load() {
    m_items.clear();
    if (m_file.empty()) return;
    std::ifstream in(m_file);
    std::string line;
    while (std::getline(in, line) && m_items.size() < kMax) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) m_items.push_back(fromUtf8(line));
    }
}

void RecentScenes::add(const fs::path& scene) {
    m_items.erase(std::remove(m_items.begin(), m_items.end(), scene), m_items.end());
    m_items.insert(m_items.begin(), scene);
    if (m_items.size() > kMax) m_items.resize(kMax);
    save();
    if (m_onChange) m_onChange(m_items);
}

void RecentScenes::remove(const fs::path& scene) {
    auto it = std::remove(m_items.begin(), m_items.end(), scene);
    if (it == m_items.end()) return;
    m_items.erase(it, m_items.end());
    save();
    if (m_onChange) m_onChange(m_items);
}

void RecentScenes::save() const {
    if (m_file.empty()) return;
    std::error_code ec;
    if (m_file.has_parent_path()) fs::create_directories(m_file.parent_path(), ec);
    std::ofstream out(m_file, std::ios::binary);
    for (const fs::path& p : m_items) out << utf8(p) << "\n";
}

}  // namespace editor
