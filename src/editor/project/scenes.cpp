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
#include "project_file.hh"
#include "scene.hh"

namespace fs = std::filesystem;

namespace editor {

using namespace project_detail;

std::vector<TemplateInfo> listTemplates(const fs::path& templatesDir) {
    std::vector<TemplateInfo> out;
    std::error_code ec;
    for (fs::directory_iterator it(templatesDir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code dec;
        if (!it->is_directory(dec)) continue;
        TemplateInfo t;
        t.id = utf8(it->path().filename());
        if (t.id == "empty") continue;
        std::ifstream in(it->path() / "template.json", std::ios::binary);
        if (!in) continue;
        nlohmann::json j = nlohmann::json::parse(in, nullptr, false);
        if (!j.is_object() || !j.contains("name") || !j["name"].is_string()) continue;
        t.name = j["name"].get<std::string>();
        if (t.name.empty()) continue;
        if (j.contains("description")) {
            if (!j["description"].is_string()) continue;
            t.description = j["description"].get<std::string>();
        }
        if (j.contains("order")) {
            if (!j["order"].is_number_integer()) continue;
            t.order = j["order"].get<int>();
        }
        t.dir = it->path();
        out.push_back(std::move(t));
    }
    std::sort(out.begin(), out.end(), [](const TemplateInfo& a, const TemplateInfo& b) {
        return a.order != b.order ? a.order < b.order : a.name != b.name ? a.name < b.name : a.id < b.id;
    });
    TemplateInfo empty;
    empty.id = "empty";
    empty.name = "Empty";
    empty.description = "An empty scene with meshes/, textures/ and scripts/ folders, ready for your own content.";
    out.insert(out.begin(), std::move(empty));
    return out;
}

NewProject createProject(const fs::path& dir, const TemplateInfo* tmpl) {
    NewProject r;
    if (dir.empty()) {
        r.error = "no folder given";
        return r;
    }
    if (fs::path existing = firstScene(dir); !existing.empty()) {
        r.error = utf8(dir.filename()) + " already holds a project (" + utf8(existing) +
                  "): use File > Open Project";
        return r;
    }
    std::string stem = utf8(dir.filename());
    if (stem.empty() || stem == "." || stem == "..") stem = "main";
    const fs::path scene = fromUtf8(stem + ".scene");
    std::error_code ec;

    // The template's files (relative to its folder) and where each goes.
    std::vector<std::pair<fs::path, fs::path>> files;
    if (tmpl && !tmpl->dir.empty()) {
        std::vector<fs::path> topScenes;
        for (fs::recursive_directory_iterator it(tmpl->dir, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code fec;
            if (!it->is_regular_file(fec)) continue;
            fs::path rel = it->path().lexically_relative(tmpl->dir);
            if (rel == fs::path("template.json")) continue;
            if (rel.extension() == ".scene" && !rel.has_parent_path()) topScenes.push_back(rel);
            files.emplace_back(rel, rel);
        }
        if (ec) {
            r.error = "could not read template " + utf8(tmpl->dir) + ": " + ec.message();
            return r;
        }
        if (topScenes.empty()) {
            r.error = "template " + tmpl->id + " has no scene";
            return r;
        }
        if (topScenes.size() == 1) {
            for (auto& [from, to] : files)
                if (from == topScenes[0]) to = scene;
            r.scene = scene;
        } else {
            // The template's build list says which scene the game starts
            // on; without one (or with none of its entries among the top
            // scenes) the alphabetically first opens.
            std::sort(topScenes.begin(), topScenes.end());
            r.scene = topScenes[0];
            for (const fs::path& p : loadBuildList(tmpl->dir))
                if (std::find(topScenes.begin(), topScenes.end(), p) != topScenes.end()) {
                    r.scene = p;
                    break;
                }
        }
        for (const auto& [from, to] : files)
            if (fs::exists(dir / to, ec)) {
                r.error = utf8(fs::path(to.generic_u8string())) + " already exists in " +
                          utf8(dir.filename());
                r.scene.clear();
                return r;
            }
    }

    for (const char* sub : {"meshes", "textures", "scripts"}) {
        fs::create_directories(dir / sub, ec);
        if (ec) {
            r.error = "could not create " + utf8(dir / sub) + ": " + ec.message();
            r.scene.clear();
            return r;
        }
    }
    if (tmpl && !tmpl->dir.empty()) {
        // A copy that fails part way takes back what it copied, so the
        // folder can be tried again.
        std::vector<fs::path> copied;
        for (const auto& [from, to] : files) {
            const fs::path dest = dir / to;
            if (dest.has_parent_path()) fs::create_directories(dest.parent_path(), ec);
            if (!ec) fs::copy_file(tmpl->dir / from, dest, fs::copy_options::none, ec);
            if (ec) {
                r.error = "could not copy " + utf8(fs::path(from.generic_u8string())) + ": " + ec.message();
                r.scene.clear();
                std::error_code rec;
                for (const fs::path& p : copied) fs::remove(p, rec);
                return r;
            }
            copied.push_back(dest);
        }
        splash::createProjectFile(dir);  // refused, the project keeps the older files, which work too
        return r;
    }
    try {
        splash::saveScene(splash::Scene{}, dir / scene);
    } catch (const std::exception& e) {
        r.error = e.what();
        return r;
    }
    r.scene = scene;
    splash::createProjectFile(dir);  // refused, the project keeps the older files, which work too
    return r;
}

bool isProject(const fs::path& dir) { return !dir.empty() && !firstScene(dir).empty(); }

fs::path projectStartScene(const fs::path& dir) {
    if (!isProject(dir)) return {};
    std::error_code ec;
    for (const fs::path& p : loadBuildList(dir))
        if (!p.has_parent_path() && p.extension() == ".scene" && fs::is_regular_file(dir / p, ec)) return p;
    return firstScene(dir);
}

NewProject createScene(const fs::path& project, const std::string& rawName, const fs::path& openScene) {
    NewProject r;
    std::string name = rawName;
    while (!name.empty() && (name.back() == ' ' || name.back() == '\t')) name.pop_back();
    name.erase(0, std::min(name.size(), name.find_first_not_of(" \t")));
    if (name.size() > 6 && name.compare(name.size() - 6, 6, ".scene") == 0) name.resize(name.size() - 6);
    if (project.empty()) {
        r.error = "no project is open";
        return r;
    }
    if (name.empty()) {
        r.error = "enter a scene name";
        return r;
    }
    if (name.find_first_of("/\\:") != std::string::npos || name == "." || name == "..") {
        r.error = "a scene name cannot hold / \\ or :";
        return r;
    }
    const fs::path scene = fromUtf8(name + ".scene");
    std::error_code ec;
    if (fs::exists(project / scene, ec)) {
        r.error = utf8(scene) + " already exists in " + utf8(project.filename());
        return r;
    }
    try {
        splash::saveScene(splash::Scene{}, project / scene);
    } catch (const std::exception& e) {
        r.error = e.what();
        return r;
    }
    std::vector<fs::path> list = loadBuildList(project);
    if (list.empty() && !openScene.empty() && openScene.lexically_normal() != scene) list.push_back(openScene);
    list.push_back(scene);
    if (!saveBuildList(project, list)) {
        r.error = "could not write " + utf8(splash::projectSettingsFile(project, "scenes.list"));
        fs::remove(project / scene, ec);
        return r;
    }
    r.scene = scene;
    return r;
}

std::string safeFileStem(const std::string& name) {
    std::string out;
    for (unsigned char c : name)
        if (c >= 0x20 && c != 0x7f && !std::strchr("<>:\"/\\|?*", c)) out += char(c);
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    out.erase(0, std::min(out.size(), out.find_first_not_of(" .")));
    std::string upper = out.substr(0, out.find('.'));
    for (char& c : upper) c = char(std::toupper(static_cast<unsigned char>(c)));
    static const char* kReserved[] = {"CON", "PRN", "AUX", "NUL"};
    bool reserved = false;
    for (const char* n : kReserved) reserved |= upper == n;
    if (upper.size() == 4 && (upper.rfind("COM", 0) == 0 || upper.rfind("LPT", 0) == 0) && upper[3] >= '1' && upper[3] <= '9')
        reserved = true;
    if (reserved) out += '_';
    return out;
}

std::string exportFileStem(const fs::path& project, const std::string& sceneStem) {
    if (!project.empty()) {
        if (std::string v = safeFileStem(loadDiscSettings(project).volume); !v.empty()) return v;
        fs::path folder = project.filename();
        if (folder.empty()) folder = project.parent_path().filename();  // a trailing separator
        if (std::string v = safeFileStem(utf8(folder)); !v.empty()) return v;
    }
    if (std::string v = safeFileStem(sceneStem); !v.empty()) return v;
    return "disc";
}

std::optional<fs::path> sceneInProject(const fs::path& project, const fs::path& file) {
    if (project.empty() || file.empty()) return std::nullopt;
    std::error_code ec;
    fs::path root = fs::weakly_canonical(project, ec);
    if (ec) return std::nullopt;
    fs::path target = fs::weakly_canonical(file, ec);
    if (ec) return std::nullopt;
    fs::path rel = target.lexically_relative(root);
    if (rel.empty() || rel == "." || *rel.begin() == "..") return std::nullopt;
    if (rel.extension() != ".scene") rel += ".scene";
    return rel;
}

}  // namespace editor
