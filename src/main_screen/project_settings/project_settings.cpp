#include "main_screen/main_screen_internal.h"
#include "main_screen/project_settings/project_files/project_files.h"

namespace mainscreen {

// The Project settings tab of the inspector (#343): what the whole project
// shares, kept in its project file (core/project_file.hh), or in an older
// project in files at its root, not in any scene: the build list
// (scenes.list), the VRAM layout (vram.json) and the disc (disc.json). The
// string table (strings.json) has its own window, opened from here or View >
// Strings. Shown whatever is selected; every change is saved at once and is
// not part of undo.
void projectSettings(State& st, ImDrawList* dl, ImRect r, float y, editor::Document& doc) {
    Fonts& f = fonts();
    ImGui::PushClipRect(ImVec2(r.Min.x, y), ImVec2(r.Max.x, r.Max.y - 1), true);
    // The tab's visible body: --scroll-to wheels it until a control is inside.
    nameRect("project.panel", ImRect(ImVec2(r.Min.x, y), ImVec2(r.Max.x, r.Max.y - 1)));
    const float x0 = r.Min.x + space::md, x1 = r.Max.x - space::md;
    static float scroll = 0;
    const float top0 = y;
    y -= scroll;

    ImRect ic(ImVec2(x0, y), ImVec2(x0 + 40, y + 40));
    dl->AddRectFilled(ic.Min, ic.Max, (color::accentHover & 0x00ffffffu) | (34u << IM_COL32_A_SHIFT), radius::card);
    textCentered(dl, ic, f.medium, type::icon + 3, color::accentHover, icon::folderOpen);
    const std::string projName =
        doc.projectRoot().empty() ? std::string("No project") : utf8(doc.projectRoot().filename());
    text(dl, ImVec2(ic.Max.x + space::md, y + 2), f.semibold, type::title, color::text, projName.c_str());
    static std::filesystem::path fileOf;
    static std::string projectFile;
    static double fileAt = -1;
    if (fileOf != doc.projectRoot() || ImGui::GetTime() - fileAt > 1.0) {
        fileOf = doc.projectRoot();
        fileAt = ImGui::GetTime();
        projectFile = utf8(splash::findProjectFile(fileOf).filename());
    }
    text(dl, ImVec2(ic.Max.x + space::md, y + 22), f.regular, type::caption, color::textFaint,
         projectFile.empty() ? "Project settings, shared by every scene"
                             : (projectFile + ", shared by every scene").c_str());
    y += 40 + space::lg;

    const std::optional<splash::ExportResult>& res = st.live.result();
    const splash::ExportStats* stats = res && res->ok() ? &res->stats : nullptr;
    const float lw = 112, rowH = 32;
    auto row = [&](const char* id, const char* label, const char* tip) {
        ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + rowH));
        y += rowH;
        return property(id, rr, lw, label, tip);
    };
    auto caption = [&](const std::string& s, ImU32 col) {
        float tx = x0 + space::sm + lw;
        dl->AddText(f.regular, type::caption, ImVec2(tx, y - 2), col, s.c_str(), nullptr, x1 - space::sm - tx);
        y += f.regular->CalcTextSizeA(type::caption, FLT_MAX, x1 - space::sm - tx, s.c_str()).y + space::xs;
    };
    (void)stats;
    (void)caption;
    // What the sections below read and advance (project_settings/project_files/project_files.h).
    ProjectSettings cx{.st = st,
                       .dl = dl,
                       .y = y,
                       .doc = doc,
                       .f = f,
                       .x0 = x0,
                       .x1 = x1,
                       .res = res,
                       .stats = stats,
                       .row = row,
                       .caption = caption};

    projectFileProblem(cx);
    // The build list (scenes.list): the scenes Play and Export write, in order.
    // A project setting, saved as soon as it changes and not part of undo.
    buildListSection(cx);
    // The project's VRAM layout (vram.json): a map of where export packs the
    // framebuffers, atlases, CLUTs and fonts, and the prohibited areas the
    // packer keeps textures and CLUTs out of. A project setting, saved as soon
    // as it changes and not part of undo.
    vramLayoutSection(cx);
    // The project's disc settings (disc.json): the volume name and the
    // licence data Export writes into sectors 0-15. A project setting like
    // vram.json, saved as soon as it changes and not part of undo.
    discSettingsSection(cx);
    // Sound banks (disc.json too): sets of clips a scene preloads or Lua
    // loads, each written as BANKS/<NAME>.SPB.
    soundBanksSection(cx);
    // The project's standalone player (player.json): what Export Standalone
    // Player names the game and its launcher, the launcher's icon and Windows
    // details, and how pcsx-redux starts it. Saved as soon as it changes, not
    // part of undo, as disc.json.
    standalonePlayerSection(cx);
    projectFontsSection(cx);
    // The string table: a file of its own, edited in its own window.
    {
        const float bw = buttonWidth(icon::globe, "Edit strings...");
        if (button("project.strings", ImVec2(x0 + space::sm, y), icon::globe, "Edit strings...", ButtonKind::Secondary))
            st.strings.open = true;
        text(dl, ImVec2(x0 + space::sm + bw + space::md, centerY(f.regular, type::caption, y, y + size::field + 6)),
             f.regular, type::caption, color::textFaint, "strings.json: the project's text in every language");
        y += size::field + 6 + space::md;
    }
    makeProjectFile(cx);
    ImGui::PopClipRect();

    scrollPanelBody(dl, r, top0, y + space::xl - (top0 - scroll), scroll);
}

}  // namespace mainscreen
