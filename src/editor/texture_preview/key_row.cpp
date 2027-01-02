#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <optional>
#include <string>

#include "editor/document.hh"
#include "editor/texture_preview_view.hh"
#include "editor/texture_settings.hh"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui {

using namespace theme;

namespace {

constexpr splash::TextureKey kMagenta{255, 0, 255};

// The colour in the open picker of row `name`, set once the mouse or the keyboard lets go of it.
struct Draft {
    std::string name;
    float c[3] = {};
    bool edited = false;
};
Draft g_draft;

splash::TextureKey keyOf(const float c[3]) {
    auto u8 = [](float v) { return uint8_t(std::lround(std::clamp(v, 0.f, 1.f) * 255.f)); };
    return {u8(c[0]), u8(c[1]), u8(c[2])};
}

}  // namespace

float textureKeyRow(ImDrawList* dl, float x0, float x1, float y, editor::Document& doc, const std::string& texPath,
                    const std::string& name, TexturePreviewView* tp) {
    Fonts& f = fonts();
    const float top = y, rowH = 32;
    static std::string failedFor, failed;  // the last write that did not take
    const editor::TextureSettingsState st = editor::textureSettings(doc, texPath);
    const std::optional<splash::TextureKey>& key = st.settings.transparent;
    auto set = [&](const std::optional<splash::TextureKey>& k) {
        failedFor = texPath;
        failed.clear();
        editor::setTextureKey(doc, texPath, k, &failed);
    };

    ImGui::PushID(name.c_str());
    const char* label = "Transparent colour";
    const float lw = std::max(92.0f, measure(f.regular, type::label, label).x + space::sm);
    ImRect r = property("label", ImRect(ImVec2(x0, y), ImVec2(x1, y + rowH)), lw, label,
                        "Texels of exactly this colour are see-through, for images without an alpha channel. It "
                        "belongs to the image, wherever the project draws it, and is kept beside it in a "
                        ".texture.json file.");
    y += rowH;

    // At the right: the way back to None, and the eyedropper.
    auto square = [&] {
        const ImRect b(ImVec2(r.Max.x - r.GetHeight(), r.Min.y), r.Max);
        r.Max.x = b.Min.x - space::xs;
        return b;
    };
    bool clear = false;
    if (st.exists) {
        const ImRect b = square();
        nameRect(name + ".none", b);
        clear = iconButton("none", b, icon::trash, false, "Back to None: removes the image's .texture.json");
    }
    if (tp && st.error.empty()) {
        const ImRect b = square();
        nameRect(name + ".pick", b);
        if (iconButton("pick", b, icon::pipette, tp->picking, "Take the colour from the source image above")) {
            tp->picking = !tp->picking;
            tp->pickFrom = doc.resolve(texPath);
        }
    }
    nameRect(name, r);

    const char* popup = "##texkeypick";
    bool open = false;
    if (key) {
        const ColorFieldHit hit =
            colorField("colour", r, {(*key)[0] / 255.f, (*key)[1] / 255.f, (*key)[2] / 255.f}, name.c_str());
        open = hit.clicked;
        if (hit.pasted) set(keyOf(hit.pasted->data()));
    } else {
        const bool bad = !st.error.empty();
        const Hit h = interact("colour", r);
        dl->AddRectFilled(r.Min, r.Max, color::field, radius::field);
        dl->AddRect(r.Min, r.Max, lerpColor(color::border, color::borderStrong, h.hover), radius::field);
        const char* shown = bad ? "Unreadable" : "None";
        const float th = measure(f.regular, type::body, shown).y;
        text(dl, ImVec2(r.Min.x + space::sm, r.GetCenter().y - th * 0.5f), f.regular, type::body,
             bad ? color::warn : color::textDim, shown);
        open = h.clicked && !bad;
    }
    if (open) {
        ImGui::OpenPopup(popup);
        g_draft = Draft();
    }

    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::raised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::borderStrong);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space::lg, space::lg));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, radius::card);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(space::sm, space::sm));
    bool done = true;  // a closed popup leaves what was typed in it
    if (ImGui::IsPopupOpen(popup)) placePopupBelow(popup, r);
    if (ImGui::BeginPopup(popup)) {
        if (!g_draft.edited) {
            const splash::TextureKey c = key.value_or(kMagenta);
            for (int i = 0; i < 3; i++) g_draft.c[i] = c[size_t(i)] / 255.f;
            g_draft.name = name;
        }
        ImGui::SetNextItemWidth(220);
        if (ImGui::ColorPicker3("##texkeywheel", g_draft.c,
                                ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex |
                                    ImGuiColorEditFlags_NoAlpha))
            g_draft.edited = true;
        nameRect(name + ".wheel", ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
        done = ImGui::IsItemDeactivated();
        if (key != kMagenta) {
            if (ImGui::Button("Use #ff00ff", ImVec2(220, 0))) {
                set(kMagenta);
                g_draft.edited = false;
                ImGui::CloseCurrentPopup();
            }
            nameRect(name + ".magenta", ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    if (done && g_draft.edited && g_draft.name == name) {
        g_draft.edited = false;
        set(keyOf(g_draft.c));
    }
    if (tp && tp->picked && tp->pickFrom == doc.resolve(texPath)) {
        set(tp->picked);
        tp->picked.reset();
    }
    if (clear) set(std::nullopt);
    ImGui::PopID();

    const std::string why = !st.error.empty() ? st.error : failedFor == texPath ? failed : std::string();
    if (!why.empty()) {
        const ImVec2 sz = f.regular->CalcTextSizeA(type::caption, FLT_MAX, x1 - x0, why.c_str());
        dl->AddText(f.regular, type::caption, ImVec2(x0, y), color::warn, why.c_str(), nullptr, x1 - x0);
        nameRect(name + ".error", ImRect(ImVec2(x0, y), ImVec2(x0 + sz.x, y + sz.y)));
        y += sz.y + space::sm;
    }
    return y - top;
}

}  // namespace ui
