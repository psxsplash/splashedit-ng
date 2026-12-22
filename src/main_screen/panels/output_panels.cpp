#include "main_screen/main_screen_internal.h"

namespace mainscreen {

std::string kb(size_t bytes) {
    char b[32];
    std::snprintf(b, sizeof b, "%zu", (bytes + 512) / 1024);
    return b;
}

std::string mb(size_t bytes) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", double(bytes) / (1024.0 * 1024.0));
    return b;
}

// What a block script's field lists offer from the open scene: object names
// (tree order), audio clip names, cutscene names and the runtime point lights
// the export ships (as the timeline's light tracks offer them); each once,
// none empty.
BlocksView::Context blockContext(const editor::Document& doc) {
    BlocksView::Context c;
    auto add = [](std::vector<std::string>& v, const std::string& s) {
        if (!s.empty() && std::find(v.begin(), v.end(), s) == v.end()) v.push_back(s);
    };
    std::function<void(const std::vector<splash::Object>&)> walk = [&](const std::vector<splash::Object>& objects) {
        for (const splash::Object& o : objects) {
            add(c.objects, o.name);
            if (o.audio) add(c.sounds, o.audio->clipName);
            walk(o.children);
        }
    };
    walk(doc.scene().objects);
    for (const splash::Cutscene& cs : doc.scene().cutscenes) add(c.cutscenes, cs.name);
    for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
        if (fo.activeInHierarchy && fo.object->light && fo.object->light->runtime) add(c.lights, fo.object->name);
    for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
        if (fo.activeInHierarchy && fo.object->particles) add(c.emitters, fo.object->name);
    const std::vector<splash::FlatObject> flat = splash::flatten(doc.scene());
    for (const splash::FlatObject* fo : splash::exportedTriggers(flat)) add(c.triggers, fo->object->name);
    for (const splash::TimelineEvent& e : doc.scene().timelineEvents) add(c.events, e.name);
    // The project's string keys and the scene's UI text elements ("Canvas/Element").
    editor::projectStrings().sync(doc.projectRoot());
    for (const splash::StringEntry& e : editor::projectStrings().table().entries) add(c.stringKeys, e.key);
    for (const splash::UICanvas& cv : doc.scene().canvases)
        for (const splash::UIElement& e : cv.elements)
            if (e.type == splash::UIElementType::Text && !cv.name.empty() && !e.name.empty()) add(c.uiTexts, cv.name + "/" + e.name);
    return c;
}

// Scripted runs print `line`; with a `tag`, only when it differs from the
// last line printed under that tag.
void scriptLine(const char* tag, const std::string& line) {
    if (!namedRectsOn()) return;
    if (tag) {
        static std::map<std::string, std::string> printed;
        std::string& last = printed[tag];
        if (last == line) return;
        last = line;
    }
    std::printf("%s\n", line.c_str());
    std::fflush(stdout);
}

