#include "disc.hh"
#include "main_screen/inspector/scene_sections/scene_sections.h"

namespace mainscreen {

// The project's sound banks (Project Settings) this scene loads with it.
void sceneSoundBanksSection(SceneInspector& cx) {
    auto& dl = cx.dl;
    auto& y = cx.y;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& set = cx.set;
    auto& stats = cx.stats;
    auto& row = cx.row;
    auto& caption = cx.caption;
    namespace fs = std::filesystem;
    const fs::path root = doc.projectRoot();
    static fs::path cachedRoot;
    static std::vector<splash::SoundBank> banks;
    static std::map<std::string, std::optional<size_t>> bankBytes;  // by bank file name
    static double readAt = -1;
    const double now = ImGui::GetTime();
    if (root != cachedRoot || now - readAt > 1.0) {
        cachedRoot = root;
        readAt = now;
        banks = editor::loadDiscSettings(root).banks;
        bankBytes.clear();
        for (const splash::SoundBank& b : banks) {
            std::optional<size_t> total = size_t(0);
            for (const splash::BankClip& c : b.clips) {
                const std::optional<size_t> n = splash::bankClipSpuBytes(c, root);
                total = (total && n) ? std::optional<size_t>(*total + *n) : std::nullopt;
            }
            bankBytes[splash::bankFileName(b.name)] = total;
        }
    }
    auto preloaded = [&](const std::string& name) {
        for (const std::string& p : set.preloadBanks)
            if (splash::bankFileName(p) == splash::bankFileName(name)) return true;
        return false;
    };

    const float stop = y;
    const bool open = section("s_scenebanks", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::music, color::textDim,
                              "Sound banks", true, true, false);
    if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
    y += 34 + space::xs;
    std::string report = "scene banks:";
    if (banks.empty())
        caption(
            "The project has no sound banks. Make them in Project Settings > Sound banks; a scene can load them "
            "with it, or Lua with Audio.LoadBank.",
            color::textFaint);
    for (size_t i = 0; i < banks.size(); ++i) {
        const splash::SoundBank& b = banks[i];
        ImGui::PushID(int(i));
        const std::string tip =
            "On: psxsplash loads " + b.name +
            " with this scene, before its scripts run. Off: Lua can still load it with Audio.LoadBank(\"" + b.name +
            "\"), which reads the disc at that moment.";
        const ImRect v = row("lpreload", b.name.c_str(), tip.c_str());
        const ImRect sw(ImVec2(v.Min.x, v.GetCenter().y - 8), ImVec2(v.Min.x + 30, v.GetCenter().y + 8));
        nameRect("scene.bank." + b.name, sw);
        const bool on = preloaded(b.name);
        if (toggle("preload", sw, on)) {
            const std::string name = b.name;
            doc.editSettings([name, on](splash::SceneSettings& s) {
                if (on)
                    std::erase_if(s.preloadBanks, [&](const std::string& p) {
                        return splash::bankFileName(p) == splash::bankFileName(name);
                    });
                else
                    s.preloadBanks.push_back(name);
            });
        }
        const std::optional<size_t> n = bankBytes[splash::bankFileName(b.name)];
        const std::string state = (on ? std::string("Loads with the scene, ") : std::string("Lua loads it, ")) +
                                  (n ? fmtKB(int(*n)) : std::string("a file is missing"));
        text(dl, ImVec2(sw.Max.x + space::sm, centerY(f.regular, type::caption, v.Min.y, v.Max.y)), f.regular,
             type::caption, n ? color::textFaint : color::warn, state.c_str());
        report += " " + b.name + (on ? "=on" : "=off");
        ImGui::PopID();
    }
    // Preloaded names the project no longer has, and what does not fit.
    size_t used = stats ? stats->spuEnd + stats->reverbBytes : 0;
    const std::vector<std::string> preload = set.preloadBanks;  // a button below edits the list
    for (const std::string& p : preload) {
        auto it = bankBytes.find(splash::bankFileName(p));
        if (it == bankBytes.end()) {
            caption("Preloads " + p +
                        ", which the project has no bank of: add it in Project Settings > Sound banks, "
                        "or switch it off here.",
                    color::warn);
            const std::string name = p;
            const ImRect fix(ImVec2(x0 + space::sm, y), ImVec2(x0 + space::sm + 200, y + size::field));
            float w = 0;
            if (button(("unpreload" + p).c_str(), fix.Min, nullptr, ("Stop preloading " + p).c_str(),
                       ButtonKind::Secondary, &w))
                doc.editSettings([name](splash::SceneSettings& s) { std::erase(s.preloadBanks, name); });
            y += size::field + space::xs;
            continue;
        }
        if (it->second) used += *it->second;
        if (stats && used > splash::kSpuRamCapacity)
            caption("Sound RAM: " + p + " does not fit after the scene's clips, reverb and the banks before it (" +
                        std::to_string(used / 1024) + " of " + std::to_string(splash::kSpuRamCapacity / 1024) +
                        " KB), so psxsplash will not load it. Use fewer or smaller clips, or a lower sample rate.",
                    color::warn);
    }
    scriptLine("scene.banks", report);
    endSectionCard(dl, open, x0, x1, stop, y);
}

}  // namespace mainscreen
