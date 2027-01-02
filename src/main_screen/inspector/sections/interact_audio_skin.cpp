#include "main_screen/inspector/sections/sections.h"
#include "reverb.hh"
#include "spu_voice.hh"
#include "ui/sound_preview.hh"

namespace mainscreen {

void interactableSection(ObjectInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& path = cx.path;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& sectionEnd = cx.sectionEnd;
    std::string& interactLine = *cx.interactLine;
    auto& toggleRow = cx.toggleRow;
    auto& dimFrom = cx.dimFrom;
    auto& compSection = cx.compSection;
    auto& number = cx.number;
    if (o->interactable) {
        const splash::InteractableComponent& in = *o->interactable;
        top = y;
        compSection("s_interact", editor::ComponentKind::Interactable);
        {
            const ImRect sr =
                row("lishape", "Shape",
                    "Sphere measures the radius from the middle of the object. Box measures it from the sides of the "
                    "mesh, for a long counter or a wide door.");
            nameRect("obj.ishape", sr);
            const int pick =
                dropdownMenu("ishape", sr, nullptr, in.box ? "Box" : "Sphere", {"Sphere", "Box"}, in.box ? 1 : 0);
            if (pick >= 0) doc.edit(path, [pick](splash::Object& ob) { ob.interactable->box = pick == 1; });
        }
        number("iradius", "Radius",
               in.box ? "How close to the object's sides the player has to be." : "How close the player has to be.",
               in.radius, "m", "iradius", 0, 1000, [](splash::Object& ob, float v) { ob.interactable->radius = v; });
        {
            // Menu order: face buttons, shoulders, Start/Select, d-pad, sticks.
            // Values are psyqo's pad bits (AdvancedPad::Button), what psxsplash tests.
            static const int bits[16] = {14, 13, 15, 12, 10, 11, 8, 9, 3, 0, 4, 6, 7, 5, 1, 2};
            static const char* const names[16] = {"Cross", "Circle", "Square", "Triangle", "L1",   "R1",    "L2", "R2",
                                                  "Start", "Select", "Up",     "Down",     "Left", "Right", "L3", "R3"};
            int cur = -1;
            for (int i = 0; i < 16; i++)
                if (bits[i] == in.button) cur = i;
            const ImRect br = row("libutton", "Button",
                                  "The pad button that uses the object. A script can change it for every object with "
                                  "Player.SetAction(PlayerAction.Interact, ...).");
            nameRect("obj.ibutton", br);
            int pick = dropdownMenu("ibutton", br, nullptr, cur >= 0 ? names[cur] : "None",
                                    std::vector<const char*>(names, names + 16), cur);
            if (pick >= 0) doc.edit(path, [&](splash::Object& ob) { ob.interactable->button = bits[pick]; });
        }
        toggleRow("irepeat", "Repeatable", "On, it can be used again after the cooldown. Off, it works once.",
                  in.repeatable,
                  [](splash::Object& ob) { ob.interactable->repeatable = !ob.interactable->repeatable; });
        const float coolTop = y;
        number("icooldown", "Cooldown",
               in.repeatable ? "Wait before it can be used again. The console runs 60 frames a second (50 on PAL)."
                             : "Not used: turn on Repeatable first. Wait before it can be used again, in frames.",
               float(in.cooldownFrames), "frames", "icooldown", 0, 65535, [](splash::Object& ob, float v) {
                   ob.interactable->cooldownFrames = static_cast<uint16_t>(std::lround(v));
               });
        if (!in.repeatable) dimFrom(coolTop);
        toggleRow("iprompt", "Show prompt", "Shows a UI canvas while the player is close enough to use it.",
                  in.showPrompt,
                  [](splash::Object& ob) { ob.interactable->showPrompt = !ob.interactable->showPrompt; });
        {
            const float promptTop = y;
            std::vector<const char*> items{"None"};
            int cur = in.promptCanvas.empty() ? 0 : -1;
            for (const splash::UICanvas& c : doc.scene().canvases) {
                if (c.name == in.promptCanvas) cur = int(items.size());
                items.push_back(c.name.c_str());
            }
            std::string shown = in.promptCanvas.empty() ? std::string("None")
                                : cur < 0               ? in.promptCanvas + "  (no such canvas)"
                                                        : in.promptCanvas;
            const ImRect cr =
                row("licanvas", "Prompt",
                    in.showPrompt ? "The UI canvas shown as the prompt. Its name has to fit in 15 characters."
                                  : "Not used: turn on Show prompt first. The UI canvas shown as the prompt.");
            nameRect("obj.icanvas", cr);
            int pick = dropdownMenu("icanvas", cr, nullptr, shown.c_str(), items, cur);
            if (pick >= 0) {
                std::string name = pick == 0 ? std::string() : std::string(items[size_t(pick)]);
                doc.edit(path, [name](splash::Object& ob) { ob.interactable->promptCanvas = name; });
            }
            if (in.promptCanvas.size() > 15) {
                const std::string t = "Only 15 characters of the canvas name are kept, so the console will not find '" +
                                      in.promptCanvas + "'. Rename the canvas.";
                const float tx = x0 + space::sm, w = x1 - space::sm - tx;
                dl->AddText(f.regular, type::caption, ImVec2(tx, y), color::warn, t.c_str(), nullptr, w);
                y += f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, t.c_str()).y + space::sm;
            }
            if (!in.showPrompt) dimFrom(promptTop);
        }
        ImRect fv = row("lifacing", "Require facing", "The player has to be looking toward the object to use it.");
        if (toggle("ifacing",
                   ImRect(ImVec2(fv.Min.x, fv.GetCenter().y - 8), ImVec2(fv.Min.x + 30, fv.GetCenter().y + 8)),
                   in.lineOfSight))
            doc.edit(path, [](splash::Object& ob) { ob.interactable->lineOfSight = !ob.interactable->lineOfSight; });
        // Facing angle only matters with Require facing on; it stays editable
        // when off, dimmed, so it can be set up front.
        float angleTop = y;
        number("iangle", "Facing angle",
               in.lineOfSight ? "How far to either side of straight ahead the object can be and still count as faced. "
                                "90 is anywhere in front, 180 is any direction."
                              : "Not used: turn on Require facing first. How far to either side of straight ahead the "
                                "object can be and still count as faced.",
               in.facingAngle, "deg", "iangle", 0, 180,
               [](splash::Object& ob, float v) { ob.interactable->facingAngle = v; });
        if (!in.lineOfSight)
            dl->AddRectFilled(ImVec2(x0 + space::sm, angleTop), ImVec2(x1 - space::sm, y), rgb(0x1b1e24, 150));
        {
            // What using it runs: psxsplash calls onInteract(self) in the
            // object's own script.
            const ImRect er = row("lievent", "Event", "What the console calls when the player uses it.");
            nameRect("obj.ievent", er);
            const ImVec2 at(er.Min.x, er.Min.y - 3);
            std::string caption;
            bool warn = true;
            if (!o->script) {
                caption =
                    "Nothing happens when it is used: the console calls onInteract(self) in this object's script.";
                interactLine = "interact: event none";
                if (auto lang = newScriptButtons("newiblocks", "newilua", at, x1 - space::sm,
                                                 "Adds a Script component with scripts/<object name>.blocks, a 'when "
                                                 "the player interacts' stack ready, and opens it.",
                                                 "Adds a Script component with scripts/<object name>.lua, onInteract "
                                                 "ready to fill in, and opens it."))
                    newScript(st, doc, &path, *lang, false, true);
            } else {
                const std::string& lua = o->script->lua;
                bool exists = false;
                const bool defined = !lua.empty() && interactDefined(st, doc, lua, &exists);
                if (defined) {
                    warn = false;
                    caption = "onInteract(self) in " + fileName(lua);
                    interactLine = "interact: event defined " + lua;
                    if (button("iedit", at, icon::fileCode, "Edit script", ButtonKind::Secondary, nullptr,
                               "Opens the script in the script editor, beside the Scene."))
                        openScript(st, doc, lua);
                } else {
                    interactLine = "interact: event missing " + (lua.empty() ? std::string("(no file)") : lua);
                    if (lua.empty()) {
                        caption =
                            "The Script component has no file, so using it does nothing. Make one with New blocks or "
                            "New Lua in the Script section.";
                    } else if (!exists) {
                        caption = fileName(lua) +
                                  " does not exist, so using it does nothing. Make it with Create script in the Script "
                                  "section.";
                    } else {
                        caption = fileName(lua) + " has no onInteract(self), so using it does nothing.";
                        if (button("iaddevent", at, icon::plus, "Add onInteract", ButtonKind::Secondary, nullptr,
                                   "Adds an empty onInteract(self) to the script and opens it."))
                            addInteractEvent(st, doc, lua);
                    }
                }
            }
            const float tx = x0 + space::sm, w = x1 - space::sm - tx;
            y += space::xs;
            dl->AddText(f.regular, type::caption, ImVec2(tx, y), warn ? color::warn : color::textDim, caption.c_str(),
                        nullptr, w);
            y += f.regular->CalcTextSizeA(type::caption, FLT_MAX, w, caption.c_str()).y + space::sm;
        }
        sectionEnd(top);
    }
}