// The body of an output popup: a toolbar (filter, Wrap, Copy, Clear and how
// many lines show), then the lines after the clear point that match the
// filter, errors in red, kept at the newest while scrolled to the bottom.
// `who` ("play", "hw") names the controls and the scripted console: lines.
// The lines take `linesH` (below 0: all the room left but that much).
void outputLog(State& st, const char* who, const std::deque<std::string>& lines, uint64_t total, editor::LogView& v,
                      float linesH) {
    const std::string w = who;
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float rowH = size::field + 6;
    const ImRect fr(o, ImVec2(o.x + 240, o.y + rowH));
    searchField((w + "filter").c_str(), fr, "Filter", nullptr, &v.filter);
    nameRect(w + ".filter", fr);
    std::vector<size_t> shown = editor::visibleLines(lines, total, v);

    float bw = 0;
    ImVec2 bp(fr.Max.x + space::sm, o.y);
    if (button((w + "wrap").c_str(), bp, nullptr, "Wrap", v.wrap ? ButtonKind::Secondary : ButtonKind::Ghost, &bw,
               v.wrap ? "Long lines wrap. Click to scroll them sideways instead." : "Wrap long lines instead of scrolling sideways."))
        v.wrap = !v.wrap;
    nameRect(w + ".wrap", ImRect(bp, bp + ImVec2(bw, rowH)));
    bp.x += bw + space::xs;
    if (button((w + "copy").c_str(), bp, icon::copy, "Copy", ButtonKind::Ghost, &bw, "Copy the lines shown to the clipboard.")) {
        const std::string text = editor::joinLines(lines, shown);
        if (!text.empty() && !SDL_SetClipboardText(text.c_str())) notify(st, std::string("Cannot copy: ") + SDL_GetError(), true);
        scriptLine(nullptr, "console: " + w + " copied " + std::to_string(shown.size()) + " lines");
    }
    nameRect(w + ".copy", ImRect(bp, bp + ImVec2(bw, rowH)));
    bp.x += bw + space::xs;
    if (button((w + "clear").c_str(), bp, icon::trash, "Clear", ButtonKind::Ghost, &bw,
               "Hide the lines printed so far; new ones still show.")) {
        v.clearedAt = total;
        shown = editor::visibleLines(lines, total, v);
        scriptLine(nullptr, "console: " + w + " cleared");
    }
    nameRect(w + ".clear", ImRect(bp, bp + ImVec2(bw, rowH)));

    const uint64_t since = editor::linesSinceClear(total, v);
    const std::string count = std::to_string(shown.size()) + " of " + std::to_string(since) + " lines";
    Fonts& f = fonts();
    const ImVec2 cs = measure(f.regular, type::caption, count.c_str());
    text(ImGui::GetWindowDrawList(), ImVec2(o.x + width - cs.x, o.y + (rowH - cs.y) * 0.5f), f.regular, type::caption,
         color::textFaint, count.c_str());
    scriptLine((w + "shown").c_str(), "console: " + w + " shown " + std::to_string(shown.size()) + " of " + std::to_string(since));

    ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + rowH + space::sm));
    ImGui::PushFont(f.regular, type::caption);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, color::field);
    ImGui::BeginChild((w + "lines").c_str(), ImVec2(0, linesH), ImGuiChildFlags_None, v.wrap ? 0 : ImGuiWindowFlags_HorizontalScrollbar);
    if (v.wrap) ImGui::PushTextWrapPos(0.0f);
    for (size_t i : shown) {
        ImGui::PushStyleColor(ImGuiCol_Text, editor::containsNoCase(lines[i], "error") ? color::bad : color::textDim);
        ImGui::TextUnformatted(lines[i].c_str());
        ImGui::PopStyleColor();
    }
    if (v.wrap) ImGui::PopTextWrapPos();
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4) ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

// `s` cut to `room` pixels in `font` at `size`, ending in "..." when cut.
std::string cutTo(ImFont* font, float size, const std::string& s, float room) {
    if (measure(font, size, s.c_str()).x <= room) return s;
    std::string shown = s;
    while (!shown.empty() && measure(font, size, (shown + "...").c_str()).x > room) {
        while (!shown.empty() && (static_cast<unsigned char>(shown.back()) & 0xC0) == 0x80) shown.pop_back();
        if (!shown.empty()) shown.pop_back();  // a whole UTF-8 character
    }
    return shown + "...";
}

// ---- The Network view: what Play's relay routed (editor/relay.hh). ----

// A colour per kind of packet: handshakes blue, reliable traffic green,
// application data amber, snapshots cyan, keepalives faint.
static ImU32 packetColor(uint8_t type) {
    namespace rl = editor::relay;
    switch (type) {
        case rl::Hello:
        case rl::HelloAck:
        case rl::Bye: return color::accent;
        case rl::Event:
        case rl::EventAck: return color::good;
        case rl::ObjectState:
        case rl::AppData: return color::warn;
        case rl::Snapshot: return code::api;
        case rl::Ping:
        case rl::Pong: return color::textFaint;
        default: return color::textDim;
    }
}

