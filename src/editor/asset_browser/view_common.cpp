#include "editor/asset_browser_view.hh"

#include <SDL3/SDL.h>
#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <set>

#include "editor/document.hh"
#include "editor/project.hh"
#include "gl.h"
#include "ui/icons.h"
#include "ui/texture_image.h"
#include "ui/theme.h"
#include "ui/widgets.h"
#include "editor/asset_browser/view_internal.hh"

namespace ui {

using namespace theme;
using editor::AssetEntry;
using editor::AssetType;
namespace fs = std::filesystem;

namespace assetview::detail {

const char* typeIcon(AssetType t) {
    switch (t) {
        case AssetType::Folder: return icon::folder;
        case AssetType::Model: return kShapes;
        case AssetType::Mesh: return icon::box;
        case AssetType::Texture: return kImage;
        case AssetType::Script: return icon::fileCode;
        case AssetType::Audio: return icon::music;
        case AssetType::Animation: return kFilm;
        case AssetType::Scene: return kClapper;
        case AssetType::Prefab: return icon::package;
        case AssetType::Font: return kType;
        case AssetType::Other: return kFile;
    }
    return kFile;
}

ImU32 typeColor(AssetType t) {
    switch (t) {
        case AssetType::Folder: return rgb(0xd8b46a);
        case AssetType::Model: return rgb(0x7aa7ff);
        case AssetType::Mesh: return rgb(0x7aa7ff);
        case AssetType::Texture: return rgb(0xf0a46a);
        case AssetType::Script: return rgb(0x5ccfe0);
        case AssetType::Audio: return rgb(0x46c98a);
        case AssetType::Animation: return rgb(0xd98ad2);
        case AssetType::Scene: return color::accent;
        case AssetType::Prefab: return rgb(0x6ab0ff);
        case AssetType::Font: return color::text;
        case AssetType::Other: return color::textFaint;
    }
    return color::textFaint;
}

ImU32 withAlpha(ImU32 c, int a) { return (c & ~IM_COL32_A_MASK) | (static_cast<ImU32>(a) << IM_COL32_A_SHIFT); }

float centerY(ImFont* font, float size, float y0, float y1) { return y0 + (y1 - y0 - measure(font, size, "Ag").y) * 0.5f; }

// `s` cut to fit `width` with an ellipsis.
std::string fit(ImFont* font, float size, const std::string& s, float width) {
    if (measure(font, size, s.c_str()).x <= width) return s;
    std::string t = s;
    while (!t.empty() && measure(font, size, (t + "...").c_str()).x > width) {
        t.pop_back();
        while (!t.empty() && (static_cast<unsigned char>(t.back()) & 0xc0) == 0x80) t.pop_back();  // whole UTF-8 characters
    }
    return t + "...";
}

std::string stemOf(const AssetEntry& e) {
    if (e.type == AssetType::Folder) return e.name;
    const size_t dot = e.name.rfind('.');
    return dot == std::string::npos || dot == 0 ? e.name : e.name.substr(0, dot);
}

std::string baseName(const std::string& path) {
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string parentOfPath(const std::string& path) {
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

// "; 3 references updated in 2 scenes" after a rename or move, or nothing.
std::string updatedNote(const editor::AssetOp& op) {
    if (!op.error.empty() || op.references == 0) return {};
    std::string s = "; " + std::to_string(op.references) + (op.references == 1 ? " reference" : " references") + " updated";
    if (!op.scenes.empty())
        s += ", " + std::to_string(op.scenes.size()) + (op.scenes.size() == 1 ? " saved scene" : " saved scenes") + " rewritten";
    return s;
}

// The project folder's name, as UTF-8.
std::string projectName(const fs::path& project) {
    fs::path p = project.has_filename() ? project.filename() : project.parent_path().filename();
    std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

fs::path absPath(const fs::path& project, const std::string& rel) { return project / fs::path(std::u8string(rel.begin(), rel.end())); }

}  // namespace assetview::detail

}  // namespace ui
