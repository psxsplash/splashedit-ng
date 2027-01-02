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

namespace assets::detail {

std::string refusal(const AssetIndex& index, const AssetReferences& refs, const AssetEntry& e,
                    const std::string& openScene, bool deleting) {
    const std::string os = normal(openScene);
    if (!os.empty() && (e.path == os || (e.type == AssetType::Folder && inside(os, e.path))))
        return std::string(e.type == AssetType::Folder ? "it holds" : "it is") + " the open scene" +
               (deleting ? "" : "; use Save As to give the scene another name");
    // A scene that could not be read may name it: its reference could not be updated.
    for (const auto& [scene, why] : refs.unreadable()) {
        std::string text;
        if (FILE* f = std::fopen(utf8(index.project() / fromUtf8(scene)).c_str(), "rb")) {
            char buf[4096];
            for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
            std::fclose(f);
        }
        std::vector<std::string> names{e.path};
        if (e.type == AssetType::Model)
            for (const std::string& o : modelOutputs(index, e.path)) names.push_back(o);
        for (const std::string& n : names)
            if (text.find("\"" + n + "\"") != std::string::npos ||
                (e.type == AssetType::Folder && text.find("\"" + n + "/") != std::string::npos))
                return scene + " names it but could not be read (" + why +
                       "), so its reference could not be updated. Fix or remove " + scene + " first";
    }
    if (!deleting) return {};
    const std::vector<AssetRef> used = refs.to(index, e.path);
    if (used.empty()) return {};
    std::string where;
    std::set<std::string> listed;
    for (const AssetRef& r : used) {
        const std::string one = (r.object.empty() ? r.field : r.object) + " in " + r.scene;
        if (!listed.insert(one).second) continue;
        if (listed.size() > 3) continue;
        where += (where.empty() ? "" : ", ") + one;
    }
    if (listed.size() > 3) where += " and " + std::to_string(listed.size() - 3) + " more";
    return std::string("it is used by ") + where + "; deleting it would break " +
           (used.size() == 1 ? "that reference" : "those references") + ". Point them at another file first";
}

}  // namespace assets::detail

namespace {

// Checks a name typed for `e`: trimmed, no separators, not hidden; a file
// keeps its extension (added when left out). Empty with `*error` set when bad.
std::string checkName(const AssetEntry& e, const std::string& rawName, std::string* error) {
    std::string name = rawName;
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back()))) name.pop_back();
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.front()))) name.erase(name.begin());
    if (name.empty()) {
        *error = "the name is empty";
        return {};
    }
    if (name.find_first_of("/\\:") != std::string::npos || name == "." || name == "..") {
        *error = "a name cannot hold / \\ or :";
        return {};
    }
    if (name[0] == '.') {
        *error = "a name starting with '.' would hide the file";
        return {};
    }
    if (e.type != AssetType::Folder) {
        const std::string ext = utf8(fromUtf8(e.name).extension());
        const std::string got = utf8(fromUtf8(name).extension());
        if (got.empty())
            name += ext;
        else if (lower(got) != lower(ext)) {
            *error = "keep the " + ext + " extension: the file would change type";
            return {};
        }
    }
    return name;
}

}  // namespace

namespace assets::detail {

// The texture settings of each image in `moves` go with it.
void addTextureSettings(const fs::path& root, std::vector<std::pair<std::string, std::string>>& moves) {
    std::error_code ec;
    for (size_t i = 0, n = moves.size(); i < n; ++i) {
        const auto [from, to] = moves[i];
        if (fs::is_regular_file(root / fromUtf8(from + splash::kTextureSettingsSuffix), ec))
            moves.push_back({from + splash::kTextureSettingsSuffix, to + splash::kTextureSettingsSuffix});
    }
}

// The plan for `e` to become `to` (a path in the project): the moves and the checks they share.
AssetPlan planTo(const AssetIndex& index, const AssetReferences& refs, const AssetEntry& e, const std::string& to,
                 const std::string& openScene) {
    AssetPlan r;
    r.path = to;
    if (to == e.path) return r;
    const fs::path root = index.project();
    std::error_code ec;
    const bool sameFile =
        fs::exists(root / fromUtf8(to), ec) && fs::equivalent(root / fromUtf8(to), root / fromUtf8(e.path), ec);
    if (!sameFile && fs::exists(root / fromUtf8(to), ec)) {
        r.error = to + " already exists";
        return r;
    }
    if (!e.madeBy.empty()) {
        r.error =
            "the import of " + e.madeBy + " wrote it and writes it again on the next import; rename the model instead";
        return r;
    }
    if (e.type == AssetType::Folder)
        for (const AssetEntry& c : index.entries())
            if (inside(c.path, e.path) && !c.madeBy.empty() && !inside(c.madeBy, e.path)) {
                r.error = "it holds " + c.path + ", which the import of " + c.madeBy +
                          " wrote and writes there again on the next import";
                return r;
            }
    if (e.type == AssetType::Folder && inside(to, e.path)) {
        r.error = "a folder cannot go inside itself";
        return r;
    }
    if (std::string why = refusal(index, refs, e, openScene, false); !why.empty()) {
        r.error = why;
        return r;
    }
    r.moves.push_back({e.path, to});
    if (e.type == AssetType::Model && fs::exists(root / fromUtf8(e.path + kSidecar), ec)) {
        r.moves.push_back({e.path + kSidecar, to + kSidecar});
        // Outputs in folders of their own stay there: the sidecar names them.
        if (!outputsOfModel(root / fromUtf8(e.path)).folder.starts_with("models/")) return r;
        const std::vector<std::string> outputs = modelOutputs(index, e.path);
        if (parentOf(to) != parentOf(e.path) && !outputs.empty()) {
            r.error = "its import wrote " + outputs.front() + (outputs.size() > 1 ? " and more" : "") +
                      " in models/, named after it, and imports only write there; rename it in place instead";
            r.moves.clear();
            return r;
        }
        // The outputs follow the new import name.
        const std::string from = "models/" + splash::importName(fromUtf8(e.name));
        const std::string dest = "models/" + splash::importName(fromUtf8(to).filename());
        if (from != dest)
            for (const std::string& o : outputs) {
                if (index.find(parentOf(o)) && index.find(parentOf(o))->madeBy == e.path)
                    continue;  // moves with its folder
                const std::string moved = dest + o.substr(from.size());
                if (fs::exists(root / fromUtf8(moved), ec)) {
                    r.error = moved + " already exists";
                    r.moves.clear();
                    return r;
                }
                r.moves.push_back({o, moved});
            }
    }
    addTextureSettings(root, r.moves);
    return r;
}

}  // namespace assets::detail

