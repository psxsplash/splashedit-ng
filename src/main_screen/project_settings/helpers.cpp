#include "main_screen/main_screen_internal.h"

namespace mainscreen {

// Fixed two decimals, as position and scale read in a column ("0.50").
std::string fmtFixed(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", static_cast<double>(v));
    std::string s = b;
    if (s == "-0.00") s = "0.00";
    return s;
}

// Up to two decimals with trailing zeros dropped ("15", "12.5", "0.75").
std::string fmtShort(float v, int decimals) {
    std::string s = fmtFixed(v);
    if (decimals != 2) {
        char b[32];
        std::snprintf(b, sizeof b, "%.*f", decimals, static_cast<double>(v));
        s = b;
    }
    if (s.find('.') != std::string::npos) {  // "20" with no decimals keeps its zero
        s.erase(s.find_last_not_of('0') + 1);
        if (s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}

PalGroupInfo palGroupInfo(const editor::Document& doc, const std::string& group, splash::BitDepth depth, bool cutout) {
    auto cutoutOf = [&](const std::string& p) -> std::optional<bool> {
        const editor::TextureInfo* t = doc.texture(p);
        if (!t || t->status != editor::AssetStatus::Ok) return std::nullopt;
        return t->holes;
    };
    PalGroupInfo g;
    g.members = splash::paletteGroupMembers(doc.scene(), group, depth, cutout, cutoutOf);
    for (splash::BitDepth d : {splash::BitDepth::Bpp4, splash::BitDepth::Bpp8})
        for (bool c : {false, true})
            if (d != depth || c != cutout)
                g.elsewhere += int(splash::paletteGroupMembers(doc.scene(), group, d, c, cutoutOf).size());
    std::string key = group + "#" + std::to_string(int(depth)) + (cutout ? "#cutout" : "");
    for (const std::string& m : g.members) {
        const editor::TextureInfo* t = doc.texture(m);
        key += "\n" + m + " " + std::to_string(t->width) + "x" + std::to_string(t->height) + " " +
               std::to_string(t->colors15);
    }
    static std::map<std::string, std::vector<uint16_t>> built;
    static unsigned builtAssets = ~0u;
    static std::filesystem::path builtRoot;
    if (builtAssets != doc.assetsId() || builtRoot != doc.projectRoot()) {
        built.clear();
        builtAssets = doc.assetsId();
        builtRoot = doc.projectRoot();
    }
    auto it = built.find(key);
    if (it == built.end()) {
        std::map<std::string, splash::Image> images;
        auto image = [&](const std::string& p) -> const splash::Image& {
            auto at = images.find(p);
            if (at == images.end()) at = images.emplace(p, splash::loadImage(doc.resolve(p))).first;
            return at->second;
        };
        std::vector<uint16_t> pal;
        try {
            pal = splash::paletteGroup(doc.scene(), group, depth, cutout, image).palette;
        } catch (const std::exception&) {
        }
        it = built.emplace(key, std::move(pal)).first;
    }
    g.palette = it->second;
    size_t end = g.palette.size();
    while (end > size_t(cutout) && g.palette[end - 1] == 0) end--;
    g.colours = int(end) - int(cutout && end > 0);
    return g;
}

// CRC-32 (zlib's) of a palette's words as little-endian bytes, for scripted runs.
uint32_t paletteCrc(const std::vector<uint16_t>& pal) {
    uint32_t c = 0xffffffffu;
    for (uint16_t w : pal)
        for (uint8_t b : {uint8_t(w & 0xff), uint8_t(w >> 8)}) {
            c ^= b;
            for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1)));
        }
    return c ^ 0xffffffffu;
}

std::string fmtKB(int bytes) { return fmtShort(static_cast<float>(bytes) / 1024.0f) + " KB"; }

