#include "editor/prompt_modal.hh"

#include "ui/widgets.h"

namespace ui {

using namespace theme;

bool beginPromptModal(const char* id, float w) {
    ImVec2 d = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(d.x * 0.5f, d.y * 0.42f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::raised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::borderStrong);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space::lg, space::lg));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, radius::card);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    const bool open = ImGui::BeginPopupModal(
        id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
    return open;
}

void promptBody(ImDrawList* dl, theme::Fonts& f, float x, float& y, float inner, const std::string& body) {
    std::string line, word;
    auto flush = [&]() {
        text(dl, ImVec2(x, y), f.regular, type::label, color::textDim, line.c_str());
        y += 18;
        line.clear();
    };
    for (size_t i = 0; i <= body.size(); ++i) {
        if (i == body.size() || body[i] == ' ') {
            const std::string next = line.empty() ? word : line + " " + word;
            if (!line.empty() && measure(f.regular, type::label, next.c_str()).x > inner) {
                flush();
                line = word;
            } else {
                line = next;
            }
            word.clear();
        } else {
            word += body[i];
        }
    }
    if (!line.empty()) flush();
}

}  // namespace ui
