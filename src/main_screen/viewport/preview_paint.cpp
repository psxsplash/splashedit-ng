#include "main_screen/main_screen_internal.h"

namespace mainscreen {

// The VRAM window (the Game view's VRAM button): the whole 1024 x 512 VRAM
// of the console with the keyboard, live, at the largest whole scale that
// fits the editor (1x at least, smaller only when even that does not fit),
// the display area outlined, texture pages marked every 64 pixels, and the
// word under the pointer read out. Escape or Close shuts it.
void vramWindow(State& st, ImVec2 size) {
    State::Play& p = st.play;
    const int i = p.players >= 2 ? std::clamp(p.focus, 0, p.players - 1) : 0;
    const char* id = "##vramview";
    if (p.vramOpen) {
        p.vramOpen = false;
        if (consoleGame(p, i).attached()) ImGui::OpenPopup(id);
    }
    const float pad = space::lg, headH = 52;
    const float fitW = (size.x - 80 - pad * 2) / 1024.0f, fitH = (size.y - 80 - pad * 2 - headH) / 512.0f;
    const float fit = std::min(fitW, fitH);
    const float scale = fit >= 1 ? std::floor(fit) : std::max(0.25f, fit);
    const float w = 1024 * scale + pad * 2, h = 512 * scale + pad * 2 + headH;
    ImGui::SetNextWindowPos(ImVec2(size.x * 0.5f, size.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    pushPopupStyle();
    const bool open = ImGui::BeginPopupModal(id, nullptr,
                                             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings |
                                                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                                                 ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoResize);
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    for (int k = 0; k < editor::kMaxPlayers; ++k) p.cons[size_t(k)].game.setWantVram(open && k == i);
    p.vramShown = open;
    if (!open) return;
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const GameView& game = consoleGame(p, i);
    char scaleText[16];
    std::snprintf(scaleText, sizeof scaleText, scale == std::floor(scale) ? "%.0fx" : "%.2fx", scale);
    text(dl, o, f.semibold, type::title, color::text, "VRAM");
    const std::string sub = (p.players >= 2 ? "Console " + std::to_string(i + 1) + ", live. " : std::string("Live. ")) +
                            "1024 x 512, 16-bit words, shown " + scaleText + (p.paused ? ", paused" : "") +
                            ". The display area is outlined; lines mark the 64-pixel texture pages.";
    text(dl, ImVec2(o.x, o.y + 28), f.regular, type::caption, color::textDim, sub.c_str());
    bool close = !game.attached();
    {
        const float cw = buttonWidth(icon::x, "Close");
        if (button("vram.close", ImVec2(o.x + w - pad * 2 - cw, o.y), icon::x, "Close", ButtonKind::Secondary))
            close = true;
        nameRect("vram.close",
                 ImRect(ImVec2(o.x + w - pad * 2 - cw, o.y), ImVec2(o.x + w - pad * 2, o.y + size::field)));
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) close = true;
    const ImRect img(ImVec2(o.x, o.y + headH), ImVec2(o.x + 1024 * scale, o.y + headH + 512 * scale));
    dl->AddRectFilled(img.Min, img.Max, IM_COL32_BLACK);
    if (unsigned tex = game.vramTexture()) ui::addTextureImage(dl, (ImTextureID)(intptr_t)tex, img.Min, img.Max);
    for (int x = 64; x < 1024; x += 64)
        dl->AddLine(ImVec2(img.Min.x + x * scale, img.Min.y), ImVec2(img.Min.x + x * scale, img.Max.y),
                    IM_COL32(255, 255, 255, 28));
    dl->AddLine(ImVec2(img.Min.x, img.Min.y + 256 * scale), ImVec2(img.Max.x, img.Min.y + 256 * scale),
                IM_COL32(255, 255, 255, 28));
    if (game.width() > 0 && game.height() > 0) {
        // A 24-bit frame takes 3 bytes a pixel: 1.5 words.
        const float dw = float(game.width()) * (game.depth24() ? 1.5f : 1.0f), dx = float(game.displayX()),
                    dy = float(game.displayY());
        const ImVec2 a(img.Min.x + dx * scale, img.Min.y + dy * scale);
        dl->AddRect(a, a + ImVec2(dw * scale, float(game.height()) * scale), color::accent, 0, 0, 2.0f);
    }
    interact("vram.image", img);
    nameRect("vram.image", img);
    const ImVec2 m = ImGui::GetIO().MousePos;
    if (img.Contains(m) && game.vram().size() >= size_t(1024 * 512 * 2)) {
        const int vx = std::clamp(int((m.x - img.Min.x) / scale), 0, 1023),
                  vy = std::clamp(int((m.y - img.Min.y) / scale), 0, 511);
        const size_t at = (size_t(vy) * 1024 + size_t(vx)) * 2;
        const unsigned v = game.vram()[at] | game.vram()[at + 1] << 8;
        char tip[96];
        std::snprintf(tip, sizeof tip, "x %d, y %d: 0x%04x (r %u g %u b %u%s), texture page %d", vx, vy, v, v & 31,
                      v >> 5 & 31, v >> 10 & 31, v & 0x8000 ? ", mask" : "", vx / 64 + (vy / 256) * 16);
        tooltip(tip);
    }
    scriptLine("vram", std::string("vram: open console ") + std::to_string(i + 1) + " scale " + scaleText +
                           " texture " + (game.vramTexture() ? "live" : "waiting"));
    if (close) {
        scriptLine("vram", "vram: closed");
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

// While a game runs the middle panel splits in two, the tab in front (Scene,
// UI, Tilemap or a script) and Game, both live: the scene stays editable while
// the game plays. Side by side when there is room, stacked otherwise; the bar
// between them drags. A click in either one gives it the keyboard. Returns the
// tab's part.
ImRect splitViewport(State& st, ImDrawList* dl, ImRect r) {
    State::Play& p = st.play;
    // Whichever way gives the 4:3 game the bigger picture at an even split.
    const float g = size::gutter, w = r.GetWidth(), h = r.GetHeight();
    const bool across = std::min((w - g) / 2, h * 4 / 3) > std::min(w, (h - g) / 2 * 4 / 3);
    const float len = across ? w : h;
    const float lo = 160, hi = std::max(lo, len - g - 160);
    float at = std::clamp(len * p.split, lo, hi);
    ImRect bar = across ? ImRect(ImVec2(r.Min.x + at, r.Min.y), ImVec2(r.Min.x + at + g, r.Max.y))
                        : ImRect(ImVec2(r.Min.x, r.Min.y + at), ImVec2(r.Max.x, r.Min.y + at + g));
    ImGui::SetCursorScreenPos(bar.Min);
    ImGui::InvisibleButton("##vpsplit", ImMax(bar.GetSize(), ImVec2(1, 1)));
    nameRect("viewport.split", bar);  // scripted tests drag it (--mousedown @viewport.split)
    if (ImGui::IsItemHovered() || ImGui::IsItemActive())
        ImGui::SetMouseCursor(across ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
    if (ImGui::IsItemActive()) {
        float d = across ? ImGui::GetIO().MouseDelta.x : ImGui::GetIO().MouseDelta.y;
        at = std::clamp(at + d, lo, hi);
        p.split = at / len;
    }
    ImRect scene = across ? ImRect(r.Min, ImVec2(r.Min.x + at, r.Max.y)) : ImRect(r.Min, ImVec2(r.Max.x, r.Min.y + at));
    ImRect game = across ? ImRect(ImVec2(bar.Max.x, r.Min.y), r.Max) : ImRect(ImVec2(r.Min.x, bar.Max.y), r.Max);
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
        (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right) ||
         ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
        if (game.Contains(ImGui::GetMousePos())) p.gameFocus = true;
        if (scene.Contains(ImGui::GetMousePos())) p.gameFocus = false;
        if (p.players >= 2) {
            const std::vector<ImRect> cr = consoleRects(game, p.players);
            for (int i = 0; i < p.players; ++i)
                if (cr[size_t(i)].Contains(ImGui::GetMousePos())) p.focus = i;
        }
    }
    gamePanel(st, dl, game);
    return scene;
}

// The same pose as far as the console can tell: the preview samples in its
// fixed point, so a key on the scene's own pose comes back rounded. Within
// one position step (gte / 4096 world units) and half an angle step on each
// axis (180 / 2048 degrees) it is the scene's own.
bool samePose(const splash::FlatObject& a, const splash::FlatObject& b, float gte) {
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j)
            if (std::fabs(a.localToWorld.m[i][j] - b.localToWorld.m[i][j]) > (j == 3 ? gte / 4096.0f + 1e-4f : 5e-3f))
                return false;
    return (a.object->mesh.has_value() == b.object->mesh.has_value());
}

// The camera a cutscene's camera tracks put at the scrub head: a frustum
// (Unity camera axes, 4:3) with a camera icon at the eye.
void previewCamera(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, const editor::Preview& p) {
    if (!p.cameraPosition && !p.cameraRotation && !p.cameraH) return;
    const splash::Vec3 eye = p.cameraPosition.value_or(splash::Vec3{});
    const splash::Quat q = editor::quatEuler(p.cameraRotation.value_or(splash::Vec3{}));
    const splash::Vec3 f = splash::rotate(q, {0, 0, 1}), u = splash::rotate(q, {0, 1, 0}),
                       rt = splash::rotate(q, {1, 0, 0});
    // A Camera H track sets the projection distance: half the 240 lines over H
    // is the half height at distance 1 (camera.cpp projects with H).
    const float d = 1.2f, hh = d * (p.cameraH ? 120.0f / std::max(1.0f, *p.cameraH) : 0.45f), hw = hh * 4.0f / 3.0f;
    const ImU32 col = rgb(0x5ccfe0);
    ImVec2 e, c[4];
    if (!view.project(toGl(eye), mn, sz, &e)) return;
    const float sx[4] = {-1, 1, 1, -1}, sy[4] = {1, 1, -1, -1};
    for (int i = 0; i < 4; ++i)
        if (!view.project(toGl(eye + f * d + rt * (hw * sx[i]) + u * (hh * sy[i])), mn, sz, &c[i])) return;
    for (int i = 0; i < 4; ++i) {
        dl->AddLine(e, c[i], col, 1.5f);
        dl->AddLine(c[i], c[(i + 1) % 4], col, 1.5f);
    }
    // The up side, so a rolled camera reads as one.
    ImVec2 top;
    if (view.project(toGl(eye + f * d + u * (hh * 1.4f)), mn, sz, &top))
        dl->AddTriangleFilled(c[0], c[1], top, (col & 0x00ffffffu) | (150u << IM_COL32_A_SHIFT));
    ImGui::PushID("previewCamera");
    sceneIcon(dl, view, mn, sz, toGl(eye), icon::camera, col);
    ImGui::PopID();
}

// The screen effect tracks at the scrub head, over the Scene view as the
// console would draw them over its picture: the fade colour at the fade's
// share, the letterbox bars (their pixels of the 240 lines, scaled to the
// view's height), and a caption naming shake and trail, which a still frame
// cannot show. Prints "screenfx: preview ..." when what it shows changes.
void previewScreen(ImDrawList* dl, ImVec2 mn, ImVec2 sz, const editor::Preview& p) {
    static std::string reported;
    const editor::ScreenPose& s = p.screen;
    if (s.empty()) {
        if (!reported.empty()) std::printf("screenfx: preview none\n");
        reported.clear();
        return;
    }
    nameRect("screenfx.preview", ImRect(mn, ImVec2(mn.x + sz.x, mn.y + sz.y)));  // the view it covers, for tests
    const std::array<float, 3> c = s.fadeColor.value_or(std::array<float, 3>{0, 0, 0});
    auto byte = [](float v) { return int(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    const float fade = std::clamp(s.fade.value_or(0.0f), 0.0f, 1.0f);
    if (fade > 0)
        dl->AddRectFilled(mn, ImVec2(mn.x + sz.x, mn.y + sz.y),
                          IM_COL32(byte(c[0]), byte(c[1]), byte(c[2]), byte(fade)));
    const float bar = std::clamp(s.letterbox.value_or(0.0f), 0.0f, 120.0f) * sz.y / 240.0f;
    if (bar > 0) {
        dl->AddRectFilled(mn, ImVec2(mn.x + sz.x, mn.y + bar), IM_COL32(0, 0, 0, 255));
        dl->AddRectFilled(ImVec2(mn.x, mn.y + sz.y - bar), ImVec2(mn.x + sz.x, mn.y + sz.y), IM_COL32(0, 0, 0, 255));
    }
    char line[160];
    std::snprintf(line, sizeof line, "fade %d%% #%02X%02X%02X letterbox %d shake %d trail %s", int(fade * 100 + 0.5f),
                  byte(c[0]), byte(c[1]), byte(c[2]), int(std::lround(s.letterbox.value_or(0.0f))),
                  int(std::lround(s.shake.value_or(0.0f))), s.trail.value_or(false) ? "on" : "off");
    // In view when the picture is enlarged past the panel.
    ImRect seen(mn, ImVec2(mn.x + sz.x, mn.y + sz.y - bar));
    seen.ClipWith(ImGui::GetCurrentWindow()->ClipRect);
    const ImVec2 at(seen.Min.x + 8, seen.Max.y - 22);
    const float lw = ImGui::CalcTextSize("Screen  ").x;
    dl->AddRectFilled(ImVec2(at.x - 4, at.y - 2), ImVec2(at.x + lw + ImGui::CalcTextSize(line).x + 4, at.y + 18),
                      IM_COL32(0, 0, 0, 170), 3);
    dl->AddText(at, rgb(0xe8a33c), "Screen");
    dl->AddText(ImVec2(at.x + lw, at.y), rgb(0xffffff), line);
    if (reported != line) std::printf("screenfx: preview %s\n", (reported = line).c_str());
}

// The Paint tool in the Scene view (#199): its settings bar at `at` (colour,
// radius, strength, falloff, Fill, and under it a row with Bake occlusion and
// its distance and strength (#305); named paint.*), the brush circle on the
// selected mesh under the cursor, strokes and Ctrl+click sampling. Scripted
// checks read "vpaint:" lines: the brush when it changes, each stroke, fill,
// sample and occlusion bake.
void paintTool(State& st, ImDrawList* dl, viewport::Ps1View& view, ImRect r, ImVec2 at, editor::Document& doc,
               int chrome, int scene) {
    Fonts& f = fonts();
    ImGuiContext& g = *GImGui;
    ImGuiIO& io = ImGui::GetIO();
    editor::PaintBrush& brush = st.paintBrush;
    auto hex = [](editor::Rgb c) { return ui::colourHex({c[0] / 255.f, c[1] / 255.f, c[2] / 255.f}); };
    const std::vector<editor::ObjectPath> targets = editor::paintTargets(doc);

    // The settings bar.
    dl->ChannelsSetCurrent(chrome);
    const float h = 36, fw = 58, pad = 6;
    const char* labels[3] = {"Radius", "Strength", "Falloff"};
    float lw[3];
    for (int i = 0; i < 3; ++i) lw[i] = measure(f.medium, type::caption, labels[i]).x;
    const float colW = 92, fillW = buttonWidth(icon::paintBucket, "Fill");
    const char* aoLabels[2] = {"Distance", "Strength"};
    const float aoLw[2] = {measure(f.medium, type::caption, aoLabels[0]).x,
                           measure(f.medium, type::caption, aoLabels[1]).x};
    const float bakeW = buttonWidth(icon::sun, "Bake occlusion");
    // colour, then a label and field each, then Fill.
    const float barW = pad + colW + pad + (pad * 2 + fw) * 3 + lw[0] + lw[1] + lw[2] + pad * 2 + fillW + pad;
    const ImRect bar(at, at + ImVec2(barW, h));
    dl->AddRectFilled(bar.Min, bar.Max, rgb(0x0e1014, 210), radius::button + 2);
    dl->AddRect(bar.Min, bar.Max, rgb(0xffffff, 14), radius::button + 2);
    nameRect("paint.bar", bar);
    // Under it, the occlusion bake: its button, then distance and strength.
    const float aoBarW = pad + bakeW + pad + (pad * 2 + fw) * 2 + aoLw[0] + aoLw[1] + pad;
    const ImRect aoBar(ImVec2(at.x, bar.Max.y + 4), ImVec2(at.x + aoBarW, bar.Max.y + 4 + h));
    dl->AddRectFilled(aoBar.Min, aoBar.Max, rgb(0x0e1014, 210), radius::button + 2);
    dl->AddRect(aoBar.Min, aoBar.Max, rgb(0xffffff, 14), radius::button + 2);
    nameRect("paint.aobar", aoBar);
    float x = bar.Min.x + pad;
    const float fy = bar.Min.y + (h - size::field) / 2;
    const std::array<float, 3> cf{brush.color[0] / 255.f, brush.color[1] / 255.f, brush.color[2] / 255.f};
    const ImRect colRow(ImVec2(x, fy), ImVec2(x + colW, fy + size::field));
    const ColorFieldHit colHit = colorField("paintcol", colRow, cf, "paint.color");
    nameRect("paint.color", colRow);
    auto toBytes = [](const std::array<float, 3>& c) {
        editor::Rgb b;
        for (int k = 0; k < 3; k++) b[size_t(k)] = uint8_t(std::lround(std::clamp(c[size_t(k)], 0.f, 1.f) * 255));
        return b;
    };
    if (colHit.pasted) brush.color = toBytes(*colHit.pasted);
    if (colHit.clicked) ImGui::OpenPopup("##paintcolpick");
    placePopupBelow("##paintcolpick", colRow);
    pushPopupStyle();
    if (ImGui::BeginPopup("##paintcolpick")) {
        float c[3] = {cf[0], cf[1], cf[2]};
        ImGui::SetNextItemWidth(220);
        if (ImGui::ColorPicker3(
                "##paintcolwheel", c,
                ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_NoAlpha))
            brush.color = toBytes({c[0], c[1], c[2]});
        nameRect("paint.colorpick", ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    x += colW + pad;
    float* values[3] = {&brush.radius, &brush.strength, &brush.falloff};
    const char* ids[3] = {"paintradius", "paintstrength", "paintfalloff"};
    const char* names[3] = {"paint.radius", "paint.strength", "paint.falloff"};
    for (int i = 0; i < 3; ++i) {
        x += pad;
        text(dl, ImVec2(x, bar.Min.y + (h - type::caption) / 2 - 1), f.medium, type::caption, color::textDim,
             labels[i]);
        x += lw[i] + pad;
        const ImRect fr(ImVec2(x, fy), ImVec2(x + fw, fy + size::field));
        nameRect(names[i], fr);
        float nv = *values[i];
        if (numberField(ids[i], fr, fmtShort(nv, 2).c_str(), i == 0 ? "m" : nullptr, 0, nullptr, &nv).changed)
            *values[i] = i == 0 ? std::clamp(nv, 0.01f, 100.f) : std::clamp(nv, 0.f, 1.f);
        x += fw;
    }
    x += pad * 2;
    {
        // button() names its rect by its id: paint.fill.
        const ImVec2 bp(x, bar.Min.y + (h - size::field - 6) / 2);
        if (button("paint.fill", bp, icon::paintBucket, "Fill", ButtonKind::Secondary, nullptr,
                   "Sets every vertex of the selected meshes to the brush colour, one undo step")) {
            const int n = editor::fillPaint(doc, targets, brush.color);
            if (namedRectsOn()) std::printf("vpaint: fill %d %s\n", n, hex(brush.color).c_str()), std::fflush(stdout);
        }
        x += fillW + pad;
    }
    // The occlusion bake's row: the button, then its distance and strength.
    editor::OcclusionBake& ao = st.paintAo;
    {
        // button() names its rect by its id: paint.aobake.
        const ImVec2 bp(aoBar.Min.x + pad, aoBar.Min.y + (h - size::field - 6) / 2);
        if (button("paint.aobake", bp, icon::sun, "Bake occlusion", ButtonKind::Secondary, nullptr,
                   "Darkens the selected meshes where the scene's geometry closes in around them (ambient occlusion), "
                   "multiplied into the colours they show now: they become Painted, one undo step")) {
            const auto t0 = std::chrono::steady_clock::now();
            const int n = editor::bakeOcclusion(doc, targets, ao);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (namedRectsOn())
                std::printf("vpaint: aobake %d distance %.3f strength %.3f rays %d ms %.1f\n", n, double(ao.distance),
                            double(ao.strength), ao.rays, ms),
                    std::fflush(stdout);
        }
    }
    float ax = aoBar.Min.x + pad + bakeW + pad;
    const float afy = aoBar.Min.y + (h - size::field) / 2;
    float* aoValues[2] = {&ao.distance, &ao.strength};
    const char* aoIds[2] = {"paintaodist", "paintaostrength"};
    const char* aoNames[2] = {"paint.aodist", "paint.aostrength"};
    const char* aoTips[2] = {
        "Bake occlusion: how far away, in metres, geometry still shades a vertex",
        "Bake occlusion: how dark a fully enclosed vertex gets, 0 changes nothing, 1 takes it to black"};
    for (int i = 0; i < 2; ++i) {
        ax += pad;
        text(dl, ImVec2(ax, aoBar.Min.y + (h - type::caption) / 2 - 1), f.medium, type::caption, color::textDim,
             aoLabels[i]);
        ax += aoLw[i] + pad;
        const ImRect fr(ImVec2(ax, afy), ImVec2(ax + fw, afy + size::field));
        nameRect(aoNames[i], fr);
        float nv = *aoValues[i];
        if (numberField(aoIds[i], fr, fmtShort(nv, 2).c_str(), i == 0 ? "m" : nullptr, 0, nullptr, &nv).changed)
            *aoValues[i] = i == 0 ? std::clamp(nv, 0.1f, 20.f) : std::clamp(nv, 0.f, 1.f);
        tooltip(aoTips[i]);
        ax += fw;
    }
    if (namedRectsOn()) {
        static std::string last;
        char buf[160];
        std::snprintf(buf, sizeof buf, "vpaint: brush %s radius %.3f strength %.3f falloff %.3f",
                      hex(brush.color).c_str(), double(brush.radius), double(brush.strength), double(brush.falloff));
        if (last != buf) last = buf, std::printf("%s\n", buf), std::fflush(stdout);
    }

    // Why nothing is painted, when nothing selected can be.
    if (targets.empty()) {
        std::string note = "Paint: select a mesh to paint its vertex colours";
        if (doc.selection())
            if (const std::string why = editor::paintRefusal(doc, *doc.selection()); !why.empty())
                note = "Paint: not this object, " + why;
        const ImVec2 ns = measure(f.regular, type::caption, note.c_str());
        const ImRect nc(ImVec2(r.Min.x + space::md, r.Max.y - space::md - 24 - space::sm - 24),
                        ImVec2(r.Min.x + space::md + ns.x + 20, r.Max.y - space::md - 24 - space::sm));
        dl->AddRectFilled(nc.Min, nc.Max, rgb(0x0e1014, 190), radius::pill);
        textCentered(dl, nc, f.regular, type::caption, color::textDim, note.c_str());
        nameRect("vp.painthint", nc);
        if (st.paintStroke.active) editor::endPaintStroke(st.paintStroke, doc);
        return;
    }

    // The brush under the cursor, the stroke and Ctrl+click.
    const ImGuiID wid = ImGui::GetID("##vertexpaint");
    editor::PaintStroke& ps = st.paintStroke;
    static bool sampling = false;  // a Ctrl+click holds the mouse until release
    static std::optional<splash::Vec3> lastHit;
    static splash::Vec3 firstHit;
    const bool active = g.ActiveId == wid;
    if (active) ImGui::KeepAliveID(wid);
    std::optional<editor::PaintHit> hit;
    if (r.Contains(io.MousePos) && !bar.Contains(io.MousePos) && !aoBar.Contains(io.MousePos)) {
        viewport::Vec3 ro, rd;
        view.ray(io.MousePos, r.Min, r.GetSize(), &ro, &rd);
        hit = editor::paintHit(doc, targets, {ro.x, ro.y, -ro.z}, {rd.x, rd.y, -rd.z}, st.cullBack,
                               view.cameraRotation());
    }
    auto print = [](const std::string& s) {
        if (!namedRectsOn()) return;
        std::printf("vpaint: %s\n", s.c_str());
        std::fflush(stdout);
    };
    auto v3 = [](splash::Vec3 v) {
        char buf[96];
        std::snprintf(buf, sizeof buf, "%.3f,%.3f,%.3f", double(v.x), double(v.y), double(v.z));
        return std::string(buf);
    };
    // One application per stretch of a brush quarter, so a fast drag leaves no gaps.
    auto paintTo = [&](splash::Vec3 to) {
        if (lastHit) {
            const splash::Vec3 d = to - *lastHit;
            const int n = std::clamp(int(splash::magnitude(d) / std::max(brush.radius * 0.25f, 0.01f)), 1, 256);
            for (int i = 1; i <= n; ++i)
                editor::stepPaintStroke(ps, doc, *lastHit + d * (float(i) / float(n)), view.cameraRotation());
        } else {
            editor::stepPaintStroke(ps, doc, to, view.cameraRotation());
        }
        lastHit = to;
    };
    if (hit && !active && gizmoMayHover(false, r)) {
        ImGui::SetHoveredID(wid);
        if (ImGui::IsMouseClicked(0)) {
            ImGui::SetActiveID(wid, g.CurrentWindow);
            ImGui::FocusWindow(g.CurrentWindow);
            if (io.KeyCtrl) {
                sampling = true;
                brush.color = hit->color;
                print("sampled " + hex(hit->color) + " on " + doc.object(hit->path)->name + " at " + v3(hit->world));
            } else {
                sampling = false;
                editor::beginPaintStroke(ps, doc, targets, brush);
                lastHit.reset();
                firstHit = hit->world;
                paintTo(hit->world);
            }
        }
    } else if (active) {
        if (ImGui::IsMouseDown(0)) {
            if (!sampling && ps.active && hit) paintTo(hit->world);
        } else {
            if (!sampling && ps.active) {
                print("stroke steps " + std::to_string(ps.steps) + " objects " + std::to_string(ps.paths.size()) +
                      " from " + v3(firstHit) + " to " + v3(lastHit ? *lastHit : firstHit) + " radius " +
                      fmtShort(brush.radius, 3));
                editor::endPaintStroke(ps, doc);
            }
            sampling = false;
            ImGui::ClearActiveID();
        }
    } else if (ps.active) {
        editor::endPaintStroke(ps, doc);
    }

    // The brush circle in the plane of the face under the cursor, lifted a
    // little towards it, and its full strength ring dimmer.
    if (hit) {
        dl->ChannelsSetCurrent(scene);
        const splash::Vec3 n = hit->normal;
        const splash::Vec3 u =
            splash::normalized(std::fabs(n.y) < 0.9f ? splash::cross(n, {0, 1, 0}) : splash::cross(n, {1, 0, 0}));
        const splash::Vec3 v = splash::cross(n, u);
        const splash::Vec3 c = hit->world + n * 0.02f;
        const ImU32 col = rgb(brush.color[0] << 16 | brush.color[1] << 8 | brush.color[2]);
        auto ring = [&](float rad, ImU32 rc, float thick) {
            if (rad <= 0) return;
            ImVec2 pts[64];
            for (int k = 0; k < 64; k++) {
                const float a = float(k) / 64.f * 6.2831853f;
                if (!view.project(toGl(c + u * (std::cos(a) * rad) + v * (std::sin(a) * rad)), r.Min, r.GetSize(),
                                  &pts[k]))
                    return;
            }
            dl->AddPolyline(pts, 64, rc, ImDrawFlags_Closed, thick);
        };
        ring(brush.radius, rgb(0x000000, 150), 4.f);
        ring(brush.radius, rgb(0xffffff, 230), 2.f);
        ring(brush.radius * (1 - std::clamp(brush.falloff, 0.f, 1.f)), rgb(0xffffff, 110), 1.2f);
        ImVec2 cp;
        if (view.project(toGl(hit->world), r.Min, r.GetSize(), &cp)) {
            dl->AddCircleFilled(cp, 5.f, col);
            dl->AddCircle(cp, 5.f, rgb(0xffffff, 230), 0, 1.5f);
            nameRect("vp.brush", ImRect(cp - ImVec2(5, 5), cp + ImVec2(5, 5)));
        }
    }
}

}  // namespace mainscreen
