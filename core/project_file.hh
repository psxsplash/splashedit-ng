// A project's settings, whichever way they are kept. A project made since
// #343 has one project file at its root, <name>.psxsplashproj:
//   {"format": "splashedit-ng/project", "version": 1,
//    "scenes": ["title.scene", ...],  the build list, scene 0 first
//    "disc": {...},    what disc.json held (splash::DiscSettings)
//    "vram": {...},    what vram.json held (splash::VramSettings)
//    "player": {...},  what player.json held (splash::PlayerSettings)
//    "fonts": [...]}   the fonts scenes share, written as a scene's own are
// Every key but the first two may be missing. An older project has scenes.list,
// disc.json, vram.json and player.json instead, and keeps working: everything
// here reads and writes the project file when `root` holds one, else those
// files. strings.json stays a file of its own either way.
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "disc.hh"
#include "player.hh"
#include "scene.hh"

namespace splash {

inline constexpr const char* kProjectExtension = ".psxsplashproj";

// The project file directly in `root`, the first by name when there are
// several (one whose name starts with a dot is none); empty when there is none.
std::filesystem::path findProjectFile(const std::filesystem::path& root);

// The project a scene file is in: the nearest folder above it, four levels up
// at most, that has a project file, else the folder it lies in ("." for a bare
// file name).
std::filesystem::path projectRootOf(const std::filesystem::path& scene);

// Why `root`'s project file cannot be used (not JSON, not a project file, made
// by a newer SplashEdit), or empty. Reads of such a file give the defaults and
// writes refuse; exports report this and stop.
std::string projectFileError(const std::filesystem::path& root);

// The file a setting of `root` is written to, to name in a message: the
// project file, else root / `legacy` ("disc.json").
std::filesystem::path projectSettingsFile(const std::filesystem::path& root, const char* legacy);

// Each read gives the defaults for what is missing or unreadable, each write
// replaces that one part and is false when it cannot be written.
std::vector<std::filesystem::path> readProjectScenes(const std::filesystem::path& root);
bool writeProjectScenes(const std::filesystem::path& root, const std::vector<std::filesystem::path>& scenes);
DiscSettings readProjectDisc(const std::filesystem::path& root);
bool writeProjectDisc(const std::filesystem::path& root, const DiscSettings& s);
VramSettings readProjectVram(const std::filesystem::path& root);
bool writeProjectVram(const std::filesystem::path& root, const VramSettings& s);
PlayerSettings readProjectPlayer(const std::filesystem::path& root);
bool writeProjectPlayer(const std::filesystem::path& root, const PlayerSettings& s);

// The project's fonts (UIFont::shared set on each). Only a project file holds
// any: without one the list is empty and a write is false. A font that does
// not read is left out of the list and stays in the file. Writing puts each of
// `fonts` in the place of the one of its name, or adds it.
std::vector<UIFont> readProjectFonts(const std::filesystem::path& root);
bool writeProjectFonts(const std::filesystem::path& root, const std::vector<UIFont>& fonts);
bool removeProjectFont(const std::filesystem::path& root, const std::string& name);
// Every font file the project names, as `to` renames it. Returns how many
// changed, or -1 when the project file cannot be read or written.
int moveProjectFontFiles(const std::filesystem::path& root, const std::function<std::string(const std::string&)>& to);

// Gives `root` a project file named after its folder, holding what its older
// settings files hold, then removes those. Returns what went wrong, or empty;
// on an error the older files are untouched, but for one that could not be removed. A file that is not valid JSON is
// an error, as is a project that has a project file already.
std::string createProjectFile(const std::filesystem::path& root);

// A scene's shared fonts are the project's: each takes the definition of the
// project font of its name. One the project has not (any more) becomes the
// scene's own, as the copy the scene file holds. One whose entry in the
// project does not read, or any while the project file does not, stays shared,
// as that copy. loadScene does this for the scene's project (projectRootOf).
void useProjectFonts(Scene& scene, const std::filesystem::path& root);
// The other way, when a scene is saved: its shared fonts that are not in
// `before` as they are now are written to the project, when it has a project
// file. False when that cannot be written.
bool shareSceneFonts(const Scene& scene, const std::vector<UIFont>& before, const std::filesystem::path& root);

}  // namespace splash
