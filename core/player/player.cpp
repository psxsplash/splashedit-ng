#include "player.hh"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>
#include <system_error>

#include "player/internal.hh"
#include "settings_json.hh"
#include "stb_image_write.h"
#include "texture.hh"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace splash {

namespace player_detail {

std::string utf8(const fs::path& p) {
    std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}
fs::path fromUtf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

PlayerOs hostOs() {
#if defined(_WIN32)
    return PlayerOs::Windows;
#elif defined(__APPLE__)
    return PlayerOs::Mac;
#else
    return PlayerOs::Linux;
#endif
}

// Whether `inner` is `outer` or inside it, both made absolute and resolved as far as they exist.
bool within(const fs::path& inner, const fs::path& outer) {
    std::error_code ec;
    const fs::path i = fs::weakly_canonical(fs::absolute(inner, ec), ec);
    const fs::path o = fs::weakly_canonical(fs::absolute(outer, ec), ec);
    const fs::path rel = i.lexically_relative(o);
    return !rel.empty() && *rel.begin() != "..";
}

// `s` inside "..." of a POSIX shell: \ $ ` and " escaped.
std::string shQuoted(const std::string& s) {
    std::string q = "\"";
    for (char c : s) {
        if (c == '\\' || c == '$' || c == '`' || c == '"') q += '\\';
        q += c;
    }
    return q + "\"";
}

// `rel` ('/' separators) under %~dp0 inside "..." of a .bat: backslashes, % doubled.
std::string batQuoted(const std::string& rel) {
    std::string q = "\"%~dp0";
    for (char c : rel) {
        if (c == '/')
            q += '\\';
        else if (c == '%')
            q += "%%";
        else
            q += c;
    }
    return q + "\"";
}

void writeText(const fs::path& file, const std::string& text) {
    std::ofstream f(file, std::ios::binary | std::ios::trunc);
    f << text;
    f.close();
    if (!f) throw std::runtime_error("cannot write " + utf8(file));
}

void makeExecutable(const fs::path& file) {
    std::error_code ec;
    fs::permissions(file, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add,
                    ec);
}

// An AppImage starts as an ELF with "AI" 2 at offset 8.
bool isAppImage(const fs::path& file) {
    std::ifstream f(file, std::ios::binary);
    char head[11] = {};
    f.read(head, sizeof head);
    return f && head[0] == 0x7f && head[1] == 'E' && head[8] == 'A' && head[9] == 'I' && head[10] == 2;
}

// Texel (x, y) of `ic` drawn `n` pixels square, 0xAABBGGRR: a 16x16 icon
// (the memory card's) nearest-neighbour, a bigger one averaged down (colour
// weighted by alpha) or nearest up.
uint32_t iconTexel(const ExeIcon& ic, int n, int x, int y) {
    const int s = ic.size;
    if (s == 16 || s <= n) return ic.rgba[size_t(y * s / n) * size_t(s) + size_t(x * s / n)];
    // The source texels under this one, colour weighted by alpha.
    const int x0 = x * s / n, x1 = std::max(x0 + 1, (x + 1) * s / n);
    const int y0 = y * s / n, y1 = std::max(y0 + 1, (y + 1) * s / n);
    uint64_t r = 0, g = 0, b = 0, a = 0;
    for (int sy = y0; sy < y1; ++sy)
        for (int sx = x0; sx < x1; ++sx) {
            const uint32_t c = ic.rgba[size_t(sy) * size_t(s) + size_t(sx)];
            const uint32_t ca = c >> 24;
            r += (c & 0xff) * ca;
            g += ((c >> 8) & 0xff) * ca;
            b += ((c >> 16) & 0xff) * ca;
            a += ca;
        }
    const uint64_t count = uint64_t(x1 - x0) * uint64_t(y1 - y0);
    if (!a) return 0;
    return uint32_t(r / a) | uint32_t(g / a) << 8 | uint32_t(b / a) << 16 | uint32_t(a / count) << 24;
}

// `ic` as a PNG, RGBA (colour type 6, what pcsx-redux's gui.WindowIcon
// decodes), 256 pixels square or its own size when smaller.
void writeIconPng(const ExeIcon& ic, const fs::path& file) {
    const int n = std::min(ic.size, 256);
    std::vector<uint8_t> rgba;
    rgba.reserve(size_t(n) * size_t(n) * 4);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const uint32_t c = iconTexel(ic, n, x, y);
            for (int k = 0; k < 4; ++k) rgba.push_back(uint8_t(c >> (8 * k)));
        }
    std::string png;
    auto put = [](void* to, void* data, int size) {
        static_cast<std::string*>(to)->append(static_cast<const char*>(data), size_t(size));
    };
    if (!stbi_write_png_to_func(put, &png, n, n, 4, rgba.data(), n * 4))
        throw std::runtime_error("cannot encode " + utf8(file));
    writeText(file, png);
}

}  // namespace player_detail

