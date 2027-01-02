#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <system_error>

#include "audio.hh"
#include "blocks.hh"
#include "editor/asset_browser.hh"
#include "editor/asset_browser/internal.hh"
#include "editor/document.hh"
#include "editor/file_swaps.hh"
#include "editor/project.hh"
#include "import.hh"
#include "project_file.hh"

namespace editor {

namespace fs = std::filesystem;
using namespace assets::detail;

namespace {

// Moves each (from, to) pair, making the destination's folder; undoes the
// ones done when one fails.
std::string moveAll(const fs::path& root, const std::vector<std::pair<std::string, std::string>>& moves) {
    std::error_code ec;
    for (size_t i = 0; i < moves.size(); ++i) {
        const fs::path to = root / fromUtf8(moves[i].second);
        fs::create_directories(to.parent_path(), ec);
        ec.clear();
        const fs::path from = root / fromUtf8(moves[i].first);
        if (fs::exists(to, ec) && !fs::equivalent(from, to, ec))
            ec = std::make_error_code(std::errc::file_exists);
        else
            fs::rename(from, to, ec);
        if (ec) {
            const std::string why = "could not move " + moves[i].first + " to " + moves[i].second + ": " + ec.message();
            for (size_t j = i; j-- > 0;) {
                std::error_code back;
                fs::rename(root / fromUtf8(moves[j].second), root / fromUtf8(moves[j].first), back);
            }
            return why;
        }
    }
    return {};
}

std::vector<std::pair<std::string, std::string>> reversed(
    const std::vector<std::pair<std::string, std::string>>& moves) {
    std::vector<std::pair<std::string, std::string>> r;
    for (size_t i = moves.size(); i-- > 0;) r.push_back({moves[i].second, moves[i].first});
    return r;
}

// The project's shared fonts, their files where `moves` puts them. How many
// changed; -1 when the project file could not be read or written.
int moveProjectFonts(const fs::path& root, const std::vector<std::pair<std::string, std::string>>& moves) {
    return splash::moveProjectFontFiles(root, [&](const std::string& p) { return movedPath(p, moves); });
}

// Removes `dir` and its parents up to (not including) `stop` while empty.
void pruneEmpty(const fs::path& stop, fs::path dir) {
    std::error_code ec;
    auto inside = [&](const fs::path& d) {
        fs::path rel = d.lexically_relative(stop);
        return !rel.empty() && *rel.begin() != "..";
    };
    while (!dir.empty() && dir != stop && inside(dir) && fs::is_directory(dir, ec) && fs::is_empty(dir, ec)) {
        fs::remove(dir, ec);
        if (ec) return;
        dir = dir.parent_path();
    }
}

std::string g_historyError;

// The files a plan moved (and the saved scenes it rewrote), and the open
// scene before and after its references were updated: one undo step.
class AssetFilesCommand : public Command {
  public:
    struct SceneFile {
        std::string path;
        std::string before, after;
    };
    fs::path root;
    std::vector<std::pair<std::string, std::string>> moves;
    std::vector<SceneFile> scenes;
    bool sceneChanged = false;
    splash::Scene before, after;
    std::vector<std::string> recheck;  // asset paths the document should look up again
    // Files whose contents change too, at the moved path: `after` once moved,
    // `before` put back before moving back.
    struct Swap {
        std::string path;  // where the file is after the moves
        std::string before, after;
    };
    std::vector<Swap> swaps;
    bool prune = false;  // folders the moves left empty go

    void apply(Document& doc) override {
        if (!m_first) {
            if (std::string why = moveAll(root, moves); !why.empty()) g_historyError = "Redo: " + why;
            if (moveProjectFonts(root, moves) < 0) g_historyError = "Redo: could not write the project file";
            for (const Swap& s : swaps)
                if (!writeBytes(root / fromUtf8(s.path), s.after)) g_historyError = "Redo: could not write " + s.path;
            for (const SceneFile& s : scenes)
                if (!writeBytes(root / fromUtf8(s.path), s.after)) g_historyError = "Redo: could not write " + s.path;
        }
        m_first = false;
        if (prune) pruneFrom(moves);
        if (sceneChanged) doc.sceneMut() = after;
        // Prefab files moved or rewritten: what the instances show, again.
        doc.resolvePrefabs();
        if (!recheck.empty()) doc.refreshAssets(recheck);
        log(moves);
    }
    void revert(Document& doc) override {
        for (const SceneFile& s : scenes)
            if (!writeBytes(root / fromUtf8(s.path), s.before)) g_historyError = "Undo: could not write " + s.path;
        for (const Swap& s : swaps)
            if (!writeBytes(root / fromUtf8(s.path), s.before)) g_historyError = "Undo: could not write " + s.path;
        if (std::string why = moveAll(root, reversed(moves)); !why.empty()) g_historyError = "Undo: " + why;
        if (moveProjectFonts(root, reversed(moves)) < 0) g_historyError = "Undo: could not write the project file";
        // A trashed file back home leaves its trash folder empty.
        for (const auto& [from, to] : moves) pruneEmpty(root / ".trash", (root / fromUtf8(to)).parent_path());
        if (prune) pruneFrom(reversed(moves));
        if (sceneChanged) doc.sceneMut() = before;
        doc.resolvePrefabs();
        if (!recheck.empty()) doc.refreshAssets(recheck);
        log(reversed(moves));
    }

