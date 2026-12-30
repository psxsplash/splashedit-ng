#include "editor/about_view.hh"

#include <SDL3/SDL_misc.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string>

#include "ui/about_supporters.hh"
#include "ui/brand.h"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets.h"

#ifndef SPLASHEDIT_VERSION
#define SPLASHEDIT_VERSION "dev"
#endif

namespace ui {

using namespace theme;

namespace {

constexpr const char* kDiscordUrl = "https://discord.com/invite/Pp6fenHkxH";
constexpr const char* kDocsUrl = "https://psxsplash.github.io/docs/latest/";
constexpr const char* kWebsiteUrl = "https://psxsplash.github.io/";
constexpr const char* kJoinTierUrl = "https://www.youtube.com/channel/UCzp1RaZ3HmejKl723qlKOAw/join";
constexpr const char* kJoinLine = "If you wanna be part of this list become a member of \"The PlayStation\" tier.";

// Card padding, the gap between cards, a supporter row's height.
constexpr float kPad = space::md, kGap = space::md, kNameRow = 22;

}  // namespace

void aboutModal(AboutPage& page, ImVec2 size) {
    const char* id = "##about";
    if (page.open) {
        page.open = false;
        ImGui::OpenPopup(id);
    }
    const float w = std::clamp(std::floor(size.x * 0.5f), 460.0f, 760.0f);
    ImGui::SetNextWindowPos(ImVec2(size.x * 0.5f, size.y * 0.45f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::raised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::borderStrong);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space::lg, space::lg));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, radius::card);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(space::sm, space::sm));
    const bool open = ImGui::BeginPopupModal(
        id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    page.shown = open;
    if (!open) return;

    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float inner = w - space::lg * 2;
    const std::string version = SPLASHEDIT_VERSION;
    float y = o.y;
    // Cards are drawn under their contents: channel 0 the cards, 1 the rest.
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    auto card = [&](float top, float bottom) {
        dl->ChannelsSetCurrent(0);
        dl->AddRectFilled(ImVec2(o.x, top), ImVec2(o.x + inner, bottom), color::panel, radius::card);
        dl->AddRect(ImVec2(o.x, top), ImVec2(o.x + inner, bottom), color::border, radius::card);
        dl->ChannelsSetCurrent(1);
    };
    const float lineH = measure(f.regular, type::label, "Ag").y;

    // Header: the title, the version on a badge at the right.
    text(dl, ImVec2(o.x, y + 3), f.semibold, type::title, color::text, "About SplashEdit");
    {
        const ImVec2 vs = measure(f.medium, type::caption, version.c_str());
        const ImRect badge(ImVec2(o.x + inner - vs.x - space::md * 2, y), ImVec2(o.x + inner, y + 22));
        dl->AddRectFilled(badge.Min, badge.Max, color::accentSoft, radius::pill);
        textCentered(dl, badge, f.medium, type::caption, color::accent, version.c_str());
        nameRect("about/version", badge);
    }
    y += 22 + kGap;

    // Overview: the logo, the name, the authors, the licence and version.
    {
        const float top = y;
        y += kPad;
        const float logoW = brand::drawLogo(dl, ImVec2(o.x + kPad, y), 40);
        const float tx = o.x + kPad + (logoW > 0 ? logoW + space::md : 0);
        text(dl, ImVec2(tx, y + 2), f.semibold, type::title, color::text, "SplashEdit");
        text(dl, ImVec2(tx, y + 22), f.regular, type::label, color::textDim, "By Bandwidth and contributors");
        y += 40 + space::sm;
        text(dl, ImVec2(o.x + kPad, y), f.regular, type::label, color::textDim, "Licensed under MIT");
        y += lineH + space::xxs;
        const std::string v = "Version: " + version;
        text(dl, ImVec2(o.x + kPad, y), f.regular, type::label, color::textDim, v.c_str());
        y += lineH + kPad;
        card(top, y);
        y += kGap;
    }

    // Community and Resources: three links.
    {
        const float top = y;
        y += kPad;
        text(dl, ImVec2(o.x + kPad, y), f.semibold, type::body, color::text, "Community and Resources");
        y += 24;
        float bx = o.x + kPad, bw = 0;
        if (button("about/discord", ImVec2(bx, y), icon::users, "Discord", ButtonKind::Secondary, &bw, kDiscordUrl))
            SDL_OpenURL(kDiscordUrl);
        bx += bw + space::sm;
        if (button("about/docs", ImVec2(bx, y), icon::help, "Documentation", ButtonKind::Secondary, &bw, kDocsUrl))
            SDL_OpenURL(kDocsUrl);
        bx += bw + space::sm;
        if (button("about/website", ImVec2(bx, y), icon::globe, "Website", ButtonKind::Secondary, &bw, kWebsiteUrl))
            SDL_OpenURL(kWebsiteUrl);
        y += size::field + 6 + kPad;
        card(top, y);
        y += kGap;
    }

    // Supporters: the names in 2 to 4 columns, then how to join them.
    {
        const float top = y;
        y += kPad;
        text(dl, ImVec2(o.x + kPad, y), f.semibold, type::body, color::text, "Supporters");
        y += 26;
        const float cardInner = inner - kPad * 2, colGap = space::sm;
        const int cols = supporterColumns(cardInner);
        const float cellW = (cardInner - (cols - 1) * colGap) / cols;
        const int n = int(kSupporters.size());
        for (int i = 0; i < n; ++i) {
            const float cx = o.x + kPad + (i % cols) * (cellW + colGap), cy = y + (i / cols) * kNameRow;
            const ImRect cell(ImVec2(cx, cy), ImVec2(cx + cellW, cy + kNameRow));
            dl->PushClipRect(cell.Min, cell.Max, true);
            text(dl, ImVec2(cx, cy + (kNameRow - lineH) * 0.5f), f.medium, type::label, color::textDim, kSupporters[i]);
            dl->PopClipRect();
            nameRect(std::string("about/supporter/") + kSupporters[i], cell);
        }
        y += ((n + cols - 1) / cols) * kNameRow + space::sm;
        // The join line wraps on a narrow page.
        const ImVec2 js = f.regular->CalcTextSizeA(type::label, FLT_MAX, cardInner, kJoinLine);
        dl->AddText(f.regular, type::label, ImVec2(o.x + kPad, y), color::textDim, kJoinLine, nullptr, cardInner);
        nameRect("about/join-line", ImRect(ImVec2(o.x + kPad, y), ImVec2(o.x + kPad + js.x, y + js.y)));
        y += js.y + space::sm;
        if (button("about/join", ImVec2(o.x + kPad, y), nullptr, "Join The PlayStation Tier", ButtonKind::Primary,
                   nullptr, kJoinTierUrl))
            SDL_OpenURL(kJoinTierUrl);
        y += size::field + 6 + kPad;
        card(top, y);
        y += kGap;
    }

    // Close, at the right; Escape too.
    bool close = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    {
        const float lw = buttonWidth(nullptr, "Licences");
        if (button("about/licences", ImVec2(o.x + inner - buttonWidth(nullptr, "Close") - space::sm - lw, y), nullptr,
                   "Licences", ButtonKind::Secondary)) {
            page.licencesOpen = true;  // licencesModal, drawn after this one
            close = true;
        }
    }
    if (button("about/close", ImVec2(o.x + inner - buttonWidth(nullptr, "Close"), y), nullptr, "Close",
               ButtonKind::Secondary))
        close = true;
    y += size::field + 6;
    dl->ChannelsMerge();
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(inner, y - o.y));
    if (close) {
        ImGui::CloseCurrentPopup();
        page.shown = false;
    }
    ImGui::EndPopup();
}

}  // namespace ui
