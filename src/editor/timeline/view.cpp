#include "editor/timeline_view.hh"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>

#include "timelineevents.hh"
#include "editor/document.hh"
#include "editor/timeline/view_internal.hh"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui {

using namespace timeline_detail;

void TimelinePanel::show(const editor::Document& doc, SeqRef ref) {
    open = true;
    ++shows;
    m_ref = ref;
    m_loadId = doc.loadId();
    m_frame = 0;
    m_playing = false;
    m_sel = {};
    m_scrollY = 0;
    m_fitPending = true;
}

void TimelinePanel::validate(const editor::Document& doc) {
    if (doc.loadId() != m_loadId) {
        // Another scene: start on its first sequence.
        m_loadId = doc.loadId();
        m_ref = {};
        m_sel = {};
        m_frame = 0;
        m_playing = false;
        m_fitPending = true;
    }
    if (!editor::valid(doc, m_ref)) {
        const std::vector<SeqRef> all = editor::allSequences(doc);
        m_ref = all.empty() ? SeqRef{} : all.front();
        m_sel = {};
        m_fitPending = true;
    }
    // Tracks moved, added or removed since (or that undone): the selected keys
    // are still the same ones.
    const std::vector<splash::CutsceneTrack>* tracks = editor::seqTracks(doc, m_ref);
    editor::TrackIds ids = tracks ? editor::trackIds(*tracks) : editor::TrackIds{};
    if (m_selRef == m_ref) m_sel = editor::followTracks(std::move(m_sel), m_selTracks, ids);
    m_selRef = m_ref;
    m_selTracks = std::move(ids);
    std::erase_if(m_sel.keys, [&](const KeyRef& k) { return !editor::key(doc, m_ref, k); });
    const auto* audio = editor::seqAudio(doc, m_ref);
    const auto* skin = editor::seqSkin(doc, m_ref);
    std::erase_if(m_sel.audio, [&](int i) { return !audio || i < 0 || i >= int(audio->size()); });
    std::erase_if(m_sel.skin, [&](int i) { return !skin || i < 0 || i >= int(skin->size()); });
}

std::vector<TimelinePanel::Sampled> TimelinePanel::sampled(const editor::Document& doc) const {
    std::vector<Sampled> out;
    const std::vector<splash::CutsceneTrack>* tracks = editor::seqTracks(doc, m_ref);
    if (!tracks) return out;
    for (int i = 0; i < int(tracks->size()); ++i) {
        const splash::CutsceneTrack& t = (*tracks)[size_t(i)];
        out.push_back({i, t.type, t.target, editor::sampleAt(doc, m_ref, i, m_frame)});
    }
    return out;
}

editor::Preview TimelinePanel::preview(const editor::Document& doc) const {
    // Closed, or not yet validated against a newly loaded scene: no preview.
    if (!open || doc.loadId() != m_loadId || !editor::valid(doc, m_ref)) return {};
    return editor::samplePreview(doc, m_ref, m_frame);
}

void TimelinePanel::takeKeys(editor::Document& doc) {
    if (!open || !m_focused) return;
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput) return;
    validate(doc);
    if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Delete, false) && !m_sel.empty()) {
        editor::deleteSelection(doc, m_ref, m_sel);
        m_sel = {};
    }
    if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Space, false) && editor::valid(doc, m_ref)) m_playing = !m_playing;
    const bool ctrlOnly = io.KeyCtrl && !io.KeyShift && !io.KeyAlt;
    if (ctrlOnly && ImGui::IsKeyPressed(ImGuiKey_C, false) && !m_sel.empty()) {
        m_clip = editor::copySelection(doc, m_ref, m_sel);
        const size_t n = m_clip.keys.size() + m_clip.audio.size() + m_clip.skin.size();
        note("Copied " + std::to_string(n) + (n == 1 ? " item" : " items") + ": Ctrl+V pastes at the scrub head");
    }
    if (ctrlOnly && ImGui::IsKeyPressed(ImGuiKey_V, false)) paste(doc);
    // The keys belong to the timeline this frame: the scene's Delete, copy and paste stay out.
    const ImGuiID owner = ImHashStr("timeline-keys");
    for (ImGuiKey k : {ImGuiKey_Delete, ImGuiKey_Space, ImGuiKey_C, ImGuiKey_V})
        ImGui::SetKeyOwner(k, owner, ImGuiInputFlags_LockThisFrame);
}