void audioSection(ObjectInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& path = cx.path;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& sectionEnd = cx.sectionEnd;
    auto& fileCard = cx.fileCard;
    auto& report = cx.report;
    std::string& audioLine = *cx.audioLine;
    auto& toggleRow = cx.toggleRow;
    auto& compSection = cx.compSection;
    auto& number = cx.number;
    if (o->audio) {
        const splash::AudioComponent& a = *o->audio;
        top = y;
        compSection("s_audio", editor::ComponentKind::Audio);
        bool found = doc.fileExists(a.clip);
        if (slotField(st, doc, static_cast<int>(AssetSlot::Clip), path, "clip", "obj.clip",
                      row("lclip", "Clip",
                          "An audio file (WAV, AIFF, MP3, Ogg Vorbis or FLAC), converted to SPU ADPCM at export. Click "
                          "to pick one."),
                      icon::music, found ? kind::audio : color::warn,
                      a.clip.empty() ? "None" : fileName(a.clip).c_str(), nullptr) |
            fileCard("fixclip", found ? editor::AssetStatus::Ok : editor::AssetStatus::Missing, a.clip, std::string()))
            pickAsset(AssetSlot::Clip, path);
        // The source and what export makes of it: trim, resample, then ADPCM.
        if (const editor::AudioInfo* ai = found ? doc.audio(a.clip) : nullptr;
            ai && ai->status == editor::AssetStatus::Ok && ai->rate > 0) {
            const size_t bytes =
                splash::spuAdpcmBytes(splash::resampledCount(size_t(ai->frames), ai->rate, a.sampleRate), a.loop);
            const double secs = double(ai->frames) / double(ai->rate);
            char sec[32];
            std::snprintf(sec, sizeof sec, "%.2f", secs);
            const std::string chans = ai->channels == 1   ? "mono"
                                      : ai->channels == 2 ? "stereo"
                                                          : std::to_string(ai->channels) + " ch";
            // Two lines, the source then the export, so it fits the field's width.
            const std::string src = std::to_string(ai->rate) + " Hz, " + sec + " s, " + chans;
            // Trimming can only shrink the clip, so the size is a bound then.
            const std::string bound = a.trimLeadingSilence ? "at most " : "";
            const std::string out = "-> " + std::to_string(a.sampleRate) + " Hz ADPCM, " + bound + fmtKB(int(bytes));
            const float lineH = 18;
            const ImRect ir =
                row("lainfo", "Source",
                    "The audio file as it is, and the sound RAM the exported clip takes. With Trim silence "
                    "it can take less: how much depends on the file's quiet start.");
            y += lineH;
            nameRect("obj.ainfo", ImRect(ir.Min, ImVec2(ir.Max.x, ir.Max.y + lineH)));
            const float ty = centerY(f.regular, type::body, ir.Min.y, ir.Max.y);
            text(dl, ImVec2(ir.Min.x, ty), f.regular, type::body, color::textDim, src.c_str());
            text(dl, ImVec2(ir.Min.x, ty + lineH), f.regular, type::body, color::textDim, out.c_str());
            audioLine = "audio: source " + std::to_string(ai->rate) + " " + sec + " " + std::to_string(ai->channels) +
                        " adpcm " + bound + std::to_string(bytes);
            std::string key = "object";
            for (int i : path) key += "/" + std::to_string(i);
            const bool on = ui::sound::playing(key);
            ui::sound::Settings how{a.sampleRate, 0, a.trimLeadingSilence, a.loop,
                                    a.playOnStart ? float(a.defaultVolume) / 128 : 1.0f};
            // The reverb of where the object is, found when it counts: it walks the scene.
            const auto findReverb = [&] {
                if (!a.reverbSend) return;
                for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
                    if (fo.object == o) how.reverb = splash::reverbAt(doc.scene(), fo.worldPosition);
            };
            if (on) findReverb();
            const std::filesystem::path file = doc.resolve(a.clip);
            ui::sound::keep(key, file, how);
            const ImRect pr =
                row("lalisten", "Listen",
                    "Plays the clip as export makes it, with the sample rate, the sound chip's "
                    "compression and the settings below, and with the reverb of the place the object is in. "
                    "Near and Far are not in it.");
            const ImVec2 at(pr.Min.x, pr.GetCenter().y - (size::field + 6) * 0.5f);
            const std::string why = ui::sound::error(key);
            float bw = 0;
            if (button("aplay", at, on ? icon::square : icon::play, on ? "Stop" : "Play", ButtonKind::Secondary, &bw,
                       on             ? "Stop the clip."
                       : !why.empty() ? why.c_str()
                                      : "Play the clip from its start.")) {
                if (on) {
                    ui::sound::stop();
                } else {
                    findReverb();
                    ui::sound::play(key, file, how);
                }
            }
            nameRect("obj.aplay", ImRect(at, at + ImVec2(bw, size::field + 6)));
            if (!why.empty()) {
                const float wx = at.x + bw + space::sm;
                text(dl, ImVec2(wx, centerY(f.regular, type::body, pr.Min.y, pr.Max.y)), f.regular, type::body,
                     color::warn, fit(f.regular, type::body, why, pr.Max.x - wx).c_str());
            }
        }
        std::string typed;
        const ImRect nr = row("laname", "Name", "What scripts play it by, as in Audio.Play(\"name\").");
        nameRect("obj.aname", nr);
        if (textField("aname", nr, a.clipName, &typed, "No name", 255))
            doc.edit(path, [typed](splash::Object& ob) { ob.audio->clipName = typed; });
        number("arate", "Sample rate",
               "The clip is resampled to this at export. Lower takes less sound RAM and sounds duller; 22050 is a good "
               "middle.",
               float(a.sampleRate), "Hz", "arate", 4000, 44100,
               [](splash::Object& ob, float v) { ob.audio->sampleRate = static_cast<int>(std::lround(v)); });
        const float most = splash::maxSoundDistance(doc.scene().settings.gteScaling);
        number("anear", "Near",
               "Play on start and Audio.PlayAt are at full volume up to this distance from the camera. A script can "
               "give its own.",
               a.nearDistance, "m", "anear", 0, splash::maxNear(most),
               [most](splash::Object& ob, float v) { splash::setNear(*ob.audio, v, most); });
        number("afar", "Far",
               "Play on start and Audio.PlayAt are silent from this distance on, and get quieter from Near to here. A "
               "script can give its own.",
               a.farDistance, "m", "afar", splash::kSoundGap, std::max(most, splash::kSoundGap),
               [](splash::Object& ob, float v) { splash::setFar(*ob.audio, v); });
        toggleRow(
            "astart", "Play on start",
            "The clip plays from this object when the scene starts, and follows it. Turn Loop on for a sound that "
            "stays, like a fire or a machine.",
            a.playOnStart, [](splash::Object& ob) { ob.audio->playOnStart = !ob.audio->playOnStart; });
        if (a.playOnStart)
            number("avolume", "Volume", "How loud it is up to Near, from 0 to 128.", float(a.defaultVolume), "",
                   "avolume", 0, 128,
                   [](splash::Object& ob, float v) { ob.audio->defaultVolume = static_cast<int>(std::lround(v)); });
        toggleRow("aloop", "Loop", "Plays again from the start when it ends, until stopped.", a.loop,
                  [](splash::Object& ob) { ob.audio->loop = !ob.audio->loop; });
        toggleRow("atrim", "Trim silence",
                  "Cuts the quiet part at the start of the file, so it plays the moment it is triggered.",
                  a.trimLeadingSilence,
                  [](splash::Object& ob) { ob.audio->trimLeadingSilence = !ob.audio->trimLeadingSilence; });
        toggleRow("areverb", "Reverb send",
                  "The clip goes through the room's or zone's reverb. Off for sounds that should stay "
                  "dry anywhere: menu blips, music stingers.",
                  a.reverbSend, [](splash::Object& ob) { ob.audio->reverbSend = !ob.audio->reverbSend; });
        report("audioreverb", "reverb: send " + o->name + " " + (a.reverbSend ? "on" : "off"));
        sectionEnd(top);
    }
}

