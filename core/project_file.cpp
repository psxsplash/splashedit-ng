#include "project_file.hh"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <thread>

#include "scene/internal.hh"
#include "settings_json.hh"

namespace splash {

namespace {

using Doc = nlohmann::ordered_json;

constexpr const char* kFormat = "splashedit-ng/project";
constexpr int kVersion = 1;

std::string utf8(const fs::path& p) {
    const std::u8string u = p.generic_u8string();
    return {u.begin(), u.end()};
}
fs::path fromUtf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

Doc emptyProject() { return Doc{{"format", kFormat}, {"version", kVersion}}; }

// The project file `file`, or why it cannot be used.
Doc readDoc(const fs::path& file, std::string* error) {
    auto bad = [&](const std::string& why) {
        if (error) *error = utf8(file.filename()) + " " + why;
        return Doc();
    };
    std::ifstream in(file, std::ios::binary);
    if (!in) return bad("cannot be read");
    Doc j = Doc::parse(in, nullptr, false);
    if (j.is_discarded()) return bad("is not valid JSON");
    auto it = j.is_object() ? j.find("format") : j.end();
    if (it == j.end() || *it != kFormat) return bad("is not a SplashEdit project file");
    it = j.find("version");
    if (it == j.end() || !it->is_number_integer() || it->get<int64_t>() < 1) return bad("has no version");
    if (it->get<int64_t>() > kVersion) return bad("was made by a newer SplashEdit (version " + it->dump() + ")");
    return j;
}

// Written beside it, then renamed over it: the file holds every setting of
// the project, so a write cut short must not lose the old one.
bool writeDoc(const fs::path& file, const Doc& j) {
    fs::path tmp = file;
    tmp += ".tmp";
    std::error_code ec;
    std::string text;
    try {
        text = j.dump(2) + "\n";
    } catch (const nlohmann::json::exception&) {
        return false;  // a string that is not UTF-8
    }
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << text;
        out.close();
        if (out.fail()) {
            fs::remove(tmp, ec);
            return false;
        }
    }
    // Windows refuses while an export in the background reads the old one.
    for (int tries = 0; tries < 10; ++tries) {
        fs::rename(tmp, file, ec);
        if (!ec) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::error_code rm;
    fs::remove(tmp, rm);
    return false;
}

// One setting: the project file's `key`, or the older file `legacy`.
nlohmann::json readPart(const fs::path& root, const char* key, const char* legacy) {
    if (root.empty()) return nullptr;
    const fs::path file = findProjectFile(root);
    if (file.empty()) return readSettingsJson(root / legacy);
    const Doc j = readDoc(file, nullptr);
    if (!j.is_object()) return nullptr;
    auto it = j.find(key);
    return it == j.end() ? nlohmann::json() : nlohmann::json(*it);
}

bool writeKey(const fs::path& file, const char* key, Doc value) {
    Doc j = readDoc(file, nullptr);
    if (!j.is_object()) return false;
    j[key] = std::move(value);
    return writeDoc(file, j);
}

bool writePart(const fs::path& root, const char* key, const char* legacy, const nlohmann::json& value) {
    if (root.empty()) return false;
    const fs::path file = findProjectFile(root);
    return file.empty() ? writeSettingsJson(root / legacy, value) : writeKey(file, key, Doc(value));
}

std::vector<fs::path> readListFile(const fs::path& file, bool* ok = nullptr) {
    std::vector<fs::path> out;
    std::ifstream in(file, std::ios::binary);
    if (ok) *ok = in.is_open();
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        if (!line.empty()) out.push_back(fromUtf8(line));
    }
    if (ok && in.bad()) *ok = false;
    return out;
}

Doc sceneArray(const std::vector<fs::path>& scenes) {
    Doc a = Doc::array();
    for (const fs::path& p : scenes) a.push_back(utf8(p));
    return a;
}

// The entry of `fonts` called `name`, whether or not it reads as a font.
Doc* fontEntry(Doc& j, const std::string& name) {
    auto it = j.find("fonts");
    if (it == j.end() || !it->is_array()) return nullptr;
    for (Doc& e : *it)
        if (e.is_object() && e.contains("name") && e["name"] == name) return &e;
    return nullptr;
}

bool sameDefinition(const UIFont& a, const UIFont& b) { return sceneimpl::writeFont(a) == sceneimpl::writeFont(b); }

const UIFont* named(const std::vector<UIFont>& fonts, const std::string& name) {
    for (const UIFont& f : fonts)
        if (f.name == name) return &f;
    return nullptr;
}

}  // namespace