void TimelinePanel::paste(editor::Document& doc) {
    if (m_clip.empty()) {
        note("Nothing copied: select keys or events and press Ctrl+C");
        return;
    }
    int skipped = 0;
    const int at = int(std::lround(m_frame));
    const size_t before = editor::seqTracks(doc, m_ref) ? editor::seqTracks(doc, m_ref)->size() : 0;
    if (auto sel = editor::pasteClipboard(doc, m_ref, m_clip, at, &skipped)) {
        m_sel = *sel;
        const int added = int(editor::seqTracks(doc, m_ref)->size() - before);
        std::string msg;
        if (added) msg = "Pasted; added " + std::to_string(added) + (added == 1 ? " track" : " tracks") + " for the keys";
        if (skipped) msg += (msg.empty() ? "Pasted; " : "; ") + std::to_string(skipped) + " skipped (an animation has no camera or audio)";
        if (!msg.empty()) note(msg);
    } else if (skipped) {
        note("Not pasted: an animation has no camera tracks or audio events");
    } else {
        note("Not pasted: it would pass frame " + std::to_string(editor::kMaxTimelineFrame) + " or the runtime's limits");
    }
}

ImRect TimelinePanel::dock(ImRect area) {
    if (!open) return area;
    const float g = size::gutter;
    const float hi = std::max(180.0f, area.GetHeight() - 200);
    m_height = std::clamp(m_height, 180.0f, hi);
    ImRect bar(ImVec2(area.Min.x, area.Max.y - m_height - g), ImVec2(area.Max.x, area.Max.y - m_height));
    ImGui::SetCursorScreenPos(bar.Min);
    ImGui::InvisibleButton("##timelinesplit", ImMax(bar.GetSize(), ImVec2(1, 1)));
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    if (ImGui::IsItemActive()) m_height = std::clamp(m_height - ImGui::GetIO().MouseDelta.y, 180.0f, hi);
    m_rect = ImRect(ImVec2(area.Min.x, area.Max.y - m_height), area.Max);
    return ImRect(area.Min, ImVec2(area.Max.x, bar.Min.y));
}

float TimelinePanel::xOf(float frame) const { return m_bodyX0 + (frame - m_view0) * m_ppf; }
float TimelinePanel::frameAt(float x) const { return m_view0 + (x - m_bodyX0) / m_ppf; }

void TimelinePanel::fit(int length) {
    // Room after the end for its ruler label.
    m_ppf = std::max(0.2f, (m_bodyX1 - m_bodyX0 - 28) / float(std::max(length, 1)));
    m_view0 = 0;
    m_fitPending = false;
}

void TimelinePanel::draw(ImDrawList* dl, editor::Document& doc) {
    if (!open) return;
    validate(doc);
    const ImRect r = m_rect;
    ImGuiIO& io = ImGui::GetIO();
    // The panel has the keyboard from a click in it until a click elsewhere.
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        if (r.Contains(io.MousePos))
            m_focused = true;
        else if (!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
            m_focused = false;
    }
    dl->AddRectFilled(r.Min, r.Max, color::panel, radius::window);
    dl->AddRect(r.Min, r.Max, m_focused ? withAlpha(color::accent, 90) : color::border, radius::window);
    ImGui::PushID("timeline");
    ImGui::PushClipRect(r.Min, r.Max, true);

    const int len = editor::seqLength(doc, m_ref);
    if (m_playing && len > 0) {
        m_frame += io.DeltaTime * editor::kTimelineFps;
        if (m_frame > float(len)) {
            if (m_loop) {
                m_frame = 0;
            } else {
                m_frame = float(len);
                m_playing = false;
            }
        }
    }

    const ImRect head(r.Min, ImVec2(r.Max.x, r.Min.y + kHeaderH));
    header(dl, head, doc);
    if (editor::valid(doc, m_ref)) {
        const float top = head.Max.y;
        const ImRect keyRowR(ImVec2(r.Min.x, r.Max.y - kKeyRowH), r.Max);
        const ImRect rulerR(ImVec2(r.Min.x + kLabelW, top), ImVec2(r.Max.x - space::xs, top + kRulerH));
        const ImRect labels(ImVec2(r.Min.x + 1, top + kRulerH), ImVec2(r.Min.x + kLabelW, keyRowR.Min.y));
        const ImRect body(ImVec2(r.Min.x + kLabelW, top + kRulerH), ImVec2(r.Max.x - space::xs, keyRowR.Min.y));
        m_bodyX0 = body.Min.x + kPad;
        m_bodyX1 = body.Max.x - kPad;
        if (m_fitPending) fit(len);
        // Corner over the labels: how many tracks of the runtime's limit for this kind.
        const ImRect corner(ImVec2(r.Min.x + 1, top), ImVec2(r.Min.x + kLabelW, top + kRulerH));
        dl->AddRectFilled(corner.Min, corner.Max, rgb(0x1f2229));
        char tc[48];
        std::snprintf(tc, sizeof tc, "TRACKS  %d / %d", int(editor::seqTracks(doc, m_ref)->size()), editor::maxTracks(m_ref.kind));
        text(dl, ImVec2(corner.Min.x + space::md, corner.Min.y + 6), fonts().medium, type::caption, color::textFaint, tc);
        ruler(dl, rulerR, len);
        // The key row before the lanes: a press on a lane selects at once, and
        // a field being typed in commits on that same press, so it has to run
        // while the selection is still the one it edits (#521).
        keyRow(dl, keyRowR, doc);
        lanes(dl, labels, body, doc);
    }
    // The note (a refused rename, a delete), over the lanes' bottom right.
    if (ImGui::GetTime() < m_noteUntil) {
        const ImVec2 ts = measure(fonts().medium, type::label, m_note.c_str());
        const ImVec2 mx(r.Max.x - space::md, r.Max.y - kKeyRowH - space::sm);
        const ImRect pill(mx - ts - ImVec2(space::md * 2, space::sm * 2), mx);
        dl->AddRectFilled(pill.Min, pill.Max, color::raised, radius::field);
        dl->AddRect(pill.Min, pill.Max, color::warn, radius::field);
        text(dl, pill.Min + ImVec2(space::md, space::sm), fonts().medium, type::label, color::text, m_note.c_str());
    }
    ImGui::PopClipRect();
    ImGui::PopID();
}