// A small toggle chip at `at`, flowing onto a new line past `maxX` (back to
// `x0`); `at` moves past it. True when clicked.
static bool netChip(const std::string& id, ImVec2& at, float x0, float maxX, const std::string& label, ImU32 tone, bool on,
                    const std::string& tip = {}) {
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 ts = measure(f.medium, type::caption, label.c_str());
    const float w = ts.x + 30, h = 24;
    if (at.x + w > maxX && at.x > x0) {
        at.x = x0;
        at.y += h + space::xs;
    }
    const ImRect r(at, at + ImVec2(w, h));
    const Hit hit = interact(id.c_str(), r);
    nameRect(id, r);
    dl->AddRectFilled(r.Min, r.Max, on ? lerpColor(color::hover, color::active, hit.hover) : lerpColor(color::field, color::hover, hit.hover),
                      radius::pill);
    if (on) dl->AddRect(r.Min, r.Max, tone, radius::pill, 0, 1.0f);
    dl->AddCircleFilled(ImVec2(r.Min.x + 12, r.GetCenter().y), 3.5f, on ? tone : color::textFaint, 12);
    text(dl, ImVec2(r.Min.x + 21, r.Min.y + (h - ts.y) * 0.5f), f.medium, type::caption, on ? color::text : color::textFaint, label.c_str());
    if (!tip.empty() && hit.hovered) tooltip(tip.c_str());
    at.x += w + space::xs;
    return hit.clicked;
}