fs::path findProjectFile(const fs::path& root) {
    fs::path best;
    if (root.empty()) return best;
    std::error_code ec, fec;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
        // Not the ._ files macOS leaves beside others on a shared drive.
        if (it->path().extension() == kProjectExtension && it->path().filename().native()[0] != '.' &&
            (best.empty() || it->path().filename() < best.filename()) && it->is_regular_file(fec))
            best = it->path();
    return best;
}

fs::path projectRootOf(const fs::path& scene) {
    std::error_code ec;
    fs::path dir = fs::absolute(scene, ec).parent_path();
    for (int up = 0; !ec && up <= 4 && !dir.empty(); ++up) {
        if (!findProjectFile(dir).empty()) return dir;
        if (dir == dir.parent_path()) break;
        dir = dir.parent_path();
    }
    return scene.has_parent_path() ? scene.parent_path() : fs::path(".");
}

std::string projectFileError(const fs::path& root) {
    std::string error;
    if (const fs::path file = findProjectFile(root); !file.empty()) readDoc(file, &error);
    return error;
}

fs::path projectSettingsFile(const fs::path& root, const char* legacy) {
    const fs::path file = findProjectFile(root);
    return file.empty() ? root / legacy : file;
}

std::vector<fs::path> readProjectScenes(const fs::path& root) {
    if (root.empty()) return {};
    const fs::path file = findProjectFile(root);
    if (file.empty()) return readListFile(root / "scenes.list");
    std::vector<fs::path> out;
    const nlohmann::json list = readPart(root, "scenes", "");
    if (list.is_array())
        for (const auto& e : list)
            if (e.is_string() && !e.get_ref<const std::string&>().empty())
                out.push_back(fromUtf8(e.get<std::string>()));
    return out;
}

bool writeProjectScenes(const fs::path& root, const std::vector<fs::path>& scenes) {
    if (root.empty()) return false;
    if (const fs::path file = findProjectFile(root); !file.empty()) return writeKey(file, "scenes", sceneArray(scenes));
    std::ofstream out(root / "scenes.list", std::ios::binary | std::ios::trunc);
    for (const fs::path& p : scenes) out << utf8(p) << '\n';
    out.close();
    return !out.fail();
}

DiscSettings readProjectDisc(const fs::path& root) { return discSettingsFromJson(readPart(root, "disc", "disc.json")); }
bool writeProjectDisc(const fs::path& root, const DiscSettings& s) {
    return writePart(root, "disc", "disc.json", discSettingsToJson(s));
}
VramSettings readProjectVram(const fs::path& root) { return vramSettingsFromJson(readPart(root, "vram", "vram.json")); }
bool writeProjectVram(const fs::path& root, const VramSettings& s) {
    return writePart(root, "vram", "vram.json", vramSettingsToJson(s));
}
PlayerSettings readProjectPlayer(const fs::path& root) {
    return playerSettingsFromJson(readPart(root, "player", "player.json"));
}
bool writeProjectPlayer(const fs::path& root, const PlayerSettings& s) {
    return writePart(root, "player", "player.json", playerSettingsToJson(s));
}

std::vector<UIFont> readProjectFonts(const fs::path& root) {
    std::vector<UIFont> out;
    const fs::path file = findProjectFile(root);
    if (file.empty()) return out;
    const Doc j = readDoc(file, nullptr);
    if (!j.is_object() || !j.contains("fonts") || !j["fonts"].is_array()) return out;
    for (const Doc& e : j["fonts"]) {
        try {
            UIFont f = sceneimpl::readFont(json(e));
            f.shared = true;
            if (!f.name.empty() && !named(out, f.name)) out.push_back(std::move(f));
        } catch (const std::exception&) {
        }
    }
    return out;
}

bool writeProjectFonts(const fs::path& root, const std::vector<UIFont>& fonts) {
    const fs::path file = findProjectFile(root);
    if (file.empty()) return false;
    Doc j = readDoc(file, nullptr);
    if (!j.is_object()) return false;
    for (UIFont f : fonts) {
        f.shared = false;  // said by where it is
        Doc written(sceneimpl::writeFont(f));
        if (Doc* e = fontEntry(j, f.name)) {
            *e = std::move(written);
            continue;
        }
        if (!j.contains("fonts") || !j["fonts"].is_array()) j["fonts"] = Doc::array();
        j["fonts"].push_back(std::move(written));
    }
    return writeDoc(file, j);
}

