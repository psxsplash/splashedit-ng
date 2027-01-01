#include "import/internal.hh"

namespace splash {

using namespace importimpl;

bool canImportModel(const fs::path& file) {
    std::string e = lower(projectPath(file.extension()));
    return e == ".gltf" || e == ".glb" || e == ".fbx" || e == ".obj" || e == ".blend";
}

std::string importName(const fs::path& file) { return safeStem(file); }

ImportOutputs importOutputs(const ImportSettings& settings, const fs::path& model) {
    const std::string& at = settings.outputs;
    if (at.empty()) {
        const std::string base = "models/" + importName(model);
        return {base + ".mesh", base + "/", base};
    }
    const std::string name = at.substr(at.rfind('/') + 1);
    return {"meshes/" + at + "/" + name + ".mesh", "meshes/" + at + "/", "textures/" + at + "/" + name};
}

bool isImportOutput(const ImportOutputs& o, const std::string& file) {
    if (file == o.mesh || file.starts_with(o.folder)) return true;
    if (!file.starts_with(o.textures) || !file.ends_with(".png")) return false;
    // ".png" or "_<digits>.png" after the name.
    const std::string n = file.substr(o.textures.size(), file.size() - o.textures.size() - 4);
    return n.empty() || (n.size() > 1 && n[0] == '_' && n.find_first_not_of("0123456789", 1) == std::string::npos);
}

std::string defaultImportOutputs(const fs::path& project, const fs::path& model) {
    std::error_code ec;
    const fs::path at = fs::weakly_canonical(model, ec), root = fs::weakly_canonical(project, ec);
    fs::path rel = at.lexically_relative(root);
    if (rel.empty() || *rel.begin() == ".." || rel.is_absolute()) rel = at.filename();
    std::vector<std::string> parts;
    const fs::path folder = rel.parent_path();
    for (const fs::path& p : folder)
        if (!parts.empty() || p != "models" || p != *folder.begin()) parts.push_back(safeName(projectPath(p)));
    std::string out;
    for (size_t i = 0; i < parts.size(); i++) out += parts[i] + "/";
    return out + importName(rel);
}

std::string freeImportOutputs(const fs::path& project, const fs::path& model) {
    const std::string base = defaultImportOutputs(project, model);
    auto taken = [&](const std::string& at) {
        for (const char* under : {"meshes", "textures"}) {
            const fs::path dir = project / under / fs::path(std::u8string(at.begin(), at.end()));
            std::error_code ec;
            for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
                std::error_code sec;
                if (!it->is_directory(sec)) return true;
            }
        }
        return false;
    };
    std::string at = base;
    for (int n = 2; taken(at); n++) at = base + "_" + std::to_string(n);
    return at;
}

ImportSettings loadImportSettings(const fs::path& project, const fs::path& model) {
    ImportSettings s = loadImportSettings(model);
    if (!s.outputs.empty()) return s;
    std::error_code ec;
    if (fs::exists(project / pathOf(importOutputs(s, model).mesh), ec)) return s;
    const fs::path rel = fs::weakly_canonical(model, ec).lexically_relative(fs::weakly_canonical(project, ec));
    const bool inside = !rel.empty() && *rel.begin() != "..";
    if (!inside || !fs::exists(importSettingsPath(model), ec)) s.outputs = defaultImportOutputs(project, model);
    return s;
}

ImportedModel importModel(const fs::path& source, const fs::path& project, const ImportSettings& settings,
                          const fs::path& as, ImportProgress* progress) {
    if (!canImportModel(source))
        fail(projectPath(source.filename()) + ": only .glb, .gltf, .fbx, .obj and .blend models can be imported");
    if (!(settings.scale > 0) || !std::isfinite(settings.scale)) fail("the import scale must be above 0");
    std::string e = lower(projectPath(source.extension()));
    const std::string stem = safeStem(as.empty() ? source : as);
    struct Scope {
        ImportProgress* old;
        ~Scope() { t_progress = old; }
    } scope{t_progress};
    t_progress = progress;
    checkpoint();
    ImportedModel out = e == ".blend"                ? importBlend(source, project, settings, stem)
                        : e == ".fbx" || e == ".obj" ? importUfbx(source, project, settings, stem)
                                                     : importGltf(source, project, settings, stem);
    checkpoint(1.0f);
    return out;
}

std::string clipFolder(const fs::path& source) {
    std::u8string u = source.filename().u8string();
    return "clips/" + safeName(std::string(u.begin(), u.end()));
}

ImportedClips importClips(const fs::path& source, const fs::path& project, const ImportSettings& settings,
                          const ClipTarget& target, ImportProgress* progress) {
    if (!canImportModel(source))
        fail(projectPath(source.filename()) + ": animations come from .glb, .gltf, .fbx, .obj and .blend files");
    if (target.outputs.empty() || target.folder.empty()) fail("no folder for the clips");
    std::set<std::string> left;
    struct Scope {
        const ClipTarget* clips;
        std::set<std::string>* dropped;
        ~Scope() { t_clips = clips, t_dropped = dropped; }
    } scope{t_clips, t_dropped};
    t_clips = &target;
    t_dropped = &left;
    // importModel names nothing after `as` in this mode: the folder is the target's.
    ImportedModel m = importModel(source, project, settings, {}, progress);
    ImportedClips out;
    out.clips = std::move(m.clips);
    out.clipTakes = std::move(m.clipTakes);
    out.droppedJoints = int(left.size());
    if (!left.empty())
        out.warnings.push_back(std::to_string(left.size()) +
                               (left.size() == 1 ? " animated node is" : " animated nodes are") +
                               " not a joint of the skeleton, its keys were left out (the first: '" + *left.begin() +
                               "'): the files must share the rig");
    // What concerns the animations; the rest is about the file's meshes.
    static const char* const kAbout[] = {"moves no joint", "non-uniform scale", "could not be read", "cubic-spline",
                                         "morph target"};
    for (const std::string& w : m.warnings)
        for (const char* k : kAbout)
            if (w.find(k) != std::string::npos) {
                out.warnings.push_back(w);
                break;
            }
    return out;
}

}  // namespace splash
