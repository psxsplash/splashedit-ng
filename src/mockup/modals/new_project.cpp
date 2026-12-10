#include "mockup/main_screen_internal.h"

namespace mockup {

// New Project: a card per template (name and description, the chosen one
// lit), the project's name and the folder it goes in (typed, or picked with
// Choose folder...), then Create, which makes <location>/<name> from the
// template and opens its scene. Scripted runs print "newproject: created
// <template id> <scene>" or "newproject: failed <reason>".
void newProjectModal(State& st, editor::Document& doc, ImVec2 size) {
    State::NewProjectDialog& np = st.newProject;
    {
        std::lock_guard<std::mutex> lock(g_newProjMutex);
        if (g_newProjPicked) {
            np.location = *g_newProjPicked;
            g_newProjPicked.reset();
        }
    }
    const char* id = "##newproject";
    if (np.open) {
        np.open = false;
        ImGui::OpenPopup(id);
    }
    const float w = 680;
    ImGui::SetNextWindowPos(ImVec2(size.x * 0.5f, size.y * 0.42f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    pushPopupStyle();
    const bool open = ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    np.shown = open;
    if (!open) return;
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float inner = w - space::lg * 2;
    float y = o.y;
    text(dl, ImVec2(o.x, y), f.semibold, type::title, color::text, "New Project");
    y += 26;
    text(dl, ImVec2(o.x, y), f.regular, type::label, color::textDim, "Start from a template. It is copied into a new folder you can change freely.");
    y += 30;

    // Template cards, three to a row; a row is as tall as its longest
    // wrapped description needs, and never shorter than 112.
    if (np.templates.empty()) np.templates = editor::listTemplates(np.templatesDir);
    np.selected = std::clamp(np.selected, 0, int(np.templates.size()) - 1);
    const int perRow = 3;
    const float gap = space::sm, cardW = std::floor((inner - gap * (perRow - 1)) / perRow), minCardH = 112;
    const float descTop = space::sm + 26, descW = cardW - space::md * 2;
    auto descSize = [&](const editor::TemplateInfo& t) {
        return f.regular->CalcTextSizeA(type::caption, FLT_MAX, descW, t.description.c_str());
    };
    std::vector<float> cardRowH((np.templates.size() + perRow - 1) / perRow, minCardH);
    for (size_t i = 0; i < np.templates.size(); ++i)
        cardRowH[i / perRow] = std::max(cardRowH[i / perRow], std::ceil(descTop + descSize(np.templates[i]).y + space::md));
    for (size_t i = 0; i < np.templates.size(); ++i) {
        const editor::TemplateInfo& t = np.templates[i];
        const int col = int(i) % perRow;
        if (i > 0 && col == 0) y += cardRowH[i / perRow - 1] + gap;
        const float cardH = cardRowH[i / perRow];
        const ImRect r(ImVec2(o.x + col * (cardW + gap), y), ImVec2(o.x + col * (cardW + gap) + cardW, y + cardH));
        const std::string name = "newproj.tmpl." + t.id;
        const Hit h = interact(name.c_str(), r);
        nameRect(name, r);
        // The description's wrapped extent, so a check can see it fits the card.
        const ImVec2 ds = descSize(t);
        const ImVec2 dmin(r.Min.x + space::md, r.Min.y + descTop);
        nameRect(name + ".desc", ImRect(dmin, ImVec2(dmin.x + ds.x, dmin.y + ds.y)));
        const bool sel = int(i) == np.selected;
        if (h.clicked) np.selected = int(i);
        dl->AddRectFilled(r.Min, r.Max, sel ? color::accentSoft : h.hovered ? color::hover : color::field, radius::card);
        dl->AddRect(r.Min, r.Max, sel ? color::accent : color::border, radius::card, 0, sel ? 2.0f : 1.0f);
        ImGui::PushClipRect(r.Min, r.Max, true);
        text(dl, ImVec2(r.Min.x + space::md, r.Min.y + space::sm + 2), f.semibold, type::body, color::text, t.name.c_str());
        dl->AddText(f.regular, type::caption, dmin, color::textDim, t.description.c_str(), nullptr, descW);
        ImGui::PopClipRect();
    }
    if (!np.templates.empty()) y += cardRowH.back() + space::md;

    // Project name and Location: label on the left, a field on the right.
    const float labelW = 110, rowH = size::field + 8;
    auto field = [&](const char* label, const char* fieldId, const char* ctl, const char* hint, std::string* value, float right) {
        text(dl, ImVec2(o.x, centerY(f.medium, type::body, y, y + rowH)), f.medium, type::body, color::text, label);
        const float fx = o.x + labelW, fw = inner - labelW - right;
        ImGui::SetCursorScreenPos(ImVec2(fx, y + (rowH - size::field) * 0.5f));
        ImGui::SetNextItemWidth(fw);
        ImGui::PushFont(f.regular, type::body);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, color::field);
        ImGui::PushStyleColor(ImGuiCol_Text, color::text);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(space::sm, (size::field - type::body) * 0.5f - 1));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, radius::field);
        ImGui::InputTextWithHint(fieldId, hint, value->data(), value->capacity() + 1,
                                 ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_AutoSelectAll, resizePort, value);
        const ImRect fr(ImVec2(fx, y), ImVec2(fx + fw, y + rowH));
        interactiveRects().push_back(fr);
        nameRect(ctl, fr);
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
        ImGui::PopFont();
    };
    field("Project name", "##newprojname", "newproj.name", "my_game", &np.name, 0);
    y += rowH + space::sm;
    const float bw = buttonWidth(icon::folderOpen, "Choose folder...");
    field("Location", "##newprojlocation", "newproj.location", "The folder the project folder goes in", &np.location, bw + space::sm);
    if (button("newproj.browse", ImVec2(o.x + inner - bw, y + (rowH - size::field - 6) * 0.5f), icon::folderOpen, "Choose folder...",
               ButtonKind::Secondary)) {
        const std::string loc = np.location;
        ui::showOpenFolderDialog("new-project-folder", onNewProjectFolder, nullptr, loc.empty() ? nullptr : loc.c_str(), false);
    }
    y += rowH + space::sm;