using namespace player_detail;

bool findReduxInstall(const fs::path& redux, ReduxInstall& out, std::string& error) {
    std::error_code ec;
    if (redux.empty() || !fs::is_regular_file(redux, ec)) {
        error = redux.empty() ? "no pcsx-redux is set (Build > Tools...)" : "pcsx-redux not found: " + utf8(redux);
        return false;
    }
    out = ReduxInstall();
    // An AppDir's AppRun is often a symlink itself (to usr/bin/pcsx-redux), so
    // the links are followed one at a time and the first AppRun on the way wins.
    fs::path p = fs::absolute(redux, ec);
    for (int hop = 0; hop < 32; ++hop) {
        if (p.filename() == "AppRun") {
            out.kind = ReduxKind::AppDir;
            out.root = p.parent_path();
            out.exe = utf8(out.root.filename()) + "/AppRun";
            out.os = PlayerOs::Linux;
            return true;
        }
        if (!fs::is_symlink(p, ec)) break;
        fs::path target = fs::read_symlink(p, ec);
        if (ec) break;
        p = (target.is_absolute() ? target : p.parent_path() / target).lexically_normal();
    }
    fs::path real = fs::canonical(redux, ec);
    if (ec) real = fs::absolute(redux, ec);
    for (fs::path a = real.parent_path(); a.has_relative_path(); a = a.parent_path()) {
        if (lower(utf8(a.extension())) == ".app") {
            out.kind = ReduxKind::App;
            out.root = a;
            const std::u8string rel = real.lexically_relative(a).generic_u8string();
            out.exe = utf8(a.filename()) + "/" + std::string(rel.begin(), rel.end());
            out.os = PlayerOs::Mac;
            return true;
        }
        if (a == a.parent_path()) break;
    }
    const std::string name = utf8(real.filename());
    if (lower(utf8(real.extension())) == ".exe" || name == "pcsx-redux.main") {
        out.kind = ReduxKind::Folder;
        out.root = real.parent_path();
        // pcsx-redux.main is what pcsx-redux.exe starts (editor::withDefaults
        // runs it directly); a launcher starts the .exe beside it, as a user would.
        out.exe =
            name == "pcsx-redux.main" && fs::is_regular_file(out.root / "pcsx-redux.exe", ec) ? "pcsx-redux.exe" : name;
        out.os = PlayerOs::Windows;
        return true;
    }
    out.kind = ReduxKind::File;
    out.root = real;
    out.exe = name;
    out.os = hostOs();
    return true;
}

std::string playerFileName(const std::string& title, bool ascii) {
    std::string s;
    for (char c : title) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20 || u == 0x7f || (ascii && u > 0x7e)) continue;
        if (std::string_view("<>:\"/\\|?*%$`!").find(c) != std::string_view::npos) continue;
        s += c;
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '.')) s.pop_back();
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '.')) ++start;
    s = s.substr(start);
    if (s.empty()) return "Game";
    static const char* const reserved[] = {"con",  "prn",  "aux",  "nul",  "com1", "com2", "com3", "com4",
                                           "com5", "com6", "com7", "com8", "com9", "lpt1", "lpt2", "lpt3",
                                           "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};
    const std::string stem = lower(s.substr(0, s.find('.')));
    for (const char* r : reserved)
        if (stem == r) return s + " Game";
    return s;
}

std::string launcherName(const std::string& title, PlayerOs os) {
    return playerFileName(title) + (os == PlayerOs::Windows ? ".bat" : os == PlayerOs::Mac ? ".command" : ".sh");
}

