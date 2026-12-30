#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>

#include "editor/document.hh"
#include "editor/timeline/view_internal.hh"
#include "editor/timeline_view.hh"
#include "timelineevents.hh"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui {

namespace timeline_detail {

ImU32 trackColor(TrackType t) {
    const int v = int(t);
    if (t == TrackType::CameraPosition || t == TrackType::CameraRotation || t == TrackType::CameraH)
        return rgb(0x5ccfe0);
    if (v >= 5 && v <= 9) return rgb(0xd98ad2);
    if (splash::isScreenTrack(t)) return rgb(0xe8a33c);
    if (t == TrackType::ParticleEvent) return rgb(0xf0d060);
    if (t == TrackType::RoomVisible) return rgb(0x8fd18a);
    if (t == TrackType::LuaEvent) return rgb(0xb59cf0);
    if (v >= 14) return color::warn;
    if (t == TrackType::RumbleSmall || t == TrackType::RumbleLarge) return color::textDim;
    return color::good;
}

ImU32 withAlpha(ImU32 c, int a) { return (c & 0x00ffffffu) | (ImU32(a) << IM_COL32_A_SHIFT); }

std::string fmtValue(const editor::Document& doc, TrackType t, const KeyValue& v) {
    if (editor::isDiscrete(t)) return v[0] > 0.5f ? "on" : "off";
    if (t == TrackType::RoomVisible) {
        const int r = int(std::lround(v[0]));
        const std::vector<std::string> rooms = editor::roomNames(doc);
        std::string s = (r >= 0 && r < int(rooms.size()) ? rooms[size_t(r)] : "Room " + std::to_string(r)) +
                        (v[1] > 0.5f ? " shown" : " hidden");
        return v[2] > 0.5f ? s + ", forced" : s;
    }
    if (t == TrackType::LuaEvent) {
        const int id = int(std::lround(v[0]));
        const splash::TimelineEvent* e = splash::findTimelineEvent(doc.scene().timelineEvents, id);
        return (e ? e->name : "Event " + std::to_string(id)) + ", arg " + std::to_string(int(std::lround(v[1])));
    }
    if (t == TrackType::ParticleEvent) {
        const int a = int(std::lround(v[0]));
        if (a != int(splash::ParticleAction::Burst)) return editor::particleActionName(a);
        return std::string("Burst ") + std::to_string(std::max(0, int(std::lround(v[1]))));
    }
    if (t == TrackType::ScreenFadeColor) {
        char c[48];
        std::snprintf(c, sizeof c, "#%02X%02X%02X", int(std::clamp(v[0], 0.f, 1.f) * 255 + 0.5f),
                      int(std::clamp(v[1], 0.f, 1.f) * 255 + 0.5f), int(std::clamp(v[2], 0.f, 1.f) * 255 + 0.5f));
        return c;
    }
    char buf[96];
    const int n = editor::valueCount(t);
    if (n == 1)
        std::snprintf(buf, sizeof buf, "%.2f", v[0]);
    else if (n == 2)
        std::snprintf(buf, sizeof buf, "%.2f, %.2f", v[0], v[1]);
    else
        std::snprintf(buf, sizeof buf, "%.2f, %.2f, %.2f", v[0], v[1], v[2]);
    return buf;
}

std::string fmtNum(float v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", v);
    return buf;
}

const char* kInterpNames[] = {"Linear", "Step", "Ease in", "Ease out", "Ease in-out"};

// Frames between labelled ruler ticks: the first step that leaves room for a label.
int tickStep(float ppf) {
    static const int steps[] = {1, 2, 5, 10, 15, 30, 60, 90, 150, 300, 600, 900, 1800, 3600};
    for (int s : steps)
        if (s * ppf >= 56) return s;
    return 3600;
}

void pushPopupStyle() {
    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::raised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::borderStrong);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, color::hover);
    ImGui::PushStyleColor(ImGuiCol_Header, color::active);
    ImGui::PushStyleColor(ImGuiCol_Text, color::text);
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, color::textFaint);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space::sm, space::sm));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, radius::card);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(space::sm, space::xs + 2));
    ImGui::PushFont(fonts().medium, type::label);
}

void popPopupStyle() {
    ImGui::PopFont();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(6);
}

// Transport buttons drawn as shapes: 0 play, 1 pause, 2 back to start.
bool transport(const char* id, ImRect r, int shape, const char* tip, bool on) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Hit h = interact(id, r);
    if (on || h.hover > 0)
        dl->AddRectFilled(r.Min, r.Max, on ? color::active : withAlpha(color::hover, int(255 * h.hover)),
                          radius::button);
    if (tip) tooltip(tip);
    const ImVec2 c = r.GetCenter();
    const ImU32 col = lerpColor(color::textDim, color::text, std::max(h.hover, on ? 1.0f : 0.0f));
    if (shape == 0) {
        dl->AddTriangleFilled(c + ImVec2(-4, -6), c + ImVec2(-4, 6), c + ImVec2(6, 0), col);
    } else if (shape == 1) {
        dl->AddRectFilled(c + ImVec2(-5, -6), c + ImVec2(-1, 6), col, 1);
        dl->AddRectFilled(c + ImVec2(1, -6), c + ImVec2(5, 6), col, 1);
    } else {
        dl->AddRectFilled(c + ImVec2(-6, -6), c + ImVec2(-4, 6), col);
        dl->AddTriangleFilled(c + ImVec2(5, -6), c + ImVec2(5, 6), c + ImVec2(-3, 0), col);
    }
    return h.clicked;
}

void diamond(ImDrawList* dl, ImVec2 c, float s, ImU32 fill, ImU32 edge, float thick) {
    const ImVec2 p[4] = {c + ImVec2(0, -s), c + ImVec2(s, 0), c + ImVec2(0, s), c + ImVec2(-s, 0)};
    dl->AddConvexPolyFilled(p, 4, fill);
    dl->AddPolyline(p, 4, edge, ImDrawFlags_Closed, thick);
}

std::vector<int>& eventsOf(editor::Selection& s, Item::Kind k) { return k == Item::Audio ? s.audio : s.skin; }

bool selHas(const editor::Selection& s, const Item& it) {
    if (it.kind == Item::Key) return std::find(s.keys.begin(), s.keys.end(), it.key) != s.keys.end();
    const std::vector<int>& v = it.kind == Item::Audio ? s.audio : s.skin;
    return std::find(v.begin(), v.end(), it.index) != v.end();
}

void selAdd(editor::Selection& s, const Item& it) {
    if (selHas(s, it)) return;
    if (it.kind == Item::Key)
        s.keys.push_back(it.key);
    else
        eventsOf(s, it.kind).push_back(it.index);
}

void selRemove(editor::Selection& s, const Item& it) {
    if (it.kind == Item::Key)
        std::erase(s.keys, it.key);
    else
        std::erase(eventsOf(s, it.kind), it.index);
}

std::string skinLabel(const splash::SkinAnimEvent& e) { return e.object + ": " + e.clip + (e.loop ? " (loop)" : ""); }

}  // namespace timeline_detail

}  // namespace ui