    // Where it goes, or why Create is off.
    auto trimmed = [](std::string v) {
        while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.pop_back();
        size_t a = v.find_first_not_of(" \t");
        return a == std::string::npos ? std::string() : v.substr(a);
    };
    const std::string name = trimmed(np.name), location = trimmed(np.location);
    std::string reason;
    if (name.empty()) reason = "Enter a project name";
    else if (name.find_first_of("/\\:") != std::string::npos || name == "." || name == "..")
        reason = "A project name cannot hold / \\ or :";
    else if (location.empty()) reason = "Choose a location";
    const std::filesystem::path dir = reason.empty() ? fromUtf8(location) / fromUtf8(name) : std::filesystem::path();
    // A folder that is a project already (editor::isProject) is said before
    // Create, which refuses it: that is File > Open Project's job.
    const bool taken = reason.empty() && editor::isProject(dir);
    const std::string where = taken ? utf8(dir.filename()) + " is already a project (" + utf8(editor::firstScene(dir)) +
                                          "): use File > Open Project..."
                              : reason.empty() ? "Creates " + utf8(dir)
                                               : reason;
    ImGui::PushClipRect(ImVec2(o.x, y), ImVec2(o.x + inner, y + 20), true);
    text(dl, ImVec2(o.x + labelW, y), f.regular, type::caption, reason.empty() && !taken ? color::textFaint : color::warn, where.c_str());
    ImGui::PopClipRect();
    y += 20;
    if (!np.error.empty()) {
        ImGui::PushClipRect(ImVec2(o.x, y), ImVec2(o.x + inner, y + 20), true);
        text(dl, ImVec2(o.x + labelW, y), f.regular, type::caption, color::bad, ("Could not create it: " + np.error).c_str());
        ImGui::PopClipRect();
    }
    y += 20 + space::sm;