void skinSection(ObjectInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& path = cx.path;
    auto& lw = cx.lw;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& sectionEnd = cx.sectionEnd;
    auto& card = cx.card;
    auto& report = cx.report;
    std::string& skinLine = *cx.skinLine;
    auto& dimFrom = cx.dimFrom;
    auto& compSection = cx.compSection;
    auto& number = cx.number;
    if (o->skin) {
        const splash::SkinComponent& sk = *o->skin;
        top = y;
        compSection("s_skin", editor::ComponentKind::Skin);
        std::string clips = std::to_string(sk.clips.size()) + (sk.clips.size() == 1 ? " clip" : " clips");
        if (slotField(st, doc, static_cast<int>(AssetSlot::SkinClips), path, "clips", "obj.skinclips",
                      row("lclips", "Clips",
                          "Animation clips, at most 32. Click to pick the .anim files; the pick replaces the list."),
                      icon::play, kind::camera, clips.c_str(), nullptr))
            pickAsset(AssetSlot::SkinClips, path);
        // Animations from other model files (Mixamo: one per file), named
        // obj.skinaddclips; a click picks the files, a model dropped on it adds its clips.
        {
            const size_t n = sk.clipSources.size();
            const std::string meta = n == 0 ? std::string() : std::to_string(n) + (n == 1 ? " file" : " files");
            const ImRect ar =
                row("lclipmodels", "From models",
                    "Adds the animations of other model files made for the same rig (Mixamo writes one animation per "
                    "file): matched by joint name and converted with this model's import settings. Click to pick "
                    "the files, or drop them here. Changing either file imports them again.");
            nameRect("obj.skinaddclips", ar);
            if (slotField(st, doc, static_cast<int>(AssetSlot::ClipModels), path, "clipmodels", "obj.skinaddclips", ar,
                          icon::box, kind::mesh, "Add clips from model...", meta.empty() ? nullptr : meta.c_str()))
                pickAsset(AssetSlot::ClipModels, path);
        }
        // A row per clip: its name (obj.skinclip.<i>; double-click to rename,
        // the name SkinnedAnim.Play takes) and its loop flag, kept in its
        // .anim file (obj.skinloop.<i>). Either change is one undo step.
        static const char* const kLoopTip =
            "Looping clips start over when they end. A clip that plays once holds its last frame "
            "when it ends. Kept in the clip's .anim file.";
        for (size_t i = 0; i < sk.clips.size(); i++) {
            ImGui::PushID(int(i));
            const std::filesystem::path clipFile = doc.projectRoot() / std::filesystem::path(sk.clips[i]);
            const std::optional<ClipInfo> info = clipInfo(clipFile);
            const std::string clipName = info ? info->name : std::filesystem::path(sk.clips[i]).stem().string();
            const bool renaming = textEditing("skinclipname");
            const std::string label = renaming ? std::string() : fitWidth(clipName, lw - space::sm);
            const std::string nameTip = "SkinnedAnim.Play(\"" + clipName +
                                        "\") plays it. Double-click to rename, at most 24 characters. " + sk.clips[i];
            const ImRect lr = row("lskinloop", label.c_str(), nameTip.c_str());
            const ImRect nr(ImVec2(x0 + space::sm, lr.Min.y), ImVec2(lr.Min.x - space::xs, lr.Max.y));
            if (!renaming) {
                nameRect("obj.skinclip." + std::to_string(i), nr);
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) beginTextEdit("skinclipname", clipName);
            }
            std::string typed;
            const ImRect field(ImVec2(nr.Min.x - space::xs, lr.Min.y), lr.Max);
            const TextEdit te = textEdit("skinclipname", field, f.regular, type::body, field.Min.x + space::xs,
                                         field.Max.x - space::xs, &typed, 96);
            if (te == TextEdit::Commit && typed != clipName) {
                const std::string why = editor::renameSkinClip(doc, path, i, typed);
                scriptLine(nullptr, why.empty() ? "skinclip: renamed " + clipName + " -> " + typed
                                                : "skinclip: rename refused: " + why);
                if (!why.empty()) notify(st, "Can't rename the clip: " + why, true);
                st.importPanel.checked = -1;  // its sidecar may hold the name now
            }
            if (te != TextEdit::Inactive) {
                ImGui::PopID();
                continue;
            }
            const std::optional<bool> loops = info ? std::optional<bool>(info->loop) : std::nullopt;
            const float cy = lr.GetCenter().y;
            if (loops) {
                const ImRect sw(ImVec2(lr.Min.x, cy - 8), ImVec2(lr.Min.x + 30, cy + 8));
                nameRect("obj.skinloop." + std::to_string(i), sw);
                const bool flip = toggle("skinloop", sw, *loops);
                tooltip(kLoopTip);
                text(dl, ImVec2(sw.Max.x + space::sm, centerY(f.regular, type::body, lr.Min.y, lr.Max.y)), f.regular,
                     type::body, color::textDim, *loops ? "Loops" : "Plays once");
                if (flip)
                    if (std::string why = editor::setAnimLoop(doc, sk.clips[i], !*loops); !why.empty())
                        notify(st, "Can't change the clip: " + why, true);
            } else {
                text(dl, ImVec2(lr.Min.x, centerY(f.regular, type::body, lr.Min.y, lr.Max.y)), f.regular, type::body,
                     color::textFaint, "Clip file not readable");
            }
            ImGui::PopID();
        }
        number("sfps", "Bake rate", "Frames per second the clips are sampled at.", static_cast<float>(sk.fps), "fps",
               "sfps", 1, 30, [](splash::Object& ob, float v) { ob.skin->fps = static_cast<int>(std::lround(v)); });
        // What the last live export baked for this object, matched by name.
        // The height is fixed by the clip list, so nothing below moves when
        // the export lands.
        {
            const std::optional<splash::ExportResult>& lr = st.live.result();
            const splash::ExportStats::SkinInfo* si = nullptr;
            if (lr && lr->ok())
                for (const splash::ExportStats::SkinInfo& k : lr->stats.skins)
                    if (k.object == o->name && k.clips.size() == sk.clips.size()) si = &k;
            const float lineH = 18;
            const size_t lines = sk.clips.size() + 2;
            const ImRect ir = row("lsinfo", "Baked",
                                  "What the export makes of the clips at this bake rate: the bones, the triangles, "
                                  "and the bytes each clip and the whole skin take in the splashpack.");
            y += lineH * float(lines - 1);
            nameRect("obj.skininfo", ImRect(ir.Min, ImVec2(ir.Max.x, ir.Max.y + lineH * float(lines - 1))));
            const float ty = centerY(f.regular, type::body, ir.Min.y, ir.Max.y);
            auto line = [&](size_t i, const std::string& t) {
                text(dl, ImVec2(ir.Min.x, ty + lineH * float(i)), f.regular, type::body, color::textDim, t.c_str());
            };
            if (!si) {
                line(0, "Sizes appear after the next export.");
            } else {
                line(0, "Bones " + std::to_string(si->bones) + ", " + std::to_string(si->triangles) + " triangles");
                skinLine = "skin: " + si->object + " bones " + std::to_string(si->bones) + " clips " +
                           std::to_string(si->clips.size()) + " bytes " + std::to_string(si->bytes);
                for (size_t i = 0; i < si->clips.size(); i++) {
                    const splash::ExportStats::SkinClipInfo& c = si->clips[i];
                    // The rate is the Bake rate's, above: the loop takes its place.
                    line(i + 1, c.name + "  " + std::to_string(c.frames) + " frames, " + fmtKB(int(c.bytes)) +
                                    (c.loop ? ", loops" : ", once"));
                    skinLine += "\nskin: clip " + c.name + " frames " + std::to_string(c.frames) + " bytes " +
                                std::to_string(c.bytes) + (c.loop ? " loops" : " once");
                }
                line(lines - 1, "Skin data " + fmtKB(int(si->bytes)));
                // A clip this long is most of the skin's RAM; usually the rate
                // or the clip's range is the mistake.
                std::string body;
                for (const splash::ExportStats::SkinClipInfo& c : si->clips)
                    if (c.frames > 1000)
                        body += std::string(body.empty() ? "" : " ") + "Clip '" + c.name + "' bakes " +
                                std::to_string(c.frames) + " frames (" + fmtKB(int(c.bytes)) + ").";
                if (!body.empty())
                    card("skinlong", "Long clip", body + " Lower the bake rate or trim the clip.", nullptr);
            }
        }
        // The Scene view preview (obj.skinprev, obj.skinframe, obj.skinplay,
        // obj.skinfrom, obj.skinfade): a clip as psxsplash plays it, maybe
        // crossfading from another, while this section is on screen. Not saved.
        {
            State::SkinPreview& sp = st.skinPreview;
            if (sp.object != o->name) sp = State::SkinPreview{}, sp.object = o->name, sp.pose.fadeFrames = 15;
            sp.drawnFrame = ImGui::GetFrameCount();
            const int n = int(sk.clips.size());
            if (sp.pose.clip >= n) sp.on = false, sp.pose.clip = 0;
            if (sp.pose.fromClip >= n) sp.pose.fromClip = -1;
            std::vector<std::string> names;
            for (const std::string& c : sk.clips) {
                const std::optional<ClipInfo> ci = clipInfo(doc.projectRoot() / std::filesystem::path(c));
                names.push_back(ci ? ci->name : std::filesystem::path(c).stem().string());
            }
            std::vector<const char*> clipItems{"Off"}, fromItems{"None"};
            for (const std::string& nm : names) clipItems.push_back(nm.c_str()), fromItems.push_back(nm.c_str());
            const ImRect pr = row("lskinprev", "Preview",
                                  "Shows a clip in the Scene view the way psxsplash plays it. Nothing is saved.");
            nameRect("obj.skinprev", pr);
            const int cur = sp.on ? sp.pose.clip + 1 : 0;
            if (const int pick = dropdownMenu("skinprev", pr, nullptr, clipItems[size_t(cur)], clipItems, cur);
                pick >= 0) {
                sp.on = pick > 0;
                sp.pose.clip = std::max(0, pick - 1);
                sp.pose.frames = 0;
                sp.playing = false;
            }
            const float dimTop = y;
            // Frames at 30 fps since the clip started; the button runs them on.
            const ImRect fr = row("lskinframe", "Frame",
                                  "30 fps frames since SkinnedAnim.Play started the clip. Drag to scrub, or play.");
            const float bw = fr.GetHeight();
            const ImRect nf(fr.Min, ImVec2(fr.Max.x - bw - space::xs, fr.Max.y)),
                pb(ImVec2(fr.Max.x - bw, fr.Min.y), fr.Max);
            nameRect("obj.skinframe", nf);
            nameRect("obj.skinplay", pb);
            float nv = float(sp.pose.frames);
            const std::string shown = std::to_string(sp.pose.frames);
            if (numberField("skinframe", nf, shown.c_str(), "frames", 0, nullptr, &nv, true).changed) {
                sp.pose.frames = uint16_t(std::clamp(std::lround(nv), 0l, 65535l));
                sp.playing = false;
            }
            if (iconButton("skinplay", pb, icon::play, sp.playing, sp.playing ? "Stop" : "Play at 30 fps") && sp.on)
                sp.playing = !sp.playing, sp.carry = 0;
            if (sp.playing && sp.on) {
                sp.carry += ImGui::GetIO().DeltaTime;
                for (; sp.carry >= 1.f / 30.f; sp.carry -= 1.f / 30.f)
                    sp.pose.frames = uint16_t(sp.pose.frames == 65535 ? 0 : sp.pose.frames + 1);
            }
            const ImRect cr = row("lskinfrom", "Crossfade from",
                                  "The clip that was playing when this one started, from its first frame: "
                                  "SkinnedAnim.Play's fade blends out of it over the frames below.");
            nameRect("obj.skinfrom", cr);
            const int fcur = sp.pose.fromClip + 1;
            if (const int pick = dropdownMenu("skinfrom", cr, nullptr, fromItems[size_t(fcur)], fromItems, fcur);
                pick >= 0)
                sp.pose.fromClip = pick - 1;
            const ImRect dr =
                row("lskinfade", "Fade", "The crossfade's length in 30 fps frames, as SkinnedAnim.Play takes it.");
            nameRect("obj.skinfade", dr);
            float fv = float(sp.pose.fadeFrames);
            const std::string fshown = std::to_string(sp.pose.fadeFrames);
            if (numberField("skinfade", dr, fshown.c_str(), "frames", 0, nullptr, &fv, true).changed)
                sp.pose.fadeFrames = uint16_t(std::clamp(std::lround(fv), 0l, 65535l));
            if (!sp.on) dimFrom(dimTop);
            report("skinprev",
                   !sp.on ? "skinpreview: " + o->name + " off"
                          : "skinpreview: " + o->name + " clip " + names[size_t(sp.pose.clip)] + " frame " +
                                std::to_string(sp.pose.frames) + " from " +
                                (sp.pose.fromClip < 0 ? std::string("none") : names[size_t(sp.pose.fromClip)]) +
                                " fade " + std::to_string(sp.pose.fadeFrames));
        }
        sectionEnd(top);
    }
}

}  // namespace mainscreen
