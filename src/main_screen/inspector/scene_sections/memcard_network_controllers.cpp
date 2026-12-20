#include "main_screen/inspector/scene_sections/scene_sections.h"

namespace mainscreen {

void memoryCardSection(SceneInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& y = cx.y;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& set = cx.set;
    auto& row = cx.row;
    auto& caption = cx.caption;
    {
        const splash::MemCardSettings& mc = set.memCard;
        auto edit = [&](const std::function<void(splash::MemCardSettings&)>& fn) {
            doc.editSettings([&](splash::SceneSettings& s) { fn(s.memCard); });
        };
        // Each field's tip; while saves are off it says so first.
        auto tip = [&](const char* t) { return mc.enabled ? std::string(t) : "Not used: turn on Enable saves first. " + std::string(t); };
        const float stop = y;
        const bool open = section("s_memcard", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::hardDrive, color::textDim, "Memory card",
                                  true, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        ImRect ev = row("lmcenable", "Enable saves",
                        "Pack memory card settings into this scene. Off, the console keeps the last scene's settings. Use the same "
                        "values in every scene.");
        const ImRect mcSw(ImVec2(ev.Min.x, ev.GetCenter().y - 8), ImVec2(ev.Min.x + 30, ev.GetCenter().y + 8));
        nameRect("scene.mcenable", mcSw);
        if (toggle("mcenable", mcSw, mc.enabled))
            edit([](splash::MemCardSettings& m) { m.enabled = !m.enabled; });
        const float dimTop = y;

        static const char* const regions[3] = {"BA", "BE", "BI"};
        int cur = -1;
        for (int i = 0; i < 3; i++)
            if (mc.region == regions[i]) cur = i;
        static const char* const regionNames[3] = {"BA  America", "BE  Europe", "BI  Japan"};
        const std::string shown = cur >= 0 ? regionNames[cur] : mc.region.empty() ? "None" : mc.region + "  (not a BIOS region)";
        int pick = dropdownMenu("mcregion", row("lmcregion", "Region", tip("Starts every save filename.").c_str()), nullptr,
                                shown.c_str(), {regionNames[0], regionNames[1], regionNames[2]}, cur);
        if (pick >= 0 && pick != cur) edit([&](splash::MemCardSettings& m) { m.region = regions[pick]; });

        std::string typed;
        if (textField("mcproduct",
                      row("lmcproduct", "Product code",
                          tip("e.g. SLUS-00000. The save filename is region + product + the Lua key, cut at 20 characters.").c_str()),
                      mc.product, &typed, "SLUS-00000", splash::kMemCardProductMax))
            edit([&](splash::MemCardSettings& m) { m.product = typed; });
        const int room = editor::memCardKeyRoom(mc);
        if (room > 0)
            caption("File " + editor::memCardFilename(mc, "SAVE1") + " for key SAVE1\nKeys keep their first " + std::to_string(room) +
                        " characters.",
                    color::textFaint);
        else
            caption("Region and product fill all 20 characters of the filename, so every key saves to the same file.", color::warn);
        y += space::xs;

        const ImRect titleRow = row("lmctitle", "Save title",
                                    tip("Shown in the console's memory card screen. ASCII only; \" ' - \\ ~ show as ?. MemCard.Save's "
                                        "4th argument overrides it per save.")
                                        .c_str());
        nameRect("scene.mctitle", titleRow);
        if (textField("mctitle", titleRow, mc.title, &typed, "No title", splash::kMemCardTitleMax))
            edit([&](splash::MemCardSettings& m) { m.title = typed; });

        // Icon: up to 3 frames, each drawn 4x as the console shows it, after
        // the shared 16-colour palette.
        static struct {
            std::vector<std::string> icons;
            unsigned assets = ~0u;
            std::filesystem::path root;
            editor::MemCardIcon icon;
        } cache;
        if (cache.icons != mc.icons || cache.assets != doc.assetsId() || cache.root != doc.projectRoot()) {
            cache.icons = mc.icons;
            cache.assets = doc.assetsId();
            cache.root = doc.projectRoot();
            cache.icon = editor::memCardIcon(mc.icons, doc.projectRoot());
        }
        const editor::MemCardIcon& icn = cache.icon;
        const char* iconTip = "16x16 images; 2 or 3 frames animate. All frames share one 16-colour palette. Alpha below 0.5 is "
                              "transparent. Click a frame to pick another image.";
        ImRect iv = row("lmcicon", "Icon", tip(iconTip).c_str());
        const float tile = 4.0f * splash::kMemCardIconSize, gap = 4;
        const float ty = iv.Min.y;
        const int nFrames = int(icn.frames.size());
        for (int i = 0; i < nFrames + (nFrames < int(splash::kMemCardIconsMax) ? 1 : 0); i++) {
            ImRect tr(ImVec2(iv.Min.x + i * (tile + gap), ty), ImVec2(iv.Min.x + i * (tile + gap) + tile, ty + tile));
            ImGui::PushID(i);
            // An image dragged from the Project panel lands on a frame (replacing
            // it) or on Add (a new frame), as on a Texture field (#160).
            ImRect shownTile = tr;
            shownTile.ClipWith(ImRect(dl->GetClipRectMin(), dl->GetClipRectMax()));
            slotTarget(st, static_cast<int>(AssetSlot::MemCardIcon), {}, tr, shownTile, i == nFrames ? -1 : i);
            if (i == nFrames) {
                Hit h = interact("mcadd", tr);
                tooltip(nFrames ? "Add a frame: 2 or 3 frames animate. Pick several images to add them at once." : iconTip);
                dl->AddRectFilled(tr.Min, tr.Max, lerpColor(color::field, color::hover, h.hover), radius::field);
                dl->AddRect(tr.Min, tr.Max, lerpColor(color::border, color::borderStrong, h.hover), radius::field);
                textCentered(dl, ImRect(tr.Min, ImVec2(tr.Max.x, tr.Max.y - 14)), f.medium, type::icon, color::textDim, icon::plus);
                textCentered(dl, ImRect(ImVec2(tr.Min.x, tr.Max.y - 26), ImVec2(tr.Max.x, tr.Max.y - 6)), f.regular, type::caption,
                             color::textFaint, nFrames ? "Add frame" : "Add icon");
                nameRect("scene.mcicon.add", tr);
                if (h.clicked) pickAsset(AssetSlot::MemCardIcon, {}, -1);
            } else {
                const editor::MemCardIcon::Frame& fr = icn.frames[size_t(i)];
                Hit h = interact("mcframe", tr);
                const std::string ft = "Frame " + std::to_string(i + 1) + ": " + fr.path +
                                       (fr.error.empty() ? "" : " (" + fr.error + ")") + ". Click to pick another image.";
                tooltip(ft.c_str());
                // Transparent texels show a checkerboard, as in image editors.
                for (int cy = 0; cy < 4; cy++)
                    for (int cx = 0; cx < 4; cx++)
                        dl->AddRectFilled(tr.Min + ImVec2(cx * 16.f, cy * 16.f), tr.Min + ImVec2(cx * 16.f + 16, cy * 16.f + 16),
                                          (cx + cy) % 2 ? rgb(0x2a2f39) : rgb(0x1f232b));
                if (!fr.rgba.empty()) {
                    const int n = splash::kMemCardIconSize;
                    for (int py = 0; py < n; py++)
                        for (int px = 0; px < n; px++) {
                            const ImU32 c = fr.rgba[size_t(py) * n + px];
                            if (c) dl->AddRectFilled(tr.Min + ImVec2(px * 4.f, py * 4.f), tr.Min + ImVec2(px * 4.f + 4, py * 4.f + 4), c);
                        }
                } else {
                    textCentered(dl, tr, f.medium, type::icon, color::warn, icon::warning);
                }
                dl->AddRect(tr.Min, tr.Max,
                            !fr.error.empty() ? color::warn : lerpColor(color::border, color::borderStrong, h.hover), radius::field);
                // The file fields' right-click menu; its Clear takes the frame out, as the x under it does.
                const std::string mcName = "scene.mcicon." + std::to_string(i);
                nameRect(mcName, tr);
                const AssetAction ma = assetMenu("mcframe", tr, h.hovered, mcName.c_str(), !fr.path.empty());
                if (h.clicked || assetAction(st, doc, ma, mcName.c_str(), static_cast<int>(AssetSlot::MemCardIcon), {}, i))
                    pickAsset(AssetSlot::MemCardIcon, {}, i);
                // Under it: its number and a button that takes it out.
                const float ly = tr.Max.y + 2;
                text(dl, ImVec2(tr.Min.x + 2, ly + 2), f.regular, type::caption, color::textFaint, std::to_string(i + 1).c_str());
                const std::string rt = "Remove frame " + std::to_string(i + 1);
                if (iconButton("mcremove", ImRect(ImVec2(tr.Max.x - 18, ly), ImVec2(tr.Max.x, ly + 18)), icon::x, false, rt.c_str()))
                    edit([&](splash::MemCardSettings& m) {
                        if (size_t(i) < m.icons.size()) m.icons.erase(m.icons.begin() + i);
                    });
            }
            ImGui::PopID();
        }
        y = ty + tile + 22 + space::xs;
        if (nFrames)
            caption(nFrames == 1 ? "1 frame: still" : std::to_string(nFrames) + " frames: animated", color::textFaint);
        if (icn.colors > icn.paletteColors)
            caption("The frames use " + std::to_string(icn.colors) + " colours and share a palette of " +
                        std::to_string(icn.paletteColors) + (icn.paletteColors == 15 ? " (one more is transparent)" : "") +
                        ", so close colours merge. The frames above show the result.",
                    color::warn);
        y += space::xs;
        // Off: dimmed like other settings that do nothing yet, still editable.
        if (!mc.enabled) dl->AddRectFilled(ImVec2(x0 + space::sm, dimTop), ImVec2(x1 - space::sm, y), rgb(0x1b1e24, 150));
        endSectionCard(dl, open, x0, x1, stop, y);

        // What the export would refuse or warn about, each with its fix.
        if (mc.enabled) {
            auto problemAt = [&](const std::string& id, const std::string& title, const std::string& body, const char* fixLabel) {
                bool fix = false;
                float h = problemCard(id.c_str(), ImVec2(x0, y), x1 - x0, title.c_str(), body.c_str(), fixLabel, &fix);
                y += h + space::sm;
                return fix;
            };
            for (int i = 0; i < nFrames; i++) {
                const editor::MemCardIcon::Frame& fr = icn.frames[size_t(i)];
                if (fr.error.empty()) continue;
                const bool missing = fr.error == "not found";
                const std::string title = "Icon frame " + std::to_string(i + 1) + (missing ? " not found" : " can't be used");
                const std::string body =
                    missing ? fr.path + " is not in the project. The export stops until it is found or replaced."
                    : fr.width ? fr.path + " is " + std::to_string(fr.width) + "x" + std::to_string(fr.height) +
                                     ", the BIOS icon is 16x16: resize it or pick another image. The export stops until then."
                               : fr.path + ": " + fr.error + ". The export stops until it is replaced.";
                if (problemAt("mcframefix" + std::to_string(i), title, body, missing ? "Locate file" : "Pick another image"))
                    pickAsset(AssetSlot::MemCardIcon, {}, i);
            }
            const std::vector<editor::MemCardProblem> problems = editor::memCardProblems(mc);
            for (size_t i = 0; i < problems.size(); i++) {
                const editor::MemCardProblem& p = problems[i];
                const std::string body = p.error ? p.body + ". The export stops until it is fixed." : p.body + ".";
                if (p.fix == editor::MemCardFix::None) {
                    caption(body, p.error ? color::bad : color::warn);
                    continue;
                }
                if (!problemAt("mcfix" + std::to_string(i), p.title, body, p.fixLabel)) continue;
                if (p.fix == editor::MemCardFix::AddIcon) pickAsset(AssetSlot::MemCardIcon, {}, -1);
                else edit([&](splash::MemCardSettings& m) { editor::applyMemCardFix(m, p.fix, doc.sceneStem()); });
            }
        }
    }
}

void networkSection(SceneInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& y = cx.y;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& set = cx.set;
    auto& lw = cx.lw;
    auto& row = cx.row;
    auto& caption = cx.caption;
    {
        const float stop = y;
        const bool open = section("s_network", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::globe, color::textDim, "Network",
                                  true, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        const ImRect idRow = row("lnetid", "Network id",
                                 "Consoles linked with Net.Connect only connect when their scenes have the same id. Name the scene "
                                 "here to keep the id stable between builds.");
        nameRect("scene.netid", idRow);
        std::string typed;
        if (textField("netid", idRow, set.networkId, &typed, "Derived from the scene"))
            doc.editSettings([&](splash::SceneSettings& s) { s.networkId = typed; });
        const uint32_t hash = splash::hashSceneId(set.networkId);
        char hex[16];
        std::snprintf(hex, sizeof hex, "0x%08X", unsigned(hash));
        scriptLine("network", set.networkId.empty() ? std::string("network: derived")
                                                     : "network: locked " + set.networkId + " hash " + hex);
        if (set.networkId.empty()) {
            caption("Derived at run time: it changes when objects are added, so consoles running different builds may not "
                    "connect.",
                    color::textFaint);
            // One click locks it to the scene's name: stable, and the same on every build of it.
            const std::string stem = doc.sceneStem();
            const std::string label = "Use \"" + stem + "\"";
            const std::string tip = "Sets the Network id to the scene's name, " + stem + ". Ctrl+Z puts it back.";
            if (!stem.empty() && button("scene.netid.fill", ImVec2(x0 + space::sm + lw, y), icon::lock, label.c_str(), ButtonKind::Secondary,
                                        nullptr, tip.c_str()))
                doc.editSettings([stem](splash::SceneSettings& s) { s.networkId = stem; });
            if (!stem.empty()) y += size::field + 6 + space::xs;
        } else
            caption(std::string("Locked: hash ") + hex + ".", color::good);

        // Play's consoles: the Players list (toolbar), saved for this user, not in the scene.
        y += space::sm;
        State::Play& play = st.play;
        const ImRect playersRow = row("lnetplayers", "Play boots",
                                      "How many consoles Play starts for this scene's network code: the toolbar's Players list. "
                                      "Saved for you in the editor's settings, not in the scene.");
        nameRect("scene.players", playersRow);
        std::vector<std::string> counts;
        for (int n = 1; n <= editor::kMaxPlayers; ++n)
            counts.push_back(n == 1 ? std::string("1 Console") : n == 2 ? std::string("2 Linked Consoles") : std::to_string(n) + " Consoles");
        std::vector<const char*> countItems;
        for (const std::string& c : counts) countItems.push_back(c.c_str());
        const int cur = std::clamp(play.tools.players, 1, editor::kMaxPlayers) - 1;
        const int pickPlayers = dropdownMenu("scene.players", playersRow, icon::users, countItems[size_t(cur)], countItems, cur);
        if (pickPlayers >= 0 && pickPlayers != cur) setPlayers(st, pickPlayers + 1);
        const ImRect relayRow = row("lnetrelay", "Relay",
                                    "Route 2 consoles through the editor's relay instead of linking them directly: the Players "
                                    "list's Use the Relay for 2 Consoles. 3 or more always use it.");
        {
            // 3 or more have no choice: no switch then, only what happens.
            float tx = relayRow.Min.x;
            if (play.tools.players < 3) {
                const ImRect relaySw(ImVec2(relayRow.Min.x, relayRow.GetCenter().y - 8), ImVec2(relayRow.Min.x + 30, relayRow.GetCenter().y + 8));
                nameRect("scene.relay", relaySw);
                if (toggle("scene.relay", relaySw, play.tools.relay)) setRelay(st, !play.tools.relay);
                tx = relaySw.Max.x + space::sm;
            }
            const char* what = play.tools.players >= 3 ? "Always, for 3 or more consoles" : "Use it for 2 consoles";
            const float ty = relayRow.GetCenter().y - measure(f.regular, type::caption, what).y * 0.5f;
            text(dl, ImVec2(tx, ty), f.regular, type::caption, editor::usesRelay(play.tools) ? color::textDim : color::textFaint, what);
        }
        caption("2 consoles link directly, 3 or more through the relay.", color::textFaint);
        scriptLine("scene.play", "scene: play " + std::to_string(play.tools.players) + (play.tools.relay ? " relay on" : " relay off") +
                                     (editor::usesRelay(play.tools) ? " via relay" : ""));
        y += space::xs;
        endSectionCard(dl, open, x0, x1, stop, y);
    }
}

void controllersSection(SceneInspector& cx) {
    auto& doc = cx.doc;
    auto& set = cx.set;
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& y = cx.y;
    auto& f = cx.f;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& row = cx.row;
    auto& caption = cx.caption;
    {
        const float stop = y;
        const bool open = section("s_controllers", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::gamepad, color::textDim,
                                  "Controllers", true, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        // Exported with the scene (the stick-as-buttons threshold), unlike the Play devices below.
        const ImRect stickRow = row("lstickthresh", "Stick buttons",
                                    "How far a stick must be pushed, 0 to 1, before its directions count as buttons (Input.LSUP and the rest). "
                                    "Exported with the scene; Lua can change it with Input.SetAnalogDeadZone.");
        nameRect("scene.stickthreshold", stickRow);
        float stickV = set.stickThreshold;
        const FieldEdit stickFe = numberField("stickthresh", stickRow, fmtShort(set.stickThreshold).c_str(), nullptr, 0, nullptr, &stickV);
        if (stickFe.changed) {
            const float t = std::clamp(stickV, 0.01f, 1.f);
            doc.editSettings([t](splash::SceneSettings& s) { s.stickThreshold = t; }, "stickthresh");
        }
        if (stickFe.done) doc.endMerge();
        const editor::PlayInput pi = st.play.tools.input;
        std::string line = "scene: controllers";
        for (int port = 0; port < 2; ++port) {
            const std::string id = "scene.multitap." + std::to_string(port + 1);
            const std::string label = "Multitap " + std::to_string(port + 1);
            const std::string tip = "Play plugs a multitap into port " + std::to_string(port + 1) + ", for players " +
                                    (port ? "6 to 8" : "3 to 5") + " in its slots B to D.";
            const ImRect tapRow = row(("ltap" + std::to_string(port)).c_str(), label.c_str(), tip.c_str());
            const ImRect sw(ImVec2(tapRow.Min.x, tapRow.GetCenter().y - 8), ImVec2(tapRow.Min.x + 30, tapRow.GetCenter().y + 8));
            nameRect(id, sw);
            if (toggle(id.c_str(), sw, pi.multitap[size_t(port)]))
            {
                editor::PlayInput next = pi;
                next.multitap[size_t(port)] = !next.multitap[size_t(port)];
                setPlayInput(st, next);
            }
            const char* what = port ? "Port 2: players 6, 7 and 8" : "Port 1: players 3, 4 and 5";
            const float ty = tapRow.GetCenter().y - measure(f.regular, type::caption, what).y * 0.5f;
            text(dl, ImVec2(sw.Max.x + space::sm, ty), f.regular, type::caption,
                 pi.multitap[size_t(port)] ? color::textDim : color::textFaint, what);
            line += std::string(" tap") + char('1' + port) + (pi.multitap[size_t(port)] ? " on" : " off");
        }
        static const char* const kDeviceNames[] = {"Pad", "Analog pad", "Mouse", "None"};
        for (int p = 1; p <= editor::kPlayInputPlayers; ++p) {
            // A multitap slot is there only with its tap, and holds a pad or nothing.
            const bool slot = p >= 3;
            if (slot && !pi.multitap[p <= 5 ? 0 : 1]) continue;
            const std::string id = "scene.playdevice." + std::to_string(p);
            const std::string label = "Player " + std::to_string(p);
            const std::string tip = slot ? "What Play plugs into this multitap slot: a pad, fed by a gamepad, or nothing."
                                         : "What Play plugs into port " + std::to_string(p) +
                                               ": a pad or an analog pad, fed by the keyboard and gamepads, a mouse, fed by "
                                               "the host mouse over the Game view, or nothing.";
            const ImRect devRow = row(("lplay" + std::to_string(p)).c_str(), label.c_str(), tip.c_str());
            nameRect(id, devRow);
            std::vector<const char*> items(kDeviceNames, kDeviceNames + 4);
            if (slot) items = {"Pad", "None"};
            const editor::PlayDevice d = pi.device[size_t(p - 1)];
            int cur = int(d);
            if (slot) cur = d == editor::PlayDevice::None ? 1 : 0;
            const int pick = dropdownMenu(id.c_str(), devRow, icon::gamepad, items[size_t(cur)], items, cur);
            if (pick >= 0 && pick != cur) {
                editor::PlayInput next = pi;
                next.device[size_t(p - 1)] = slot ? (pick ? editor::PlayDevice::None : editor::PlayDevice::Pad) : editor::PlayDevice(pick);
                setPlayInput(st, next);
            }
            line += " p" + std::to_string(p) + " " + editor::playDeviceName(d);
        }
        caption("Only Play plugs these in, saved for you in the editor's settings; the exported game reads whatever is in "
                "the console's ports.",
                color::textFaint);
        scriptLine("scene.controllers", line);
        y += space::xs;
        endSectionCard(dl, open, x0, x1, stop, y);
    }
}

}  // namespace mainscreen
