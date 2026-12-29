#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <set>

#include "editor/document.hh"
#include "editor/timeline/view_internal.hh"
#include "editor/timeline_view.hh"
#include "ui/icons.h"
#include "ui/row_drag.hh"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui {

using namespace timeline_detail;

void TimelinePanel::ruler(ImDrawList* dl, ImRect r, int length) {
    Fonts& f = fonts();
    ImGuiIO& io = ImGui::GetIO();
    dl->AddRectFilled(r.Min, r.Max, rgb(0x1f2229));
    dl->AddLine(ImVec2(r.Min.x, r.Max.y - 0.5f), ImVec2(r.Max.x, r.Max.y - 0.5f), color::border);
    ImGui::PushClipRect(r.Min, r.Max, true);
    const float endX = xOf(float(length));
    if (endX < r.Max.x) dl->AddRectFilled(ImVec2(std::max(endX, r.Min.x), r.Min.y), r.Max, rgb(0x000000, 70));
    const int step = tickStep(m_ppf);
    const int minor = step % 5 == 0 ? step / 5 : step % 2 == 0 ? step / 2 : step;
    const int first = std::max(0, int(std::floor(frameAt(r.Min.x))) / minor * minor);
    for (int fr = first; xOf(float(fr)) <= r.Max.x; fr += minor) {
        const float x = std::floor(xOf(float(fr))) + 0.5f;
        if (fr % step == 0) {
            dl->AddLine(ImVec2(x, r.Min.y + 12), ImVec2(x, r.Max.y), color::textFaint);
            char b[16];
            std::snprintf(b, sizeof b, "%d", fr);
            text(dl, ImVec2(x + 3, r.Min.y + 2), f.regular, type::caption,
                 fr > length ? color::textFaint : color::textDim, b);
        } else {
            dl->AddLine(ImVec2(x, r.Max.y - 6), ImVec2(x, r.Max.y), color::borderStrong);
        }
    }
    // The end of the sequence.
    if (endX >= r.Min.x && endX <= r.Max.x) dl->AddLine(ImVec2(endX, r.Min.y), ImVec2(endX, r.Max.y), color::bad, 1.5f);

    ImGui::SetCursorScreenPos(r.Min);
    ImGui::InvisibleButton("##ruler", ImMax(r.GetSize(), ImVec2(1, 1)));
    if (ImGui::IsItemActive()) {
        m_frame = std::clamp(std::round(frameAt(io.MousePos.x)), 0.0f, float(length));
        m_playing = false;
    }
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    // The scrub head: a pill with the frame number.
    const float hx = std::floor(xOf(m_frame)) + 0.5f;
    char b[16];
    std::snprintf(b, sizeof b, "%d", int(std::floor(m_frame)));
    const float w = measure(f.semibold, type::caption, b).x + space::sm * 2;
    const ImRect pill(ImVec2(hx - w / 2, r.Min.y + 3), ImVec2(hx + w / 2, r.Max.y - 5));
    dl->AddRectFilled(pill.Min, pill.Max, color::accent, radius::field);
    dl->AddTriangleFilled(ImVec2(hx - 4, pill.Max.y), ImVec2(hx + 4, pill.Max.y), ImVec2(hx, r.Max.y), color::accent);
    textCentered(dl, pill, f.semibold, type::caption, rgb(0xffffff), b);
    ImGui::PopClipRect();
}

