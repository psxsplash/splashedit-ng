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

using namespace timeline_detail;

void TimelinePanel::addEventPopups(editor::Document& doc) {
    pushPopupStyle();
    // The panel sits at the bottom of the window: these open upwards.
    ImGui::SetNextWindowPos(m_addAt, ImGuiCond_Always, ImVec2(0, 1));
    if (ImGui::BeginPopup("##addaudio")) {
        ImGui::TextDisabled("Audio event at frame %d", m_addFrame);
        ImGui::Separator();
        const std::vector<std::string> clips = editor::audioClips(doc);
        if (clips.empty()) ImGui::TextDisabled("No audio clips: give an object an Audio component");
        for (const std::string& c : clips) {
            const bool picked = ImGui::MenuItem(c.c_str());
            nameRect("timeline.addaudio/" + c, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
            if (picked) {
                const int i = editor::addAudioEvent(doc, m_ref, m_addFrame, c);
                if (i >= 0) m_sel = {{}, {i}, {}};
            }
        }
        ImGui::EndPopup();
    }
    ImGui::SetNextWindowPos(m_addAt, ImGuiCond_Always, ImVec2(0, 1));
    if (ImGui::BeginPopup("##addskin")) {
        ImGui::TextDisabled("Skin clip from frame %d", m_addFrame);
        ImGui::Separator();
        const std::vector<editor::SkinTarget> targets = editor::skinTargets(doc);
        if (targets.empty()) ImGui::TextDisabled("No skinned objects");
        for (const editor::SkinTarget& t : targets) {
            // (An open menu's Begin takes over the last item: its row is named while closed.)
            const bool open = ImGui::BeginMenu(t.object.c_str(), !t.clips.empty());
            if (!open)
                nameRect("timeline.addskin/" + t.object, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
            if (open) {
                for (const std::string& c : t.clips) {
                    const bool picked = ImGui::MenuItem(c.c_str());
                    nameRect("timeline.addskin/" + t.object + "/" + c,
                             ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                    if (picked) {
                        const int i = editor::addSkinEvent(doc, m_ref, m_addFrame, t.object, c);
                        if (i >= 0) m_sel = {{}, {}, {i}};
                    }
                }
                ImGui::EndMenu();
            }
        }
        ImGui::EndPopup();
    }
    // The selected event's clip, from the bottom row.
    ImGui::SetNextWindowPos(m_evClipAt, ImGuiCond_Always, ImVec2(0, 1));
    if (ImGui::BeginPopup("##evclip")) {
        const auto* audio = editor::seqAudio(doc, m_ref);
        const auto* skin = editor::seqSkin(doc, m_ref);
        if (m_sel.size() == 1 && m_sel.audio.size() == 1 && audio) {
            splash::CutsceneAudioEvent a = (*audio)[size_t(m_sel.audio[0])];
            for (const std::string& c : editor::audioClips(doc)) {
                const bool picked = ImGui::MenuItem(c.c_str(), nullptr, c == a.clip);
                nameRect("timeline.evclip/" + c, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                if (picked) {
                    a.clip = c;
                    editor::setAudioEvent(doc, m_ref, m_sel.audio[0], a);
                }
            }
        } else if (m_sel.size() == 1 && m_sel.skin.size() == 1 && skin) {
            splash::SkinAnimEvent e = (*skin)[size_t(m_sel.skin[0])];
            for (const editor::SkinTarget& t : editor::skinTargets(doc)) {
                const bool open = ImGui::BeginMenu(t.object.c_str(), !t.clips.empty());
                if (!open)
                    nameRect("timeline.evclip/" + t.object, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                if (open) {
                    for (const std::string& c : t.clips) {
                        const bool picked = ImGui::MenuItem(c.c_str(), nullptr, t.object == e.object && c == e.clip);
                        nameRect("timeline.evclip/" + t.object + "/" + c,
                                 ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
                        if (picked) {
                            e.object = t.object;
                            e.clip = c;
                            editor::setSkinEvent(doc, m_ref, m_sel.skin[0], e);
                        }
                    }
                    ImGui::EndMenu();
                }
            }
        } else {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    // The selected room or Lua event keys' room or event, from the key row.
    ImGui::SetNextWindowPos(m_kPickAt, ImGuiCond_Always, ImVec2(0, 1));
    if (ImGui::BeginPopup("##kpick")) {
        const std::vector<editor::KeyRef> keys = m_sel.keys;
        const int ti = editor::keysTrack(keys);
        const auto* tracks = editor::seqTracks(doc, m_ref);
        const TrackType type =
            tracks && ti >= 0 && ti < int(tracks->size()) ? (*tracks)[size_t(ti)].type : TrackType::ObjectPosition;
        auto pick = [&](int v) {
            editor::setKeysComponent(doc, m_ref, keys, 0, std::vector<float>(keys.size(), float(v)));
        };
        if (type == TrackType::RoomVisible) {
            const std::vector<std::string> rooms = editor::roomNames(doc);
            if (rooms.empty()) ImGui::MenuItem("The scene has no Room objects", nullptr, false, false);
            for (size_t i = 0; i < rooms.size(); ++i) {
                const std::string row = std::to_string(i) + "  " + rooms[i];
                if (ImGui::MenuItem(row.c_str())) pick(int(i));
                nameRect("timeline.kpick/" + rooms[i], ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
            }
        } else if (type == TrackType::LuaEvent) {
            eventPicker(doc, pick);
        } else {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    popPopupStyle();
}

void TimelinePanel::eventPicker(editor::Document& doc, const std::function<void(int)>& pick) {
    const std::vector<splash::TimelineEvent> events = doc.scene().timelineEvents;
    auto taken = [&](const char* name, std::optional<int> but) {
        return std::any_of(events.begin(), events.end(),
                           [&](const splash::TimelineEvent& e) { return e.name == name && e.id != but; });
    };
    if (ImGui::IsWindowAppearing()) m_renamingEvent.reset();
    const float rowW = 230, btn = ImGui::GetFrameHeight();
    for (const splash::TimelineEvent& e : events) {
        ImGui::PushID(e.id);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (m_renamingEvent == e.id) {
            ImGui::SetNextItemWidth(rowW);
            if (m_renameEventFocus) ImGui::SetKeyboardFocusHere();
            m_renameEventFocus = false;
            const bool enter =
                ImGui::InputText("##rename", m_eventName, sizeof m_eventName,
                                 ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
            nameRect("timeline.kpick.name", ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
            const bool ok = splash::isLuaName(m_eventName) && !taken(m_eventName, e.id);
            if (enter && ok) {
                renameEvent(doc, e.id, m_eventName);
                m_renamingEvent.reset();
            } else if (enter || (ImGui::IsItemDeactivated() && !ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
                m_renameEventFocus = enter;  // refused: the caret stays, the reason is under the field
                if (!enter) m_renamingEvent.reset();
            } else if (ImGui::IsItemDeactivated()) {
                m_renamingEvent.reset();
            }
            if (!ok) ImGui::TextDisabled("A Lua name (letters, digits, _), not taken");
            ImGui::PopID();
            continue;
        }
        const int uses = editor::timelineEventUses(doc, e.id);
        const std::string row = e.name + "  (" + std::to_string(e.id) + ")";
        if (ImGui::Selectable(row.c_str(), false, 0, ImVec2(rowW - 2 * btn, 0))) pick(e.id);
        nameRect("timeline.kpick/" + e.name, ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
        const ImVec2 after = ImGui::GetCursorScreenPos();
        const float cy = (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f;
        const ImRect pen(ImVec2(at.x + rowW - 2 * btn, cy - btn * 0.5f), ImVec2(at.x + rowW - btn, cy + btn * 0.5f));
        const ImRect bin(ImVec2(pen.Max.x, pen.Min.y), ImVec2(at.x + rowW, pen.Max.y));
        if (iconButton("kpick.pen", pen, icon::pencil, false, "Rename this event, in the scene's scripts too")) {
            m_renamingEvent = e.id;
            m_renameEventFocus = true;
            std::snprintf(m_eventName, sizeof m_eventName, "%s", e.name.c_str());
        }
        nameRect("timeline.kpick.rename/" + e.name, pen);
        const std::string why = uses ? std::to_string(uses) + (uses == 1 ? " key fires" : " keys fire") +
                                           " this event: delete " + (uses == 1 ? "it" : "them") + " or give " +
                                           (uses == 1 ? "it" : "them") + " another event first"
                                     : std::string("Remove this event from the scene");
        if (iconButton("kpick.bin", bin, icon::trash, false, why.c_str(), color::textDim, uses == 0))
            editor::removeTimelineEvent(doc, e.id);
        nameRect("timeline.kpick.remove/" + e.name, bin);
        ImGui::SetCursorScreenPos(after);
        ImGui::PopID();
    }
    if (!events.empty()) ImGui::Separator();
    // A new name: added to the scene's events with the next id, and picked.
    ImGui::SetNextItemWidth(160);
    const bool enter = ImGui::InputTextWithHint("##newevent", "New event name", m_newEvent, sizeof m_newEvent,
                                                ImGuiInputTextFlags_EnterReturnsTrue);
    nameRect("timeline.kpick.new", ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
    const bool ok = splash::isLuaName(m_newEvent) && !taken(m_newEvent, std::nullopt);
    ImGui::SameLine();
    const bool add = ImGui::MenuItem("Add", nullptr, false, ok);
    nameRect("timeline.kpick.add", ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
    if ((enter && ok) || add) {
        if (std::optional<int> id = editor::addTimelineEvent(doc, m_newEvent)) pick(*id);
        m_newEvent[0] = 0;
        ImGui::CloseCurrentPopup();
    }
    if (m_newEvent[0] && !ok) ImGui::TextDisabled("A Lua name (letters, digits, _), not taken");
}

void TimelinePanel::keyRow(ImDrawList* dl, ImRect r, editor::Document& doc) {
    Fonts& f = fonts();
    dl->AddRectFilled(r.Min + ImVec2(1, 0), r.Max - ImVec2(1, 1), rgb(0x1d2026), radius::window,
                      ImDrawFlags_RoundCornersBottom);
    dl->AddLine(ImVec2(r.Min.x, r.Min.y + 0.5f), ImVec2(r.Max.x, r.Min.y + 0.5f), color::border);
    const float cy = r.GetCenter().y;
    float x = r.Min.x + space::md;
    if (m_sel.empty()) {
        text(dl, ImVec2(x, cy - 9), f.regular, type::label, color::textFaint,
             "Double-click a lane to key it at that frame. Drag across lanes to box-select, drag a key to move the "
             "selection; Del deletes, Ctrl+C / Ctrl+V copy and paste at the scrub head.");
        return;
    }
    // Keys of one track edit together (#375); keys across tracks, or with events, only say how many.
    const bool oneTrack = m_sel.audio.empty() && m_sel.skin.empty() && editor::keysTrack(m_sel.keys) >= 0;
    if (m_sel.size() > 1 && !oneTrack) {
        char b[96];
        const int ev = int(m_sel.audio.size() + m_sel.skin.size());
        if (ev == 0)
            std::snprintf(b, sizeof b, "%d keys selected", int(m_sel.keys.size()));
        else if (m_sel.keys.empty())
            std::snprintf(b, sizeof b, "%d events selected", ev);
        else
            std::snprintf(b, sizeof b, "%d keys and %d event%s selected", int(m_sel.keys.size()), ev,
                          ev == 1 ? "" : "s");
        text(dl, ImVec2(x, cy - 9), f.medium, type::label, color::text, b);
        x += measure(f.medium, type::label, b).x + space::lg;
        text(dl, ImVec2(x, cy - 9), f.regular, type::label, color::textFaint,
             "Drag one to move them all; Del deletes them; Ctrl+C copies them.");
        nameRect("timeline.delkeys", ImRect(ImVec2(r.Max.x - 36, cy - 13), ImVec2(r.Max.x - 10, cy + 13)));
        if (iconButton("delkeys", ImRect(ImVec2(r.Max.x - 36, cy - 13), ImVec2(r.Max.x - 10, cy + 13)), icon::x, false,
                       "Delete the selection (Del)")) {
            editor::deleteSelection(doc, m_ref, m_sel);
            m_sel = {};
        }
        return;
    }
    if (m_sel.keys.empty()) {
        eventRow(dl, r, x, doc);
        return;
    }
    const std::vector<KeyRef> keys = m_sel.keys;
    const std::optional<editor::KeysShown> shown = editor::keysShown(doc, m_ref, keys);
    if (!shown) return;
    const bool multi = keys.size() > 1;
    const splash::CutsceneTrack& t = (*editor::seqTracks(doc, m_ref))[size_t(keys.front().track)];
    std::string label = editor::trackLabel(t);
    if (multi) label = std::to_string(keys.size()) + " keys  " + label;
    ImGui::PushClipRect(ImVec2(x, r.Min.y), ImVec2(x + 150, r.Max.y), true);
    text(dl, ImVec2(x, cy - 9), f.medium, type::label, trackColor(t.type), label.c_str());
    ImGui::PopClipRect();
    if (multi && ImGui::IsMouseHoveringRect(ImVec2(x, r.Min.y), ImVec2(x + 150, r.Max.y)))
        tooltip(
            "Each field edits every selected key; a mixed one takes +n, *n, /n or a drag on each key from its own.");
    x += 150 + space::sm;

    // A drag or a typed +n, *n, /n on a field works on each key from its own
    // value; a drag from the values when it began, kept until release.
    auto scrubbing = [&](const char* id) { return m_keyScrub.field == id && m_keyScrub.keys == keys; };
    auto scrubStart = [&](const char* id) -> const KeyScrub& {
        if (!scrubbing(id)) {
            m_keyScrub = {id, keys, {}, {}};
            for (const KeyRef& k : keys) {
                const splash::Keyframe kk = *editor::key(doc, m_ref, k);
                m_keyScrub.frames.push_back(kk.frame);
                m_keyScrub.values.push_back(kk.value);
            }
        }
        return m_keyScrub;
    };

    text(dl, ImVec2(x, cy - 8), f.medium, type::caption, color::textFaint, "FRAME");
    x += measure(f.medium, type::caption, "FRAME").x + space::sm;
    {
        float v = float(shown->frame);
        char b[16];
        std::snprintf(b, sizeof b, "%d", shown->frame);
        const ImRect fr(ImVec2(x, cy - 12), ImVec2(x + 54, cy + 12));
        FieldEdit fe = numberField("kframe", fr, shown->frameMixed ? "mixed" : b, nullptr, 0, nullptr, &v, true,
                                   shown->frameMixed);
        nameRect("timeline.kframe", fr);
        if (fe.changed) {
            std::vector<int> to;
            if (fe.perValue() || scrubbing("kframe")) {
                const bool drag = !fe.typed.on;
                const KeyScrub& from = drag ? scrubStart("kframe") : KeyScrub{};
                for (size_t j = 0; j < keys.size(); ++j) {
                    const float own = drag ? float(from.frames[j]) : float(editor::key(doc, m_ref, keys[j])->frame);
                    to.push_back(int(ui::eachValue(fe, own, v, 0, float(editor::kMaxTimelineFrame), true)));
                }
            } else {
                to.assign(keys.size(), std::clamp(int(std::lround(v)), 0, editor::kMaxTimelineFrame));
            }
            if (auto moved = editor::setKeyFrames(doc, m_ref, keys, to, "timeline.kframe")) {
                m_sel = {*moved, {}, {}};
                if (scrubbing("kframe")) m_keyScrub.keys = *moved;
            }
        }
        if (fe.done) {
            doc.endMerge();
            m_keyScrub = {};
        }
        x += 54 + space::md;
    }

    text(dl, ImVec2(x, cy - 8), f.medium, type::caption, color::textFaint, "VALUE");
    x += measure(f.medium, type::caption, "VALUE").x + space::sm;
    if (editor::isDiscrete(t.type)) {
        const bool on = shown->value[0] > 0.5f;
        const bool mixed = shown->valueMixed[0];
        const ImRect tr(ImVec2(x, cy - 10), ImVec2(x + 36, cy + 10));
        nameRect("timeline.kon", tr);
        if (toggle("kon", tr, on, mixed))
            editor::setKeysComponent(doc, m_ref, keys, 0, std::vector<float>(keys.size(), on ? 0.0f : 1.0f));
        text(dl, ImVec2(x + 44, cy - 9), f.regular, type::label, color::textDim, mixed ? "mixed" : on ? "on" : "off");
        x += 80;
        text(dl, ImVec2(x, cy - 9), f.regular, type::label, color::textFaint,
             "On/off tracks hold each key until the next.");
    } else if (t.type == TrackType::RoomVisible || t.type == TrackType::LuaEvent) {
        // Room keys: the room, visible, force (Room.SetVisible). Lua event
        // keys: the event and its arg (onTimelineEvent). Each fires once.
        const bool room = t.type == TrackType::RoomVisible;
        const char* cap = room ? "ROOM" : "EVENT";
        text(dl, ImVec2(x, cy - 8), f.medium, type::caption, color::textFaint, cap);
        x += measure(f.medium, type::caption, cap).x + space::sm;
        const int idx = int(std::lround(shown->value[0]));
        std::string label;
        if (shown->valueMixed[0]) {
            label = "mixed";
        } else if (room) {
            const std::vector<std::string> rooms = editor::roomNames(doc);
            label = std::to_string(idx) + "  " +
                    (idx >= 0 && idx < int(rooms.size()) ? rooms[size_t(idx)] : std::string("(no such room)"));
        } else {
            const splash::TimelineEvent* e = splash::findTimelineEvent(doc.scene().timelineEvents, idx);
            label = e ? e->name + "  (" + std::to_string(idx) + ")" : std::string("(pick an event)");
        }
        {
            const ImRect dd(ImVec2(x, cy - 12), ImVec2(x + 170, cy + 12));
            Hit h = interact("kpick", dd);
            nameRect("timeline.kpick", dd);
            dl->AddRectFilled(dd.Min, dd.Max, h.hover > 0 ? color::hover : color::field, radius::field);
            dl->AddRect(dd.Min, dd.Max, color::borderStrong, radius::field);
            ImGui::PushClipRect(dd.Min, ImVec2(dd.Max.x - 22, dd.Max.y), true);
            text(dl, ImVec2(dd.Min.x + space::sm, cy - 9), f.medium, type::label, color::text, label.c_str());
            ImGui::PopClipRect();
            textCentered(dl, ImRect(ImVec2(dd.Max.x - 22, dd.Min.y), dd.Max), f.medium, type::caption + 1,
                         color::textDim, icon::chevronDown);
            if (h.hover > 0)
                tooltip(room ? "The room, numbered as Room.SetVisible numbers them (the Room objects in scene order)."
                             : "The scene's named event; scripts see it as TimelineEvents.<name>.");
            if (h.clicked) {
                ImGui::OpenPopup("##kpick");
                m_kPickAt = ImVec2(dd.Min.x, dd.Min.y - 4);
                m_newEvent[0] = 0;
            }
            x += 170 + space::md;
        }
        if (room) {
            for (int c = 1; c <= 2; ++c) {
                const char* name = c == 1 ? "VISIBLE" : "FORCE";
                text(dl, ImVec2(x, cy - 8), f.medium, type::caption, color::textFaint, name);
                x += measure(f.medium, type::caption, name).x + space::sm;
                const bool on = shown->value[size_t(c)] > 0.5f;
                const bool mixed = shown->valueMixed[size_t(c)];
                const ImRect tr(ImVec2(x, cy - 10), ImVec2(x + 36, cy + 10));
                nameRect(c == 1 ? "timeline.kvisible" : "timeline.kforce", tr);
                if (toggle(c == 1 ? "kvisible" : "kforce", tr, on, mixed))
                    editor::setKeysComponent(doc, m_ref, keys, c, std::vector<float>(keys.size(), on ? 0.0f : 1.0f));
                if (ImGui::IsMouseHoveringRect(tr.Min, tr.Max))
                    tooltip(c == 1 ? "Shown or hidden from this frame on."
                                   : "Force (with Visible): draw the room every frame, portals or not. A hidden room "
                                     "is hidden either way.");
                x += 36 + space::md;
            }
            text(dl, ImVec2(x, cy - 9), f.regular, type::label, color::textFaint, "Fires once, as Room.SetVisible.");
        } else {
            text(dl, ImVec2(x, cy - 8), f.medium, type::caption, color::textFaint, "ARG");
            x += measure(f.medium, type::caption, "ARG").x + space::sm;
            const bool mixed = shown->valueMixed[1];
            float v = std::round(shown->value[1]);
            char b[16];
            std::snprintf(b, sizeof b, "%d", int(v));
            const ImRect vr(ImVec2(x, cy - 12), ImVec2(x + 64, cy + 12));
            FieldEdit fe = numberField("karg", vr, mixed ? "mixed" : b, nullptr, 0, nullptr, &v, true, mixed);
            nameRect("timeline.karg", vr);
            if (ImGui::IsItemHovered()) tooltip("The second argument onTimelineEvent gets, -32768..32767.");
            if (fe.changed)
                editor::setKeysComponent(
                    doc, m_ref, keys, 1,
                    std::vector<float>(keys.size(), std::clamp(std::round(v), -32768.0f, 32767.0f)), "timeline.karg");
            if (fe.done) doc.endMerge();
            x += 64 + space::md;
            text(dl, ImVec2(x, cy - 9), f.regular, type::label, color::textFaint,
                 "Fires once: onTimelineEvent(id, arg).");
        }
    } else if (editor::isEventTrack(t.type)) {
        // Particle keys: the action, and the count a burst spawns. No curve:
        // each key fires once when playback reaches its frame.
        const int act = shown->valueMixed[0] ? -1 : int(std::lround(shown->value[0]));
        float segW = 0;
        const int pick =
            segmented("timeline.kaction", ImVec2(x, cy - 13), {"Stop", "Play", "Burst", "Clear"}, act, &segW);
        if (ImGui::IsMouseHoveringRect(ImVec2(x, cy - 13), ImVec2(x + segW, cy + 13)))
            tooltip(shown->valueMixed[0] ? "These keys do different things: pick one for them all."
                                         : "What the key does to the emitter when playback reaches its frame.");
        if (pick != act && pick >= 0)
            editor::setKeysComponent(doc, m_ref, keys, 0, std::vector<float>(keys.size(), float(pick)));
        x += segW + space::md;
        if (act == int(splash::ParticleAction::Burst)) {
            text(dl, ImVec2(x, cy - 8), f.medium, type::caption, color::textFaint, "COUNT");
            x += measure(f.medium, type::caption, "COUNT").x + space::sm;
            const bool mixed = shown->valueMixed[1];
            float v = std::max(0.0f, std::round(shown->value[1]));
            char b[16];
            std::snprintf(b, sizeof b, "%d", int(v));
            const ImRect vr(ImVec2(x, cy - 12), ImVec2(x + 64, cy + 12));
            FieldEdit fe = numberField("kcount", vr, mixed ? "mixed" : b, nullptr, 0, nullptr, &v, true, mixed);
            nameRect("timeline.kcount", vr);
            if (ImGui::IsItemHovered()) tooltip("Particles the burst spawns at once (the pool caps it).");
            if (fe.changed)
                editor::setKeysComponent(doc, m_ref, keys, 1,
                                         std::vector<float>(keys.size(), std::clamp(std::round(v), 0.0f, 32767.0f)),
                                         "timeline.kcount");
            if (fe.done) doc.endMerge();
            x += 64 + space::md;
        }
        text(dl, ImVec2(x, cy - 9), f.regular, type::label, color::textFaint,
             "Fires once when playback reaches the frame.");
    } else {
        const int nv = editor::valueCount(t.type);
        const bool rgbTrack =
            t.type == TrackType::UIColor || t.type == TrackType::LightColor || t.type == TrackType::ScreenFadeColor;
        static const char* xyz[3] = {"X", "Y", "Z"};
        static const char* rgbl[3] = {"R", "G", "B"};
        const ImU32 axes[3] = {color::axisX, color::axisY, color::axisZ};
        const float fw = nv == 1 ? 84 : 76;
        constexpr float kNoLimit = std::numeric_limits<float>::infinity();
        for (int c = 0; c < nv; ++c) {
            float v = shown->value[size_t(c)];
            const bool mixed = shown->valueMixed[size_t(c)];
            char id[16];
            std::snprintf(id, sizeof id, "kv%d", c);
            const std::string txt = mixed ? std::string("mixed") : fmtNum(v);
            const ImRect vr(ImVec2(x, cy - 12), ImVec2(x + fw, cy + 12));
            if (splash::hasAxes(t.type) && (t.keepAxes & (1 << c))) {
                const std::string kept = std::string(xyz[c]) + "  not keyed";
                text(dl, ImVec2(x + space::xs, cy - 9), f.regular, type::label, color::textFaint, kept.c_str());
                if (ImGui::IsMouseHoveringRect(vr.Min, vr.Max))
                    tooltip("This track leaves the axis alone. Turn it back on in the track's menu.");
                x += fw + space::xs;
                continue;
            }
            FieldEdit fe = numberField(id, vr, txt.c_str(), nullptr, nv == 1 ? 0 : axes[c],
                                       nv == 1 ? nullptr : (rgbTrack ? rgbl[c] : xyz[c]), &v, false, mixed);
            nameRect(std::string("timeline.") + id, vr);
            if (fe.changed) {
                std::vector<float> to;
                if (fe.perValue() || scrubbing(id)) {
                    const bool drag = !fe.typed.on;
                    const KeyScrub& from = drag ? scrubStart(id) : KeyScrub{};
                    for (size_t j = 0; j < keys.size(); ++j) {
                        const float own =
                            drag ? from.values[j][size_t(c)] : editor::key(doc, m_ref, keys[j])->value[size_t(c)];
                        to.push_back(ui::eachValue(fe, own, v, -kNoLimit, kNoLimit, false));
                    }
                } else {
                    to.assign(keys.size(), v);
                }
                editor::setKeysComponent(doc, m_ref, keys, c, to, "timeline.value." + std::to_string(c));
            }
            if (fe.done) {
                doc.endMerge();
                m_keyScrub = {};
            }
            x += fw + space::xs;
        }
        x += space::md;
        text(dl, ImVec2(x, cy - 8), f.medium, type::caption, color::textFaint, "CURVE");
        x += measure(f.medium, type::caption, "CURVE").x + space::sm;
        const int cur = shown->interpMixed ? -1 : int(shown->interp);
        const int pick = segmented("kinterp", ImVec2(x, cy - 13), {"Linear", "Step", "In", "Out", "In-out"}, cur);
        if (ImGui::IsItemHovered())
            tooltip(shown->interpMixed ? "The curves into these keys differ: pick one for them all."
                                       : "The curve from the previous key into this one, as the runtime plays it.");
        if (pick != cur && pick >= 0) editor::setKeysInterp(doc, m_ref, keys, splash::Interp(pick));
    }
    nameRect("timeline.delkey", ImRect(ImVec2(r.Max.x - 36, cy - 13), ImVec2(r.Max.x - 10, cy + 13)));
    if (iconButton("delkey", ImRect(ImVec2(r.Max.x - 36, cy - 13), ImVec2(r.Max.x - 10, cy + 13)), icon::x, false,
                   multi ? "Delete these keys (Del)" : "Delete this key (Del)")) {
        editor::deleteSelection(doc, m_ref, m_sel);
        m_sel = {};
    }
}

void TimelinePanel::eventRow(ImDrawList* dl, ImRect r, float x, editor::Document& doc) {
    Fonts& f = fonts();
    const float cy = r.GetCenter().y;
    const bool isAudio = !m_sel.audio.empty();
    const int index = isAudio ? m_sel.audio[0] : m_sel.skin[0];
    const auto* audio = editor::seqAudio(doc, m_ref);
    const auto& skin = *editor::seqSkin(doc, m_ref);
    splash::CutsceneAudioEvent a;
    splash::SkinAnimEvent e;
    if (isAudio)
        a = (*audio)[size_t(index)];
    else
        e = skin[size_t(index)];
    text(dl, ImVec2(x, cy - 9), f.medium, type::label, isAudio ? kAudioColor : kSkinColor,
         isAudio ? "Audio event" : "Skin clip event");
    x += 150 + space::sm;

    auto number = [&](const char* label, const char* id, int value, float w, auto apply, const char* tip = nullptr) {
        text(dl, ImVec2(x, cy - 8), f.medium, type::caption, color::textFaint, label);
        x += measure(f.medium, type::caption, label).x + space::sm;
        float v = float(value);
        char b[16];
        std::snprintf(b, sizeof b, "%d", value);
        const ImRect nr(ImVec2(x, cy - 12), ImVec2(x + w, cy + 12));
        FieldEdit fe = numberField(id, nr, b, nullptr, 0, nullptr, &v);
        nameRect(std::string("timeline.") + id, nr);
        if (tip && ImGui::IsItemHovered()) tooltip(tip);
        if (fe.changed) apply(int(std::lround(v)));
        if (fe.done) doc.endMerge();
        x += w + space::md;
    };
    number("FRAME", "evframe", isAudio ? a.frame : e.frame, 54, [&](int v) {
        if (isAudio) {
            a.frame = v;
            editor::setAudioEvent(doc, m_ref, index, a, "timeline.evframe");
        } else {
            e.frame = v;
            editor::setSkinEvent(doc, m_ref, index, e, "timeline.evframe");
        }
    });

    // The clip: a dropdown of the project's audio clips, or of each skinned object's clips.
    text(dl, ImVec2(x, cy - 8), f.medium, type::caption, color::textFaint, "CLIP");
    x += measure(f.medium, type::caption, "CLIP").x + space::sm;
    {
        const ImRect dd(ImVec2(x, cy - 12), ImVec2(x + 190, cy + 12));
        const std::string label = isAudio ? a.clip : e.object + " / " + e.clip;
        Hit h = interact("evclip", dd);
        nameRect("timeline.evclip", dd);
        dl->AddRectFilled(dd.Min, dd.Max, h.hover > 0 ? color::hover : color::field, radius::field);
        dl->AddRect(dd.Min, dd.Max, color::borderStrong, radius::field);
        ImGui::PushClipRect(dd.Min, ImVec2(dd.Max.x - 22, dd.Max.y), true);
        text(dl, ImVec2(dd.Min.x + space::sm, cy - 9), f.medium, type::label, color::text, label.c_str());
        ImGui::PopClipRect();
        textCentered(dl, ImRect(ImVec2(dd.Max.x - 22, dd.Min.y), dd.Max), f.medium, type::caption + 1, color::textDim,
                     icon::chevronDown);
        if (h.clicked) {
            ImGui::OpenPopup("##evclip");
            m_evClipAt = ImVec2(dd.Min.x, dd.Min.y - 4);
        }
        x += 190 + space::md;
    }
    if (isAudio) {
        char tip[96];
        std::snprintf(tip, sizeof tip, "0..%d, as the runtime reads it", editor::kMaxEventVolume);
        number(
            "VOLUME", "evvol", a.volume, 54,
            [&](int v) {
                a.volume = v;
                editor::setAudioEvent(doc, m_ref, index, a, "timeline.evvol");
            },
            tip);
        number(
            "PAN", "evpan", a.pan, 54,
            [&](int v) {
                a.pan = v;
                editor::setAudioEvent(doc, m_ref, index, a, "timeline.evpan");
            },
            "0 left, 64 centre, 127 right");
    } else {
        text(dl, ImVec2(x, cy - 8), f.medium, type::caption, color::textFaint, "LOOP");
        x += measure(f.medium, type::caption, "LOOP").x + space::sm;
        const ImRect lr(ImVec2(x, cy - 10), ImVec2(x + 36, cy + 10));
        nameRect("timeline.evloop", lr);
        if (toggle("evloop", lr, e.loop)) {
            e.loop = !e.loop;
            editor::setSkinEvent(doc, m_ref, index, e);
        }
    }
    nameRect("timeline.delev", ImRect(ImVec2(r.Max.x - 36, cy - 13), ImVec2(r.Max.x - 10, cy + 13)));
    if (iconButton("delev", ImRect(ImVec2(r.Max.x - 36, cy - 13), ImVec2(r.Max.x - 10, cy + 13)), icon::x, false,
                   "Delete this event (Del)")) {
        editor::deleteSelection(doc, m_ref, m_sel);
        m_sel = {};
    }
}

float TimelinePanel::sequenceList(ImDrawList* dl, float x0, float x1, float y, editor::Document& doc) {
    Fonts& f = fonts();
    const std::vector<SeqRef> all = editor::allSequences(doc);
    if (all.empty()) {
        text(dl, ImVec2(x0, y + 2), f.regular, type::label, color::textFaint, "None in this scene yet.");
        y += 24;
    }
    const char* editLabel = "Edit in timeline";
    const float bw = space::md * 2 + measure(f.medium, type::body, editLabel).x;
    std::optional<SeqRef> removing;
    for (SeqRef ref : all) {
        ImGui::PushID(ref.kind == SeqKind::Cutscene ? ref.index : 1000 + ref.index);
        const bool cs = ref.kind == SeqKind::Cutscene;
        textCentered(dl, ImRect(ImVec2(x0, y), ImVec2(x0 + 18, y + 34)), f.medium, type::icon,
                     cs ? rgb(0x5ccfe0) : color::good, cs ? icon::camera : icon::play);
        // Delete, left of Edit in timeline.
        const float delX = x1 - bw - space::xs - 26;
        if (iconButton(
                "del", ImRect(ImVec2(delX, y + 4), ImVec2(delX + 24, y + 28)), icon::x, false,
                cs ? "Delete this cutscene (Ctrl+Z brings it back)" : "Delete this animation (Ctrl+Z brings it back)"))
            removing = ref;
        // The name: double-click to rename (Enter commits, Esc cancels).
        const std::string& name = *editor::seqName(doc, ref);
        const ImVec2 np(x0 + 26, y);
        std::string typed;
        const TextEdit te = textEdit("seqname", ImRect(np - ImVec2(space::xs, 2), ImVec2(delX - space::xs, np.y + 17)),
                                     f.medium, type::label, np.x, delX - space::sm, &typed, 96);
        if (te == TextEdit::Commit) rename(doc, ref, typed);
        ImGui::PushClipRect(ImVec2(x0, y), ImVec2(delX - space::xs, y + 34), true);
        if (te == TextEdit::Inactive) {
            const ImVec2 ns = measure(f.medium, type::label, name.c_str());
            interact("seqname", ImRect(np, np + ImVec2(std::max(ns.x, 40.0f), ns.y)));
            tooltip("Double-click to rename; Lua plays it by this name");
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) beginTextEdit("seqname", name);
            text(dl, np, f.medium, type::label, color::text, name.c_str());
        }
        char meta[64];
        const int nt = int(editor::seqTracks(doc, ref)->size());
        std::snprintf(meta, sizeof meta, "%s, %d frames, %d track%s", cs ? "cutscene" : "animation",
                      editor::seqLength(doc, ref), nt, nt == 1 ? "" : "s");
        text(dl, ImVec2(x0 + 26, y + 17), f.regular, type::caption, color::textFaint, meta);
        ImGui::PopClipRect();
        if (button("edit", ImVec2(x1 - bw, y + 2), nullptr, editLabel, ButtonKind::Secondary, nullptr,
                   "Opens it in the Timeline panel under the Scene."))
            show(doc, ref);
        ImGui::PopID();
        y += 34 + space::xs;
    }
    if (removing) remove(doc, *removing);
    if (ImGui::GetTime() < m_noteUntil) {
        // Wrapped to the section: a rename note naming its scripts runs long.
        const float wrap = x1 - x0;
        const ImVec2 ns = f.medium->CalcTextSizeA(type::label, FLT_MAX, wrap, m_note.c_str());
        dl->AddText(f.medium, type::label, ImVec2(x0, y + 2), color::warn, m_note.c_str(), nullptr, wrap);
        y += std::max(24.0f, ns.y + 8);
    }
    float w = 0;
    if (button("newcs", ImVec2(x0, y + space::xs), icon::plus, "New cutscene", ButtonKind::Ghost, &w))
        if (auto ref = editor::addSequence(doc, SeqKind::Cutscene, "cutscene")) show(doc, *ref);
    if (button("newanim", ImVec2(x0 + w + space::xs, y + space::xs), icon::plus, "New animation", ButtonKind::Ghost))
        if (auto ref = editor::addSequence(doc, SeqKind::Animation, "animation")) show(doc, *ref);
    return y + space::xs + size::field + 6;
}

}  // namespace ui