bool removeProjectFont(const fs::path& root, const std::string& name) {
    const fs::path file = findProjectFile(root);
    if (file.empty()) return false;
    Doc j = readDoc(file, nullptr);
    if (!j.is_object()) return false;
    if (!fontEntry(j, name)) return true;
    Doc kept = Doc::array();
    for (const Doc& e : j["fonts"])
        if (!e.is_object() || !e.contains("name") || e["name"] != name) kept.push_back(e);
    j["fonts"] = std::move(kept);
    return writeDoc(file, j);
}

int moveProjectFontFiles(const fs::path& root, const std::function<std::string(const std::string&)>& to) {
    const fs::path file = findProjectFile(root);
    if (file.empty()) return 0;
    Doc j = readDoc(file, nullptr);
    if (!j.is_object()) return -1;
    if (!j.contains("fonts") || !j["fonts"].is_array()) return 0;
    int n = 0;
    for (Doc& e : j["fonts"])
        for (const char* key : {"source", "bitmap"}) {
            if (!e.is_object() || !e.contains(key) || !e[key].is_string()) continue;
            const std::string was = e[key].get<std::string>();
            const std::string now = to(was);
            if (now == was) continue;
            e[key] = now;
            ++n;
        }
    return n == 0 || writeDoc(file, j) ? n : -1;
}

std::string createProjectFile(const fs::path& root) {
    if (root.empty()) return "no project is open";
    if (const fs::path has = findProjectFile(root); !has.empty())
        return "the project has a project file already: " + utf8(has.filename());
    Doc j = emptyProject();
    std::vector<fs::path> old;
    std::error_code ec;
    if (fs::is_regular_file(root / "scenes.list", ec)) {
        bool ok = false;
        j["scenes"] = sceneArray(readListFile(root / "scenes.list", &ok));
        if (!ok) return "scenes.list cannot be read";
        old.push_back(root / "scenes.list");
    }
    for (const auto& [key, name] : {std::pair{"disc", "disc.json"}, {"vram", "vram.json"}, {"player", "player.json"}}) {
        if (!fs::exists(root / name, ec)) continue;
        // The objects as they are, so what this build does not know stays.
        const nlohmann::json part = readSettingsJson(root / name);
        if (!part.is_object()) return std::string(name) + " cannot be read as JSON: fix or remove it first";
        j[key] = Doc(part);
        old.push_back(root / name);
    }
    // Named after the folder, which names the project everywhere else.
    fs::path folder = fs::absolute(root, ec).lexically_normal();
    if (folder.filename().empty()) folder = folder.parent_path();
    const std::string stem = folder.filename().empty() ? "project" : utf8(folder.filename());
    const fs::path file = root / fromUtf8(stem + kProjectExtension);
    if (!writeDoc(file, j)) return "cannot write " + utf8(file.filename());
    // The older files go only once what was written reads back the same.
    if (readDoc(file, nullptr) != j) {
        fs::remove(file, ec);
        return "cannot write " + utf8(file.filename());
    }
    std::string left;
    for (const fs::path& p : old)
        if (!fs::remove(p, ec)) left += (left.empty() ? "" : ", ") + utf8(p.filename());
    // They are not read any more, so what is left only misleads.
    return left.empty() ? left : utf8(file.filename()) + " is made, but these could not be removed: " + left;
}

void useProjectFonts(Scene& scene, const fs::path& root) {
    if (std::none_of(scene.fonts.begin(), scene.fonts.end(), [](const UIFont& f) { return f.shared; })) return;
    const fs::path file = findProjectFile(root);
    Doc j = file.empty() ? emptyProject() : readDoc(file, nullptr);
    if (!j.is_object()) return;
    const std::vector<UIFont> project = readProjectFonts(root);
    for (UIFont& f : scene.fonts) {
        if (!f.shared) continue;
        if (const UIFont* p = named(project, f.name))
            f = *p;
        else if (!fontEntry(j, f.name))
            f.shared = false;
    }
}

bool shareSceneFonts(const Scene& scene, const std::vector<UIFont>& before, const fs::path& root) {
    if (findProjectFile(root).empty()) return true;
    std::vector<UIFont> edited;
    for (const UIFont& f : scene.fonts) {
        const UIFont* was = named(before, f.name);
        if (f.shared && !f.name.empty() && !(was && was->shared && sameDefinition(*was, f))) edited.push_back(f);
    }
    return edited.empty() || writeProjectFonts(root, edited);
}

}  // namespace splash
