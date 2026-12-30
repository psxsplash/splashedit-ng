#include "main_screen/main_screen_internal.h"

namespace mainscreen {

std::vector<ImRect> consoleRects(ImRect r, int n) {
    const float g = space::sm, w = r.GetWidth(), h = r.GetHeight(), lh = kLinkStatusH;
    std::vector<ImRect> out;
    if (n == 2) {
        const bool across = std::min((w - g) / 2, (h - lh) * 4 / 3) >= std::min(w, ((h - g) / 2 - lh) * 4 / 3);
        if (across) {
            const float half = (w - g) / 2;
            out.push_back(ImRect(r.Min, ImVec2(r.Min.x + half, r.Max.y)));
            out.push_back(ImRect(ImVec2(r.Max.x - half, r.Min.y), r.Max));
        } else {
            const float half = (h - g) / 2;
            out.push_back(ImRect(r.Min, ImVec2(r.Max.x, r.Min.y + half)));
            out.push_back(ImRect(ImVec2(r.Min.x, r.Max.y - half), r.Max));
        }
        return out;
    }
    const int cols = std::max(1, int(std::ceil(std::sqrt(double(n) - 1e-9))));
    const int rows = (n + cols - 1) / cols;
    const float cw = (w - g * float(cols - 1)) / float(cols), ch = (h - g * float(rows - 1)) / float(rows);
    for (int i = 0; i < n; ++i) {
        const int cx = i % cols, cy = i / cols;
        const ImVec2 a(r.Min.x + float(cx) * (cw + g), r.Min.y + float(cy) * (ch + g));
        out.push_back(ImRect(a, a + ImVec2(cw, ch)));
    }
    return out;
}

// The relay connection console `i` is (its accept order, see updatePlay), if it connected.
static std::optional<editor::relay::Connection> relayConnection(const State::Play& p, int i) {
    if (!p.relayed || !p.relay) return std::nullopt;
    for (const editor::relay::Connection& c : p.relay->connections())
        if (c.index == i + 1) return c;
    return std::nullopt;
}

static GameFrame gameFrameRect(State::Play& p, GameView& game, ImRect pic) {
    const int fw = game.width(), fh = game.height();
    const editor::tv::Crop c = editor::tv::cropDisplay({pic.Min.x, pic.Min.y, pic.Max.x, pic.Max.y}, fw, fh,
                                                       editor::tv::cropFraction(p.tools.gameCrop), p.tools.tvAspect);
    game.setLook(editor::tv::Look(std::clamp(p.tools.look, 0, 2)), fh > 0 && c.dst.h() >= 2.0f * c.src.h());
    GameFrame g;
    g.rect = g.whole = ImRect(c.dst.x0, c.dst.y0, c.dst.x1, c.dst.y1);
    if (fw > 0 && fh > 0 && c.src.w() > 0 && c.src.h() > 0) {
        g.uv0 = ImVec2(c.src.x0 / float(fw), c.src.y0 / float(fh));
        g.uv1 = ImVec2(c.src.x1 / float(fw), c.src.y1 / float(fh));
        const float sx = c.dst.w() / c.src.w(), sy = c.dst.h() / c.src.h();
        g.whole = ImRect(c.dst.x0 - c.src.x0 * sx, c.dst.y0 - c.src.y0 * sy, c.dst.x1 + (float(fw) - c.src.x1) * sx,
                         c.dst.y1 + (float(fh) - c.src.y1) * sy);
    }
    return g;
}

// The frame and its guides, named `name` for scripted checks.
static void drawGameFrame(const State::Play& p, ImDrawList* dl, const GameFrame& g, unsigned tex,
                          const std::string& name) {
    ui::addTextureImage(dl, (ImTextureID)(intptr_t)tex, g.rect.Min, g.rect.Max, g.uv0, g.uv1);
    if (p.tools.safeArea) {
        dl->PushClipRect(g.rect.Min, g.rect.Max, true);
        safeAreaGuides(dl, g.whole);
        dl->PopClipRect();
    }
    nameRect(name, g.rect);
}

static float barSegW(std::initializer_list<const char*> items) {
    float w = 4;
    for (const char* it : items) w += measure(fonts().medium, type::label, it).x + space::md * 2;
    return w;
}

static GameBarFit gameBarFit(float x, float maxX, float rowMaxX, float tagMinX) {
    const float iconW = kBarIconW, pairW = iconW * 2 + space::sm;
    const float aspectW = barSegW({"4:3", "Integer"}) + (space::sm + iconW) * 2,
                lookW = barSegW({"RGB", "S-video", "Composite"});
    GameBarFit f;
    GameBarFit::Slot* slots[] = {&f.transport, &f.safe, &f.aspect, &f.look};
    const float widths[] = {pairW, pairW, aspectW, lookW};
    int row = 1;
    for (int k = 0; k < 4; ++k) {
        if (row == 1 && x + widths[k] > maxX) row = 2, x = tagMinX;
        if (row == 2 && x + widths[k] > rowMaxX) break;
        slots[k]->row = row, slots[k]->x = x;
        x += widths[k] + space::sm * (k == 0 ? 2 : 1);
    }
    return f;
}

// The Game view's display bar on the row of the view's tag (`tag`) and the
// one below, as `fit` (gameBarFit) lays it out: Pause and Screenshot, the
// safe-area guides and crop, 4:3 or integer scaling, dithering on or off,
// wireframe on or off,
// and the RGB, S-video or composite look. Saved with Play's tools.
static void gameDisplayBar(State& st, ImRect tag, const GameBarFit& fit) {
    State::Play& p = st.play;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float h = size::field + 2, y1 = std::floor(tag.GetCenter().y - h / 2);
    const float safeW = kBarIconW, aspectW = barSegW({"4:3", "Integer"}) + (space::sm + safeW) * 2,
                lookW = barSegW({"RGB", "S-video", "Composite"});
    bool changed = false;
    float y = y1;
    auto iconAt = [&](float at) {
        const ImRect b(ImVec2(at, y), ImVec2(at + safeW, y + h));
        dl->AddRectFilled(b.Min, b.Max, rgb(0x0e1014, 210), radius::button + 2);
        return b;
    };
    // Each group at its slot: its left and its row.
    float x = 0;
    auto at = [&](const GameBarFit::Slot& s) {
        x = s.x;
        y = s.row == 2 ? y1 + h + space::xs : y1;
        return s.row != 0;
    };
    if (at(fit.transport)) {
        const ImRect pr = iconAt(x);
        const bool can = canPause(st) || p.paused;
        const char* pauseTip = p.paused                  ? "Paused. Click to resume the game"
                               : p.captureScript.empty() ? "Pause needs framecapture.lua beside the editor"
                               : p.players >= 2          ? "Pause the game: every linked console together"
                                                         : "Pause the game";
        if (iconButton("game.pause", pr, p.paused ? icon::play : icon::pause, p.paused, pauseTip, color::textDim, can))
            setPaused(st, !p.paused);
        nameRect("game.pause", pr);
        const ImRect sr = iconAt(pr.Max.x + space::sm);
        const bool hasFrame = consoleGame(p, p.players >= 2 ? p.focus : 0).texture() != 0;
        if (iconButton(
                "game.screenshot", sr, icon::imageDown, false,
                hasFrame
                    ? "Save the frame as a PNG at the console's own resolution, without the overlay, guides, look or "
                      "crop: into the project's screenshots folder"
                    : "Save the frame as a PNG, once the game shows one",
                color::textDim, hasFrame))
            p.screenshot = true;
        nameRect("game.screenshot", sr);
    }
    if (at(fit.safe)) {
        const ImRect sr = iconAt(x);
        if (iconButton("game.safearea", sr, icon::squareDashed, p.tools.safeArea,
                       p.tools.safeArea ? "Safe area guides: on. Orange: action safe (90%), blue: title safe (80%). A "
                                          "TV may crop outside them"
                                        : "Show the safe area guides: what a TV's overscan may crop"))
            p.tools.safeArea = !p.tools.safeArea, changed = true;
        nameRect("game.safearea", sr);
        const ImRect cr = iconAt(sr.Max.x + space::sm);
        const int crop = std::clamp(p.tools.gameCrop, 0, 2);
        const char* cropTip =
            crop == 1 ? "Cropped to action safe (90%), as most TVs show it. Click for title safe (80%)"
            : crop == 2
                ? "Cropped to title safe (80%), what every TV shows. Click to show the whole frame"
                : "Crop the picture to action safe (90%), as most TVs show it; click again for title safe (80%)";
        if (iconButton("game.crop", cr, icon::crop, crop != 0, cropTip))
            p.tools.gameCrop = (crop + 1) % 3, changed = true;
        nameRect("game.crop", cr);
    }
    if (at(fit.aspect)) {
        const float segmentW = aspectW - (space::sm + safeW) * 2;
        const int a = segmented("game.aspect", ImVec2(x, y), {"4:3", "Integer"}, p.tools.tvAspect ? 0 : 1);
        if ((a == 0) != p.tools.tvAspect) p.tools.tvAspect = a == 0, changed = true;
        if (ImGui::IsMouseHoveringRect(ImVec2(x, y), ImVec2(x + segmentW, y + h)))
            tooltip(
                "4:3: as a TV shows every PS1 mode, whatever its width. Integer: the largest whole multiple of the "
                "console's frame that fits, square pixels, sharp (4:3 when even 1x does not fit)");
        x += segmentW + space::sm;
        // pcsx-redux reads its dithering setting once, at startup: the next Play.
        const ImRect dr = iconAt(x);
        const std::string ditherTip =
            std::string(p.tools.dither ? "Dithering: on, as the PS1 dithers shaded and blended polygons"
                                       : "Dithering: off, smooth shading the PS1 does not have") +
            (p.cons[0].emu.running() ? ". A change takes effect the next time Play starts"
                                     : ". Takes effect when Play starts");
        if (iconButton("game.dither", dr, icon::grip, p.tools.dither, ditherTip.c_str()))
            p.tools.dither = !p.tools.dither, changed = true;
        nameRect("game.dither", dr);
        // PolygonMode too (not the Scene view's wireframe): the next Play.
        const ImRect wr = iconAt(dr.Max.x + space::sm);
        const std::string wireTip =
            std::string(p.tools.wireframe ? "Wireframe: on, the consoles draw their polygons as outlines"
                                          : "Wireframe: off. Click to draw the consoles' polygons as outlines") +
            (p.cons[0].emu.running() ? ". A change takes effect the next time Play starts"
                                     : ". Takes effect when Play starts");
        if (iconButton("game.wireframe", wr, icon::box, p.tools.wireframe, wireTip.c_str()))
            p.tools.wireframe = !p.tools.wireframe, changed = true;
        nameRect("game.wireframe", wr);
    }
    if (at(fit.look)) {
        const ImVec2 lookAt(x, y);
        const int l = segmented("game.look", lookAt, {"RGB", "S-video", "Composite"}, std::clamp(p.tools.look, 0, 2));
        if (l != p.tools.look) p.tools.look = l, changed = true;
        if (ImGui::IsMouseHoveringRect(lookAt, lookAt + ImVec2(lookW, h)))
            tooltip(
                "The picture through an RGB, S-video or composite cable: chroma blurred across, scanlines in 240-line "
                "modes");
    }
    if (changed && !p.settingsFile.empty()) editor::savePlayTools(p.settingsFile, p.tools);
    scriptLine("game.dither", std::string("game: dither ") + (p.tools.dither ? "on" : "off"));
    scriptLine("game.wireframe", std::string("game: wireframe ") + (p.tools.wireframe ? "on" : "off"));
    scriptLine("game.display", std::string("game: display safe ") + (p.tools.safeArea ? "on" : "off") + " aspect " +
                                   (p.tools.tvAspect ? "4:3" : "integer") + " look " +
                                   editor::tv::lookName(editor::tv::Look(std::clamp(p.tools.look, 0, 2))));
}

static void gameViewButtons(State& st, ImRect tag, float maxX) {
    State::Play& p = st.play;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float h = size::field + 2, y = std::floor(tag.GetCenter().y - h / 2);
    bool changed = false;
    float x = maxX - kViewButtonsW;
    auto iconAt = [&](float at) {
        const ImRect b(ImVec2(at, y), ImVec2(at + kBarIconW, y + h));
        dl->AddRectFilled(b.Min, b.Max, rgb(0x0e1014, 210), radius::button + 2);
        return b;
    };
    const ImRect fr = iconAt(x);
    if (iconButton("game.showfps", fr, icon::gauge, p.tools.gameFps,
                   p.tools.gameFps ? "Frame rate: shown beside the tag. Click to hide it"
                                   : "Show the game's frame rate: how many new frames it shows a second"))
        p.tools.gameFps = !p.tools.gameFps, changed = true;
    nameRect("game.showfps", fr);
    const ImRect or_ = iconAt(fr.Max.x + space::sm);
    const int mode = std::clamp(p.tools.gameOverlay, 0, 2);
    static const char* const overlayIcon[] = {icon::appWindow, icon::panelTop, icon::eyeOff};
    const char* overlayTip =
        mode == 1
            ? "Buttons above and below the picture. Click to show them over it only while the pointer is on the game"
        : mode == 2 ? "Buttons show only while the pointer is on the game. Click to keep them over the picture"
                    : "Buttons over the picture. Click to move them into strips above and below it";
    if (iconButton("game.overlay", or_, overlayIcon[mode], mode != 0, overlayTip))
        p.tools.gameOverlay = (mode + 1) % 3, changed = true;
    nameRect("game.overlay", or_);
    const ImRect vr = iconAt(or_.Max.x + space::sm);
    const int i = p.players >= 2 ? p.focus : 0;
    const bool attached = consoleGame(p, i).attached();
    if (iconButton("game.vram", vr, icon::memoryStick, p.vramShown,
                   attached ? "Show the console's whole VRAM, live, in a window"
                            : "Show the console's VRAM, once pcsx-redux is up",
                   color::textDim, attached))
        p.vramOpen = true;
    nameRect("game.vram", vr);
    if (changed && !p.settingsFile.empty()) editor::savePlayTools(p.settingsFile, p.tools);
}

static GameLayout gameLayout(const State::Play& p, ImRect r, int rows) {
    GameLayout l;
    l.pic = r;
    const int mode = std::clamp(p.tools.gameOverlay, 0, 2);
    l.shown = mode != 2 || ImGui::IsMouseHoveringRect(r.Min, r.Max);
    l.strip = mode == 1;
    if (l.strip) {
        const float topH = space::md + 24 + space::sm + float(rows - 1) * (size::field + 2 + space::xs);
        const float bottomH = space::sm + 24 + space::sm;
        if (r.GetHeight() > topH + bottomH + 48) {
            l.top = ImRect(r.Min, ImVec2(r.Max.x, r.Min.y + topH));
            l.bottom = ImRect(ImVec2(r.Min.x, r.Max.y - bottomH), r.Max);
            l.pic = ImRect(ImVec2(r.Min.x, l.top.Max.y), ImVec2(r.Max.x, l.bottom.Min.y));
        } else
            l.strip = false;
    }
    l.hintBottom = l.strip ? l.bottom.Max.y - space::sm : l.pic.Max.y - space::md;
    return l;
}

// The chip beside a picture's tag: Paused, else the frame rate when shown
// (PlayTools::gameFps). Empty for none.
static std::string gameChipText(const State::Play& p, const GameView& game) {
    if (p.paused) return "Paused";
    if (!p.tools.gameFps) return {};
    const double fps = game.rate().fps();
    if (fps < 0) return "-- fps";
    char b[32];
    std::snprintf(b, sizeof b, "%.0f fps", fps);
    return b;
}

static float gameChip(ImDrawList* dl, ImVec2 at, const std::string& label, const State::Play& p, const GameView& game,
                      const std::string& name) {
    Fonts& f = fonts();
    const ImVec2 ls = measure(f.medium, type::label, label.c_str());
    const ImRect chip(at, at + ImVec2(ls.x + 20, 24));
    dl->AddRectFilled(chip.Min, chip.Max, p.paused ? rgb(0x5a3d0a, 230) : rgb(0x0e1014, 190), radius::pill);
    textCentered(dl, chip, f.medium, type::label, p.paused ? color::warn : color::text, label.c_str());
    interact(name.c_str(), chip);
    nameRect(name, chip);
    const double hz = game.rate().hz();
    char tip[400];
    std::snprintf(tip, sizeof tip,
                  "%sFrame rate: how many new frames the game shows a second, counted from the display area moving to "
                  "the buffer it has just drawn, over the last second. The console vblanks %.0f times a second. A game "
                  "showing more frames a second than the editor draws reads lower than it is.",
                  p.paused ? "Paused. " : "", hz < 0 ? 0.0 : hz);
    tooltip(tip);
    return chip.Max.x;
}

// One picture of the Game view in `r` (the whole view with 1 console, a
// console's part without its status line with more): the frame or `waiting`,
// the tag (`label`, lit when `active`), the Paused or frame rate chip, and
// with `bar` (the console with the keyboard) the view buttons, the display
// bar and Capture frame, placed as the overlay setting says.
static GameLayout gamePicture(State& st, ImDrawList* dl, ImRect r, int i, const char* label, bool active, bool bar,
                              const std::string& waiting, ImU32 waitingColour, const std::string& frameName) {
    Fonts& f = fonts();
    State::Play& p = st.play;
    GameView& game = p.cons[size_t(i)].game;
    const ImVec2 ls = measure(f.medium, type::label, label);
    const ImRect tag(r.Min + ImVec2(space::md, space::md), r.Min + ImVec2(space::md + ls.x + 20, space::md + 24));
    const std::string chip = gameChipText(p, game);
    // The chip keeps the width of its widest text, so the bar does not jump as the rate changes.
    const float chipW =
        chip.empty()
            ? 0
            : std::max({measure(f.medium, type::label, chip.c_str()).x, measure(f.medium, type::label, "000 fps").x,
                        measure(f.medium, type::label, "Paused").x}) +
                  20;
    const float flowX = tag.Max.x + space::sm + (chip.empty() ? 0 : chipW + space::sm);
    const float capW = p.captureScript.empty() ? 0
                                               : std::max(buttonWidth(icon::camera, "Capturing..."),
                                                          buttonWidth(icon::camera, "Capture frame")) +
                                                     space::sm;
    const float rightMax = r.Max.x - space::md - capW;
    const bool viewButtons = bar && flowX + kViewButtonsW <= rightMax;
    const float barMax = viewButtons ? rightMax - kViewButtonsW - space::sm : rightMax;
    const GameBarFit fit = bar ? gameBarFit(flowX, barMax, r.Max.x - space::md, tag.Min.x) : GameBarFit();
    const GameLayout l = gameLayout(p, r, fit.rows());

    dl->AddRectFilled(r.Min, r.Max, IM_COL32_BLACK, radius::window);
    if (l.strip) {
        dl->AddRectFilled(l.top.Min, l.top.Max, rgb(0x0e1014), radius::window, ImDrawFlags_RoundCornersTop);
        dl->AddRectFilled(l.bottom.Min, l.bottom.Max, rgb(0x0e1014), radius::window, ImDrawFlags_RoundCornersBottom);
        nameRect(p.players >= 2 ? "game.console" + std::to_string(i + 1) + ".striptop" : std::string("game.striptop"),
                 l.top);
        nameRect(
            p.players >= 2 ? "game.console" + std::to_string(i + 1) + ".stripbottom" : std::string("game.stripbottom"),
            l.bottom);
    }
    const GameFrame g = gameFrameRect(p, game, l.pic);
    if (unsigned tex = game.texture())
        drawGameFrame(p, dl, g, tex, frameName);
    else
        textCentered(dl, l.pic, f.regular, type::body, waitingColour,
                     cutTo(f.regular, type::body, waiting, l.pic.GetWidth() - space::md * 2).c_str());
    if (l.shown) {
        dl->AddRectFilled(tag.Min, tag.Max, active && i >= 0 && p.players >= 2 ? color::accent : rgb(0x0e1014, 190),
                          radius::pill);
        textCentered(
            dl, tag, f.medium, type::label,
            p.players >= 2 ? (active ? IM_COL32_WHITE : color::textDim) : (active ? color::text : color::textDim),
            label);
    }
    if (!chip.empty())
        gameChip(dl, l.shown ? ImVec2(tag.Max.x + space::sm, tag.Min.y) : tag.Min, chip, p, game,
                 p.players >= 2 ? "game.console" + std::to_string(i + 1) + ".fps" : std::string("game.fps"));
    if (bar && l.shown) {
        if (viewButtons) gameViewButtons(st, tag, rightMax);
        gameDisplayBar(st, tag, fit);
        // Capture frame, at the top right: one GPU frame into the Frame tab.
        if (!p.captureScript.empty()) {
            const char* capLabel = p.capturing ? "Capturing..." : "Capture frame";
            const float bw = buttonWidth(icon::camera, capLabel);
            const ImVec2 at(r.Max.x - space::md - bw, r.Min.y + space::md - 3);
            if (button("game.capture", at, icon::camera, capLabel, ButtonKind::Secondary, nullptr,
                       p.players >= 2 ? "Record the next frame this console draws and open it in the Frame tab"
                                      : "Record the next frame the game draws and open it in the Frame tab") &&
                !p.capturing)
                captureFrame(st);
        }
    }
    if (bar) {
        const GameView& gv = consoleGame(p, i);
        char rate[64];
        std::snprintf(rate, sizeof rate, "fps %.0f hz %.0f", gv.rate().fps(), gv.rate().hz());
        scriptLine("game.view", std::string("game: view overlay ") + editor::gameOverlayName(p.tools.gameOverlay) +
                                    (l.shown ? " shown" : " hidden") + " crop " +
                                    editor::gameCropName(p.tools.gameCrop) + " fps " +
                                    (p.tools.gameFps ? "on" : "off") + (p.paused ? " paused" : " running"));
        scriptLine("game.rate", std::string("game: ") + rate);
    }
    return l;
}

// One of the linked consoles: its picture, a "Console N" tag, the keys while
// it has them (the focused one is outlined), and its status line below: its
// relay slot and whose the room's authority is when relayed, then what its
// engine last reported of its link.
static void consolePanel(State& st, ImDrawList* dl, ImRect r, int i) {
    Fonts& f = fonts();
    State::Play& p = st.play;
    const GameView& game = consoleGame(p, i);
    const bool focused = p.focus == i;
    const ImRect area(r.Min, ImVec2(r.Max.x, r.Max.y - kLinkStatusH));
    const bool failed = i > 0 && !p.linkError.empty() && !consoleEmu(p, i).running();
    const std::string wait =
        failed                     ? p.linkError
        : p.starting == i && i > 0 ? (p.relayed ? "Waiting for console " + std::to_string(i) + " to reach the relay..."
                                                : std::string("Waiting for console 1's link..."))
        : p.starting > 0 && i > p.starting ? std::string("Starts after console ") + std::to_string(i)
                                           : std::string("Waiting for pcsx-redux...");
    const std::string name = "Console " + std::to_string(i + 1);
    const bool active = focused && p.gameFocus;
    // The display bar on the focused console.
    const GameLayout l =
        gamePicture(st, dl, area, i, name.c_str(), active, focused, wait, failed ? color::bad : color::textDim,
                    "game.console" + std::to_string(i + 1) + ".frame");
    const ImRect pic = l.strip ? area : l.pic;
    // The keys, shortened when the picture is narrow; the other console says how to take them.
    const char* full =
        "Arrows  \xc2\xb7  Z X A S  \xc2\xb7  Q W 1 2  \xc2\xb7  Enter Start  \xc2\xb7  Backspace Select";
    const char* brief = "Arrows  \xc2\xb7  Z X A S  \xc2\xb7  Enter Start";
    const char* info = active    ? full
                       : focused ? "Click to control this console"
                                 : "Click to control this console instead";
    const float room = pic.GetWidth() - space::md * 2 - 20;
    if (active && measure(f.regular, type::caption, info).x > room) info = brief;
    if (l.shown && measure(f.regular, type::caption, info).x <= room) {
        const ImVec2 is = measure(f.regular, type::caption, info);
        const ImRect chip(ImVec2(pic.Min.x + space::md, l.hintBottom - 24),
                          ImVec2(pic.Min.x + space::md + is.x + 20, l.hintBottom));
        dl->AddRectFilled(chip.Min, chip.Max, rgb(0x0e1014, 190), radius::pill);
        textCentered(dl, chip, f.regular, type::caption, color::textDim, info);
    }
    if (active) dl->AddRect(area.Min, area.Max, color::accent, radius::window, 0, 2.0f);
    // The link status line: what this console's engine last reported.
    const std::optional<editor::LinkStatus>& ls2 = p.cons[size_t(i)].link;
    std::string line;
    ImU32 dot = color::textFaint;
    if (!consoleEmu(p, i).running())
        line = "Not running";
    else if (!ls2)
        line = "Link: waiting for the game to report";
    else {
        line = editor::describeLinkStatus(*ls2, p.networkId);
        dot = ls2->linked()     ? color::good
              : ls2->state == 1 ? color::warn
              : ls2->state >= 3 ? color::bad
                                : color::textFaint;
    }
    if (p.relayed && consoleEmu(p, i).running()) {
        const std::optional<editor::relay::Connection> rc = relayConnection(p, i);
        const std::string relay = !rc          ? "Relay: not connected"
                                  : !rc->open  ? "Relay: disconnected"
                                  : rc->joined ? "Relay slot " + std::to_string(rc->slot) +
                                                     (rc->isAuthority() ? std::string(" \xc2\xb7 authority")
                                                      : rc->authority != editor::relay::kNoSlot
                                                          ? " \xc2\xb7 authority slot " + std::to_string(rc->authority)
                                                          : std::string())
                                               : "Relay: connected, no Hello yet";
        line = relay + " \xc2\xb7 " + line;
        if (!rc || !rc->open) dot = color::bad;
    }
    const ImRect sl(ImVec2(r.Min.x, area.Max.y), r.Max);
    const float y = sl.Min.y + (sl.GetHeight() - measure(f.regular, type::caption, "Ag").y) * 0.5f;
    dl->AddCircleFilled(ImVec2(sl.Min.x + 8, sl.GetCenter().y), 3.5f, dot, 12);
    const std::string shown = cutTo(f.regular, type::caption, line, sl.GetWidth() - 22);
    text(dl, ImVec2(sl.Min.x + 18, y), f.regular, type::caption, color::textDim, shown.c_str());
    const std::string id = "game.console" + std::to_string(i + 1);
    interact((id + ".status").c_str(), sl);
    nameRect(id, area);
    nameRect(id + ".status", sl);
    if (shown != line) tooltip(line.c_str());
    scriptLine(id.c_str(), "game: console " + std::to_string(i + 1) + (game.texture() ? " frames" : " waiting") +
                               (active ? " focused" : "") + " | " + line);
}

// The game as pcsx-redux shows it, 4:3 and letterboxed.
void gamePanel(State& st, ImDrawList* dl, ImRect r) {
    Fonts& f = fonts();
    State::Play& p = st.play;
    if (p.players >= 2) {
        const std::vector<ImRect> cr = consoleRects(r, p.players);
        for (int i = 0; i < p.players; ++i) consolePanel(st, dl, cr[size_t(i)], i);
        // The keyboard and pad go to the focused console only.
        const uint16_t pad = hostPad(p.gameFocus);
        for (int i = 0; i < p.players; ++i) p.cons[size_t(i)].game.setPads(p.focus == i ? pad : 0xffff, 0xffff);
        return;
    }
    const GameLayout l =
        gamePicture(st, dl, r, 0, "Game", p.gameFocus, true, "Waiting for pcsx-redux...", color::textDim, "game.frame");
    GameView& gv = p.cons[0].game;
    const ImRect g = gameFrameRect(p, gv, l.pic).rect;
    // The keyboard is the controller only while the Game view has focus; a gamepad always is.
    // A redux with the version 2 input fields gets every player (tools.input); one without, player 1's pad as before.
    const uint16_t pad = hostPad(p.gameFocus);
    {
        char padLine[32];
        std::snprintf(padLine, sizeof padLine, "game: pad %04x", unsigned(pad));
        scriptLine("game.pad", padLine);
    }
    const bool v2 = gv.inputV2();
    const editor::PlayInput& want = p.tools.input;
    std::vector<uint16_t> pads;
    if (v2) pads = hostGamepads();
    const editor::ControllerMap cmap = editor::mapControllers(
        want, v2 ? int(pads.size()) : (ImGui::GetIO().BackendFlags & ImGuiBackendFlags_HasGamepad ? 1 : 0), v2);
    if (gv.attached() && !v2 && !p.v1Noted) {
        p.v1Noted = true;
        if (want != editor::PlayInput{}) {
            const std::string why =
                "This pcsx-redux has no mouse or multitap input: Play gives player 1 the keyboard and a gamepad, "
                "as a pad, and ignores the Controllers settings";
            notify(st, why, false);
            scriptLine(nullptr, "play: " + why);
        }
    }
    const ImGuiIO& io = ImGui::GetIO();
    // The Controllers chip, at the bottom right across from the keys hint (the
    // top row is the tag's, the chips' and the display bar's); a click there,
    // or one that closes its list, is not the game's.
    const char* cl = "Controllers";
    const ImVec2 cs = measure(f.medium, type::caption, cl);
    const ImRect ctlChip(ImVec2(r.Max.x - space::md - cs.x - 34, l.hintBottom - 24),
                         ImVec2(r.Max.x - space::md, l.hintBottom));
    const bool clickFree = !(l.shown && ctlChip.Contains(ImGui::GetMousePos())) && !p.showControllers;
    if (p.showControllers && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ctlChip.Contains(ImGui::GetMousePos()))
        p.showControllers = false;
    if (!l.shown) p.showControllers = false;
    if (!v2 || cmap.mouse < 0 || !p.gameFocus || !gv.attached()) {
        if (p.mouseCaptured) releaseMouse(p);
    } else if (p.mouseCaptured && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        releaseMouse(p);
    } else if (!p.mouseCaptured && clickFree && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
               g.Contains(ImGui::GetMousePos()) &&
               ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
               !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
        p.mouseCaptured = true;
        p.mouseArmed = false;
        // Scripted runs move the pointer through ImGui, which relative mode would hide.
        if (!p.scripted)
            if (SDL_Window* win = SDL_GL_GetCurrentWindow())
                p.relativeMouse = SDL_SetWindowRelativeMouseMode(win, true);
        float dx, dy;
        if (p.relativeMouse) SDL_GetRelativeMouseState(&dx, &dy);  // start from here
        // The mouse is the game's now: the editor's pointer must not hover or click its own controls.
        if (p.relativeMouse) ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouse;
        scriptLine(nullptr, std::string("game: mouse captured") + (p.relativeMouse ? " relative" : ""));
    }
    if (v2) {
        editor::HostFrame fr;
        fr.keyboard = keyboardPad(p.gameFocus);
        fr.gamepads = pads;
        fr.mouseCaptured = p.mouseCaptured;
        if (p.mouseCaptured) {
            float dx = io.MouseDelta.x, dy = io.MouseDelta.y;
            bool left = io.MouseDown[0], right = io.MouseDown[1];
            if (p.relativeMouse) {
                const SDL_MouseButtonFlags b = SDL_GetRelativeMouseState(&dx, &dy);
                left = b & SDL_BUTTON_LMASK;
                right = b & SDL_BUTTON_RMASK;
            }
            if (!std::isfinite(dx) || !std::isfinite(dy)) dx = dy = 0;  // ImGui's delta with no pointer
            p.mouseRestX += dx;
            p.mouseRestY += dy;
            fr.mouseDX = int32_t(p.mouseRestX);
            fr.mouseDY = int32_t(p.mouseRestY);
            p.mouseRestX -= float(fr.mouseDX);
            p.mouseRestY -= float(fr.mouseDY);
            // The click that captured it is not the game's.
            if (!left && !right) p.mouseArmed = true;
            if (p.mouseArmed) fr.mouseButtons = (left ? 1u : 0u) | (right ? 2u : 0u);
        }
        gv.setInput(editor::shmInput(want, cmap, fr));
    } else {
        gv.setPads(pad, 0xffff);
    }
    // Which host device drives which player, behind ctlChip.
    {
        const std::vector<std::string> lines = editor::describeControllers(want, cmap, v2, p.mouseCaptured);
        if (l.shown) {
            const ui::Hit h = interact("game.controllers", ctlChip);
            nameRect("game.controllers", ctlChip);
            if (h.clicked) p.showControllers = !p.showControllers;
            dl->AddRectFilled(ctlChip.Min, ctlChip.Max, h.hovered ? rgb(0x262a33, 220) : rgb(0x0e1014, 190),
                              radius::pill);
            text(dl,
                 ImVec2(ctlChip.Min.x + 10,
                        ctlChip.GetCenter().y - measure(f.medium, type::caption, icon::gamepad).y * 0.5f),
                 f.medium, type::caption, p.showControllers ? color::accent : color::textDim, icon::gamepad);
            text(dl, ImVec2(ctlChip.Min.x + 26, ctlChip.GetCenter().y - cs.y * 0.5f), f.medium, type::caption,
                 p.showControllers ? color::text : color::textDim, cl);
            if (h.hovered && !p.showControllers)
                tooltip(
                    "Which keyboard, gamepad or mouse drives each player. Set the devices in the Scene panel's "
                    "Controllers.");
        }
        std::string all;
        for (const std::string& ln : lines) all += (all.empty() ? "" : " | ") + ln;
        scriptLine("game.controllers", "game: controllers " + std::string(v2 ? "v2" : "v1") + " | " + all);
        if (p.showControllers) {
            float wmax = 0, hsum = 0;
            for (const std::string& ln : lines) {
                const ImVec2 sz = measure(f.regular, type::caption, ln.c_str());
                wmax = std::max(wmax, sz.x);
                hsum += sz.y + 4;
            }
            // Above the chip, its right edge on the chip's.
            const ImRect panel(ImVec2(ctlChip.Max.x - wmax - 24, ctlChip.Min.y - space::xs - hsum - 14),
                               ImVec2(ctlChip.Max.x, ctlChip.Min.y - space::xs));
            dl->AddRectFilled(panel.Min, panel.Max, rgb(0x0e1014, 225), radius::window);
            nameRect("game.controllers.list", panel);
            float ly = panel.Min.y + 7;
            for (const std::string& ln : lines) {
                text(dl, ImVec2(panel.Min.x + 12, ly), f.regular, type::caption, color::textDim, ln.c_str());
                ly += measure(f.regular, type::caption, ln.c_str()).y + 4;
            }
        }
    }
    std::string mouseHint;
    if (v2 && cmap.mouse >= 0) {
        const std::string who = "player " + std::to_string(cmap.mouse + 1);
        mouseHint = p.mouseCaptured ? "Mouse captured as " + who + "  \xc2\xb7  Esc releases it"
                                    : "Click the game to capture the mouse as " + who;
    }
    const char* info = !mouseHint.empty() && (p.gameFocus || p.mouseCaptured) ? mouseHint.c_str()
                       : p.gameFocus ? "Arrows  ·  Z X A S  ·  Q W 1 2  ·  Enter Start  ·  Backspace Select"
                                     : "Click to control the game with the keyboard";
    ImVec2 is = measure(f.regular, type::caption, info);
    ImRect chip(ImVec2(r.Min.x + space::md, l.hintBottom - 24), ImVec2(r.Min.x + space::md + is.x + 20, l.hintBottom));
    if (l.shown) {
        dl->AddRectFilled(chip.Min, chip.Max, rgb(0x0e1014, 190), radius::pill);
        textCentered(dl, chip, f.regular, type::caption, color::textDim, info);
    }
    // Triangles the engine lost or bent lately, above that (over the
    // picture's bottom with the overlay in strips). It reports only when
    // there are some, every 60 frames, so a report much older than the gap
    // between the last two means there are none now.
    const bool lostNow = p.cons[0].emu.running() && p.lost && p.lost->any() &&
                         ImGui::GetTime() - p.lostAt <= std::max(3.0, 1.5 * p.lostGap);
    if (lostNow && l.shown) {
        const float above = l.strip ? l.pic.Max.y - space::sm : chip.Min.y - space::xs;
        const std::string lost = "Last 60 frames: " + editor::describeRenderLost(*p.lost);
        const float wrap = std::max(120.0f, r.GetWidth() - space::md * 2 - 20);
        const ImVec2 ts = f.regular->CalcTextSizeA(type::caption, FLT_MAX, wrap, lost.c_str());
        ImRect lr(ImVec2(r.Min.x + space::md, above - ts.y - 10), ImVec2(r.Min.x + space::md + ts.x + 20, above));
        dl->AddRectFilled(lr.Min, lr.Max, rgb(0x0e1014, 210), ts.y > 24 ? radius::window : radius::pill);
        dl->AddText(f.regular, type::caption, ImVec2(lr.Min.x + 10, lr.Min.y + 5), color::warn, lost.c_str(), nullptr,
                    wrap);
        interact("game.lost", lr);
        nameRect("game.lost", lr);
        tooltip(
            "Triangles this scene's geometry makes the console drop or draw wrong, counted by the development engine "
            "Play runs. Dropped, primitive buffer full: raise the scene's primitive buffer (Render buffers). Past the "
            "draw distance: raise the ordering table (scene, Render buffers) or add fog. Too close "
            "to the camera, squashed at the screen edge, drawn rough: large triangles near the camera; split big faces "
            "into smaller ones.");
    }
    scriptLine("game.lost", "game: lost " + (lostNow ? editor::describeRenderLost(*p.lost) : std::string("none")));
    if (p.gameFocus) dl->AddRect(r.Min, r.Max, color::accent, radius::window, 0, 2.0f);
}

}  // namespace mainscreen