AssetPlan planRename(const AssetIndex& index, const AssetReferences& refs, const std::string& asset,
                     const std::string& rawName, const std::string& openScene) {
    AssetPlan r;
    const AssetEntry* e = index.find(asset);
    if (!e) {
        r.error = asset + " is not in the project any more";
        return r;
    }
    const std::string name = checkName(*e, rawName, &r.error);
    if (name.empty()) return r;
    return planTo(index, refs, *e, join(e->folder, name), openScene);
}

AssetPlan planMove(const AssetIndex& index, const AssetReferences& refs, const std::string& asset,
                   const std::string& folder, const std::string& openScene) {
    AssetPlan r;
    const AssetEntry* e = index.find(asset);
    if (!e) {
        r.error = asset + " is not in the project any more";
        return r;
    }
    const std::string f = normal(folder);
    if (!f.empty() && (!index.find(f) || index.find(f)->type != AssetType::Folder)) {
        r.error = f + " is not a folder of the project";
        return r;
    }
    if (f == e->folder) {
        r.path = e->path;  // already there
        return r;
    }
    return planTo(index, refs, *e, join(f, e->name), openScene);
}

std::vector<std::string> deletionSet(const AssetIndex& index, const std::string& asset) {
    std::vector<std::string> out;
    const AssetEntry* e = index.find(asset);
    if (!e) return out;
    out.push_back(asset);
    std::error_code ec;
    if (e->type == AssetType::Model) {
        if (fs::exists(index.project() / fromUtf8(asset + kSidecar), ec)) out.push_back(asset + kSidecar);
        for (const std::string& o : modelOutputs(index, asset)) out.push_back(o);
    }
    if (e->type == AssetType::Folder)
        for (const AssetEntry& c : index.entries())
            if (inside(c.path, asset)) out.push_back(c.path);
    for (size_t i = 0, n = out.size(); i < n; ++i)
        if (fs::is_regular_file(index.project() / fromUtf8(out[i] + splash::kTextureSettingsSuffix), ec))
            out.push_back(out[i] + splash::kTextureSettingsSuffix);
    return out;
}

AssetPlan planDelete(const AssetIndex& index, const AssetReferences& refs, const std::string& asset,
                     const std::string& openScene) {
    AssetPlan r;
    const AssetEntry* e = index.find(asset);
    if (!e) {
        r.error = asset + " is not in the project any more";
        return r;
    }
    if (std::string why = refusal(index, refs, *e, openScene, true); !why.empty()) {
        r.error = why;
        return r;
    }
    // Into a fresh numbered folder of the project's .trash/, keeping the paths.
    const fs::path root = index.project();
    std::error_code ec;
    std::string bin;
    for (int n = 1;; ++n) {
        bin = std::string(kTrash) + "/" + std::to_string(n);
        if (!fs::exists(root / fromUtf8(bin), ec)) break;
    }
    r.trash = true;
    r.path = bin + "/" + asset;
    std::vector<std::string> set = deletionSet(index, asset);
    for (const std::string& p : set) {
        bool covered = false;  // inside a folder already going
        for (const auto& m : r.moves) covered = covered || inside(p, m.first);
        if (!covered && fs::exists(root / fromUtf8(p), ec)) r.moves.push_back({p, bin + "/" + p});
    }
    return r;
}

int emptyOldTrash(const fs::path& project, fs::file_time_type now, std::chrono::hours maxAge) {
    const fs::path trash = project / kTrash;
    std::error_code ec;
    if (project.empty() || !fs::is_directory(trash, ec)) return 0;
    std::vector<fs::path> old;
    for (fs::directory_iterator it(trash, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (name.empty() || !std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isdigit(c); }))
            continue;
        std::error_code tec;
        const fs::file_time_type t = fs::last_write_time(it->path(), tec);
        if (!tec && t + maxAge < now) old.push_back(it->path());
    }
    int removed = 0;
    for (const fs::path& p : old) {
        std::error_code rec;
        if (fs::remove_all(p, rec) != static_cast<std::uintmax_t>(-1) && !rec) ++removed;
    }
    if (fs::is_empty(trash, ec) && !ec) fs::remove(trash, ec);
    return removed;
}

}  // namespace editor
