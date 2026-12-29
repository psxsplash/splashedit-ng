#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>

#include "editor/document.hh"
#include "editor/timeline/view_internal.hh"
#include "editor/timeline_view.hh"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui {

using namespace timeline_detail;

void TimelinePanel::header(ImDrawList* dl, ImRect r, editor::Document& doc) {
    Fonts& f = fonts();
    dl->AddLine(ImVec2(r.Min.x, r.Max.y - 0.5f), ImVec2(r.Max.x, r.Max.y - 0.5f), color::border);
    const float cy = r.GetCenter().y;
    float x = r.Min.x + space::md;
    if (tabs) {
        tabs(dl, ImRect(r.Min, ImVec2(r.Min.x + tabsWidth, r.Max.y)));
        x = r.Min.x + tabsWidth + space::md;
    } else {
        textCentered(dl, ImRect(ImVec2(x, r.Min.y), ImVec2(x + 18, r.Max.y)), f.medium, type::icon, color::accentHover,
                     icon::layers);
        x += 18 + space::sm;
        text(dl, ImVec2(x, cy - 9), f.semibold, type::title, color::text, "Timeline");
        x += measure(f.semibold, type::title, "Timeline").x + space::lg;
    }

    // The sequence: a dropdown of every cutscene and animation.
    bool have = editor::valid(doc, m_ref);
    {
        const ImRect dd(ImVec2(x, cy - 13), ImVec2(x + (tabs ? 176 : 210), cy + 13));
        std::string label = have ? *editor::seqName(doc, m_ref) : std::string("No cutscenes");
        const char* kindLabel = !have ? "" : m_ref.kind == SeqKind::Cutscene ? "CUTSCENE" : "ANIM";
        const float kw = measure(f.medium, type::caption, kindLabel).x;
        const float tx = dd.Min.x + space::sm + kw + (have ? space::sm : 0);
        // Renaming: the name field takes the dropdown's place (Enter commits, Esc cancels).
        std::string typed;
        const TextEdit te = have ? textEdit("seqname", ImRect(ImVec2(tx - space::xs, dd.Min.y), dd.Max), f.medium,
                                            type::label, tx, dd.Max.x - space::sm, &typed, 96)
                                 : TextEdit::Inactive;
        if (te == TextEdit::Commit) rename(doc, m_ref, typed);
        if (te == TextEdit::Inactive) {
            Hit h = interact("seq", dd);
            dl->AddRectFilled(dd.Min, dd.Max, h.hover > 0 ? color::hover : color::field, radius::field);
            dl->AddRect(dd.Min, dd.Max, color::borderStrong, radius::field);
            ImGui::PushClipRect(dd.Min, ImVec2(dd.Max.x - 22, dd.Max.y), true);
            text(dl, ImVec2(tx, cy - 9), f.medium, type::label, have ? color::text : color::textFaint, label.c_str());
            ImGui::PopClipRect();
            textCentered(dl, ImRect(ImVec2(dd.Max.x - 22, dd.Min.y), dd.Max), f.medium, type::caption + 1,
                         color::textDim, icon::chevronDown);
            if (h.clicked) ImGui::OpenPopup("##seqpick");
        }
        text(dl, ImVec2(dd.Min.x + space::sm, cy - 8), f.medium, type::caption,
             m_ref.kind == SeqKind::Cutscene ? rgb(0x5ccfe0) : color::good, kindLabel);
        // The panel sits at the bottom of the window: its popups open upwards.
        ImGui::SetNextWindowPos(ImVec2(dd.Min.x, dd.Min.y - 4), ImGuiCond_Always, ImVec2(0, 1));
        sequencePopup(doc);
        if (m_renameArm && have) beginTextEdit("seqname", label);
        m_renameArm = false;
        x = dd.Max.x + space::md;
    }
    // The picker may have deleted the last one: the rest reads m_ref.
    have = editor::valid(doc, m_ref);

    // Close, at the right.
    if (iconButton("close", ImRect(ImVec2(r.Max.x - 34, cy - 13), ImVec2(r.Max.x - 8, cy + 13)), icon::x, false,
                   "Close the timeline"))
        open = false;
    if (!have) {
        float w = 0;
        if (button("newcs", ImVec2(x, cy - 15), icon::plus, "New cutscene", ButtonKind::Secondary, &w))
            if (auto ref = editor::addSequence(doc, SeqKind::Cutscene, "cutscene")) show(doc, *ref);
        if (button("newanim", ImVec2(x + w + space::sm, cy - 15), icon::plus, "New animation", ButtonKind::Secondary))
            if (auto ref = editor::addSequence(doc, SeqKind::Animation, "animation")) show(doc, *ref);
        return;
    }
    const int len = editor::seqLength(doc, m_ref);

    // Transport.
    dl->AddLine(ImVec2(x - space::sm + 2, cy - 12), ImVec2(x - space::sm + 2, cy + 12), color::border);
    if (transport("start", ImRect(ImVec2(x, cy - 13), ImVec2(x + 28, cy + 13)), 2, "Back to frame 0")) {
        m_frame = 0;
        m_playing = false;
    }
    x += 30;
    if (transport("play", ImRect(ImVec2(x, cy - 13), ImVec2(x + 28, cy + 13)), m_playing ? 1 : 0,
                  m_playing ? "Pause (Space)" : "Play (Space)", m_playing)) {
        if (!m_playing && m_frame >= float(len)) m_frame = 0;
        m_playing = !m_playing;
    }
    x += 30;
    if (iconButton("loop", ImRect(ImVec2(x, cy - 13), ImVec2(x + 28, cy + 13)), icon::repeat, m_loop,
                   m_loop ? "Loop: on (playback starts over at the end)" : "Loop: off"))
        m_loop = !m_loop;
    x += 28 + space::md;

    // Scrub frame, length and time.
    text(dl, ImVec2(x, cy - 8), f.medium, type::caption, color::textFaint, "FRAME");
    x += measure(f.medium, type::caption, "FRAME").x + space::sm;
    {
        float v = std::round(m_frame);
        char b[16];
        std::snprintf(b, sizeof b, "%d", int(v));
        FieldEdit fe =
            numberField("frame", ImRect(ImVec2(x, cy - 12), ImVec2(x + 58, cy + 12)), b, nullptr, 0, nullptr, &v, true);
        if (fe.changed) {
            m_frame = std::clamp(std::round(v), 0.0f, float(len));
            m_playing = false;
        }
        x += 58 + space::md;
    }
    text(dl, ImVec2(x, cy - 8), f.medium, type::caption, color::textFaint, "LENGTH");
    x += measure(f.medium, type::caption, "LENGTH").x + space::sm;
    {
        float v = float(len);
        char b[16];
        std::snprintf(b, sizeof b, "%d", len);
        FieldEdit fe = numberField("length", ImRect(ImVec2(x, cy - 12), ImVec2(x + 58, cy + 12)), b, nullptr, 0,
                                   nullptr, &v, true);
        if (fe.changed) editor::setLength(doc, m_ref, int(std::lround(v)), "timeline.length");
        if (fe.done) {
            doc.endMerge();
            m_fitPending = true;
        }
        x += 58 + space::md;
    }
    char tm[64];
    std::snprintf(tm, sizeof tm, "%.2f s / %.2f s", m_frame / editor::kTimelineFps, float(len) / editor::kTimelineFps);
    const float tmX = x;  // drawn once the right side is placed, where it fits

    // Right side: fit and add track.
    float rx = r.Max.x - 34 - space::sm;
    if (iconButton("fit", ImRect(ImVec2(rx - 28, cy - 13), ImVec2(rx, cy + 13)), icon::maximize, false,
                   "Fit the whole length in the panel (Ctrl+wheel zooms, wheel scrolls)"))
        m_fitPending = true;
    rx -= 28 + 2;
    // Zoom out and in, about the scrub head while it is in view, else the lanes' middle.
    const float headX = xOf(m_frame);
    const float zoomAt = headX >= m_bodyX0 && headX <= m_bodyX1 ? headX : (m_bodyX0 + m_bodyX1) / 2;
    if (iconButton("zoomin", ImRect(ImVec2(rx - 28, cy - 13), ImVec2(rx, cy + 13)), icon::zoomIn, false,
                   "Zoom in (Ctrl+wheel zooms about the mouse)"))
        setView(editor::zoomView(view(), kZoomStep * kZoomStep, zoomAt, m_bodyX0, kPad));
    rx -= 28 + 2;
    if (iconButton("zoomout", ImRect(ImVec2(rx - 28, cy - 13), ImVec2(rx, cy + 13)), icon::zoomOut, false,
                   "Zoom out (Ctrl+wheel zooms about the mouse)"))
        setView(editor::zoomView(view(), 1 / (kZoomStep * kZoomStep), zoomAt, m_bodyX0, kPad));
    rx -= 28 + space::sm;
    const char* addLabel = "Add track";
    const float aw = space::md * 2 + measure(f.medium, type::icon, icon::plus).x + space::sm - 2 +
                     measure(f.medium, type::body, addLabel).x;
    const int cap = editor::maxTracks(m_ref.kind);
    const bool full = int(editor::seqTracks(doc, m_ref)->size()) >= cap;
    char fullTip[64];
    std::snprintf(fullTip, sizeof fullTip, "This sequence has the runtime's %d tracks", cap);
    if (button("addtrack", ImVec2(rx - aw, cy - 15), icon::plus, addLabel, ButtonKind::Secondary, nullptr,
               full ? fullTip : "A track drives one property of one target") &&
        !full)
        ImGui::OpenPopup("##addtrack");
    // The time in seconds where it fits left of Add track (the dock's tabs
    // take room on a narrow window): scrub and length, else the scrub alone.
    if (tmX + measure(f.regular, type::label, tm).x > rx - aw - space::md)
        std::snprintf(tm, sizeof tm, "%.2f s", m_frame / editor::kTimelineFps);  // the scrub's time alone
    if (tmX + measure(f.regular, type::label, tm).x <= rx - aw - space::md)
        text(dl, ImVec2(tmX, cy - 9), f.regular, type::label, color::textDim, tm);
    ImGui::SetNextWindowPos(ImVec2(rx - aw, cy - 19), ImGuiCond_Always, ImVec2(0, 1));
    addTrackPopup(doc);
}

