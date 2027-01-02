#include <algorithm>
#include <cctype>
#include <cstdio>
#include <memory>
#include <optional>
#include <set>
#include <system_error>

#include "audio.hh"
#include "blocks.hh"
#include "editor/asset_browser.hh"
#include "editor/asset_browser/internal.hh"
#include "editor/document.hh"
#include "editor/project.hh"
#include "import.hh"
#include "texture.hh"

namespace editor {

namespace fs = std::filesystem;
using namespace assets::detail;

bool AssetIndex::scan(const fs::path& project) {
    std::vector<AssetEntry> found, settings;
    std::set<std::string> files;  // every file seen, sidecars included
    std::error_code ec;
    if (!project.empty() && fs::is_directory(project, ec)) {
        fs::recursive_directory_iterator it(project, fs::directory_options::skip_permission_denied, ec), end;
        for (; !ec && it != end; it.increment(ec)) {
            const fs::directory_entry& d = *it;
            const std::string name = utf8(d.path().filename());
            std::error_code sec;
            const bool dir = d.is_directory(sec);
            if (name.empty() || name[0] == '.') {
                if (dir) it.disable_recursion_pending();
                continue;
            }
            const std::string rel = utf8(d.path().lexically_relative(project));
            files.insert(rel);
            if (!dir && endsWith(lower(name), kSidecar)) continue;
            AssetEntry e;
            e.path = rel;
            e.name = name;
            e.folder = parentOf(rel);
            e.type = classifyAsset(d.path(), dir);
            if (!dir) e.size = d.file_size(sec);
            e.mtime = d.last_write_time(sec);
            if (!dir && endsWith(lower(name), splash::kTextureSettingsSuffix))
                settings.push_back(std::move(e));
            else
                found.push_back(std::move(e));
        }
    }
    // An image's texture settings are not listed: they go where it goes. Without their image they are.
    for (AssetEntry& s : settings) {
        const std::string image = s.path.substr(0, s.path.size() - std::string(splash::kTextureSettingsSuffix).size());
        const auto it = std::find_if(found.begin(), found.end(), [&](const AssetEntry& e) {
            return e.path == image && e.type == AssetType::Texture;
        });
        if (it != found.end())
            it->settingsTime = s.mtime;
        else
            found.push_back(std::move(s));
    }
    // What each imported model (one in models/ with a sidecar) wrote.
    struct Imported {
        std::string path;
        splash::ImportOutputs outputs;
    };
    std::vector<Imported> models;
    for (const AssetEntry& m : found) {
        if (m.type == AssetType::Model && startsWith(m.path, "models/") && files.count(m.path + kSidecar))
            models.push_back({m.path, outputsOfModel(project / fromUtf8(m.path))});
    }
    // One model's folder can lie in another's (models/car.glb, models/car/wheel.glb): the inner one's first.
    std::stable_sort(models.begin(), models.end(), [](const Imported& a, const Imported& b) {
        return a.outputs.folder.size() > b.outputs.folder.size();
    });
    for (const Imported& m : models)
        for (AssetEntry& e : found)
            if (e.madeBy.empty() && e.type != AssetType::Folder && e.path != m.path &&
                splash::isImportOutput(m.outputs, e.path))
                e.madeBy = m.path;
    // A folder a model's import made, with nothing else in it.
    for (const Imported& m : models)
        for (const std::string& folder : {m.outputs.folder, m.outputs.textures}) {
            const std::string inner = folder.substr(0, folder.rfind('/') + 1);
            if (inner == "models/") continue;
            for (AssetEntry& d : found) {
                const std::string in = d.path + "/";
                if (d.type != AssetType::Folder || !startsWith(in, inner) || !d.madeBy.empty()) continue;
                bool any = false, only = true;
                for (const AssetEntry& e : found)
                    if (e.type != AssetType::Folder && startsWith(e.path, in)) any = true, only &= e.madeBy == m.path;
                if (any && only) d.madeBy = m.path;
            }
        }
    std::sort(found.begin(), found.end(), [](const AssetEntry& a, const AssetEntry& b) {
        if (a.folder != b.folder) return a.folder < b.folder;
        const bool fa = a.type == AssetType::Folder, fb = b.type == AssetType::Folder;
        if (fa != fb) return fa;
        const std::string la = lower(a.name), lb = lower(b.name);
        return la != lb ? la < lb : a.name < b.name;
    });
    bool changed = project != m_project || found.size() != m_entries.size();
    for (size_t i = 0; !changed && i < found.size(); ++i) {
        const AssetEntry &a = found[i], &b = m_entries[i];
        // A folder's own time is not compared: on Windows the time a listing
        // reports for a folder can move by a few milliseconds between two
        // scans of an unchanged tree. What a folder holds is compared
        // through its own entries.
        const bool timeMoved =
            a.type != AssetType::Folder && (a.mtime != b.mtime || a.settingsTime != b.settingsTime);
        changed = a.path != b.path || a.size != b.size || timeMoved || a.type != b.type || a.madeBy != b.madeBy;
    }
    if (!changed) return false;
    m_project = project;
    m_entries = std::move(found);
    m_byPath.clear();
    for (size_t i = 0; i < m_entries.size(); ++i) m_byPath[m_entries[i].path] = i;
    ++m_generation;
    return true;
}

const AssetEntry* AssetIndex::find(const std::string& path) const {
    auto it = m_byPath.find(path);
    return it == m_byPath.end() ? nullptr : &m_entries[it->second];
}

std::vector<std::string> AssetIndex::folders() const {
    std::vector<std::string> out{""};
    for (const AssetEntry& e : m_entries)
        if (e.type == AssetType::Folder) out.push_back(e.path);
    std::sort(out.begin() + 1, out.end());
    return out;
}

std::vector<const AssetEntry*> AssetIndex::children(const std::string& folder) const {
    std::vector<const AssetEntry*> out;
    for (const AssetEntry& e : m_entries)
        if (e.folder == folder) out.push_back(&e);
    return out;
}

std::vector<const AssetEntry*> filterAssets(const AssetIndex& index, const AssetFilter& filter) {
    std::vector<std::string> words;
    {
        std::string w;
        for (char c : filter.query + " ") {
            if (std::isspace(static_cast<unsigned char>(c))) {
                if (!w.empty()) words.push_back(lower(w));
                w.clear();
            } else {
                w += c;
            }
        }
    }
    if (words.empty() && filter.types == 0) return index.children(filter.folder);
    std::vector<const AssetEntry*> out;
    for (const AssetEntry& e : index.entries()) {
        if (e.type == AssetType::Folder || !inside(e.path, filter.folder)) continue;
        if (filter.types && !(filter.types & (1u << static_cast<unsigned>(e.type)))) continue;
        const std::string name = lower(e.name);
        bool all = true;
        for (const std::string& w : words) all = all && name.find(w) != std::string::npos;
        if (all) out.push_back(&e);
    }
    return out;
}

}  // namespace editor