// The relay's connections, a filter by console slot and by packet type, a
// Pause, and every packet that passes, newest last.
static void networkView(State& st, float tableH = 340) {
    namespace rl = editor::relay;
    State::Play& p = st.play;
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x, maxX = o.x + width;
    if (!p.relay) {
        text(dl, o, f.regular, type::body, color::textDim,
             "The relay runs while Play boots 3 or more consoles, or 2 with Use the Relay on (the Players button).");
        ImGui::Dummy(ImVec2(width, 28));
        scriptLine("net.view", "net: no relay");
        return;
    }
    const std::vector<rl::Connection> conns = p.relay->connections();
    std::vector<rl::Packet> live;
    if (!p.netPaused) live = p.relay->packets();
    const std::vector<rl::Packet>& all = p.netPaused ? p.netFrozen : live;

    // What the relay is doing, in one line, and Pause at the right.
    int joined = 0;
    std::string authority;  // the slot each room's authority (psxsplash's host) has
    for (const rl::Connection& c : conns) {
        joined += c.open && c.joined;
        if (c.open && c.isAuthority()) authority += (authority.empty() ? "" : ", ") + std::to_string(c.slot);
    }
    const std::string head = p.relay->running() ? "Relay on 127.0.0.1:" + std::to_string(p.relay->port()) +
                                                      (p.relay->rawPort() ? " and tcp " + std::to_string(p.relay->rawPort()) : std::string()) +
                                                      "  \xc2\xb7  " +
                                                      std::to_string(joined) + " of " + std::to_string(p.players) + " consoles in a room" +
                                                      (authority.empty() ? std::string() : "  \xc2\xb7  authority: slot " + authority)
                                                : "Relay stopped  \xc2\xb7  what it routed last Play";
    scriptLine("net.authority", "net: authority " + (authority.empty() ? std::string("none") : "slot " + authority));
    const float rowH = size::field + 6;
    const ImVec2 hs = measure(f.medium, type::body, head.c_str());
    dl->AddCircleFilled(ImVec2(o.x + 6, o.y + rowH * 0.5f), 4, p.relay->running() ? color::good : color::textFaint, 12);
    text(dl, ImVec2(o.x + 18, o.y + (rowH - hs.y) * 0.5f), f.medium, type::body, color::text, head.c_str());
    {
        const char* label = p.netPaused ? "Resume" : "Pause";
        const char* ic = p.netPaused ? icon::play : nullptr;
        const float bw = buttonWidth(ic, label);
        const ImVec2 at(maxX - bw, o.y);
        if (button("net.pause", at, ic, label, p.netPaused ? ButtonKind::Secondary : ButtonKind::Ghost,
                   nullptr, p.netPaused ? "Show packets as they come again" : "Hold the list still to read it; the relay keeps routing")) {
            p.netPaused = !p.netPaused;
            if (p.netPaused) p.netFrozen = p.relay->packets();
            else p.netFrozen.clear();
            scriptLine(nullptr, std::string("net: ") + (p.netPaused ? "paused" : "resumed"));
        }
        nameRect("net.pause", ImRect(at, at + ImVec2(bw, rowH)));
    }

    // Slots: All, then a chip per console (its slot, and whether it is in).
    float y = o.y + rowH + space::sm;
    const float labelW = 52;
    text(dl, ImVec2(o.x, y + 4), f.regular, type::caption, color::textFaint, "Slot");
    ImVec2 at(o.x + labelW, y);
    if (netChip("net.slot.all", at, o.x + labelW, maxX, "All", color::accent, p.netFilter.slot < 0, "Packets from and to every console"))
        p.netFilter.slot = -1;
    std::string connLine, wireLine;
    for (const rl::Connection& c : conns) {
        const bool in = c.open && c.joined;
        const std::string label = "Console " + std::to_string(c.index) +
                                  (in ? "  slot " + std::to_string(c.slot) + (c.isAuthority() ? "  \xc2\xb7  authority" : "")
                                   : c.open ? "  no slot"
                                            : "  gone");
        char ago[48];
        std::snprintf(ago, sizeof ago, "last heard from %.1f s ago", std::max(0.0, p.relay->seconds() - c.lastSeen));
        const std::string tip = "Relay connection " + std::to_string(c.index) +
                                (c.wire == rl::Wire::Raw ? " (PCDRV tcp://)" : " (SIO1)") + (in ? ", slot " + std::to_string(c.slot) : "") +
                                (in && c.isAuthority() ? ", the room's authority (psxsplash's host: its world objects go to the others)" : "") +
                                ": " +
                                std::to_string(c.framesIn) + " frames in, " + std::to_string(c.framesOut) + " out, " +
                                (c.open ? std::string(ago) : std::string("disconnected")) + ". Click to show only packets from or to it.";
        const bool on = in && p.netFilter.slot == c.slot;
        if (netChip("net.slot." + std::to_string(c.index), at, o.x + labelW, maxX, label, in ? color::good : c.open ? color::warn : color::bad, on, tip) &&
            in)
            p.netFilter.slot = on ? -1 : c.slot;
        connLine += " " + std::to_string(c.index) + ":" + (in ? std::to_string(c.slot) : std::string("-"));
        wireLine += " " + std::to_string(c.index) + ":" + rl::wireName(c.wire);
    }
    if (conns.empty()) text(dl, ImVec2(at.x + space::sm, y + 4), f.regular, type::caption, color::textFaint, "No console has connected yet");
    scriptLine("net.conns", "net: connections" + (connLine.empty() ? std::string(" none") : connLine));
    scriptLine("net.wires", "net: wires" + (wireLine.empty() ? std::string(" none") : wireLine));

    // Types, each with how many came.
    y = at.y + 24 + space::sm;
    text(dl, ImVec2(o.x, y + 4), f.regular, type::caption, color::textFaint, "Type");
    at = ImVec2(o.x + labelW, y);
    uint64_t perType[rl::kPacketTypes + 1] = {};
    for (const rl::Packet& k : all)
        if (k.type >= 1 && k.type <= rl::kPacketTypes) perType[k.type] += k.count;
    std::string typeLine;
    for (int t = 1; t <= rl::kPacketTypes; ++t) {
        const std::string name = rl::packetTypeName(uint8_t(t));
        const bool on = p.netFilter.types & (1u << t);
        if (netChip("net.type." + name, at, o.x + labelW, maxX, name + "  " + std::to_string(perType[t]), packetColor(uint8_t(t)), on,
                    on ? "Click to hide " + name + " packets" : "Click to show " + name + " packets"))
            p.netFilter.types ^= 1u << t;
        if (perType[t]) typeLine += " " + name + " " + std::to_string(perType[t]);
    }
    scriptLine("net.types", "net: types" + typeLine);

    std::vector<const rl::Packet*> shown;
    for (const rl::Packet& k : all)
        if (p.netFilter.shows(k)) shown.push_back(&k);
    y = at.y + 24 + space::sm;
    {
        const std::string count = std::to_string(shown.size()) + " of " + std::to_string(all.size()) + " shown" +
                                  (p.netPaused ? "  \xc2\xb7  paused" : "");
        const ImVec2 cs = measure(f.regular, type::caption, count.c_str());
        text(dl, ImVec2(maxX - cs.x, y), f.regular, type::caption, p.netPaused ? color::warn : color::textFaint, count.c_str());
        text(dl, ImVec2(o.x, y), f.regular, type::caption, color::textFaint,
             "Newest last. Snapshots, Pings and Pongs a console sends within a second share a row; Authority rows are hand-offs.");
        y += cs.y + space::xs;
    }
    std::string filterWords = p.netFilter.slot < 0 ? "any" : std::to_string(p.netFilter.slot);
    scriptLine("net.view", "net: shown " + std::to_string(shown.size()) + " of " + std::to_string(all.size()) + " slot " + filterWords +
                               (p.netPaused ? " paused" : ""));
    {
        // The newest few of the rows shown, for scripted checks.
        std::string last;
        for (size_t i = shown.size() > 3 ? shown.size() - 3 : 0; i < shown.size(); ++i)
            last += " | " + rl::describeType(*shown[i]) + " " + rl::describeEnd(shown[i]->from, shown[i]->conn) + " > " +
                    rl::describeTo(shown[i]->to);
        scriptLine("net.last", "net: last" + last);
        // The newest authority change among them.
        std::string handOff;
        for (const rl::Packet* k : shown)
            if (k->handOff()) handOff = " " + rl::describeType(*k) + " " + rl::describeEnd(k->from, k->conn) + " > " + rl::describeTo(k->to);
        scriptLine("net.handoff", "net: hand-off" + (handOff.empty() ? std::string(" none") : handOff));
    }

    ImGui::SetCursorScreenPos(ImVec2(o.x, y));
    ImGui::PushFont(f.regular, type::caption);
    ImGui::PushStyleColor(ImGuiCol_TableRowBg, color::field);
    ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, lerpColor(color::field, color::raised, 0.5f));
    ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, color::raised);
    const ImGuiTableFlags tf = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit |
                               ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_PadOuterX;
    if (ImGui::BeginTable("##netpackets", 6, tf, ImVec2(width, tableH))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, 70);
        ImGui::TableSetupColumn("From", ImGuiTableColumnFlags_WidthFixed, 70);
        ImGui::TableSetupColumn("To", ImGuiTableColumnFlags_WidthFixed, 130);
        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Seq", ImGuiTableColumnFlags_WidthFixed, 56);
        ImGui::TableSetupColumn("Bytes", ImGuiTableColumnFlags_WidthFixed, 64);
        ImGui::PushStyleColor(ImGuiCol_Text, color::textDim);
        ImGui::TableHeadersRow();
        ImGui::PopStyleColor();
        ImGuiListClipper clip;
        clip.Begin(int(shown.size()));
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const rl::Packet& k = *shown[size_t(i)];
                char tbuf[32];
                std::snprintf(tbuf, sizeof tbuf, "%.3f", k.time);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(color::textFaint), "%s", tbuf);
                ImGui::TableNextColumn();
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(k.from == rl::kRelaySlot ? color::textDim : color::text), "%s",
                                   rl::describeEnd(k.from, k.conn).c_str());
                ImGui::TableNextColumn();
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(color::textDim), "\xe2\x86\x92 %s", rl::describeTo(k.to).c_str());
                ImGui::TableNextColumn();
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(k.handOff() ? color::warn : packetColor(k.type)), "%s",
                                   rl::describeType(k).c_str());
                if (k.count > 1) {
                    ImGui::SameLine();
                    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(color::textFaint), "\xc3\x97%u", unsigned(k.count));
                }
                ImGui::TableNextColumn();
                if (k.count == 1 && k.type != rl::Snapshot && !k.handOff())
                    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(color::textFaint), "%u", unsigned(k.seq));
                ImGui::TableNextColumn();
                if (!k.handOff()) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(color::textFaint), "%u", unsigned(k.size));
            }
        if (!p.netPaused && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4) ImGui::SetScrollHereY(1.0f);
        ImGui::EndTable();
    }
    ImGui::PopStyleColor(3);
    ImGui::PopFont();
}