void TimelinePanel::sequencePopup(editor::Document& doc) {
    pushPopupStyle();
    if (ImGui::BeginPopup("##seqpick")) {
        auto list = [&](SeqKind kind, const char* heading) {
            ImGui::TextDisabled("%s", heading);
            bool any = false;
            for (SeqRef ref : editor::allSequences(doc)) {
                if (ref.kind != kind) continue;
                any = true;
                char row[160];
                std::snprintf(row, sizeof row, "%s##%d", editor::seqName(doc, ref)->c_str(), ref.index);
                if (ImGui::Selectable(row, ref == m_ref, 0, ImVec2(220, 0))) show(doc, ref);
            }
            if (!any) ImGui::TextDisabled("  none");
        };
        list(SeqKind::Cutscene, "Cutscenes");
        list(SeqKind::Animation, "Animations");
        ImGui::Separator();
        if (ImGui::Selectable("New cutscene"))
            if (auto ref = editor::addSequence(doc, SeqKind::Cutscene, "cutscene")) show(doc, *ref);
        if (ImGui::Selectable("New animation"))
            if (auto ref = editor::addSequence(doc, SeqKind::Animation, "animation")) show(doc, *ref);
        if (editor::valid(doc, m_ref)) {
            ImGui::Separator();
            if (ImGui::Selectable("Rename...")) m_renameArm = true;
            const std::string del = "Delete '" + *editor::seqName(doc, m_ref) + "'";
            if (ImGui::Selectable(del.c_str())) remove(doc, m_ref);
        }
        ImGui::EndPopup();
    }
    popPopupStyle();
}