// Copies `from` to `to`, a folder merged into one that is there, a file never
// over one that is.
static void copyExtra(const fs::path& from, const fs::path& to) {
    if (fs::is_directory(from)) {
        if (fs::exists(fs::symlink_status(to)) && !fs::is_directory(to))
            throw std::runtime_error("the extra folder " + utf8(from) + " would replace the file " + utf8(to));
        fs::create_directories(to);
        for (const fs::directory_entry& e : fs::directory_iterator(from)) copyExtra(e.path(), to / e.path().filename());
        return;
    }
    if (fs::exists(fs::symlink_status(to)))
        throw std::runtime_error("the extra file " + utf8(from) + " would replace " + utf8(to));
    fs::copy_file(from, to);
}

std::string emulatorArgsLine(const std::string& args) {
    std::string line = args;
    for (char& c : line)
        if (c == '\r' || c == '\n' || c == '\t') c = ' ';
    const size_t b = line.find_first_not_of(' ');
    if (b == std::string::npos) return {};
    return line.substr(b, line.find_last_not_of(' ') - b + 1);
}

std::string launcherText(PlayerOs os, const std::string& exe, const std::string& cue, const std::string& config,
                         const std::string& args) {
    const std::string flags = " -kiosk -run -iso ";
    const std::string more = emulatorArgsLine(args);
    const std::string extra = more.empty() ? std::string() : " " + more;
    if (os == PlayerOs::Windows)
        return "@echo off\r\n"
               "rem Starts the game in pcsx-redux, from wherever this folder is. Written by SplashEdit.\r\n"
               "cd /d \"%~dp0\"\r\n"
               "start \"\" " +
               batQuoted("redux/" + exe) + flags + batQuoted(cue) + " -portable " + batQuoted(config) + extra + "\r\n";
    return "#!/bin/sh\n"
           "# Starts the game in pcsx-redux, from wherever this folder is. Written by SplashEdit.\n"
           "here=$(cd \"$(dirname \"$0\")\" && pwd)\n"
           "cd \"$here\" || exit 1\n"
           "exec \"$here\"/" +
           shQuoted("redux/" + exe) + flags + "\"$here\"/" + shQuoted(cue) + " -portable \"$here\"/" +
           shQuoted(config) + extra + "\n";
}

std::string launchConfig(const std::string& exe, const std::string& cue, const std::string& config,
                         const std::string& args) {
    const std::string more = emulatorArgsLine(args);
    return "redux/" + exe + "\n" + cue + "\n" + config + "\n" + (more.empty() ? std::string() : more + "\n");
}

ExeIcon squareIcon(const std::vector<uint32_t>& rgba, int w, int h) {
    ExeIcon ic;
    if (w <= 0 || h <= 0 || rgba.size() != size_t(w) * size_t(h)) return ic;
    ic.size = std::max(w, h);
    ic.rgba.assign(size_t(ic.size) * size_t(ic.size), 0);
    const int ox = (ic.size - w) / 2, oy = (ic.size - h) / 2;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            ic.rgba[size_t(y + oy) * size_t(ic.size) + size_t(x + ox)] = rgba[size_t(y) * size_t(w) + size_t(x)];
    return ic;
}

static int clampScale(int s) { return s >= 1 && s <= 4 ? s : 2; }

std::string reduxConfig(const PlayerOptions& opt, std::string& error) {
    error.clear();
    const int scale = clampScale(opt.windowScale);
    nlohmann::json j = {
        {"emulator",
         {{"ShownAutoUpdateConfig", true},
          {"AutoUpdate", false},
          {"LinearFiltering", opt.linearFiltering},
          {"FastBoot", opt.fastBoot}}},
        {"gui", {{"WindowSizeX", 320 * scale}, {"WindowSizeY", 240 * scale}}},
    };
    if (!opt.windowTitle.empty()) j["gui"]["WindowTitle"] = opt.windowTitle;
    if (opt.windowIcon.size) j["gui"]["WindowIcon"] = kWindowIconFile;
    if (!opt.reduxConfig.empty()) {
        const nlohmann::json own = nlohmann::json::parse(opt.reduxConfig, nullptr, false);
        if (!own.is_object()) {
            error = own.is_discarded() ? "it is not valid JSON" : "it is not a JSON object";
            return {};
        }
        j.merge_patch(own);
    }
    return j.dump(1) + "\n";
}