    // Create (off, and drawn dim, while there is a reason) and Cancel.
    const float crw = buttonWidth(icon::plus, "Create"), cw = buttonWidth(icon::x, "Cancel");
    const float bx = o.x + inner - crw;
    bool create = false;
    if (reason.empty()) {
        create = button("newproj.create", ImVec2(bx, y), icon::plus, "Create", ButtonKind::Primary) ||
                 (ImGui::IsKeyPressed(ImGuiKey_Enter, false) && !ImGui::IsAnyItemActive());
    } else {
        const ImRect r(ImVec2(bx, y), ImVec2(bx + crw, y + size::field + 6));
        nameRect("newproj.create", r);
        dl->AddRectFilled(r.Min, r.Max, color::raised, radius::button);
        dl->AddRect(r.Min, r.Max, color::border, radius::button);
        textCentered(dl, r, f.medium, type::body, color::textFaint, "Create");
    }
    bool close = false;
    if (button("newproj.cancel", ImVec2(bx - cw - space::sm, y), icon::x, "Cancel", ButtonKind::Ghost) ||
        (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsAnyItemActive()))
        close = true;
    y += size::field + 6;
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(inner, y - o.y));

    if (create && !np.templates.empty()) {
        const editor::TemplateInfo tmpl = np.templates[size_t(np.selected)];
        editor::NewProject made = editor::createProject(dir, &tmpl);
        if (!made.error.empty()) {
            np.error = made.error;
            scriptLine(nullptr, "newproject: failed " + made.error);
        } else {
            std::u8string rel = made.scene.generic_u8string();
            scriptLine(nullptr, "newproject: created " + tmpl.id + " " + std::string(rel.begin(), rel.end()));
            close = true;
            np.error.clear();
            if (openScene(st, doc, dir / made.scene))
                notify(st, "Created project " + name + " from the " + tmpl.name + " template", false);
        }
    }
    if (close) {
        ImGui::CloseCurrentPopup();
        np.shown = false;
    }
    ImGui::EndPopup();
}

// Import Unity Project's Choose folder... and Choose file... buttons: 0 = the
// Unity project, 1 = the new project's folder, 2 + k = CD track k + 2's file.
std::mutex g_unityPickMutex;

std::optional<std::pair<int, std::string>> g_unityPicked;

void SDLCALL onUnityFolder(void* which, const char* const* files, int) {
    if (!files || !files[0]) return;
    std::lock_guard<std::mutex> lock(g_unityPickMutex);
    g_unityPicked = std::make_pair(int(reinterpret_cast<intptr_t>(which)), std::string(files[0]));
}

std::string trimmedPath(std::string v) {
    while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.pop_back();
    const size_t a = v.find_first_not_of(" \t");
    return a == std::string::npos ? std::string() : v.substr(a);
}

