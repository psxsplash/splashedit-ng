#include <algorithm>
#include <fstream>
#include <set>
#include <system_error>

#include "audio.hh"
#include "disc.hh"
#include "import.hh"
#include "project_file.hh"
#include "unity_import_internal.h"

namespace splash::unity {

namespace {

bool isInside(const fs::path& child, const fs::path& parent) {
    std::error_code ec;
    const fs::path c = fs::weakly_canonical(child, ec), p = fs::weakly_canonical(parent, ec);
    auto ci = c.begin(), pi = p.begin();
    for (; pi != p.end(); ++pi, ++ci)
        if (ci == c.end() || *ci != *pi) {
            if (pi != p.end() && pi->empty()) continue;  // a trailing separator
            return false;
        }
    return true;
}

}  // namespace

Scene convertScene(const fs::path& unityProject, const GuidIndex& index, const fs::path& scenePath,
                   const fs::path& dest, ImportReport& report, const ImportOptions& options) {
    Importer imp(unityProject, index, dest, report, options.bakeDetail);
    imp.readPsxData();
    return imp.convert(scenePath, scenePath.stem().string());
}

ImportReport importProject(const fs::path& unityProject, const fs::path& dest, const ImportOptions& options) {
    ImportReport report;
    std::error_code ec;
    if (!fs::is_directory(unityProject / "Assets", ec)) {
        report.error = "this is not a Unity project (there is no Assets folder in " + generic(unityProject) + ")";
        return report;
    }
    if (dest.empty()) {
        report.error = "choose a folder for the new project";
        return report;
    }
    if (isInside(dest, unityProject)) {
        report.error = "the new project cannot go inside the Unity project; choose a folder outside it";
        return report;
    }
    if (fs::exists(dest, ec) && (!fs::is_directory(dest, ec) || !fs::is_empty(dest, ec))) {
        report.error = generic(dest) + " is not empty; choose a new or empty folder";
        return report;
    }
    const GuidIndex index = indexGuids(unityProject);
    const std::vector<SceneEntry> all = listScenes(unityProject, index);
    std::vector<SceneEntry> chosen;
    if (options.scenes.empty()) {
        chosen = defaultScenes(all);
        if (chosen.empty()) {
            report.error = "the Unity project has no scene with a PSXSceneExporter";
            return report;
        }
    } else {
        for (const std::string& want : options.scenes) {
            const SceneEntry* hit = nullptr;
            for (const SceneEntry& e : all)
                if (e.name == want || e.path == want || e.path == "Assets/" + want || e.name + ".unity" == want) {
                    hit = &e;
                    break;
                }
            if (!hit) {
                report.error = "no scene named " + want + " in the Unity project";
                return report;
            }
            if (std::none_of(chosen.begin(), chosen.end(), [&](const SceneEntry& e) { return e.path == hit->path; }))
                chosen.push_back(*hit);
        }
    }
    // CD tracks: numbered 2, 3, ... without a gap, each an audio file.
    std::vector<std::pair<int, std::string>> tracks = options.cdTracks;
    std::stable_sort(tracks.begin(), tracks.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t i = 0; i < tracks.size(); ++i) {
        const int want = int(i) + 2;
        const auto& [n, file] = tracks[i];
        if (n < 2) {
            report.error = "CD track " + std::to_string(n) + ": music tracks start at 2 (track 1 is the data)";
            return report;
        }
        if (n != want) {
            report.error = n == want - 1
                               ? "CD track " + std::to_string(n) + " is given twice"
                               : "CD track " + std::to_string(n) + " is given but not track " + std::to_string(want) +
                                     "; music tracks are numbered from 2 without a gap";
            return report;
        }
        const fs::path f = fromUtf8(file);
        if (!fs::is_regular_file(f, ec)) {
            report.error = "CD track " + std::to_string(n) + ": " + file + " is not a file";
            return report;
        }
        if (!isAudioFile(f)) {
            report.error =
                "CD track " + std::to_string(n) + ": " + file + " is not a WAV, AIFF, MP3, Ogg Vorbis or FLAC file";
            return report;
        }
    }
    fs::create_directories(dest, ec);
    if (ec) {
        report.error = "cannot create " + generic(dest) + ": " + ec.message();
        return report;
    }
    for (const char* sub : {"meshes", "textures", "scripts"}) fs::create_directories(dest / sub, ec);
    Importer imp(unityProject, index, dest, report, options.bakeDetail);
    imp.readPsxData();
    std::set<std::string> names;
    std::vector<fs::path> list;
    for (const SceneEntry& e : chosen) {
        Scene s;
        try {
            s = imp.convert(unityProject / fromUtf8(e.path), e.name);
        } catch (const std::exception& ex) {
            report.items.push_back(
                {ReportItem::Missing, e.name, "", std::string("the scene could not be read: ") + ex.what()});
            continue;
        }
        std::string file = safeStem(e.name);
        for (int n = 2; names.count(lower(file)); ++n) file = safeStem(e.name) + "_" + std::to_string(n);
        names.insert(lower(file));
        file += ".scene";
        saveScene(s, dest / fromUtf8(file));
        report.scenes.push_back(file);
        list.push_back(fromUtf8(file));
    }
    createProjectFile(dest);  // refused, what follows writes the older files, which work too
    if (!tracks.empty()) {
        DiscSettings disc;
        for (const auto& t : tracks) disc.tracks.push_back(imp.copyMusic(fromUtf8(t.second)));
        writeProjectDisc(dest, disc);
    }
    imp.finish(!tracks.empty());
    writeProjectScenes(dest, list);
    if (!imp.vramAreas().empty()) {
        VramSettings vs;
        vs.prohibited = imp.vramAreas();
        writeProjectVram(dest, vs);
    }
    std::ofstream(dest / "import-report.txt", std::ios::binary) << report.text();
    return report;
}

}  // namespace splash::unity
