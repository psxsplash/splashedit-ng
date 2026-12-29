#include "editor/licences_view.hh"

#include <SDL3/SDL_misc.h>

#include <algorithm>
#include <cmath>
#include <string>

#include "editor/licences.hh"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui {

using namespace theme;

void licencesModal(AboutPage& page, ImVec2 size) {
    const char* id = "##licences";
    if (page.licencesOpen) {
        page.licencesOpen = false;
        ImGui::OpenPopup(id);
    }
    const float w = std::clamp(std::floor(size.x * 0.6f), 480.0f, 900.0f);
    const float h = std::clamp(std::floor(size.y * 0.85f), 320.0f, 900.0f);
    ImGui::SetNextWindowPos(ImVec2(size.x * 0.5f, size.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::raised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::borderStrong);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space::lg, space::lg));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, radius::card);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(space::sm, space::sm));
    const bool open = ImGui::BeginPopupModal(id, nullptr,
                                             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings |
                                                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                                                 ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    page.licencesShown = open;
    if (!open) return;

    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float inner = w - space::lg * 2;
    text(dl, ImVec2(o.x, o.y + 3), f.semibold, type::title, color::text, "Third-party licences");
    float y = o.y + 34;
    const char* blurb = "SplashEdit is built on, and ships with, the software below. Each text is that project's own.";
    text(dl, ImVec2(o.x, y), f.regular, type::label, color::textDim, blurb);
    y += 26;

    const float closeH = size::field + 6;
    const float listH = o.y + (h - space::lg * 2) - closeH - space::sm - y;
    ImGui::SetCursorScreenPos(ImVec2(o.x, y));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, color::field);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, radius::card);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space::sm, space::sm));
    ImGui::BeginChild("##licencelist", ImVec2(inner, listH), ImGuiChildFlags_AlwaysUseWindowPadding);
    nameRect("licences/list", ImRect(ImVec2(o.x, y), ImVec2(o.x + inner, y + listH)));
    for (const editor::LicenceEntry& e : editor::licences()) {
        ImGui::PushFont(f.medium, type::body);
        ImGui::PushStyleColor(ImGuiCol_Header, color::panel);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, color::accentSoft);
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, color::accentSoft);
        const bool expanded = ImGui::CollapsingHeader(e.name);
        ImGui::PopStyleColor(3);
        ImGui::PopFont();
        nameRect(std::string("licences/") + e.name, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
        if (!expanded) continue;
        ImGui::PushFont(f.regular, type::caption);
        ImGui::PushStyleColor(ImGuiCol_Text, color::accent);
        ImGui::TextUnformatted(e.url);
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsItemClicked()) SDL_OpenURL(e.url);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, color::panel);
        ImGui::PushID(e.name);
        ImGui::BeginChild("##text", ImVec2(0, 240), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                          ImGuiWindowFlags_HorizontalScrollbar);
        nameRect(std::string("licences/") + e.name + "/text",
                 ImRect(ImGui::GetWindowPos(), ImGui::GetWindowPos() + ImGui::GetWindowSize()));
        ImGui::TextUnformatted(e.text, e.text + e.size);
        ImGui::EndChild();
        ImGui::PopID();
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ImGui::Spacing();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();

    bool close = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    const float by = o.y + (h - space::lg * 2) - closeH;
    if (button("licences/close", ImVec2(o.x + inner - buttonWidth(nullptr, "Close"), by), nullptr, "Close",
               ButtonKind::Secondary))
        close = true;
    if (close) {
        ImGui::CloseCurrentPopup();
        page.licencesShown = false;
    }
    ImGui::EndPopup();
}

}  // namespace ui
