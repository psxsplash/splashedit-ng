#include "main_screen/main_screen_internal.h"

namespace mainscreen {

namespace {

using Consoles = State::Play::Consoles;

Consoles::Terminal* terminalOf(Consoles& c, int id) {
    for (const auto& t : c.terminals)
        if (t->id == id) return t.get();
    return nullptr;
}

// A row of the stack: its name, whether it runs, and whether it can go.
struct Row {
    int id;
    std::string label, name;  // name: the scripted control's
    bool running = false, trash = false, unread = false;
};

std::vector<Row> stackRows(State& st) {
    State::Play& p = st.play;
    Consoles& c = p.consoles;
    std::vector<Row> rows;
    auto unread = [&](int id, uint64_t total) {
        uint64_t& seen = c.seen[id];
        if (c.selected == id || total < seen) seen = total;
        return total > seen;
    };
    uint64_t printed = 0;
    for (const State::Play::Console& k : p.cons) printed += k.emu.lineCount();
    rows.push_back({Consoles::kPlay, "Play", "play", p.cons[0].emu.running(), false, unread(Consoles::kPlay, printed)});
    const uint64_t hw = p.hw.lineCount();
    if (hw > c.hwGone || p.hw.active())
        rows.push_back(
            {Consoles::kHardware, "Hardware", "hw", p.hw.active(), !p.hw.active(), unread(Consoles::kHardware, hw)});
    if (c.buildTotal > c.buildGone)
        rows.push_back({Consoles::kBuild, "Build", "build", p.build.valid() || p.hwBuild.valid() || p.disc.valid(),
                        true, unread(Consoles::kBuild, c.buildTotal)});
    for (const auto& t : c.terminals)
        rows.push_back({t->id, "Terminal " + std::to_string(t->id - Consoles::kTerminals + 1),
                        "term" + std::to_string(t->id - Consoles::kTerminals + 1), t->shell.running(), true,
                        unread(t->id, t->shell.lineCount())});
    if (std::none_of(rows.begin(), rows.end(), [&](const Row& r) { return r.id == c.selected; }))
        c.selected = Consoles::kPlay;
    return rows;
}

void removeConsole(State& st, int id) {
    State::Play& p = st.play;
    Consoles& c = p.consoles;
    if (id == Consoles::kHardware)
        p.hwLog.clearedAt = c.hwGone = p.hw.lineCount();
    else if (id == Consoles::kBuild)
        c.buildLog.clearedAt = c.buildGone = c.buildTotal;
    else
        std::erase_if(c.terminals, [&](const auto& t) { return t->id == id; });
    c.seen.erase(id);
    if (c.selected == id) c.selected = c.terminals.empty() ? Consoles::kPlay : c.terminals.back()->id;
}

void addTerminal(State& st, const editor::Document& doc) {
    Consoles& c = st.play.consoles;
    auto t = std::make_unique<Consoles::Terminal>();
    t->id = Consoles::kTerminals;
    while (terminalOf(c, t->id)) t->id++;
    std::string error;
    const std::string dir = utf8(doc.projectRoot());
    if (!t->shell.startShell(dir, &error))
        t->shell.note("Cannot start a shell: " + error);
    else if (!dir.empty())
        t->shell.note("In " + dir);
    t->focus = true;
    c.selected = t->id;
    c.terminals.push_back(std::move(t));
}

// Up and Down in the command field: the commands typed before.
int recall(ImGuiInputTextCallbackData* data) {
    auto& t = *static_cast<Consoles::Terminal*>(data->UserData);
    const int n = int(t.history.size());
    const int at = std::clamp(t.recalled + (data->EventKey == ImGuiKey_UpArrow ? -1 : 1), 0, n);
    if (at == t.recalled) return 0;
    t.recalled = at;
    data->DeleteChars(0, data->BufTextLen);
    if (at < n) data->InsertChars(0, t.history[size_t(at)].c_str());
    return 0;
}

void terminalPane(State& st, Consoles::Terminal& t, float footH) {
    const std::string who = "term" + std::to_string(t.id - Consoles::kTerminals + 1);
    const float rowH = size::field + 6;
    outputLog(st, who.c_str(), t.shell.output(), t.shell.lineCount(), t.log, -(footH + rowH + space::sm * 2));
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    if (!t.shell.running()) {
        text(dl, ImVec2(at.x, at.y + (rowH - type::body) * 0.5f), f.regular, type::body, color::textFaint,
             t.shell.exitCode() ? ("The shell ended with code " + std::to_string(*t.shell.exitCode())).c_str()
                                : "The shell is not running");
        ImGui::Dummy(ImVec2(width, rowH));
        return;
    }
    // What the last command left on an unfinished line (a question) goes before the field.
    std::string prompt = t.shell.partial();
    if (prompt.size() > 200) {
        size_t end = 200;
        while (end > 0 && (static_cast<unsigned char>(prompt[end]) & 0xC0) == 0x80) end--;
        prompt.resize(end);
    }
    while (!prompt.empty() && prompt.back() == ' ') prompt.pop_back();
    prompt = prompt.empty() ? ">" : cutTo(f.regular, type::body, prompt, width * 0.5f);
    const float pw = measure(f.regular, type::body, prompt.c_str()).x;
    text(dl, ImVec2(at.x, at.y + (rowH - type::body) * 0.5f), f.regular, type::body, color::textDim, prompt.c_str());
    ImGui::SetCursorScreenPos(ImVec2(at.x + pw + space::sm, at.y));
    ImGui::PushFont(f.regular, type::body);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, color::field);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(space::sm, (rowH - type::body) * 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, radius::field);
    ImGui::SetNextItemWidth(width - pw - space::sm);
    if (t.focus) ImGui::SetKeyboardFocusHere();
    t.focus = false;
    char buf[1024];
    std::snprintf(buf, sizeof buf, "%s", t.typed.c_str());
    const bool enter = ImGui::InputTextWithHint(
        ("##" + who + "in").c_str(), "Type a command, Enter runs it", buf, sizeof buf,
        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory, recall, &t);
    st.play.consoles.typing = ImGui::IsItemActive();
    nameRect(who + ".input", ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
    t.typed = buf;
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    ImGui::PopFont();
    if (!enter) return;
    t.shell.note("> " + t.typed);
    if (!t.shell.write(t.typed + "\n")) t.shell.note("Cannot send it: the shell takes no input");
    if (!t.typed.empty() && (t.history.empty() || t.history.back() != t.typed)) t.history.push_back(t.typed);
    t.recalled = int(t.history.size());
    t.typed.clear();
    t.focus = true;
}

}  // namespace

// Pop up or Dock, and Own window, at the right of the row at `c`.
void consoleMoveButtons(State& st, ImVec2 c, bool docked) {
    State::Play& p = st.play;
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

void logBuild(State& st, const std::string& what, size_t scenes, const splash::ExportResult& r) {
    Consoles& c = st.play.consoles;
    auto line = [&](const std::string& s) {
        c.build.push_back(s);
        c.buildTotal++;
        if (c.build.size() > 400) c.build.pop_front();
    };
    const std::time_t now = std::time(nullptr);
    char at[16] = "";
    if (const std::tm* t = std::localtime(&now)) std::strftime(at, sizeof at, "%H:%M:%S", t);
    line(std::string(at) + " " + what + ", " + std::to_string(scenes) + (scenes == 1 ? " scene: " : " scenes: ") +
         (r.ok() ? "done" : "failed") + ", " + std::to_string(r.warnings.size()) +
         (r.warnings.size() == 1 ? " warning" : " warnings"));
    for (const std::string& m : r.warnings) line("warning: " + m);
    for (const std::string& m : r.errors) line("error: " + m);
    if (!r.ok()) c.selected = Consoles::kBuild;
}

void pollConsoles(State& st) {
    State::Play& p = st.play;
    Consoles& c = p.consoles;
    for (const auto& t : c.terminals) t->shell.poll();
    // What starts comes to the front.
    const bool play = p.cons[0].emu.running(), hw = p.hw.active();
    if (play && !c.playWas) c.selected = Consoles::kPlay;
    if (hw && !c.hwWas) c.selected = Consoles::kHardware;
    c.playWas = play;
    c.hwWas = hw;
}

// The Console panel (#416): the selected console, and at the right the stack
// of them, Play first, with + for a terminal and a trash can on what is spent.
void consoleStack(State& st, const editor::Document& doc, bool inWindow) {
    State::Play& p = st.play;
    Consoles& c = p.consoles;
    c.typing = false;
    const std::vector<Row> rows = stackRows(st);
    const ImVec2 o = ImGui::GetCursorScreenPos(), room = ImGui::GetContentRegionAvail();
    const float listW = std::clamp(room.x * 0.2f, 130.0f, 190.0f), rowH = size::field + 4;
    const ImRect list(ImVec2(o.x + room.x - listW, o.y), o + room);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Fonts& f = fonts();

    ImGui::SetCursorScreenPos(list.Min);
    ImGui::BeginChild("##consolelist", list.GetSize(), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    ImDrawList* ldl = ImGui::GetWindowDrawList();
    const ImVec2 lo = ImGui::GetCursorScreenPos();
    const float lw = ImGui::GetContentRegionAvail().x;
    int gone = 0;
    std::string line;
    for (size_t i = 0; i < rows.size(); i++) {
        const Row& w = rows[i];
        const ImRect r(ImVec2(lo.x + space::sm, lo.y + float(i) * rowH),
                       ImVec2(lo.x + lw, lo.y + float(i + 1) * rowH - 2));
        const ImRect bin(ImVec2(r.Max.x - rowH + 2, r.Min.y), r.Max);
        const std::string name = "console." + w.name;
        const Hit h = interact(name.c_str(), w.trash ? ImRect(r.Min, ImVec2(bin.Min.x, r.Max.y)) : r);
        nameRect(name, r);
        const bool on = c.selected == w.id;
        if (on || h.hover > 0)
            ldl->AddRectFilled(r.Min, r.Max, on ? color::active : lerpColor(color::panel, color::hover, h.hover),
                               radius::field);
        ldl->AddCircleFilled(ImVec2(r.Min.x + 12, r.GetCenter().y), 3.5f,
                             w.running  ? color::good
                             : w.unread ? color::accent
                                        : color::borderStrong,
                             12);
        const std::string shown = cutTo(f.medium, type::caption, w.label, bin.Min.x - r.Min.x - 26);
        text(ldl,
             ImVec2(r.Min.x + 22, r.Min.y + (r.GetHeight() - measure(f.medium, type::caption, shown.c_str()).y) * 0.5f),
             f.medium, type::caption, on || w.unread ? color::text : color::textDim, shown.c_str());
        if (w.trash) {
            if (iconButton((name + ".trash").c_str(), bin, icon::trash, false,
                           w.id < Consoles::kTerminals
                               ? "Remove this console. It comes back when something prints there."
                           : w.running ? "Stop this terminal and what it runs, and remove it"
                                       : "Remove this terminal"))
                gone = w.id;
            nameRect(name + ".trash", bin);
        }
        if (h.clicked) {
            c.selected = w.id;
            if (Consoles::Terminal* t = terminalOf(c, w.id)) t->focus = true;
        }
        line += " " + w.name + (w.running ? "+" : "") + (w.unread ? "*" : "");
    }
    const ImVec2 plus(lo.x + space::sm, lo.y + float(rows.size()) * rowH + space::xs);
    if (button("console.new", plus, icon::plus, "Terminal", ButtonKind::Ghost, nullptr,
               "Open a command shell in the project's folder. It runs commands line by line; programs that take over "
               "the whole "
               "terminal do not work in it."))
        addTerminal(st, doc);
    const float bw = buttonWidth(icon::plus, "Terminal");
    nameRect("console.new", ImRect(plus, plus + ImVec2(bw, size::field + 6)));
    ImGui::SetCursorScreenPos(ImVec2(lo.x, plus.y + size::field + 6));
    ImGui::Dummy(ImVec2(1, 1));
    ImGui::EndChild();
    if (gone) removeConsole(st, gone);
    std::string selected = "play";
    for (const Row& w : rows)
        if (w.id == c.selected) selected = w.name;
    scriptLine("console.stack", "console: stack" + line + ", shows " + selected);
    dl->AddLine(ImVec2(list.Min.x, list.Min.y), ImVec2(list.Min.x, list.Max.y), color::border);

    ImGui::SetCursorScreenPos(o);
    ImGui::BeginChild(
        "##consolepane", ImVec2(room.x - listW - space::sm, room.y), ImGuiChildFlags_None,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
    const float footH = size::field + 6 + ImGui::GetStyle().ItemSpacing.y;
    bool footed = false;
    if (c.selected == Consoles::kPlay && (!p.cons[0].emu.output().empty() || p.relay)) {
        playOutput(st, doc, true, inWindow);
        footed = true;
    } else if (c.selected == Consoles::kPlay) {
        text(ImGui::GetWindowDrawList(), o + ImVec2(space::sm, space::sm), f.medium, type::label, color::textDim,
             p.build.valid() ? "Building for Play..." : "Nothing printed yet: Play (F5) prints here.");
    } else if (c.selected == Consoles::kHardware) {
        uint64_t total = 0;
        const std::deque<std::string> lines = p.hw.lines(&total);
        outputLog(st, "hw", lines, total, p.hwLog, -footH);
    } else if (c.selected == Consoles::kBuild) {
        outputLog(st, "build", c.build, c.buildTotal, c.buildLog, -footH);
    } else if (Consoles::Terminal* t = terminalOf(c, c.selected)) {
        terminalPane(st, *t, inWindow ? 0 : footH);
    }
    if (!footed) {
        const ImVec2 at(o.x, o.y + room.y - size::field - 6);
        ImGui::SetCursorScreenPos(at);
        if (c.selected == Consoles::kHardware && p.hw.active() &&
            button("stophw", at, icon::square, "Stop", ButtonKind::Secondary))
            p.hw.stop();
        if (!inWindow) consoleMoveButtons(st, at, true);
        ImGui::SetCursorScreenPos(at);
        ImGui::Dummy(ImVec2(1, size::field + 6));
    }
    ImGui::EndChild();
}

}  // namespace mainscreen
