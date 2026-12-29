#include "main_screen/inspector/sections/sections.h"

namespace mainscreen {

namespace {

// The console the inspector shows: the one with the keyboard when several are linked.
int liveConsole(const State::Play& p) { return p.players >= 2 ? p.focus : 0; }

std::filesystem::path liveDir(int console) { return editor::consoleDir(playDir(), console); }

}  // namespace

void pollLive(State& st) {
    State::Play& p = st.play;
    State::Play::Live& live = p.live;
    if (!live.want) return;
    const uint64_t now = SDL_GetTicks();
    if (!p.cons[size_t(live.console)].emu.running() || now - live.wantedAt > 500) {
        editor::writeLiveWant(liveDir(live.console), std::nullopt);
        live = {};
        return;
    }
    editor::sendLiveChange(liveDir(live.console), *live.want, &live.change);
    if (now - live.readAt < 50) return;
    live.readAt = now;
    editor::LiveState s;
    if (editor::readLiveState(liveDir(live.console), &s)) live.state = std::move(s);
}

// In the game: where the object is while Play runs, moving with it, and a
// change to it there. Nothing here is saved in the scene but by its button.
void inGameSection(ObjectInspector& cx) {
    State& st = cx.st;
    State::Play& p = st.play;
    State::Play::Live& live = p.live;
    editor::Document& doc = cx.doc;
    const splash::Object* o = cx.o;
    const int console = liveConsole(p);
    // The scene Play started from, still open: the game's objects are its own.
    if (!p.cons[size_t(console)].emu.running() || p.captureScript.empty() || doc.loadId() != p.peakScene) return;
    if (live.path != cx.path || live.revision != doc.revision()) {
        live.path = cx.path;
        live.revision = doc.revision();
        live.forObject = editor::liveWantFor(doc.scene(), o);
    }
    const std::optional<editor::LiveWant> want = live.forObject;
    if (!want) return;
    const uint64_t now = SDL_GetTicks();
    if (!live.want || !(*live.want == *want) || live.console != console) {
        if (live.want && live.console != console) editor::writeLiveWant(liveDir(live.console), std::nullopt);
        live = {.path = live.path, .revision = live.revision, .forObject = live.forObject};
        live.console = console;
        // Not written while the game has the file open (Windows): again next frame.
        if (editor::writeLiveWant(liveDir(console), want)) live.want = want;
    }
    live.wantedAt = now;

    float& y = cx.y;
    const float x0 = cx.x0, x1 = cx.x1;
    cx.top = y;
    const bool open = section("s_ingame", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::gamepad, color::good,
                              "In the game", true, true, false);
    nameRect("obj.s_ingame", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)));
    cx.fold(open);
    y += 34 + space::xs;
    const editor::LiveState& s = live.state;
    const float gte = doc.scene().settings.gteScaling;
    const bool answered = live.want && s.wanted == want->line(),
               here = answered && s.error.empty() && s.scene == p.reloadIndex;
    std::string says, line;
    std::optional<splash::Vec3> keep;  // a world position the button puts in the scene
    if (!answered)
        says = p.paused ? "Waiting for the game." : "Waiting for the game...";
    else if (!s.error.empty())
        says = "The game does not say: this psxsplash build is older than the editor, or still starting.";
    else if (s.scene != p.reloadIndex)
        says = "The game is in another scene.";
    else if (o->player && !s.player)
        says = "No scene is running yet.";
    else if (!o->player && !s.object)
        says = "Not in the running scene.";
    if (here && o->player && s.player) {
        splash::Vec3 at = editor::livePosition(*s.player, gte);
        at.y -= o->player->playerHeight;  // the engine keeps the eye, the scene the feet
        vec3Field("livepos", cx.row("llivepos", "Position", "Where the player stands now, in metres in the world."),
                  fmtFixed(at.x).c_str(), fmtFixed(at.y).c_str(), fmtFixed(at.z).c_str());
        // A little above the floor: the export looks for it from here down.
        keep = splash::Vec3{at.x, at.y + 0.05f, at.z};
        line = "live: player " + fmtFixed(at.x) + " " + fmtFixed(at.y) + " " + fmtFixed(at.z);
    } else if (here && s.object) {
        const editor::LiveObject& lo = *s.object;
        // A change shows at once; the game's own answer comes a moment later.
        std::array<int32_t, 3> raw = lo.position;
        if (now >= live.heldUntil) live.held = {};
        for (size_t i = 0; i < 3; i++) raw[i] = live.held[i].value_or(raw[i]);
        splash::Vec3 at = editor::livePosition(raw, gte);
        float v[3] = {at.x, at.y, at.z};
        const ImRect pr =
            cx.row("llivepos", "Position",
                   "Where the object is now, in metres in the world. A change moves it in the game only.");
        for (int i = 0; i < 3; i++) {
            const float w = (pr.GetWidth() - space::xs * 2) / 3, left = pr.Min.x + float(i) * (w + space::xs);
            nameRect(std::string("obj.livepos.") + "xyz"[i],
                     ImRect(ImVec2(left, pr.Min.y), ImVec2(left + w, pr.Max.y)));
        }
        const FieldEdit fe = vec3Field("livepos", pr, fmtFixed(at.x).c_str(), fmtFixed(at.y).c_str(),
                                       fmtFixed(at.z).c_str(), nullptr, v);
        if (fe.changed) {
            at = {v[0], v[1], v[2]};
            const size_t axis = size_t(std::clamp(fe.index, 0, 2));
            live.held[axis] = editor::livePositionRaw(at, gte)[axis];
            live.heldUntil = now + 400;
            live.change.position[axis] = live.held[axis];
        }
        const splash::Vec3 e = eulerDegrees(editor::liveRotation(lo.rotation));
        vec3Field("liverot", cx.row("lliverot", "Rotation", "Which way it is turned now, in degrees in the world."),
                  fmtShort(e.x).c_str(), fmtShort(e.y).c_str(), fmtShort(e.z).c_str());
        const ImRect ar = cx.row("lliveactive", "Active",
                                 "Whether the object is on in the game now. Its onEnable and onDisable do not run when "
                                 "it is switched here.");
        const ImRect sw(ImVec2(ar.Min.x, ar.GetCenter().y - 8), ImVec2(ar.Min.x + 30, ar.GetCenter().y + 8));
        nameRect("obj.liveactive", sw);
        if (toggle("liveactive", sw, lo.active())) {
            live.change.mask = editor::kLiveActive;
            live.change.flags = lo.active() ? 0 : editor::kLiveActive;
        }
        keep = at;
        line = "live: " + o->name + " " + fmtFixed(at.x) + " " + fmtFixed(at.y) + " " + fmtFixed(at.z) +
               (lo.active() ? " active" : " off");
    }
    if (!says.empty()) {
        namedCaption(cx.dl, cx.f, x0, x1, y, "obj.livesays", says, color::textDim);
        line = "live: " + says;
    }
    if (keep) {
        const ImVec2 at(x0 + space::sm, y + space::xs);
        const char* label = o->player ? "Start the player here" : "Copy position to the scene";
        const float bw = buttonWidth(icon::copy, label);
        nameRect("obj.livekeep", ImRect(at, at + ImVec2(bw, size::field + 6)));
        if (button("livekeep", at, icon::copy, label, ButtonKind::Secondary, nullptr,
                   o->player ? "Moves the player's start there in the scene, onto the floor below. The game then "
                               "reloads the scene, as after any edit."
                             : "Puts the object there in the scene too. The game then reloads the scene with it, as "
                               "after any edit.")) {
            for (const splash::FlatObject& fo : splash::flatten(doc.scene())) {
                if (fo.object != o) continue;
                const splash::Object* parent = doc.parent(cx.path);
                std::optional<splash::Mat34> toWorld;
                if (parent)
                    for (const splash::FlatObject& pf : splash::flatten(doc.scene()))
                        if (pf.object == parent) toWorld = pf.localToWorld;
                const splash::Vec3 local =
                    o->transform.position + worldToParentDelta(toWorld ? &*toWorld : nullptr, *keep - fo.worldPosition);
                doc.edit(cx.path, [local](splash::Object& ob) { ob.transform.position = local; });
                doc.endMerge();
                p.gameFocus = false;  // the scene is being edited: Ctrl+S and Ctrl+Z are the editor's
                break;
            }
        }
        y += size::field + 6 + space::xs + space::sm;
    }
    cx.sectionEnd(cx.top);
    scriptLine("live", line);
}

}  // namespace mainscreen