  private:
    // The emptied folders the files left, up to the top one (models/, meshes/, textures/).
    void pruneFrom(const std::vector<std::pair<std::string, std::string>>& m) {
        for (const auto& [from, to] : m)
            pruneEmpty(root / fromUtf8(from.substr(0, from.find('/'))), (root / fromUtf8(from)).parent_path());
    }
    void log(const std::vector<std::pair<std::string, std::string>>& m) {
        for (const auto& [from, to] : m) g_movedLog.push_back({root / fromUtf8(from), root / fromUtf8(to)});
    }
    bool m_first = true;

  public:
    static std::vector<std::pair<fs::path, fs::path>> g_movedLog;
};

std::vector<std::pair<fs::path, fs::path>> AssetFilesCommand::g_movedLog;

}  // namespace

namespace {

// applyAssetPlan, with the contents of `swaps` changed as part of the step.
AssetOp applyPlan(Document& doc, const AssetIndex& index, const std::string& openScene, const AssetPlan& plan,
                  std::vector<AssetFilesCommand::Swap> swaps, bool prune = false) {
    AssetOp r;
    r.path = plan.path;
    if (!plan.error.empty()) {
        r.error = plan.error;
        return r;
    }
    if (plan.moves.empty()) return r;
    const fs::path root = index.project();
    auto cmd = std::make_unique<AssetFilesCommand>();
    cmd->root = root;
    cmd->moves = plan.moves;
    cmd->swaps = std::move(swaps);
    cmd->prune = prune;
    // Every other scene file naming a moved file, rewritten. Worked out before
    // anything moves, so a scene that cannot be read stops it untouched.
    if (!plan.trash)
        for (const AssetEntry& e : index.entries()) {
            if (!refersToAssets(e.type) || e.path == normal(openScene)) continue;
            AssetFilesCommand::SceneFile sf;
            sf.path = movedPath(e.path, plan.moves);  // a scene inside a moved folder is rewritten where it lands
            const fs::path file = root / fromUtf8(e.path);
            if (!readBytes(file, &sf.before)) {
                r.error = "could not read " + e.path;
                return r;
            }
            splash::Scene s;
            splash::ExtraKeys prefabExtra;
            try {
                s = loadReferrer(file, e.type, &prefabExtra);
            } catch (const std::exception&) {
                continue;  // the plan was refused when it names a moved file
            }
            const int n = updateReferences(s, plan.moves, nullptr);
            if (n == 0) continue;
            r.references += n;
            const fs::path tmp = file.parent_path() / fromUtf8("." + e.name + ".moving");
            try {
                saveReferrer(s, tmp, e.type, prefabExtra);
            } catch (const std::exception& ex) {
                r.error = "could not update " + e.path + ": " + ex.what();
                return r;
            }
            const bool read = readBytes(tmp, &sf.after);
            std::error_code ec;
            fs::remove(tmp, ec);
            if (!read) {
                r.error = "could not update " + e.path;
                return r;
            }
            cmd->scenes.push_back(std::move(sf));
        }
    cmd->before = doc.scene();
    cmd->after = doc.scene();
    const int inOpen = updateReferences(cmd->after, plan.moves, &cmd->recheck);
    cmd->sceneChanged = inOpen > 0;
    r.references += inOpen;
    if (std::string why = moveAll(root, plan.moves); !why.empty()) {
        r.error = why;
        return r;
    }
    const int inProject = moveProjectFonts(root, plan.moves);
    if (inProject < 0) {
        moveAll(root, reversed(plan.moves));
        const std::string why = splash::projectFileError(root);
        r.error = why.empty() ? "could not write the project file" : why;
        return r;
    }
    r.references += inProject;
    auto swapsBack = [&] {
        for (const AssetFilesCommand::Swap& s : cmd->swaps) writeBytes(root / fromUtf8(s.path), s.before);
    };
    for (const AssetFilesCommand::Swap& s : cmd->swaps)
        if (!writeBytes(root / fromUtf8(s.path), s.after)) {
            swapsBack();
            moveProjectFonts(root, reversed(plan.moves));
            moveAll(root, reversed(plan.moves));
            r.error = "could not write " + s.path;
            return r;
        }
    for (const AssetFilesCommand::SceneFile& s : cmd->scenes)
        if (!writeBytes(root / fromUtf8(s.path), s.after)) {
            for (const AssetFilesCommand::SceneFile& w : cmd->scenes) {
                if (&w == &s) break;
                writeBytes(root / fromUtf8(w.path), w.before);
            }
            swapsBack();
            moveProjectFonts(root, reversed(plan.moves));
            moveAll(root, reversed(plan.moves));
            r.error = "could not write " + s.path;
            return r;
        }
    for (const auto& [from, to] : plan.moves) {
        r.touched.push_back(from);
        r.touched.push_back(to);
    }
    for (const AssetFilesCommand::SceneFile& s : cmd->scenes) r.scenes.push_back(s.path);
    doc.execute(std::move(cmd));
    return r;
}

}  // namespace

AssetOp applyAssetPlan(Document& doc, const AssetIndex& index, const std::string& openScene, const AssetPlan& plan) {
    return applyPlan(doc, index, openScene, plan, {});
}

AssetOp convertBlocksToLua(Document& doc, const AssetIndex& index, const std::string& openScene,
                           const std::string& blocksPath) {
    AssetOp r;
    const std::string from = normal(blocksPath);
    const fs::path root = index.project();
    auto refuse = [&](const std::string& why) {
        r.error = "Can't convert: " + why;
        return r;
    };
    if (lower(fs::path(fromUtf8(from)).extension().string()) != ".blocks")
        return refuse(from + " is not a blocks script");
    const AssetEntry* e = index.find(from);
    if (!e) return refuse(from + " is not in the project any more");
    AssetFilesCommand::Swap swap;
    if (!readBytes(root / fromUtf8(from), &swap.before)) return refuse("could not read " + from);
    try {
        splash::LuaGen gen = splash::blocksToLua(splash::parseBlocks(swap.before, from));
        if (!gen.errors.empty()) return refuse(gen.errors.front());
        swap.after = std::move(gen.lua);
    } catch (const std::exception& ex) {
        return refuse(ex.what());
    }
    // <stem>.lua, or <stem>_2.lua, ... when a script of that stem (in either
    // language, the source aside) is there.
    const std::string stem = utf8(fs::path(fromUtf8(e->name)).stem());
    std::error_code ec;
    auto taken = [&](const std::string& st) {
        return fs::exists(root / fromUtf8(join(e->folder, st + ".lua")), ec) ||
               (join(e->folder, st + ".blocks") != from &&
                fs::exists(root / fromUtf8(join(e->folder, st + ".blocks")), ec));
    };
    std::string name = stem;
    for (int n = 2; taken(name); ++n) name = stem + "_" + std::to_string(n);
    AssetReferences refs;
    refs.update(index, doc.scene(), openScene, 0);
    const AssetPlan plan = planTo(index, refs, *e, join(e->folder, name + ".lua"), openScene);
    if (!plan.error.empty()) return refuse(plan.error);
    swap.path = plan.path;
    r = applyPlan(doc, index, openScene, plan, {std::move(swap)});
    if (!r.error.empty()) r.error = "Can't convert: " + r.error;
    return r;
}

std::vector<std::string> modelsBesideOutputs(const AssetIndex& index, const std::string& asset) {
    std::vector<std::string> out;
    for (const AssetEntry& e : index.entries())
        if (e.type == AssetType::Model && (e.path == asset || inside(e.path, asset)) &&
            outputsOfModel(index.project() / fromUtf8(e.path)).folder.starts_with("models/") &&
            !modelOutputs(index, e.path).empty())
            out.push_back(e.path);
    return out;
}

AssetOp moveOutputsOut(Document& doc, const AssetIndex& index, const std::string& openScene,
                       const std::vector<std::string>& models) {
    AssetOp r;
    const fs::path root = index.project();
    AssetReferences refs;
    refs.update(index, doc.scene(), openScene, 0);
    AssetPlan plan;
    std::vector<AssetFilesCommand::Swap> swaps;
    std::set<std::string> picked;
    for (const std::string& model : models) {
        const fs::path file = root / fromUtf8(model);
        splash::ImportSettings s;
        AssetFilesCommand::Swap swap;
        swap.path = model + kSidecar;
        try {
            s = splash::loadImportSettings(file);
        } catch (const std::exception& ex) {
            r.error = ex.what();
            return r;
        }
        if (!s.outputs.empty()) continue;
        const AssetEntry* e = index.find(model);
        if (!e || !readBytes(root / fromUtf8(swap.path), &swap.before)) {
            r.error = model + " is not in the project any more";
            return r;
        }
        if (std::string why = refusal(index, refs, *e, openScene, false); !why.empty()) {
            r.error = why;
            return r;
        }
        const splash::ImportOutputs from = splash::importOutputs(s, file);
        const std::string free = splash::freeImportOutputs(root, file);
        s.outputs = free;
        for (int n = 2; !picked.insert(s.outputs).second; ++n) s.outputs = free + "_" + std::to_string(n);
        const splash::ImportOutputs to = splash::importOutputs(s, file);
        // The baked mesh joins the node meshes: one with its name, and the
        // ones numbered after that, go up by one, as the import names them.
        const std::string name = s.outputs.substr(s.outputs.rfind('/') + 1);
        std::map<std::string, std::string> nodes, up;  // by name in lower case, as the import tells them apart
        for (const AssetEntry& n : index.entries())
            if (n.folder + "/" == from.folder && endsWith(n.name, ".mesh"))
                nodes[lower(n.name.substr(0, n.name.size() - 5))] = n.name;
        for (int n = 1;; ++n) {
            auto it = nodes.find(lower(name) + (n > 1 ? "_" + std::to_string(n) : ""));
            if (it == nodes.end()) break;
            up[from.folder + it->second] =
                to.folder + it->second.substr(0, name.size()) + "_" + std::to_string(n + 1) + ".mesh";
        }
        auto moved = [&](const std::string& p) {
            if (p == from.mesh) return to.mesh;
            if (auto it = up.find(p); it != up.end()) return it->second;
            if (p.starts_with(from.folder)) return to.folder + p.substr(from.folder.size());
            return to.textures + p.substr(from.textures.size());
        };
        for (const std::string& o : modelOutputs(index, model))
            if (index.find(o)->type != AssetType::Folder) plan.moves.push_back({o, moved(o)});
        std::map<std::string, splash::Vec3> pivots;
        for (const auto& [mesh, at] : s.pivots) pivots[splash::isImportOutput(from, mesh) ? moved(mesh) : mesh] = at;
        s.pivots = std::move(pivots);
        swap.after = splash::importSettingsText(s);
        swaps.push_back(std::move(swap));
    }
    if (swaps.empty()) return r;
    addTextureSettings(root, plan.moves);
    return applyPlan(doc, index, openScene, plan, std::move(swaps), true);
}

std::string setAnimLoop(Document& doc, const std::string& animPath, bool loop) {
    const fs::path root = doc.projectRoot(), file = root / fromUtf8(animPath);
    AssetFilesCommand::Swap swap;
    swap.path = normal(animPath);
    if (!readBytes(file, &swap.before)) return "could not read " + animPath;
    // Through loadAnim/saveAnim, so only the loop changes in what it says.
    const fs::path tmp = file.parent_path() / fromUtf8("." + utf8(file.filename()) + ".loop");
    try {
        splash::AnimClip c = splash::loadAnim(file);
        if (c.loop == loop) return {};
        c.loop = loop;
        splash::saveAnim(c, tmp);
    } catch (const std::exception& ex) {
        return std::string("could not change ") + animPath + ": " + ex.what();
    }
    const bool read = readBytes(tmp, &swap.after);
    std::error_code ec;
    fs::remove(tmp, ec);
    if (!read) return "could not change " + animPath;
    if (!writeBytes(file, swap.after)) return "could not write " + animPath;
    auto cmd = std::make_unique<AssetFilesCommand>();
    cmd->root = root;
    cmd->swaps = {std::move(swap)};
    doc.execute(std::move(cmd));
    return {};
}

std::string takeAssetHistoryError() {
    std::string e;
    e.swap(g_historyError);
    return e;
}

std::vector<std::pair<fs::path, fs::path>> takeAssetMoves() {
    std::vector<std::pair<fs::path, fs::path>> m;
    m.swap(AssetFilesCommand::g_movedLog);
    return m;
}

}  // namespace editor