void TimelinePanel::trackMenu(editor::Document& doc) {
    pushPopupStyle();
    if (ImGui::BeginPopup("##trackmenu")) {
        const std::vector<splash::CutsceneTrack>& tracks = *editor::seqTracks(doc, m_ref);
        const int ti = m_menuTrack;
        if (ti < 0 || ti >= int(tracks.size())) {
            ImGui::CloseCurrentPopup();
        } else {
            const splash::CutsceneTrack t = tracks[size_t(ti)];
            ImGui::TextDisabled("%s", editor::trackLabel(t).c_str());
            ImGui::Separator();
            if (editor::needsTarget(t.type)) {
                const std::vector<std::string> targets = editor::targetsFor(doc, t.type);
                if (ImGui::BeginMenu("Drive instead", !targets.empty())) {
                    for (const std::string& name : targets) {
                        const bool taken = std::any_of(tracks.begin(), tracks.end(), [&](const auto& o) {
                            return o.type == t.type && o.target == name;
                        });
                        if (ImGui::MenuItem(name.c_str(), nullptr, name == t.target, !taken))
                            editor::setTrackTarget(doc, m_ref, ti, name);
                    }
                    ImGui::EndMenu();
                }
                // The same keys on another object: a new track, this one kept.
                // A target that already has this kind of track is greyed, as above.
                if (ImGui::BeginMenu("Duplicate to", !targets.empty())) {
                    for (const std::string& name : targets) {
                        const bool taken = std::any_of(tracks.begin(), tracks.end(), [&](const auto& o) {
                            return o.type == t.type && o.target == name;
                        });
                        if (ImGui::MenuItem(name.c_str(), nullptr, false, !taken)) {
                            const int added = editor::duplicateTrack(doc, m_ref, ti, name);
                            if (added >= 0) m_scrollY = std::max(0.0f, (added + 1) * kLaneH - 4 * kLaneH);
                        }
                    }
                    ImGui::EndMenu();
                }
            } else if (t.type == TrackType::FollowPath) {
                const std::vector<std::string> paths = editor::pathNames(doc);
                if (ImGui::BeginMenu("Follow instead", !paths.empty())) {
                    for (const std::string& pn : paths)
                        if (ImGui::MenuItem(pn.c_str(), nullptr, pn == t.path))
                            editor::setTrackPath(doc, m_ref, ti, pn);
                    ImGui::EndMenu();
                }
            } else {
                ImGui::MenuItem("Drive instead", nullptr, false, false);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("Camera and rumble tracks have no target");
            }
            if (splash::hasAxes(t.type)) {
                ImGui::Separator();
                const bool object = editor::needsTarget(t.type);
                const char* who = object ? "object" : "camera";
                for (int i = 0; i < 3; ++i) {
                    const bool on = !(t.keepAxes & (1 << i));
                    const std::string item = std::string("Animate ") + "XYZ"[i];
                    const uint8_t keep = uint8_t(t.keepAxes ^ (1 << i));
                    if (ImGui::MenuItem(item.c_str(), nullptr, on, keep != 7))
                        editor::setTrackAxes(doc, m_ref, ti, keep, t.relative);
                    nameRect("timeline.trackmenu/" + item, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                        ImGui::SetTooltip(keep == 7 ? "A track needs one axis"
                                          : t.type == TrackType::ObjectRotation
                                              ? "Off: the %s keeps the angle it has in the scene"
                                              : "Off: the %s keeps its own value on this axis",
                                          who);
                }
                if (ImGui::MenuItem("Offset keys", nullptr, t.relative))
                    editor::setTrackAxes(doc, m_ref, ti, t.keepAxes, !t.relative);
                nameRect("timeline.trackmenu/offset", ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip(t.type == TrackType::ObjectRotation
                                          ? "The keys turn the %s from the rotation it has in the scene.\nThe keys are "
                                            "converted, the motion stays the same."
                                          : "The keys move the %s from where it is when playback starts.\nThe keys are "
                                            "converted, the motion stays the same.",
                                      who);
                ImGui::Separator();
            }
            for (const int by : {-1, 1}) {
                const char* item = by < 0 ? "Move up" : "Move down";
                if (ImGui::MenuItem(item, nullptr, false, ti + by >= 0 && ti + by < int(tracks.size())))
                    editor::moveTrack(doc, m_ref, ti, ti + by);
                nameRect(std::string("timeline.trackmenu/") + item,
                         ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Remove track")) {
                editor::removeTrack(doc, m_ref, ti);
                m_sel = {};
            }
        }
        ImGui::EndPopup();
    } else {
        m_menuTrack = -1;
    }
    popPopupStyle();
}

void TimelinePanel::addTrackPopup(editor::Document& doc) {
    pushPopupStyle();
    if (ImGui::BeginPopup("##addtrack")) {
        const std::vector<splash::CutsceneTrack>& tracks = *editor::seqTracks(doc, m_ref);
        auto has = [&](TrackType t, const std::string& target) {
            return std::any_of(tracks.begin(), tracks.end(),
                               [&](const auto& tr) { return tr.type == t && tr.target == target; });
        };
        auto add = [&](TrackType t, const std::string& target) {
            const int i = editor::addTrack(doc, m_ref, t, target);
            if (i >= 0) m_scrollY = std::max(0.0f, (i + 1) * kLaneH - 4 * kLaneH);
        };
        int lastGroup = -1;
        for (int ti = 0; ti <= int(TrackType::LuaEvent); ++ti) {
            const TrackType t = TrackType(ti);
            if (!editor::allowedIn(m_ref.kind, t)) continue;
            const int group = splash::isCommandTrack(t)  ? 6
                              : splash::isScreenTrack(t) ? 5
                              : !editor::needsTarget(t)  ? (ti >= 11 ? 4 : 0)
                              : ti >= 14                 ? 3
                              : (ti >= 5 && ti <= 9)     ? 2
                                                         : 1;
            if (lastGroup >= 0 && group != lastGroup) ImGui::Separator();
            lastGroup = group;
            if (!editor::needsTarget(t)) {
                if (ImGui::MenuItem(editor::trackTypeName(t), nullptr, false, !has(t, ""))) add(t, "");
                nameRect(std::string("timeline.addtrack/") + editor::trackTypeName(t),
                         ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                continue;
            }
            // What the export can address: objects with a mesh, runtime point lights, canvases, elements,
            // particle emitters.
            const std::vector<std::string> targets = editor::targetsFor(doc, t);
            const std::string row = std::string("timeline.addtrack/") + editor::trackTypeName(t);
            const bool open = ImGui::BeginMenu(editor::trackTypeName(t), !targets.empty());
            nameRect(row, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
            if (open) {
                for (const std::string& name : targets) {
                    if (ImGui::MenuItem(name.c_str(), nullptr, false, !has(t, name))) add(t, name);
                    nameRect(row + "/" + name, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                }
                ImGui::EndMenu();
            }
        }
        // Follow Path (editor only: the export bakes it into a position track): who rides, then which path.
        ImGui::Separator();
        const std::vector<std::string> paths = editor::pathNames(doc);
        if (ImGui::BeginMenu(editor::trackTypeName(TrackType::FollowPath), !paths.empty())) {
            std::vector<std::string> riders;
            if (m_ref.kind == editor::SeqKind::Cutscene) riders.push_back("");
            for (const std::string& n : editor::targetsFor(doc, TrackType::ObjectPosition)) riders.push_back(n);
            for (const std::string& who : riders)
                if (ImGui::BeginMenu(who.empty() ? "Camera" : who.c_str(), !has(TrackType::FollowPath, who))) {
                    for (const std::string& pn : paths)
                        if (ImGui::MenuItem(pn.c_str())) {
                            const int i = editor::addFollowPathTrack(doc, m_ref, who, pn);
                            if (i >= 0) m_scrollY = std::max(0.0f, (i + 1) * kLaneH - 4 * kLaneH);
                        }
                    ImGui::EndMenu();
                }
            ImGui::EndMenu();
        }
        ImGui::EndPopup();
    }
    popPopupStyle();
}

}  // namespace ui