void TimelinePanel::note(std::string msg) {
    m_note = std::move(msg);
    m_noteUntil = ImGui::GetTime() + 4;
}

namespace {
// "Renamed 'a' to 'b'" and what became of the scripts that name it.
std::string renameSummary(const std::string& old, const std::string& name, const editor::ScriptRenames& sr) {
    std::string msg = "Renamed '" + old + "' to '" + name + "'";
    if (sr.refs)
        msg += ", " + std::to_string(sr.refs) + " script reference" + (sr.refs == 1 ? "" : "s") + " updated in " +
               std::to_string(sr.files.size()) + " file" + (sr.files.size() == 1 ? "" : "s") + " (Ctrl+Z undoes both)";
    else
        msg += ", no script references to update";
    for (const std::string& f : sr.failed) msg += "; could not update " + f;
    return msg;
}
}  // namespace

void TimelinePanel::rename(editor::Document& doc, SeqRef ref, const std::string& name) {
    if (!editor::valid(doc, ref) || name == *editor::seqName(doc, ref)) return;
    const std::string why = editor::seqNameProblem(doc, ref, name);
    if (!why.empty()) {
        note("Not renamed: " + why);
        return;
    }
    const std::string old = *editor::seqName(doc, ref);
    editor::ScriptRenames sr;
    if (!editor::renameSequence(doc, ref, name, &sr)) return;
    // Scripts play it by name: say what changed with it, and what could not.
    std::string msg = renameSummary(old, name, sr);
    // Literals the rename could not prove name it: say where, so a stale one is found.
    if (const size_t left = sr.leftovers.size()) {
        msg += "; " + std::to_string(left) + " other \"" + old + "\" string" + (left == 1 ? "" : "s") + " left as " +
               (left == 1 ? "it was: " : "they were: ");
        for (size_t i = 0; i < left && i < 3; ++i) msg += (i ? ", " : "") + sr.leftovers[i];
        if (left > 3) msg += " and " + std::to_string(left - 3) + " more";
    }
    note(msg);
    m_renamed = Renamed{[=](const std::string& s) { return editor::renameSeqInLua(s, ref.kind, old, name); },
                        [=](const std::string& s) { return editor::renameSeqInBlocks(s, ref.kind, old, name); }, msg};
}

void TimelinePanel::renameEvent(editor::Document& doc, int id, const std::string& name) {
    const splash::TimelineEvent* e = splash::findTimelineEvent(doc.scene().timelineEvents, id);
    if (!e || e->name == name) return;
    const std::string old = e->name;
    editor::ScriptRenames sr;
    if (!editor::renameTimelineEvent(doc, id, name, &sr)) return;
    const std::string msg = renameSummary(old, name, sr);
    note(msg);
    m_renamed = Renamed{[=](const std::string& s) { return editor::renameEventInLua(s, old, name); },
                        [=](const std::string& s) { return editor::renameEventInBlocks(s, old, name); }, msg};
}

void TimelinePanel::remove(editor::Document& doc, SeqRef ref) {
    if (!editor::valid(doc, ref)) return;
    const std::string name = *editor::seqName(doc, ref);
    if (!editor::removeSequence(doc, ref)) return;
    note("Deleted '" + name + "' (Ctrl+Z brings it back)");
    const bool wasOpen = ref == m_ref;
    // Never left pointing past the end: the rest of this frame draws m_ref.
    m_ref = editor::shownAfterRemove(doc, m_ref, ref);
    if (wasOpen) {
        // On to whatever sits there now, or the first one.
        m_sel = {};
        m_frame = 0;
        m_playing = false;
        m_fitPending = true;
    }
}


}  // namespace ui