// Unity's Euler order (Z, then X, then Y), in degrees within -180..180.
splash::Vec3 eulerDegrees(splash::Quat q) {
    const double kDeg = 57.29577951308232;
    double x = q.x, y = q.y, z = q.z, w = q.w;
    double sx = 2 * (w * x - y * z);
    double ex, ey, ez;
    if (std::fabs(sx) > 0.99999) {
        ex = std::copysign(90.0, sx);
        ey = std::atan2(-2 * (x * z - w * y), 1 - 2 * (y * y + z * z)) * kDeg;
        ez = 0;
    } else {
        ex = std::asin(sx) * kDeg;
        ey = std::atan2(2 * (x * z + w * y), 1 - 2 * (x * x + y * y)) * kDeg;
        ez = std::atan2(2 * (x * y + w * z), 1 - 2 * (x * x + z * z)) * kDeg;
    }
    return {static_cast<float>(ex), static_cast<float>(ey), static_cast<float>(ez)};
}

// Quaternion.Euler: rotates around Z, then X, then Y (degrees).
splash::Quat quatFromEuler(splash::Vec3 deg) {
    const double h = 3.14159265358979323846 / 360.0;  // half angle, in radians per degree
    double cx = std::cos(deg.x * h), sx = std::sin(deg.x * h);
    double cy = std::cos(deg.y * h), sy = std::sin(deg.y * h);
    double cz = std::cos(deg.z * h), sz = std::sin(deg.z * h);
    // qY * qX * qZ
    return {static_cast<float>(cy * sx * cz + sy * cx * sz), static_cast<float>(sy * cx * cz - cy * sx * sz),
            static_cast<float>(cy * cx * sz - sy * sx * cz), static_cast<float>(cy * cx * cz + sy * sx * sz)};
}

const char* bppLabel(splash::BitDepth d) {
    switch (d) {
        case splash::BitDepth::Bpp4:
            return "4 bpp";
        case splash::BitDepth::Bpp8:
            return "8 bpp";
        case splash::BitDepth::Bpp16:
            return "16 bpp";
    }
    return "";
}

const char* lightingLabel(splash::VertexColorMode m) {
    switch (m) {
        case splash::VertexColorMode::Baked:
            return "Baked vertex";
        case splash::VertexColorMode::Flat:
            return "Flat";
        case splash::VertexColorMode::Mesh:
            return "Mesh colours";
        case splash::VertexColorMode::Painted:
            return "Painted";
    }
    return "";
}

const char* colliderLabel(splash::ColliderKind k) {
    switch (k) {
        case splash::ColliderKind::Static:
            return "Static";
        case splash::ColliderKind::Dynamic:
            return "Dynamic";
        case splash::ColliderKind::None:
            return "None";
    }
    return "";
}

const char* lightKindLabel(splash::LightKind k) {
    switch (k) {
        case splash::LightKind::Point:
            return "Point";
        case splash::LightKind::Spot:
            return "Spot";
        case splash::LightKind::Directional:
            return "Directional";
    }
    return "";
}

// With nothing selected (or the scene row picked) the inspector shows the
// scene's own settings. For now: psxsplash's render buffers, sized by the
// exporter unless overridden.
// The project's images (project-relative, sorted), read again now and then so
// files added outside show up.
const std::vector<std::string>& projectImages(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    static fs::path cachedRoot;
    static std::vector<std::string> list;
    static double readAt = -1;
    const double now = ImGui::GetTime();
    if (root == cachedRoot && now - readAt < 2.0) return list;
    cachedRoot = root;
    readAt = now;
    list.clear();
    std::error_code ec;
    if (root.empty()) return list;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        const std::string name = utf8(it->path().filename());
        if (it->is_directory(ec)) {
            if (!name.empty() && name[0] == '.') it.disable_recursion_pending();
            continue;
        }
        std::string ext = utf8(it->path().extension());
        for (char& c : ext) c = char(std::tolower((unsigned char)c));
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".tga" || ext == ".gif")
            list.push_back(utf8(it->path().lexically_relative(root).generic_u8string()));
        if (list.size() >= 400) break;
    }
    std::sort(list.begin(), list.end());
    return list;
}

