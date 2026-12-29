#include "main_screen/project_settings/project_files/project_files.h"

namespace mainscreen {

namespace {

// What this file's three parts show, read again every second.
struct FileState {
    std::filesystem::path root;
    double at = -1;
    bool has = false;
    std::string error;
    std::vector<splash::UIFont> fonts;
};

FileState& fileState(const std::filesystem::path& root, bool again = false) {
    static FileState s;
    if (again || root != s.root || ImGui::GetTime() - s.at > 1.0) {
        s.root = root;
        s.at = ImGui::GetTime();
        s.has = !splash::findProjectFile(root).empty();
        s.error = splash::projectFileError(root);
        s.fonts = splash::readProjectFonts(root);
    }
    return s;
}

void paragraph(ProjectSettings& cx, const char* t, ImU32 col) {
    const float tx = cx.x0 + space::sm, w = cx.x1 - space::sm - tx;
    cx.dl->AddText(cx.f.regular, type::caption, ImVec2(tx, cx.y), col, t, nullptr, w);
    cx.y += cx.f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t).y + space::xs;
}

}  // namespace

void projectFileProblem(ProjectSettings& cx) {
    const FileState& s = fileState(cx.doc.projectRoot());
    // Broken or repaired outside: the live export says so, or goes on.
    static std::string last;
    static std::filesystem::path lastOf;
    if (lastOf == s.root && last != s.error) cx.st.live.settingsChanged();
    last = s.error;
    lastOf = s.root;
    if (s.error.empty()) return;
    const float top = cx.y;
    paragraph(cx,
              (s.error + ". The settings below are the defaults, and Play and Export stop, until the file is repaired.")
                  .c_str(),
              color::bad);
    nameRect("project.file.error", ImRect(ImVec2(cx.x0, top), ImVec2(cx.x1, cx.y)));
    cx.y += space::sm;
}

// The fonts scenes share: listed, and taken out of the project. They are added
// and edited in a scene's own list (the canvas inspector's Scene fonts).
void projectFontsSection(ProjectSettings& cx) {
    const std::filesystem::path root = cx.doc.projectRoot();
    const FileState& s = fileState(root);
    if (!s.has || !s.error.empty()) return;
    auto& y = cx.y;
    const float top = y;
    const bool open = section("s_projectfonts", ImRect(ImVec2(cx.x0, y), ImVec2(cx.x1, y + 34)), icon::type,
                              color::textDim, "Fonts", true, true, false);
    if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
    y += 34 + space::xs;
    int remove = -1;
    for (size_t i = 0; i < s.fonts.size(); ++i) {
        const splash::UIFont& p = s.fonts[i];
        const ImRect rr(ImVec2(cx.x0 + space::sm, y), ImVec2(cx.x1 - space::sm, y + 28));
        const float ty = centerY(cx.f.regular, type::body, rr.Min.y, rr.Max.y), bw = 22;
        const std::string file = p.bitmap.empty() ? p.source + ", " + std::to_string(p.size) + " px" : p.bitmap;
        text(cx.dl, ImVec2(rr.Min.x + space::xs, ty), cx.f.medium, type::body, color::text, p.name.c_str());
        const float nameW = measure(cx.f.medium, type::body, p.name.c_str()).x;
        cx.dl->PushClipRect(rr.Min, ImVec2(rr.Max.x - bw - space::xs, rr.Max.y), true);
        text(cx.dl, ImVec2(rr.Min.x + space::xs + nameW + space::md, ty + 1), cx.f.regular, type::caption,
             color::textFaint, file.c_str());
        cx.dl->PopClipRect();
        const ImRect del(ImVec2(rr.Max.x - bw, rr.Min.y + 3), ImVec2(rr.Max.x, rr.Max.y - 3));
        nameRect("project.font." + std::to_string(i) + ".delete", del);
        ImGui::PushID(int(i));
        if (iconButton("projfontdel", del, icon::x, false,
                       "Stops sharing the font. Every scene that uses it keeps its own copy."))
            remove = int(i);
        ImGui::PopID();
        y += 28;
    }
    paragraph(
        cx,
        s.fonts.empty()
            ? "None yet. A scene shares one of its fonts with the link button in the UI tab, under Scene fonts."
            : "Any scene can add these in the UI tab, under Scene fonts. A change made in one scene reaches them all.",
        color::textFaint);
    endSectionCard(cx.dl, open, cx.x0, cx.x1, top, y);
    if (remove >= 0) {
        const std::string name = s.fonts[size_t(remove)].name;
        if (!splash::removeProjectFont(root, name))
            notify(cx.st, "Cannot write " + utf8(splash::projectSettingsFile(root, "")), true);
        // The open scene's too, as opening it again would.
        const std::vector<splash::UIFont>& own = cx.doc.scene().fonts;
        for (size_t i = 0; i < own.size(); ++i)
            if (own[i].shared && own[i].name == name) {
                editor::uic::setFontShared(cx.doc, int(i), false, {});
                break;
            }
        fileState(root, true);
    }
}

void makeProjectFile(ProjectSettings& cx) {
    const std::filesystem::path root = cx.doc.projectRoot();
    if (root.empty() || fileState(root).has) return;
    if (button("project.makefile", ImVec2(cx.x0 + space::sm, cx.y), icon::folderOpen, "Make a project file",
               ButtonKind::Secondary)) {
        const std::string error = splash::createProjectFile(root);
        const FileState& s = fileState(root, true);
        const std::string name = utf8(splash::findProjectFile(root).filename());
        scriptLine(nullptr, error.empty() ? "projectfile: made " + name : "projectfile: failed " + error);
        if (!s.has)
            notify(cx.st, "No project file made: " + error, true);
        else
            notify(cx.st, "Made " + name + ": it opens the project, and holds its settings from now on", false);
    }
    cx.y += size::field + 6 + space::xs;
    paragraph(cx,
              "One file that opens the project and holds its settings, in place of scenes.list, disc.json, vram.json "
              "and player.json, and "
              "fonts that scenes share. SplashEdit from before December 2026 does not read it.",
              color::textFaint);
    cx.y += space::md;
}

}  // namespace mainscreen
