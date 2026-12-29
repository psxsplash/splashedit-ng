#include "import/internal.hh"

namespace splash {

using namespace importimpl;

bool canImportModel(const fs::path& file) {
    std::string e = lower(projectPath(file.extension()));
    return e == ".gltf" || e == ".glb" || e == ".fbx" || e == ".obj" || e == ".blend";
}

std::string importName(const fs::path& file) { return safeStem(file); }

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
    if (target.model.empty() || target.folder.empty()) fail("no folder for the clips");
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