std::string seededReduxConfig() {
    std::string error;
    return reduxConfig(PlayerOptions(), error);
}

PlayerSettings readPlayerSettings(const fs::path& file) { return playerSettingsFromJson(readSettingsJson(file)); }
bool writePlayerSettings(const fs::path& file, const PlayerSettings& s) {
    return writeSettingsJson(file, playerSettingsToJson(s));
}

PlayerSettings playerSettingsFromJson(const nlohmann::json& j) {
    PlayerSettings s;
    if (!j.is_object()) return s;
    auto str = [&](const char* key, std::string& to) {
        if (auto it = j.find(key); it != j.end() && it->is_string()) to = it->get<std::string>();
    };
    str("name", s.name);
    str("exe", s.exe);
    str("icon", s.icon);
    str("company", s.company);
    str("version", s.version);
    str("copyright", s.copyright);
    str("pcsxJson", s.pcsxJson);
    str("emulatorArgs", s.emulatorArgs);
    str("extraFiles", s.extraFiles);
    if (auto it = j.find("linearFiltering"); it != j.end() && it->is_boolean()) s.linearFiltering = it->get<bool>();
    if (auto it = j.find("fastBoot"); it != j.end() && it->is_boolean()) s.fastBoot = it->get<bool>();
    if (auto it = j.find("windowScale"); it != j.end() && it->is_number_integer())
        s.windowScale = clampScale(it->get<int>());
    return s;
}

nlohmann::json playerSettingsToJson(const PlayerSettings& s) {
    nlohmann::json j = nlohmann::json::object();
    auto str = [&](const char* key, const std::string& v) {
        if (!v.empty()) j[key] = v;
    };
    str("name", s.name);
    str("exe", s.exe);
    str("icon", s.icon);
    str("company", s.company);
    str("version", s.version);
    str("copyright", s.copyright);
    str("pcsxJson", s.pcsxJson);
    str("emulatorArgs", s.emulatorArgs);
    str("extraFiles", s.extraFiles);
    if (s.linearFiltering) j["linearFiltering"] = true;
    if (!s.fastBoot) j["fastBoot"] = false;
    if (clampScale(s.windowScale) != 2) j["windowScale"] = clampScale(s.windowScale);
    return j;
}