static ProjectFileLists walkProjectFiles(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    ProjectFileLists l;
    std::error_code ec;
    if (!root.empty())
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            const fs::path& p = it->path();
            if (p.extension() == ".scene") l.scenes.push_back(p.lexically_relative(root));
            if (splash::isAudioFile(p)) l.audio.push_back(utf8(p.lexically_relative(root).generic_u8string()));
            if (splash::isSongFile(p)) l.songs.push_back(utf8(p.lexically_relative(root).generic_u8string()));
            if (splash::isMovieFile(p)) l.movies.push_back(utf8(p.lexically_relative(root).generic_u8string()));
        }
    std::sort(l.scenes.begin(), l.scenes.end());
    std::sort(l.audio.begin(), l.audio.end());
    std::sort(l.movies.begin(), l.movies.end());
    std::sort(l.songs.begin(), l.songs.end());
    return l;
}

const ProjectFileLists& projectFileLists(const std::filesystem::path& root, double now) {
    static std::filesystem::path listed, walking;
    static ProjectFileLists lists;
    static double walkedAt = -1;
    static std::future<ProjectFileLists> walk;
    // Taken in at most once a frame, so the lists the tab holds stay put
    // through its frame.
    static int polled = -1;
    if (ImGui::GetFrameCount() != polled) {
        polled = ImGui::GetFrameCount();
        if (walk.valid() && walk.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            ProjectFileLists done = walk.get();
            if (walking == listed) lists = std::move(done);
        }
    }
    if (root != listed) {
        listed = root;
        walkedAt = now;
        lists = walkProjectFiles(root);
    } else if (now - walkedAt > 1.0 && !walk.valid()) {
        walkedAt = now;
        walking = root;
        walk = std::async(std::launch::async, walkProjectFiles, root);
    }
    return lists;
}

// Reverb preset rows (scene, room, trigger): one picker over core/reverb.hh's
// presets, the first item named for what 0 means there. Returns the picked id,
// or -1. --click @<id>/<label> picks an item.
int reverbCombo(const char* id, ImRect r, int current, const char* zeroLabel) {
    std::vector<const char*> items;
    for (int i = 0; i < splash::kReverbPresetCount; i++)
        items.push_back(i ? splash::kReverbPresets[i].label : zeroLabel);
    current = std::clamp(current, 0, splash::kReverbPresetCount - 1);
    nameRect(id, r);
    return dropdownMenu(id, r, icon::music, items[size_t(current)], items, current);
}

// The rows' tooltip: what the row does, then each preset, what it suits and
// the sound RAM it keeps.
std::string reverbTip(const char* lead) {
    std::string tip = lead;
    for (int i = 1; i < splash::kReverbPresetCount; i++) {
        const splash::ReverbPreset& p = splash::kReverbPresets[i];
        tip +=
            std::string("\n") + p.label + " (" + std::to_string((p.workAreaBytes + 1023) / 1024) + " KB): " + p.goodFor;
    }
    return tip + "\nOff: " + splash::kReverbPresets[0].goodFor;
}

const char* reverbKey(int id) {
    return id >= 0 && id < splash::kReverbPresetCount ? splash::kReverbPresets[id].key : "?";
}

void endSectionCard(ImDrawList* dl, bool open, float x0, float x1, float top, float& y) {
    if (!open) {
        ImGui::PopClipRect();
        y = top + 34 + space::md;
    } else {
        dl->AddRect(ImVec2(x0, top), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
        y += space::sm + space::md;
    }
}

void scrollPanelBody(ImDrawList* dl, ImRect r, float top0, float content, float& scroll) {
    const float view = r.Max.y - top0;
    const float maxScroll = std::max(0.0f, content - view);
    if (maxScroll > 0 && ImGui::IsMouseHoveringRect(r.Min, r.Max) &&
        !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
        scroll -= ImGui::GetIO().MouseWheel * 48.0f;
    scroll = std::clamp(scroll, 0.0f, maxScroll);
    if (maxScroll > 0) {
        // A thin bar at the right edge: where the view sits in the settings.
        const float h = view * view / content, t = top0 + (view - h) * (scroll / maxScroll);
        dl->AddRectFilled(ImVec2(r.Max.x - 5, t + 2), ImVec2(r.Max.x - 2, t + h - 2), rgb(0xffffff, 40), 2);
    }
}

}  // namespace mainscreen