// File > New Scene: a name, then Create, which writes an empty scene beside
// the open project's scenes, adds it to the build list (editor::createScene)
// and opens it. Scripted runs print "newscene: created <scene>" or
// "newscene: failed <reason>".
void newSceneModal(State& st, editor::Document& doc, ImVec2 size) {
    State::NewSceneDialog& ns = st.newScene;
    const char* id = "##newscene";
    if (ns.open) {
        ns.open = false;
        ImGui::OpenPopup(id);
    }
    const float w = 520;
    ImGui::SetNextWindowPos(ImVec2(size.x * 0.5f, size.y * 0.42f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    pushPopupStyle();
    const bool open = ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    ns.shown = open;
    if (!open) return;
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float inner = w - space::lg * 2;
    float y = o.y;
    const std::filesystem::path root = doc.projectRoot();
    text(dl, ImVec2(o.x, y), f.semibold, type::title, color::text, "New Scene");
    y += 26;
    const std::string sub = "An empty scene in the project " + utf8(root.filename()) + ", added to its build list.";
    text(dl, ImVec2(o.x, y), f.regular, type::label, color::textDim, sub.c_str());
    y += 30;

    const float labelW = 110, rowH = size::field + 8;
    text(dl, ImVec2(o.x, centerY(f.medium, type::body, y, y + rowH)), f.medium, type::body, color::text, "Scene name");
    {
        const float fx = o.x + labelW, fw = inner - labelW;
        ImGui::SetCursorScreenPos(ImVec2(fx, y + (rowH - size::field) * 0.5f));
        ImGui::SetNextItemWidth(fw);
        ImGui::PushFont(f.regular, type::body);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, color::field);
        ImGui::PushStyleColor(ImGuiCol_Text, color::text);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(space::sm, (size::field - type::body) * 0.5f - 1));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, radius::field);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputTextWithHint("##newscenename", "level2", ns.name.data(), ns.name.capacity() + 1,
                                 ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_AutoSelectAll, resizePort, &ns.name);
        const ImRect fr(ImVec2(fx, y), ImVec2(fx + fw, y + rowH));
        interactiveRects().push_back(fr);
        nameRect("newscene.name", fr);
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
        ImGui::PopFont();
    }
    y += rowH + space::sm;

    const std::string name = trimmedPath(ns.name);
    std::string reason;
    if (root.empty()) reason = "Open or create a project first";
    else if (name.empty()) reason = "Enter a scene name";
    else if (name.find_first_of("/\\:") != std::string::npos || name == "." || name == "..")
        reason = "A scene name cannot hold / \\ or :";
    const std::string where = reason.empty() ? "Creates " + utf8(root.filename()) + "/" + name +
                                                   (name.size() > 6 && name.ends_with(".scene") ? "" : ".scene")
                                             : reason;
    ImGui::PushClipRect(ImVec2(o.x, y), ImVec2(o.x + inner, y + 20), true);
    text(dl, ImVec2(o.x + labelW, y), f.regular, type::caption, reason.empty() ? color::textFaint : color::warn, where.c_str());
    ImGui::PopClipRect();
    y += 20;
    if (!ns.error.empty()) {
        ImGui::PushClipRect(ImVec2(o.x, y), ImVec2(o.x + inner, y + 20), true);
        text(dl, ImVec2(o.x + labelW, y), f.regular, type::caption, color::bad, ("Could not create it: " + ns.error).c_str());
        ImGui::PopClipRect();
    }
    y += 20 + space::sm;

    const float crw = buttonWidth(icon::plus, "Create"), cw = buttonWidth(icon::x, "Cancel");
    const float bx = o.x + inner - crw;
    bool create = false;
    if (reason.empty()) {
        create = button("newscene.create", ImVec2(bx, y), icon::plus, "Create", ButtonKind::Primary) ||
                 ImGui::IsKeyPressed(ImGuiKey_Enter, false);
    } else {
        const ImRect r(ImVec2(bx, y), ImVec2(bx + crw, y + size::field + 6));
        nameRect("newscene.create", r);
        dl->AddRectFilled(r.Min, r.Max, color::raised, radius::button);
        dl->AddRect(r.Min, r.Max, color::border, radius::button);
        textCentered(dl, r, f.medium, type::body, color::textFaint, "Create");
    }
    bool close = false;
    if (button("newscene.cancel", ImVec2(bx - cw - space::sm, y), icon::x, "Cancel", ButtonKind::Ghost) ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        close = true;
    y += size::field + 6;
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(inner, y - o.y));

    if (create) {
        editor::NewProject made = editor::createScene(root, name, openSceneFile(doc));
        if (!made.error.empty()) {
            ns.error = made.error;
            scriptLine(nullptr, "newscene: failed " + made.error);
        } else {
            scriptLine(nullptr, "newscene: created " + utf8(made.scene));
            close = true;
            ns.error.clear();
            if (openScene(st, doc, root / made.scene))
                notify(st, "Created scene " + utf8(made.scene.stem()) + " in " + utf8(root.filename()), false);
        }
    }
    if (close) {
        ImGui::CloseCurrentPopup();
        ns.shown = false;
    }
    ImGui::EndPopup();
}

}  // namespace mockup