std::string playerOptions(const PlayerSettings& s, const fs::path& projectRoot, const std::string& title,
                          PlayerOptions& out) {
    out = PlayerOptions();
    out.exeName = s.exe;
    out.details.product = title;
    out.details.description = title;
    out.details.company = s.company;
    out.details.version = s.version;
    out.details.copyright = s.copyright;
    out.linearFiltering = s.linearFiltering;
    out.fastBoot = s.fastBoot;
    out.windowScale = clampScale(s.windowScale);
    out.windowTitle = title;
    out.emulatorArgs = emulatorArgsLine(s.emulatorArgs);
    auto resolve = [&](const std::string& p) {
        const fs::path f = fromUtf8(p);
        return f.is_absolute() ? f : projectRoot / f;
    };
    std::string error;
    if (!s.icon.empty()) {
        try {
            const Image img = loadImage(resolve(s.icon));
            std::vector<uint32_t> rgba(size_t(img.width) * size_t(img.height));
            auto byte = [](float v) { return uint32_t(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
            for (int y = 0; y < img.height; ++y)
                for (int x = 0; x < img.width; ++x) {
                    // Image rows are bottom up; the icon's top down.
                    const Image::Px& p = img.pixels[size_t(img.height - 1 - y) * size_t(img.width) + size_t(x)];
                    rgba[size_t(y) * size_t(img.width) + size_t(x)] =
                        byte(p.r) | byte(p.g) << 8 | byte(p.b) << 16 | byte(p.a) << 24;
                }
            out.icon = squareIcon(rgba, img.width, img.height);
            out.windowIcon = out.icon;
        } catch (const std::exception& e) {
            error = "the player's icon " + s.icon + " cannot be read: " + e.what();
        }
    }
    if (!s.pcsxJson.empty()) {
        std::ifstream in(resolve(s.pcsxJson), std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(in)), {});
        std::string e;
        if (text.empty())
            e = "it cannot be read or is empty";
        else {
            PlayerOptions probe;
            probe.reduxConfig = text;
            reduxConfig(probe, e);
        }
        if (!e.empty()) {
            if (error.empty())
                error = "the player's pcsx.json " + s.pcsxJson + " is not used: " + e;
            else
                error += "; the player's pcsx.json " + s.pcsxJson + " is not used: " + e;
        } else {
            out.reduxConfig = std::move(text);
        }
    }
    if (!s.extraFiles.empty()) {
        std::error_code ec;
        const fs::path dir = resolve(s.extraFiles);
        if (fs::is_directory(dir, ec)) {
            out.extraFiles = dir;
        } else {
            const std::string e = "the player's extra files " + s.extraFiles + " are not copied: it is not a folder";
            error += (error.empty() ? "" : "; ") + e;
        }
    }
    return error;
}

std::string exportDirError(const fs::path& out, const char* marker, const std::string& what) {
    std::error_code ec;
    if (!fs::exists(out, ec)) return {};
    if (!fs::is_directory(out, ec)) return utf8(out) + " is a file, not a folder";
    if (fs::is_regular_file(out / marker, ec)) return {};
    fs::directory_iterator it(out, ec);
    if (ec) return "cannot read " + utf8(out) + ": " + ec.message();
    if (it != fs::directory_iterator())
        return utf8(out) + " is not empty and holds no " + what + ": pick an empty folder";
    return {};
}

std::string playerDirError(const fs::path& out) { return exportDirError(out, kPlayerMarker, "standalone player"); }

void removeExported(const fs::path& out, const char* marker) {
    std::ifstream m(out / marker);
    std::string line;
    while (m && std::getline(m, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const fs::path name = fromUtf8(line);
        if (line.empty() || line == "." || line == ".." || name.has_parent_path() || name.has_root_path()) continue;
        fs::remove_all(out / name);
    }
}

PlayerResult writePlayer(const fs::path& bin, const fs::path& redux, const fs::path& out, const std::string& title,
                         const fs::path& launcherStub, const std::vector<uint32_t>* icon) {
    PlayerOptions opt;
    if (icon) opt.icon = {16, *icon};
    return writePlayer(bin, redux, out, title, launcherStub, opt);
}

PlayerResult writePlayer(const fs::path& bin, const fs::path& redux, const fs::path& out, const std::string& title,
                         const fs::path& launcherStub, const PlayerOptions& opt) {
    PlayerResult r;
    ReduxInstall ri;
    if (!findReduxInstall(redux, ri, r.error)) return r;
    r.os = ri.os;
    std::error_code ec;
    fs::path cue = bin;
    cue.replace_extension(".cue");
    if (!fs::is_regular_file(bin, ec) || !fs::is_regular_file(cue, ec)) {
        r.error = "disc image not found: " + utf8(bin);
        return r;
    }
    if (std::string e = playerDirError(out); !e.empty()) {
        r.error = e;
        return r;
    }
    if (within(out, ri.root)) {
        r.error = "the player folder " + utf8(out) + " is inside the pcsx-redux it copies (" + utf8(ri.root) +
                  "): pick a folder outside it";
        return r;
    }
    if (within(bin, out)) {
        r.error = "the disc image " + utf8(bin) + " is inside the player folder " + utf8(out);
        return r;
    }
    if (!opt.extraFiles.empty()) {
        if (!fs::is_directory(opt.extraFiles, ec)) {
            r.error = "the extra files folder " + utf8(opt.extraFiles) + " is not a folder";
            return r;
        }
        if (within(out, opt.extraFiles) || within(opt.extraFiles, out)) {
            r.error = "the extra files folder " + utf8(opt.extraFiles) + " and the player folder " + utf8(out) +
                      " are inside one another: pick folders apart";
            return r;
        }
    }
    std::string configError;
    const std::string config = reduxConfig(opt, configError);
    if (!configError.empty()) {
        r.error = "the project's pcsx.json is not used: " + configError;
        return r;
    }
    try {
        fs::create_directories(out);
        // What a previous export wrote goes; whatever else is there stays.
        removeExported(out, kPlayerMarker);

        const std::string name = opt.exeName.empty() ? title : opt.exeName;
        const bool stub = ri.os == PlayerOs::Windows && !launcherStub.empty() && fs::is_regular_file(launcherStub, ec);
        const std::string launcher = stub ? playerFileName(name) + ".exe" : launcherName(name, ri.os);
        // The extra files' top level: a folder may merge into game, redux or
        // config; anything else must not be there already (it is not ours).
        std::string marker = "game\nredux\nconfig\n" + launcher + "\n";
        std::vector<fs::path> extras;
        if (!opt.extraFiles.empty()) {
            for (const fs::directory_entry& e : fs::directory_iterator(opt.extraFiles)) {
                const fs::path n = e.path().filename();
                const std::string ns = utf8(n);
                const bool ours = ns == "game" || ns == "redux" || ns == "config";
                if ((ours && !e.is_directory()) || (!ours && fs::exists(fs::symlink_status(out / n))) ||
                    ns == launcher || ns == kPlayerMarker)
                    throw std::runtime_error("the extra file " + ns + " would replace " + utf8(out / n));
                if (!ours) marker += ns + "\n";
                extras.push_back(e.path());
            }
        }

        fs::create_directories(out / "game");
        fs::copy_file(bin, out / "game" / bin.filename(), fs::copy_options::overwrite_existing);
        fs::copy_file(cue, out / "game" / cue.filename(), fs::copy_options::overwrite_existing);

        const auto how = fs::copy_options::recursive | fs::copy_options::copy_symlinks;
        if (ri.kind == ReduxKind::Folder) {
            fs::copy(ri.root, out / "redux", how);
        } else {
            fs::create_directories(out / "redux");
            fs::copy(ri.root, out / "redux" / ri.root.filename(), how);
        }
        if (ri.os != PlayerOs::Windows) makeExecutable(out / "redux" / fromUtf8(ri.exe));
        if (ri.kind == ReduxKind::File && ri.os == PlayerOs::Linux && isAppImage(ri.root))
            r.warnings.push_back("pcsx-redux is an AppImage: some systems need FUSE installed to start it");
        else if (ri.kind == ReduxKind::File)
            r.warnings.push_back("pcsx-redux was copied on its own (" + utf8(ri.root) +
                                 "): the libraries it uses must be installed where the player runs");

        fs::create_directories(out / "config");
        writeText(out / "config" / "pcsx.json", config);
        if (opt.windowIcon.size) writeIconPng(opt.windowIcon, out / "config" / kWindowIconFile);

        const std::string cueRel = "game/" + utf8(cue.filename());
        if (ri.os == PlayerOs::Windows && !launcherStub.empty() && !stub)
            r.warnings.push_back("the player launcher " + utf8(launcherStub) +
                                 " is missing: the player starts from a .bat instead, without the game's icon");
        r.launcher = out / fromUtf8(launcher);
        if (stub) {
            fs::copy_file(launcherStub, r.launcher, fs::copy_options::overwrite_existing);
            writeText(out / "config" / "launch.txt", launchConfig(ri.exe, cueRel, "config", opt.emulatorArgs));
            const ExeDetails& d = opt.details;
            const bool details = !(d.description.empty() && d.product.empty() && d.company.empty() &&
                                   d.version.empty() && d.copyright.empty());
            if (std::string e;
                (opt.icon.size || details) &&
                !setExeResources(r.launcher, opt.icon.size ? &opt.icon : nullptr, details ? &d : nullptr, e))
                r.warnings.push_back(std::string("the player keeps the default ") +
                                     (opt.icon.size ? "icon" : "details") + ": " + e);
        } else {
            writeText(r.launcher, launcherText(ri.os, ri.exe, cueRel, "config", opt.emulatorArgs));
        }
        if (ri.os != PlayerOs::Windows) makeExecutable(r.launcher);
        writeText(out / kPlayerMarker, marker);
        // Last, with the marker already naming them, so a failed copy is
        // removed by the next export.
        for (const fs::path& from : extras) copyExtra(from, out / from.filename());
    } catch (const std::exception& e) {
        r.error = e.what();
        r.launcher.clear();
    }
    return r;
}

}  // namespace splash