void TimelinePanel::lanes(ImDrawList* dl, ImRect labels, ImRect body, editor::Document& doc) {
    Fonts& f = fonts();
    ImGuiIO& io = ImGui::GetIO();
    const std::vector<splash::CutsceneTrack>& tracks = *editor::seqTracks(doc, m_ref);
    const std::vector<splash::CutsceneAudioEvent>* audio = editor::seqAudio(doc, m_ref);
    const std::vector<splash::SkinAnimEvent>& skin = *editor::seqSkin(doc, m_ref);
    const int n = int(tracks.size());
    const int length = editor::seqLength(doc, m_ref);
    // Under the tracks: the audio lane (cutscenes only), then the skin clip
    // lane when the scene has a skinned object or the sequence skin events.
    bool anySkinned = !skin.empty();
    if (!anySkinned)
        for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
            if (fo.object->skin) {
                anySkinned = true;
                break;
            }
    const int audioRow = audio ? n : -1;
    const int skinRow = anySkinned ? n + (audio ? 1 : 0) : -1;
    const int rows = n + (audio ? 1 : 0) + (anySkinned ? 1 : 0);
    const float maxScroll = std::max(0.0f, rows * kLaneH - body.GetHeight());
    const std::vector<std::string> clips = audio ? editor::audioClips(doc) : std::vector<std::string>();
    // What the skin events can play (read from the .anim files, so only again after an edit).
    if (!skin.empty() &&
        (m_skinRev != doc.revision() || m_skinAssets != doc.assetsId() || m_skinLoad != doc.loadId())) {
        m_skinTargets = editor::skinTargets(doc);
        m_skinRev = doc.revision();
        m_skinAssets = doc.assetsId();
        m_skinLoad = doc.loadId();
    }
    auto skinProblem = [&](int i) { return editor::skinEventProblem(m_skinTargets, skin[size_t(i)]); };

    // Wheel: Ctrl zooms about the mouse, Shift (or no room to scroll) pans, else scrolls the lanes.
    const ImRect area(labels.Min, ImVec2(body.Max.x, body.Max.y));
    const ImRect rulerArea(ImVec2(body.Min.x, body.Min.y - kRulerH), body.Max);
    if ((area.Contains(io.MousePos) || rulerArea.Contains(io.MousePos)) && io.MouseWheel != 0 &&
        ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
        if (io.KeyCtrl)
            setView(editor::zoomView(view(), std::pow(kZoomStep, io.MouseWheel), io.MousePos.x, m_bodyX0, kPad));
        else if (io.KeyShift || maxScroll <= 0)
            setView(editor::panView(view(), -io.MouseWheel * 40, kPad));
        else
            m_scrollY -= io.MouseWheel * kLaneH;
    }
    if (io.MouseWheelH != 0 && area.Contains(io.MousePos))
        m_view0 = std::max(0.0f, m_view0 - io.MouseWheelH * 40 / m_ppf);
    // Middle-mouse drag pans: the frames follow the mouse, and the lanes too when they scroll.
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle) &&
        (area.Contains(io.MousePos) || rulerArea.Contains(io.MousePos)) &&
        ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
        m_panning = true;
    if (m_panning && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) m_panning = false;
    if (m_panning) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        if (io.MouseDelta.x != 0) setView(editor::panView(view(), -io.MouseDelta.x, kPad));
        m_scrollY -= io.MouseDelta.y;
    }
    // Dragging keys or a box past the left or right of the lanes scrolls them,
    // faster the further out the mouse is.
    if ((m_dragging || m_boxing) && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const float out = io.MousePos.x < body.Min.x   ? io.MousePos.x - body.Min.x
                          : io.MousePos.x > body.Max.x ? io.MousePos.x - body.Max.x
                                                       : 0;
        if (out != 0) {
            const float pxPerSec = std::min(kAutoScrollMax, kAutoScrollBase + kAutoScrollGain * std::fabs(out));
            setView(editor::panView(view(), std::copysign(pxPerSec, out) * io.DeltaTime, kPad));
        }
    }
    m_scrollY = std::clamp(m_scrollY, 0.0f, maxScroll);

    std::set<int> selTracks;
    for (const KeyRef& k : m_sel.keys) selTracks.insert(k.track);

    // Labels.
    dl->AddRectFilled(labels.Min, labels.Max, rgb(0x1d2026));
    dl->AddLine(ImVec2(labels.Max.x - 0.5f, labels.Min.y - kRulerH), ImVec2(labels.Max.x - 0.5f, labels.Max.y),
                color::border);
    ImGui::PushClipRect(labels.Min, labels.Max, true);
    int removeTrack = -1;
    std::optional<ImVec2> menuAt;
    // A lane's name drags the track up or down (#522).
    RowDrag trackDrag("trackdrag", n, true, labels);
    for (int i = 0; i < n; ++i) {
        const splash::CutsceneTrack& t = tracks[size_t(i)];
        const float y = labels.Min.y + i * kLaneH - m_scrollY;
        if (y + kLaneH < labels.Min.y || y > labels.Max.y) continue;
        const ImRect row(ImVec2(labels.Min.x, y), ImVec2(labels.Max.x - 1, y + kLaneH));
        if (selTracks.count(i)) dl->AddRectFilled(row.Min, row.Max, rgb(0x8b7bff, 22));
        const ImRect name(row.Min, ImVec2(row.Max.x - 54, row.Max.y));
        nameRect("timeline.track." + std::to_string(i), name);
        trackDrag.row(i, row, name, editor::trackLabel(t));
        dl->AddLine(ImVec2(row.Min.x, row.Max.y - 0.5f), ImVec2(row.Max.x, row.Max.y - 0.5f), color::border);
        const ImU32 tc = trackColor(t.type);
        dl->AddRectFilled(ImVec2(row.Min.x + 6, y + 8), ImVec2(row.Min.x + 9, y + kLaneH - 8), tc, 2);
        const std::string full = editor::trackLabel(t);
        const std::string who = t.target.empty() ? full.substr(0, full.find(": ")) : t.target;
        const float tx = row.Min.x + 18;
        ImGui::PushClipRect(row.Min, ImVec2(row.Max.x - 54, row.Max.y), true);
        text(dl, ImVec2(tx, y + 4), f.medium, type::label, color::text, who.c_str());
        ImGui::PopClipRect();
        const char* prop = full.c_str() + full.find(": ") + 2;
        text(dl, ImVec2(tx, y + 21), f.regular, type::caption, tc, prop);
        // What the track samples at the scrub head, as the console rounds it.
        // UI and rumble tracks have nothing in the Scene view: this is their preview.
        // A command track has done nothing before its first key.
        const bool before = !t.keyframes.empty() && editor::isEventTrack(t.type) &&
                            std::all_of(t.keyframes.begin(), t.keyframes.end(),
                                        [&](const splash::Keyframe& k) { return float(k.frame) > m_frame; });
        const std::string val = t.keyframes.empty() ? std::string("no keys")
                                : before            ? std::string()
                                                    : fmtValue(doc, t.type, editor::sampleAt(doc, m_ref, i, m_frame));
        const float vw = measure(f.regular, type::caption, val.c_str()).x;
        const float px = tx + measure(f.regular, type::caption, prop).x + space::sm;
        const float vx = std::max(px, row.Max.x - space::sm - vw);
        ImGui::PushClipRect(ImVec2(px, row.Min.y), row.Max, true);
        text(dl, ImVec2(vx, y + 21), f.regular, type::caption, color::textFaint, val.c_str());
        ImGui::PopClipRect();
        ImGui::PushID(i);
        const bool hovered = row.Contains(io.MousePos);
        // A camera track says whether it cuts or blends in (#375): hovered on
        // the label, clear of the remove and menu buttons and their own tips.
        if (const std::string hint = editor::cameraStartHint(t); !hint.empty()) {
            const ImRect tip(ImVec2(row.Min.x, std::max(row.Min.y, labels.Min.y)),
                             ImVec2(row.Max.x - 54, std::min(row.Max.y, labels.Max.y)));
            if (tip.GetHeight() > 0) {
                ImGui::SetCursorScreenPos(tip.Min);
                ImGui::InvisibleButton("##camhint", tip.GetSize());
                tooltip(hint.c_str());
            }
        }
        const ImU32 btn = hovered || m_menuTrack == i ? color::textDim : withAlpha(color::textFaint, 110);
        if (iconButton("rm", ImRect(ImVec2(row.Max.x - 28, y + 4), ImVec2(row.Max.x - 6, y + 20)), icon::x, false,
                       "Remove this track", btn))
            removeTrack = i;
        bool menu = iconButton("menu", ImRect(ImVec2(row.Max.x - 52, y + 4), ImVec2(row.Max.x - 30, y + 20)),
                               icon::ellipsis, m_menuTrack == i,
                               "Retarget this track, pick its axes, move or remove it (or right-click the lane "
                               "name).\nDragging the name up or down moves it too.",
                               btn);
        ImGui::PopID();
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && ImGui::IsWindowHovered()) menu = true;
        if (menu) {
            m_menuTrack = i;
            menuAt = ImVec2(row.Min.x + 18, y + kLaneH);
        }
    }
    // Over the event lanes, or under them: after the last track.
    trackDrag.tail(
        ImRect(ImVec2(labels.Min.x, labels.Min.y + n * kLaneH - m_scrollY), ImVec2(labels.Max.x - 1, labels.Max.y)));
    if (trackDrag.dragging() && maxScroll > 0) {
        // Held at or past the top or bottom of the lanes, they scroll.
        const float past = io.MousePos.y < labels.Min.y + kLaneH / 2   ? io.MousePos.y - (labels.Min.y + kLaneH / 2)
                           : io.MousePos.y > labels.Max.y - kLaneH / 2 ? io.MousePos.y - (labels.Max.y - kLaneH / 2)
                                                                       : 0;
        m_scrollY = std::clamp(m_scrollY + std::clamp(past, -kLaneH, kLaneH) * 10 * io.DeltaTime, 0.0f, maxScroll);
    }
    const std::optional<std::pair<int, int>> movedTrack = trackDrag.end(dl);
    // The event lanes' labels: what they hold, how many of the runtime's limit, and + to add one at the scrub head.
    const char* openAdd = nullptr;
    ImVec2 addAt;
    auto eventLabel = [&](int rowIdx, const char* name, const char* id, ImU32 col, int count, int limit,
                          const char* addTip, const char* fullTip, const char* popup, bool canAdd) {
        const float y = labels.Min.y + rowIdx * kLaneH - m_scrollY;
        if (y + kLaneH < labels.Min.y || y > labels.Max.y) return;
        const ImRect row(ImVec2(labels.Min.x, y), ImVec2(labels.Max.x - 1, y + kLaneH));
        dl->AddRectFilled(row.Min, row.Max, rgb(0x191b20));
        dl->AddLine(ImVec2(row.Min.x, row.Max.y - 0.5f), ImVec2(row.Max.x, row.Max.y - 0.5f), color::border);
        dl->AddRectFilled(ImVec2(row.Min.x + 6, y + 8), ImVec2(row.Min.x + 9, y + kLaneH - 8), col, 2);
        text(dl, ImVec2(row.Min.x + 18, y + 4), f.medium, type::label, color::text, name);
        char c[48];
        std::snprintf(c, sizeof c, "EVENTS  %d / %d", count, limit);
        text(dl, ImVec2(row.Min.x + 18, y + 21), f.medium, type::caption,
             count >= limit ? color::warn : color::textFaint, c);
        const bool full = count >= limit;
        const ImRect plus(ImVec2(row.Max.x - 28, y + 4), ImVec2(row.Max.x - 6, y + 20));
        const bool hovered = row.Contains(io.MousePos);
        nameRect(std::string("timeline.") + id, plus);
        if (iconButton(id, plus, icon::plus, false, full ? fullTip : addTip,
                       hovered ? color::textDim : withAlpha(color::textFaint, 110)) &&
            !full && canAdd) {
            openAdd = popup;
            addAt = ImVec2(plus.Min.x, plus.Min.y);
            m_addFrame = int(std::lround(m_frame));
        }
    };
    char fullAudio[96], fullSkin[96];
    std::snprintf(fullAudio, sizeof fullAudio, "This cutscene has the runtime's %d audio events",
                  editor::kMaxAudioEvents);
    std::snprintf(fullSkin, sizeof fullSkin, "This sequence has the runtime's %d skin clip events",
                  editor::kMaxSkinEvents);
    if (audio)
        eventLabel(audioRow, "Audio", "addaudio", kAudioColor, int(audio->size()), editor::kMaxAudioEvents,
                   "Add an audio event at the scrub head (or double-click the lane where it goes)", fullAudio,
                   "##addaudio", true);
    if (anySkinned)
        eventLabel(skinRow, "Skin clips", "addskin", kSkinColor, int(skin.size()), editor::kMaxSkinEvents,
                   "Play a skinned mesh's clip from the scrub head (or double-click the lane where it starts)",
                   fullSkin, "##addskin", true);
    ImGui::PopClipRect();

    // Lanes.
    dl->AddRectFilled(body.Min, body.Max, rgb(0x16181d));
    ImGui::PushClipRect(body.Min, body.Max, true);
    const float endX = xOf(float(length));
    const int step = tickStep(m_ppf);
    for (int fr = std::max(0, int(std::floor(frameAt(body.Min.x))) / step * step); xOf(float(fr)) <= body.Max.x;
         fr += step) {
        const float x = std::floor(xOf(float(fr))) + 0.5f;
        dl->AddLine(ImVec2(x, body.Min.y), ImVec2(x, body.Max.y), rgb(0xffffff, 9));
    }
    if (endX < body.Max.x)
        dl->AddRectFilled(ImVec2(std::max(endX, body.Min.x), body.Min.y), body.Max, rgb(0x000000, 80));

    auto rowY = [&](int r) { return body.Min.y + r * kLaneH - m_scrollY; };
    // An event's flag: a stem at its frame and a tab with its name.
    auto flagRect = [&](int r, int frame, const std::string& label) {
        const float x = std::floor(xOf(float(frame))) + 0.5f;
        const float w = std::min(150.0f, measure(f.medium, type::caption, label.c_str()).x + 12);
        return ImRect(ImVec2(x, rowY(r) + 7), ImVec2(x + w, rowY(r) + 23));
    };
    auto audioName = [&](int i) { return (*audio)[size_t(i)].clip; };
    auto skinName = [&](int i) { return skinLabel(skin[size_t(i)]); };

    // What the mouse is over: a lane and the nearest key or event in reach.
    const int laneAt =
        body.Contains(io.MousePos) ? int(std::floor((io.MousePos.y - body.Min.y + m_scrollY) / kLaneH)) : -1;
    std::optional<Item> hit;
    if (laneAt >= 0 && laneAt < n) {
        float best = kDiamond + 4;
        const auto& ks = tracks[size_t(laneAt)].keyframes;
        for (int k = 0; k < int(ks.size()); ++k) {
            const float d = std::fabs(xOf(float(ks[size_t(k)].frame)) - io.MousePos.x);
            if (d <= best) {
                best = d;
                hit = Item{Item::Key, KeyRef{laneAt, k}, -1};
            }
        }
    } else if (laneAt >= 0 && (laneAt == audioRow || laneAt == skinRow)) {
        // The stem nearest the mouse, else the topmost tab under it (later events draw over earlier).
        const bool isAudio = laneAt == audioRow;
        const int count = isAudio ? int(audio->size()) : int(skin.size());
        float best = kDiamond;
        for (int i = 0; i < count; ++i) {
            const int fr = isAudio ? (*audio)[size_t(i)].frame : skin[size_t(i)].frame;
            const float d = std::fabs(xOf(float(fr)) - io.MousePos.x);
            if (d <= best) {
                best = d;
                hit = Item{isAudio ? Item::Audio : Item::Skin, {}, i};
            }
        }
        if (!hit)
            for (int i = count - 1; i >= 0; --i) {
                const int fr = isAudio ? (*audio)[size_t(i)].frame : skin[size_t(i)].frame;
                if (flagRect(laneAt, fr, isAudio ? audioName(i) : skinName(i)).Contains(io.MousePos)) {
                    hit = Item{isAudio ? Item::Audio : Item::Skin, {}, i};
                    break;
                }
            }
    }

    for (int i = 0; i < n; ++i) {
        const splash::CutsceneTrack& t = tracks[size_t(i)];
        const float y = rowY(i);
        if (y + kLaneH < body.Min.y || y > body.Max.y) continue;
        const float cy = std::floor(y + kLaneH / 2) + 0.5f;
        if (i == laneAt) dl->AddRectFilled(ImVec2(body.Min.x, y), ImVec2(body.Max.x, y + kLaneH), rgb(0xffffff, 6));
        dl->AddLine(ImVec2(body.Min.x, y + kLaneH - 0.5f), ImVec2(body.Max.x, y + kLaneH - 0.5f), rgb(0xffffff, 10));
        const ImU32 tc = trackColor(t.type);
        // Keys in frame order for the connecting lines (the file may hold them unsorted).
        std::vector<int> order(t.keyframes.size());
        for (int k = 0; k < int(order.size()); ++k) order[size_t(k)] = k;
        std::stable_sort(order.begin(), order.end(),
                         [&](int a, int b) { return t.keyframes[size_t(a)].frame < t.keyframes[size_t(b)].frame; });
        if (editor::isDiscrete(t.type)) {
            // On spans as bars, to the next key or the end.
            for (size_t k = 0; k < order.size(); ++k) {
                const splash::Keyframe& kf = t.keyframes[size_t(order[k])];
                if (kf.value[0] <= 0.5f) continue;
                const float x0 = xOf(float(kf.frame));
                const float x1 =
                    k + 1 < order.size() ? xOf(float(t.keyframes[size_t(order[k + 1])].frame)) : std::max(endX, x0);
                dl->AddRectFilled(ImVec2(x0, y + 10), ImVec2(x1, y + kLaneH - 10), withAlpha(tc, 50), 3);
            }
        } else if (!editor::isEventTrack(t.type)) {
            // (Event keys fire once each: points, nothing between them.)
            for (size_t k = 0; k + 1 < order.size(); ++k) {
                const splash::Keyframe& a = t.keyframes[size_t(order[k])];
                const splash::Keyframe& b = t.keyframes[size_t(order[k + 1])];
                const float x0 = xOf(float(a.frame)), x1 = xOf(float(b.frame));
                if (b.interp == splash::Interp::Step) {
                    // Holds, then jumps at the later key.
                    dl->AddLine(ImVec2(x0, cy + 5), ImVec2(x1, cy + 5), withAlpha(tc, 120), 1.5f);
                    dl->AddLine(ImVec2(x1, cy + 5), ImVec2(x1, cy - 5), withAlpha(tc, 120), 1.5f);
                } else {
                    dl->AddRectFilled(ImVec2(x0, cy - 3), ImVec2(x1, cy + 3), withAlpha(tc, 28));
                    dl->AddLine(ImVec2(x0, cy), ImVec2(x1, cy), withAlpha(tc, 150), 1.5f);
                }
            }
        }
        for (int k : order) {
            const splash::Keyframe& kf = t.keyframes[size_t(k)];
            const ImVec2 c(std::floor(xOf(float(kf.frame))) + 0.5f, cy);
            const Item me{Item::Key, KeyRef{i, k}, -1};
            const bool sel = selHas(m_sel, me);
            const bool over = hit && *hit == me;
            const bool past = kf.frame > length;
            const ImU32 fill = sel    ? rgb(0xffffff)
                               : past ? color::textFaint
                               : over ? lerpColor(tc, rgb(0xffffff), 0.35f)
                                      : tc;
            diamond(dl, c, sel ? kDiamond + 1 : kDiamond, fill, sel ? color::accent : rgb(0x0e1014), sel ? 2.5f : 1.5f);
            if (namedRectsOn())
                nameRect("timeline.key." + std::to_string(i) + "." + std::to_string(k),
                         ImRect(c - ImVec2(kDiamond, kDiamond), c + ImVec2(kDiamond, kDiamond)));
        }
    }

    // The event lanes: a flag per event, its clip named on the tab.
    auto eventLane = [&](int r, Item::Kind kind, ImU32 col, int count, auto frameOf, auto nameOf, auto problemOf) {
        const float y = rowY(r);
        if (y + kLaneH < body.Min.y || y > body.Max.y) return;
        dl->AddRectFilled(ImVec2(body.Min.x, y), ImVec2(body.Max.x, y + kLaneH),
                          r == laneAt ? rgb(0xffffff, 8) : rgb(0x000000, 40));
        dl->AddLine(ImVec2(body.Min.x, y - 0.5f), ImVec2(body.Max.x, y - 0.5f), rgb(0xffffff, 16));
        dl->AddLine(ImVec2(body.Min.x, y + kLaneH - 0.5f), ImVec2(body.Max.x, y + kLaneH - 0.5f), rgb(0xffffff, 10));
        if (namedRectsOn())
            nameRect(std::string("timeline.lane.") + (kind == Item::Audio ? "audio" : "skin"),
                     ImRect(ImVec2(body.Min.x, y), ImVec2(body.Max.x, y + kLaneH)));
        for (int i = 0; i < count; ++i) {
            const int fr = frameOf(i);
            const std::string name = nameOf(i);
            const Item me{kind, {}, i};
            const bool sel = selHas(m_sel, me), over = hit && *hit == me;
            const bool bad = !problemOf(i).empty();
            const ImU32 c = bad ? color::bad : fr > length ? color::textFaint : col;
            const ImRect tab = flagRect(r, fr, name);
            const float x = tab.Min.x;
            if (namedRectsOn())
                nameRect(std::string("timeline.") + (kind == Item::Audio ? "audio." : "skin.") + std::to_string(i),
                         ImRect(ImVec2(x - 2, y + 5), ImVec2(x + 2, y + kLaneH - 5)));
            dl->AddLine(ImVec2(x, y + 5), ImVec2(x, y + kLaneH - 5), sel ? color::accent : c, sel ? 2.5f : 1.5f);
            dl->AddRectFilled(tab.Min, tab.Max, sel ? rgb(0xffffff) : withAlpha(c, over ? 120 : 70), 3,
                              ImDrawFlags_RoundCornersRight);
            if (sel) dl->AddRect(tab.Min, tab.Max, color::accent, 3, ImDrawFlags_RoundCornersRight, 1.5f);
            ImGui::PushClipRect(tab.Min, tab.Max, true);
            text(dl, ImVec2(tab.Min.x + 5, tab.Min.y + 1), f.medium, type::caption, sel ? rgb(0x101216) : color::text,
                 name.c_str());
            ImGui::PopClipRect();
            dl->AddTriangleFilled(ImVec2(x - 4, y + kLaneH - 5), ImVec2(x + 4, y + kLaneH - 5),
                                  ImVec2(x, y + kLaneH - 11), sel ? color::accent : c);
        }
    };
    if (audio) {
        eventLane(
            audioRow, Item::Audio, kAudioColor, int(audio->size()), [&](int i) { return (*audio)[size_t(i)].frame; },
            audioName,
            [&](int i) {
                const std::string& c = (*audio)[size_t(i)].clip;
                return std::find(clips.begin(), clips.end(), c) == clips.end()
                           ? "No active object's audio component is named '" + c + "': the export refuses it"
                           : std::string();
            });
    }
    if (anySkinned)
        eventLane(
            skinRow, Item::Skin, kSkinColor, int(skin.size()), [&](int i) { return skin[size_t(i)].frame; }, skinName,
            skinProblem);

    if (rows == 0) {
        textCentered(dl, body, f.regular, type::label, color::textFaint,
                     "No tracks yet: Add track picks a property and a target.");
    } else if (n == 0) {
        const float y = rowY(rows);
        if (y + 24 < body.Max.y)
            text(dl, ImVec2(body.Min.x + kPad, y + 8), f.regular, type::label, color::textFaint,
                 "No tracks yet: Add track picks a property and a target.");
    }
    // The scrub head across the lanes.
    const float hx = std::floor(xOf(m_frame)) + 0.5f;
    dl->AddLine(ImVec2(hx, body.Min.y), ImVec2(hx, body.Max.y), color::accent, 1.5f);

    ImGui::SetCursorScreenPos(body.Min);
    ImGui::InvisibleButton("##lanes", ImMax(body.GetSize(), ImVec2(1, 1)));
    const bool addMod = io.KeyCtrl || io.KeyShift;
    if (ImGui::IsItemActivated()) {
        m_dragging = false;
        m_boxing = false;
        if (hit) {
            const bool had = selHas(m_sel, *hit);
            if (addMod && had) {
                selRemove(m_sel, *hit);
            } else {
                // A click on an unselected item without Ctrl or Shift selects it alone;
                // on a selected one it keeps the selection, to drag it all.
                if (!addMod && !had) m_sel = {};
                selAdd(m_sel, *hit);
                m_dragging = true;
                m_dragFrom = frameAt(io.MousePos.x);
                m_dragApplied = 0;
            }
        } else {
            // Empty lane space: a box select, adding to the selection with Ctrl or Shift.
            m_boxing = true;
            m_boxBase = addMod ? m_sel : editor::Selection{};
            m_sel = m_boxBase;
            m_boxFrame = frameAt(io.MousePos.x);
            m_boxY = io.MousePos.y - body.Min.y + m_scrollY;
        }
    }
    if (ImGui::IsItemActive() && m_boxing) {
        const ImVec2 a(xOf(m_boxFrame), body.Min.y + m_boxY - m_scrollY);
        const ImRect box(ImMin(a, io.MousePos), ImMax(a, io.MousePos));
        editor::Selection s = m_boxBase;
        if (box.GetWidth() >= 3 || box.GetHeight() >= 3) {
            // Whatever has its key or stem inside the box (within a key's reach of its edge).
            const ImRect reach(box.Min - ImVec2(kDiamond, kDiamond), box.Max + ImVec2(kDiamond, kDiamond));
            auto inside = [&](int r, int frame) {
                const ImVec2 p(xOf(float(frame)), rowY(r) + kLaneH / 2);
                return reach.Contains(p) || (p.x >= reach.Min.x && p.x <= reach.Max.x &&
                                             box.Min.y <= rowY(r) + kLaneH - 8 && box.Max.y >= rowY(r) + 8);
            };
            for (int i = 0; i < n; ++i)
                for (int k = 0; k < int(tracks[size_t(i)].keyframes.size()); ++k)
                    if (inside(i, tracks[size_t(i)].keyframes[size_t(k)].frame))
                        selAdd(s, Item{Item::Key, KeyRef{i, k}, -1});
            if (audio)
                for (int i = 0; i < int(audio->size()); ++i)
                    if (inside(audioRow, (*audio)[size_t(i)].frame)) selAdd(s, Item{Item::Audio, {}, i});
            if (anySkinned)
                for (int i = 0; i < int(skin.size()); ++i)
                    if (inside(skinRow, skin[size_t(i)].frame)) selAdd(s, Item{Item::Skin, {}, i});
            dl->AddRectFilled(box.Min, box.Max, withAlpha(color::accent, 34));
            dl->AddRect(box.Min, box.Max, withAlpha(color::accent, 200), 0, 0, 1.0f);
        }
        m_sel = s;
    }
    if (ImGui::IsItemActive() && m_dragging && !m_sel.empty()) {
        const int want = int(std::lround(frameAt(io.MousePos.x) - m_dragFrom));
        if (want != m_dragApplied) {
            if (auto moved = editor::moveSelection(doc, m_ref, m_sel, want - m_dragApplied, "timeline.drag")) {
                m_sel = *moved;
                m_dragApplied = want;
            }
        }
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    }
    if (ImGui::IsItemDeactivated()) {
        if (m_dragging) doc.endMerge();
        m_dragging = false;
        m_boxing = false;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && laneAt >= 0 && laneAt < n &&
        !hit) {
        // A key at the frame clicked, or the one already there selected.
        if (auto k =
                editor::keyAtOrAdd(doc, m_ref, laneAt, editor::frameUnder(io.MousePos.x, m_bodyX0, m_view0, m_ppf)))
            m_sel = {{*k}, {}, {}};
    }
    // Double- or right-click an event lane: its add menu, for the frame clicked.
    const bool eventLaneAt = laneAt >= 0 && (laneAt == audioRow || laneAt == skinRow);
    if (eventLaneAt && !hit && ImGui::IsItemHovered() &&
        (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
        const bool isAudio = laneAt == audioRow;
        const int count = isAudio ? int(audio->size()) : int(skin.size());
        if (count >= (isAudio ? editor::kMaxAudioEvents : editor::kMaxSkinEvents)) {
            note(isAudio ? fullAudio : fullSkin);
        } else {
            openAdd = isAudio ? "##addaudio" : "##addskin";
            addAt = io.MousePos;
            m_addFrame = editor::frameUnder(io.MousePos.x, m_bodyX0, m_view0, m_ppf);
        }
    }
    if (hit && ImGui::IsItemHovered() && !ImGui::IsItemActive()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        char tip[320];
        if (hit->kind == Item::Key) {
            if (const splash::Keyframe* kf = editor::key(doc, m_ref, hit->key)) {
                const TrackType ty = tracks[size_t(hit->key.track)].type;
                const bool noCurve = editor::isDiscrete(ty) || editor::isEventTrack(ty);
                std::snprintf(tip, sizeof tip, "Frame %d: %s%s%s", kf->frame, fmtValue(doc, ty, kf->value).c_str(),
                              noCurve ? "" : ", ", noCurve ? "" : kInterpNames[int(kf->interp)]);
                tooltip(tip);
            }
        } else if (hit->kind == Item::Audio) {
            const splash::CutsceneAudioEvent& a = (*audio)[size_t(hit->index)];
            const bool missing = std::find(clips.begin(), clips.end(), a.clip) == clips.end();
            std::snprintf(
                tip, sizeof tip, "Frame %d: play '%s', volume %d, pan %d%s", a.frame, a.clip.c_str(), a.volume, a.pan,
                missing ? "\nNo active object's audio component has this clip name: the export refuses it" : "");
            tooltip(tip);
        } else {
            const splash::SkinAnimEvent& e = skin[size_t(hit->index)];
            const std::string problem = skinProblem(hit->index);
            std::snprintf(tip, sizeof tip, "Frame %d: %s plays '%s'%s%s%s", e.frame, e.object.c_str(), e.clip.c_str(),
                          e.loop ? ", looping" : "", problem.empty() ? "" : "\n", problem.c_str());
            tooltip(tip);
        }
    }
    ImGui::PopClipRect();
    // Edits to the tracks last: the lanes above were drawn from them.
    if (menuAt) {
        ImGui::OpenPopup("##trackmenu");
        ImGui::SetNextWindowPos(*menuAt, ImGuiCond_Always);
    }
    trackMenu(doc);
    if (movedTrack) editor::moveTrack(doc, m_ref, movedTrack->first, movedTrack->second);
    if (removeTrack >= 0 && editor::removeTrack(doc, m_ref, removeTrack)) m_sel = {};
    if (openAdd) {
        ImGui::OpenPopup(openAdd);
        m_addAt = addAt;
    }
    addEventPopups(doc);
}

}  // namespace ui