// Play's output, in the status bar's popup or docked in the Console tab
// (`docked`: the lines fill the room left above Stop and Restart). Relayed,
// Output (the focused console's lines) or Network (the relay's packets).
// The popup offers Dock, the Console tab Pop up: either moves it.
void playOutput(State& st, const editor::Document& doc, bool docked, bool inWindow) {
    State::Play& p = st.play;
    const bool network = p.relay && p.outputTab == 1;
    const int shownConsole = p.players >= 2 && p.focus < p.players ? p.focus : 0;
    const bool running = p.cons[0].emu.running();
    const float footH = size::field + 6 + ImGui::GetStyle().ItemSpacing.y;
    if (p.relay) {
        const ImVec2 c = ImGui::GetCursorScreenPos();
        ImVec2 at = c;
        const float maxX = c.x + ImGui::GetContentRegionAvail().x;
        if (netChip("play.tab.output", at, c.x, maxX, "Output of console " + std::to_string(shownConsole + 1), color::accent, !network,
                    "What the console with the keyboard printed; click a console in the Game view to read another"))
            p.outputTab = 0;
        if (netChip("play.tab.network", at, c.x, maxX, "Network", color::accent, network, "Every packet the relay routed between the consoles"))
            p.outputTab = 1;
        ImGui::SetCursorScreenPos(ImVec2(c.x, at.y + 24 + space::sm));
        scriptLine("play.tab", std::string("play: output tab ") + (network ? "network" : "output"));
    }
    if (network) networkView(st, docked ? -footH : 340);
    else {
        State::Play::Console& c = p.cons[size_t(shownConsole)];
        outputLog(st, "play", c.emu.output(), c.emu.lineCount(), c.log, docked ? -footH : 360);
    }
    const ImVec2 c = ImGui::GetCursorScreenPos();
    if (running) {
        float ws = 0;
        if (button("stopplay", c, icon::square, "Stop", ButtonKind::Secondary, &ws)) stopPlay(p);
        else if (button("restartplay", ImVec2(c.x + ws + space::sm, c.y), icon::restart, "Restart", ButtonKind::Secondary, nullptr,
                        "Stop, rebuild and run again (Ctrl+Shift+F5)"))
            restartPlay(st, doc);
    }
    // Out in its own window the header's Attach brings it back (drawPanelWindow).
    if (!inWindow) {
        const char* moveLabel = docked ? "Pop up" : "Dock";
        const float mw = buttonWidth(icon::panelTop, moveLabel);
        const ImVec2 mp(c.x + ImGui::GetContentRegionAvail().x - mw, c.y);
        if (button(docked ? "play.popup" : "play.dock", mp, icon::panelTop, moveLabel, ButtonKind::Ghost, nullptr,
                   docked ? "Show the output in a popup off the status bar again, as it was"
                          : "Keep the output on screen in a Console tab beside the Project panel")) {
            setConsoleDocked(st, !docked);
            if (docked) p.openOutput = true;
        }
        nameRect(docked ? "play.popup" : "play.dock", ImRect(mp, mp + ImVec2(mw, size::field + 6)));
        // Beside it: out to a window of its own (#345).
        const float dw = buttonWidth(icon::appWindow, "Own window");
        const ImVec2 dp(mp.x - space::sm - dw, c.y);
        if (button("play.detach", dp, icon::appWindow, "Own window", ButtonKind::Ghost, nullptr,
                   "Show the output in a window of its own, outside the editor's; closing that window brings it back"))
            setPanelDetached(st, editor::DetachPanel::Console, true);
        nameRect("play.detach", ImRect(dp, dp + ImVec2(dw, size::field + 6)));
    }
    ImGui::Dummy(ImVec2(1, size::field + 6));
}

// Status bar entry for Play: building, running (click for its output), how
// it ended, or why it did not start.
float playStatus(ImDrawList* dl, ImRect bar, float x, float maxX, State& st, const editor::Document& doc) {
    State::Play& p = st.play;
    Fonts& f = fonts();
    std::string label;
    ImU32 tone = color::textDim, dot = 0;
    if (p.build.valid()) {
        label = "Building for Play";
    } else if (p.cons[0].emu.running()) {
        label = p.players >= 2 ? "pcsx-redux running, " + std::to_string(p.players) + " linked consoles" +
                                     (p.relayed ? " via the relay" : "")
                               : "pcsx-redux running";
        dot = color::good;
    } else if (!p.message.empty()) {
        label = p.message;
        tone = color::bad;
    } else if (p.cons[0].emu.exitCode()) {
        int c = *p.cons[0].emu.exitCode();
        label = c ? "pcsx-redux exited with code " + std::to_string(c) : "pcsx-redux closed";
        tone = c ? color::bad : color::textFaint;
    } else {
        return x;
    }
    float pad = dot ? 22 : 10;
    const std::string whole = label;
    label = cutTo(f.medium, type::caption, label, std::max(60.0f, maxX - x - pad - 10));
    ImVec2 ls = measure(f.medium, type::caption, label.c_str());
    ImRect r(ImVec2(x, bar.Min.y + 5), ImVec2(x + pad + ls.x + 10, bar.Max.y - 5));
    const bool hasOutput = !p.cons[0].emu.output().empty() || p.relay;
    Hit h = interact("playstatus", r);
    nameRect("playstatus", r);
    if (label != whole) tooltip(whole.c_str());
    scriptLine("playstatus", "playstatus: " + whole);
    const bool ownWindow = p.tools.consoleWindow.detached;
    if (hasOutput || p.tools.consoleDocked || ownWindow) {
        dl->AddRectFilled(r.Min, r.Max, lerpColor(color::raised, color::hover, h.hover), radius::pill);
        // Docked, the click brings the Console tab to the front instead; out
        // in its own window, that window.
        if (h.clicked && ownWindow) st.raisePanel[size_t(editor::DetachPanel::Console)] = true;
        else if (h.clicked && p.tools.consoleDocked) st.bottomTab = State::BottomTab::Console;
        else if (h.clicked || (p.openOutput && hasOutput)) ImGui::OpenPopup("##playoutput");
    }
    p.openOutput = false;
    if (dot) dl->AddCircleFilled(ImVec2(r.Min.x + 12, r.GetCenter().y), 3.5f, dot, 12);
    text(dl, ImVec2(r.Min.x + pad, bar.Min.y + (size::statusBar - ls.y) * 0.5f), f.medium, type::caption, tone, label.c_str());

    const bool network = p.relay && p.outputTab == 1;
    const float popupW = network ? 900.0f : 720.0f;
    if (p.tools.consoleDocked || ownWindow) return r.Max.x + space::md;  // the Console tab or its window shows it
    // Kept inside the window: the status entry sits well right of the middle.
    const float popupX = std::max(space::sm, std::min(r.Min.x, ImGui::GetIO().DisplaySize.x - popupW - space::sm));
    ImGui::SetNextWindowPos(ImVec2(popupX, r.Min.y - space::xs), ImGuiCond_Always, ImVec2(0, 1));
    ImGui::SetNextWindowSize(ImVec2(popupW, 0));
    pushPopupStyle();
    const bool open = ImGui::BeginPopup("##playoutput", ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    if (!open) return r.Max.x + space::md;
    playOutput(st, doc, false);
    if (p.tools.consoleDocked || p.tools.consoleWindow.detached) ImGui::CloseCurrentPopup();  // Dock or Own window was clicked
    ImGui::EndPopup();
    return r.Max.x + space::md;
}

// The Console tab (#345): Play's output docked at the bottom of the middle
// panel like the Frame tab, so it stays on screen beside the Scene, UI or
// script tab and the Game view. consoleDock takes the bottom of `area` (the
// bar above it drags its height) and returns what is left above.
ImRect consoleDock(State& st, ImRect area) {
    const float g = size::gutter, lo = 160;
    const float hi = std::max(lo, area.GetHeight() - 160);
    st.consoleHeight = std::clamp(st.consoleHeight, lo, hi);
    const ImRect bar(ImVec2(area.Min.x, area.Max.y - st.consoleHeight - g), ImVec2(area.Max.x, area.Max.y - st.consoleHeight));
    ImGui::SetCursorScreenPos(bar.Min);
    ImGui::InvisibleButton("##consolesplit", ImMax(bar.GetSize(), ImVec2(1, 1)));
    nameRect("console.split", bar);
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    if (ImGui::IsItemActive()) st.consoleHeight = std::clamp(st.consoleHeight - ImGui::GetIO().MouseDelta.y, lo, hi);
    st.consoleRect = ImRect(ImVec2(area.Min.x, area.Max.y - st.consoleHeight), area.Max);
    return ImRect(area.Min, ImVec2(area.Max.x, bar.Min.y));
}

void consoleTab(State& st, ImDrawList* dl, const editor::Document& doc, float tabsW) {
    State::Play& p = st.play;
    const ImRect r = st.consoleRect;
    constexpr float headerH = 46, pad = 10;
    dl->AddRectFilled(r.Min, r.Max, color::panel, radius::window);
    dl->AddRect(r.Min, r.Max, color::border, radius::window);
    const ImRect head(r.Min, ImVec2(r.Max.x, r.Min.y + headerH));
    dl->AddLine(ImVec2(head.Min.x, head.Max.y - 0.5f), ImVec2(head.Max.x, head.Max.y - 0.5f), color::border);
    dockTabs(st, dl, ImRect(head.Min, ImVec2(head.Min.x + tabsW, head.Max.y)));
    nameRect("console.panel", r);
    const ImRect body(ImVec2(r.Min.x + pad, head.Max.y + pad), ImVec2(r.Max.x - pad, r.Max.y - pad));
    const bool hasOutput = !p.cons[0].emu.output().empty() || p.relay;
    if (!hasOutput) {
        Fonts& f = fonts();
        const float cy = head.GetCenter().y;
        text(dl, ImVec2(head.Min.x + tabsW + space::md, cy - 8), f.medium, type::label, color::textDim,
             p.build.valid() ? "Building for Play..." : "Nothing printed yet: Play (F5) prints here.");
        const char* label = "Pop up";
        const float mw = buttonWidth(icon::panelTop, label);
        const ImVec2 mp(head.Max.x - space::md - mw, cy - (size::field + 6) / 2);
        if (button("play.popup", mp, icon::panelTop, label, ButtonKind::Ghost, nullptr,
                   "Show the output in a popup off the status bar again, as it was"))
            setConsoleDocked(st, false);
        nameRect("play.popup", ImRect(mp, mp + ImVec2(mw, size::field + 6)));
        const float dw = buttonWidth(icon::appWindow, "Own window");
        const ImVec2 dp(mp.x - space::sm - dw, mp.y);
        if (button("play.detach", dp, icon::appWindow, "Own window", ButtonKind::Ghost, nullptr,
                   "Show the output in a window of its own, outside the editor's; closing that window brings it back"))
            setPanelDetached(st, editor::DetachPanel::Console, true);
        nameRect("play.detach", ImRect(dp, dp + ImVec2(dw, size::field + 6)));
        scriptLine("console.dock", "console: docked, empty");
        return;
    }
    ImGui::SetCursorScreenPos(body.Min);
    ImGui::BeginChild("##consoletab", body.GetSize(), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                                                               ImGuiWindowFlags_NoBackground);
    playOutput(st, doc, true);
    ImGui::EndChild();
    scriptLine("console.dock", "console: docked");
}

}  // namespace mainscreen
