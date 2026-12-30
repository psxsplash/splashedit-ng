#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <functional>

#include "editor/blocks/view_internal.hh"
#include "editor/blocks_view.hh"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui {

using namespace theme;
using namespace blocks_detail;

BlocksView::Result BlocksView::draw(ImDrawList* dl, ImRect r, bool* focused, const Context& context) {
    Result res;
    Fonts& f = fonts();
    ImGuiIO& io = ImGui::GetIO();
    ImFont* font = f.medium;
    const float fs = type::label;
    const blk::TextWidth tw = [font, fs](std::string_view s) {
        return font->CalcTextSizeA(fs, FLT_MAX, 0, s.data(), s.data() + s.size()).x;
    };
    const blk::Metrics m;
    const ImVec2 mouse = io.MousePos;
    ImGui::PushID("blocks");

    const bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !popup) *focused = r.Contains(mouse);

    if (!error.empty()) {
        const char* what = "This file is not a block script the editor can read.";
        const float y = r.GetCenter().y - 30;
        const float w = measure(f.semibold, type::title, what).x;
        text(dl, ImVec2(r.GetCenter().x - w * 0.5f, y), f.semibold, type::title, color::text, what);
        const float ew = std::min(measure(f.regular, type::label, error.c_str()).x, r.GetWidth() - 40);
        dl->PushClipRect(ImVec2(r.Min.x + 20, y + 24), ImVec2(r.Max.x - 20, y + 48), true);
        text(dl, ImVec2(r.GetCenter().x - ew * 0.5f, y + 28), f.regular, type::label, color::bad, error.c_str());
        dl->PopClipRect();
        ImGui::PopID();
        return res;
    }

    const ImRect status(ImVec2(r.Min.x, r.Max.y - kStatusH), r.Max);
    const ImRect palette(r.Min, ImVec2(r.Min.x + kPaletteW, status.Min.y));
    // The column narrows before the canvas goes under 240 px.
    const float colW = std::round(std::clamp(r.GetWidth() - kPaletteW - 240, 200.0f, kColumnW));
    const ImRect column(ImVec2(r.Max.x - colW, r.Min.y), ImVec2(r.Max.x, status.Min.y));
    const ImRect canvas(ImVec2(palette.Max.x + 1, r.Min.y), ImVec2(column.Min.x - 1, status.Min.y));
    const splash::BlockScript& cur = m_history.current();
    auto originNow = [&] {
        return ImVec2(std::round(canvas.Min.x + space::xl - m_scroll.x),
                      std::round(canvas.Min.y + space::xl - m_scroll.y));
    };

    // --- The palette's contents, in palette coordinates ---
    // Category chips wrap at the top; the list under them scrolls.
    const std::vector<std::string_view>& cats = splash::blockCategories();
    std::vector<ImRect> chips;
    {
        float x = palette.Min.x + space::md, y = palette.Min.y + space::md;
        for (std::string_view c : cats) {
            const std::string name(c);
            const float w =
                space::sm + 8 + space::xs + 2 + measure(f.medium, type::caption, name.c_str()).x + space::sm + 2;
            if (x + w > palette.Max.x - space::md && x > palette.Min.x + space::md) {
                x = palette.Min.x + space::md;
                y += 22 + space::xs;
            }
            chips.push_back(ImRect(ImVec2(x, y), ImVec2(x + w, y + 22)));
            x += w + space::xs;
        }
    }
    const float listTop = (chips.empty() ? palette.Min.y : chips.back().Max.y) + space::md;
    const ImRect list(ImVec2(palette.Min.x, listTop), palette.Max);
    splash::BlockScript pal;
    std::vector<PaletteItem> palItems;
    std::vector<float> catY;  // each category header's top
    {
        float y = space::xs;
        auto add = [&](splash::Block b, std::string name, std::string_view c) {
            splash::BlockStack st{space::md + 2, y, {std::move(b)}};
            y += blk::stackSize(st, tw, m).second + space::sm + 2;
            pal.stacks.push_back(std::move(st));
            palItems.push_back({std::move(name), c});
        };
        const std::vector<splash::BlockVariable>& vars = cur.variables;
        for (std::string_view c : cats) {
            catY.push_back(y);
            y += 26;
            // Variables: a reporter per variable first, ready to drop in.
            if (c == "Variables")
                for (const splash::BlockVariable& v : vars)
                    add(splash::Block{"var", v.name, {}, {}}, "var." + v.name, c);
            for (const splash::BlockSpec& s : splash::blockCatalogue()) {
                if (s.category != c) continue;
                splash::Block b = blk::newBlock(s.op);
                // set and change come with the first variable chosen.
                if (s.field == splash::BlockField::Variable && s.kind != splash::BlockKind::Reporter && !vars.empty())
                    b.field = vars[0].name;
                add(std::move(b), std::string(s.op), c);
            }
            y += space::md;
        }
        m_paletteHeight = y;
    }
    auto clampPalette = [&] {
        m_paletteScroll = std::clamp(m_paletteScroll, 0.0f, std::max(0.0f, m_paletteHeight - list.GetHeight()));
    };
    clampPalette();
    const blk::Layout palL = blk::layout(pal, tw, m);
    auto paletteOrigin = [&] { return ImVec2(list.Min.x, std::round(list.Min.y - m_paletteScroll)); };

    // --- Input ---
    Hit canvasHit = interact("##canvas", canvas);
    Hit paletteHit = interact("##palette", list);
    // The block whose help the status line shows: the one under the pointer
    // (palette or canvas), else the selected one.
    const splash::BlockSpec* help = nullptr;
    if (paletteHit.hovered && !m_drag.on) {
        const ImVec2 po = paletteOrigin();
        for (size_t i = 0; i < palL.stacks.size() && !help; i++)
            if (screen(palL.stacks[i].rect, po).Contains(io.MousePos))
                help = splash::findBlockSpec(pal.stacks[i].blocks[0].op);
        if (help) tooltip(std::string(help->help).c_str());
    }
    bool typing = !m_editing.empty() && textEditing(kFieldId);
    for (size_t i = 0; i < cur.variables.size() && !typing; i++) {
        const std::string id = "blocks.var." + std::to_string(i) + ".";
        typing = textEditing((id + "name").c_str()) || textEditing((id + "value").c_str());
    }
    const blk::Layout curL = blk::layout(cur, tw, m);

    // The keyboard first, so a frame's undo comes before its edits.
    if (*focused && !typing && m_picking.empty() && m_colouring.empty() && !m_drag.on) {
        const bool ctrl = io.KeyCtrl, shift = io.KeyShift;
        if (ctrl && !shift && ImGui::IsKeyPressed(ImGuiKey_Z, true)) {
            if (m_history.undo()) {
                res.ops.push_back({Result::Op::Undo, splash::saveBlocks(m_history.current())});
                m_selected = m_editing = {};
            }
        } else if (ctrl &&
                   ((shift && ImGui::IsKeyPressed(ImGuiKey_Z, true)) || ImGui::IsKeyPressed(ImGuiKey_Y, true))) {
            if (m_history.redo()) {
                res.ops.push_back({Result::Op::Redo, splash::saveBlocks(m_history.current())});
                m_selected = m_editing = {};
            }
        }
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) res.save = true;
        if (!ctrl && !m_selected.empty() &&
            (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false))) {
            if (auto d = blk::deleteFragment(m_history.current(), m_selected)) edit(std::move(*d), &res);
            m_selected = {};
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) m_selected = {};
    } else if (m_drag.on && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        m_drag = {};
        m_press = {};
    }

    // Wheel: the canvas scrolls (Shift for sideways), the palette scrolls.
    if (!popup && io.MouseWheel != 0 && canvas.Contains(mouse)) {
        if (io.KeyShift)
            m_scroll.x -= io.MouseWheel * 48;
        else
            m_scroll.y -= io.MouseWheel * 48;
    }
    if (!popup && io.MouseWheelH != 0 && canvas.Contains(mouse)) m_scroll.x -= io.MouseWheelH * 48;
    if (!popup && io.MouseWheel != 0 && list.Contains(mouse)) {
        m_paletteScroll -= io.MouseWheel * 48;
        clampPalette();
    }
    // Middle-drag pans too.
    if (canvasHit.hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0)) m_scroll -= io.MouseDelta;

    // A press: on a palette block, on a canvas block (or field), or on empty canvas (a pan).
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !popup && !m_drag.on) {
        if (canvasHit.hovered) {
            const ImVec2 o = originNow();
            m_press = {};
            m_press.on = true;
            m_press.at = mouse;
            m_press.hit = blk::hitTest(curL, mouse.x - o.x, mouse.y - o.y);
            m_press.pan = m_press.hit.kind == blk::Hit::None;
            m_press.scrollAt = m_scroll;
        } else if (paletteHit.hovered) {
            const ImVec2 po = paletteOrigin();
            for (size_t i = 0; i < palL.stacks.size(); i++) {
                const ImRect sr = screen(palL.stacks[i].rect, po);
                if (!sr.Contains(mouse)) continue;
                m_press = {};
                m_press.on = true;
                m_press.palette = true;
                m_press.block = pal.stacks[i].blocks[0];
                m_press.blockMin = sr.Min;
                m_press.at = mouse;
                break;
            }
        }
    }
    if (m_press.on && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const ImVec2 d = mouse - m_press.at;
        if (m_press.pan) {
            m_scroll = m_press.scrollAt - d;
        } else if (!m_drag.on && d.x * d.x + d.y * d.y > kDragStart * kDragStart) {
            if (m_press.palette) {
                m_drag = {};
                m_drag.on = true;
                m_drag.fragment.blocks.push_back(m_press.block);
                m_drag.rest = cur;
                m_drag.grab = m_press.at - m_press.blockMin;
            } else {
                const Path owner = dragOwner(cur, m_press.hit.path);
                const blk::BlockBox* box = curL.find(owner);
                std::optional<blk::Taken> t = box ? blk::takeStack(cur, owner) : std::nullopt;
                if (t) {
                    const ImVec2 o = originNow();
                    m_drag = {};
                    m_drag.on = true;
                    m_drag.fromCanvas = true;
                    m_drag.fragment = std::move(t->fragment);
                    m_drag.rest = std::move(t->rest);
                    m_drag.grab = m_press.at - ImVec2(o.x + box->rect.x0, o.y + box->rect.y0);
                    m_selected = m_editing = {};
                } else {
                    m_press.on = false;
                }
            }
        }
    }
    // Where the fragment would land, in canvas coordinates.
    blk::Target target;
    ImVec2 dragAt;
    const blk::Layout* shownL = &curL;
    blk::Layout restL;
    if (m_drag.on) {
        const ImVec2 o = originNow();
        dragAt = ImVec2(std::round(mouse.x - m_drag.grab.x - o.x), std::round(mouse.y - m_drag.grab.y - o.y));
        restL = blk::layout(m_drag.rest, tw, m);
        shownL = &restL;
        if (canvas.Contains(mouse) && !palette.Contains(mouse))
            target = blk::findTarget(m_drag.rest, restL, m_drag.fragment, dragAt.x, dragAt.y, tw, m);
    }
    if (m_press.on && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (m_drag.on) {
            if (palette.Contains(mouse)) {
                // Dropped on the palette: gone.
                if (m_drag.fromCanvas) edit(m_drag.rest, &res);
            } else if (canvas.Contains(mouse)) {
                blk::Target t = target;
                if (t.kind == blk::Target::None) t = {blk::Target::Canvas, {}, 0, dragAt.x, dragAt.y};
                Path placed;
                if (auto out = blk::dropStack(m_drag.rest, m_drag.fragment, t, &placed)) {
                    if (edit(std::move(*out), &res)) m_selected = placed;
                }
            }
            m_drag = {};
            target = {};
        } else if (!m_press.palette && !m_press.pan) {
            const blk::Hit& h = m_press.hit;
            const splash::Block* b = blk::blockAt(cur, h.path);
            const splash::BlockSpec* spec = b ? splash::findBlockSpec(b->op) : nullptr;
            if (h.kind == blk::Hit::Field && spec && h.player) {
                m_picking = h.path;
                m_pickPlayer = true;
                m_pickQuery.clear();
                ImGui::OpenPopup(kPickId);
                m_selected = dragOwner(cur, h.path);
            } else if (h.kind == blk::Hit::Field && spec) {
                if (spec->field == splash::BlockField::Bool) {
                    if (auto out = blk::setField(cur, h.path, b->field == "true" ? "false" : "true"))
                        edit(std::move(*out), &res);
                } else if (spec->field == splash::BlockField::Button || spec->field == splash::BlockField::Variable ||
                           spec->field == splash::BlockField::Object || spec->field == splash::BlockField::Sound ||
                           spec->field == splash::BlockField::Cutscene || spec->field == splash::BlockField::Light ||
                           spec->field == splash::BlockField::Emitter || spec->field == splash::BlockField::Trigger ||
                           spec->field == splash::BlockField::Event || spec->field == splash::BlockField::StringKey ||
                           spec->field == splash::BlockField::UiText || spec->field == splash::BlockField::Device ||
                           spec->field == splash::BlockField::Stick) {
                    m_picking = h.path;
                    m_pickPlayer = false;
                    m_pickQuery.clear();
                    ImGui::OpenPopup(kPickId);
                } else if (spec->field == splash::BlockField::Color) {
                    m_colouring = h.path;
                    ImGui::OpenPopup(kColourId);
                } else {
                    m_editing = h.path;
                    beginTextEdit(kFieldId, b->field);
                }
                m_selected = dragOwner(cur, h.path);
            } else if (h.kind != blk::Hit::None) {
                m_selected = dragOwner(cur, h.path);
            }
        } else if (m_press.pan && m_press.at.x == mouse.x && m_press.at.y == mouse.y) {
            m_selected = {};
        }
        m_press = {};
    }
    // Edits above may have changed the script: lay out what is shown now.
    blk::Layout nowL;
    if (!m_drag.on && !res.ops.empty()) {
        nowL = blk::layout(m_history.current(), tw, m);
        shownL = &nowL;
    }
    const splash::BlockScript& shown = m_drag.on ? m_drag.rest : m_history.current();
    const ImVec2 o = originNow();

    // --- Canvas ---
    dl->AddRectFilled(canvas.Min, canvas.Max, color::base, radius::window, ImDrawFlags_RoundCornersNone);
    ImGui::PushClipRect(canvas.Min, canvas.Max, true);
    {
        const float step = 24;
        const float sx = canvas.Min.x + std::fmod(std::fmod(-m_scroll.x, step) + step, step);
        const float sy = canvas.Min.y + std::fmod(std::fmod(-m_scroll.y, step) + step, step);
        for (float y = sy; y < canvas.Max.y; y += step)
            for (float x = sx; x < canvas.Max.x; x += step)
                dl->AddRectFilled(ImVec2(x, y), ImVec2(x + 2, y + 2), blocks::grid);
    }
    nameRect("blocks.canvas", canvas);
    if (shown.stacks.empty() && !m_drag.on) {
        const char* hint = "Drag blocks here from the left. A script starts with an Events block.";
        const float w = measure(f.regular, type::body, hint).x;
        text(dl, ImVec2(std::round(canvas.GetCenter().x - w * 0.5f), std::round(canvas.GetCenter().y - 10)), f.regular,
             type::body, color::textFaint, hint);
    }
    DrawOpts opts;
    opts.selected = m_selected;
    opts.names = namedRectsOn();
    opts.unknown = [&](std::string_view op, const std::string& value) {
        const splash::BlockSpec* sp = splash::findBlockSpec(op);
        return sp && !known(sp->field, value, context);
    };
    if (!m_drag.on && !m_press.on && canvasHit.hovered && !popup) {
        const blk::Hit h = blk::hitTest(*shownL, mouse.x - o.x, mouse.y - o.y);
        if (h.kind != blk::Hit::None) opts.hovered = dragOwner(shown, h.path);
        if (const splash::Block* b = h.kind != blk::Hit::None ? blk::blockAt(shown, h.path) : nullptr; b && !help)
            help = splash::findBlockSpec(b->op);
        if (h.kind == blk::Hit::Field) {
            opts.hoveredField = h.path;
            opts.hoveredPlayer = h.player;
        }
    }
    drawLayout(dl, *shownL, o, opts);
    // Where the dragged blocks would go.
    if (m_drag.on && target.kind != blk::Target::None) {
        const std::pair<float, float> fsz = blk::stackSize(m_drag.fragment, tw, m);
        // The fragment's outline where it would go, and a bar where it joins.
        auto bar = [&](float x, float y, bool above) {
            const ImVec2 g0(o.x + x, o.y + (above ? y - fsz.second : y)), g1(g0.x + fsz.first, g0.y + fsz.second);
            dl->AddRectFilled(g0, g1, rgb(0xffffff, 18), kBlockRadius);
            dl->AddRect(g0, g1, color::accentHover, kBlockRadius, ImDrawFlags_None, 1.5f);
            dl->AddRectFilled(ImVec2(o.x + x - 1, o.y + y - 3), ImVec2(o.x + x + fsz.first + 1, o.y + y + 3),
                              blocks::seam, 3);
            dl->AddRectFilled(ImVec2(o.x + x, o.y + y - 2), ImVec2(o.x + x + fsz.first, o.y + y + 2), color::text, 2);
        };
        if (target.kind == blk::Target::Slot) {
            if (const blk::BlockBox* b = shownL->find(target.path)) {
                const ImRect sr = screen(b->slots[size_t(target.index)], o);
                dl->AddRectFilled(sr.Min - ImVec2(2, 2), sr.Max + ImVec2(2, 2), color::accentSoft, radius::field + 2);
                dl->AddRect(sr.Min - ImVec2(2, 2), sr.Max + ImVec2(2, 2), color::accent, radius::field + 2,
                            ImDrawFlags_None, 2.0f);
            }
        } else if (target.kind == blk::Target::StackTop) {
            const blk::StackBox& sb = shownL->stacks[size_t(target.path.stack)];
            bar(sb.rect.x0, sb.rect.y0, true);
        } else if (const blk::BlockBox* b = shownL->find(target.path)) {
            if (target.kind == blk::Target::After)
                bar(b->rect.x0, b->rect.y1, false);
            else
                bar(b->mouths[size_t(target.index)].x0, b->mouths[size_t(target.index)].y0, false);
        }
    }
    // A field being typed into, over its block.
    if (!m_editing.empty() && !m_drag.on) {
        const blk::BlockBox* b = shownL->find(m_editing);
        if (!b || !b->hasField) {
            m_editing = {};
        } else {
            const ImRect fr = screen(b->field, o);
            const ImRect er(fr.Min, ImVec2(std::max(fr.Max.x, fr.Min.x + 120), fr.Max.y));
            const splash::Block* blkp = blk::blockAt(m_history.current(), m_editing);
            const splash::BlockSpec* spec = blkp ? splash::findBlockSpec(blkp->op) : nullptr;
            const bool number = spec && spec->field == splash::BlockField::Number;
            std::string out;
            TextEdit te = textEdit(kFieldId, er, f.medium, fs, er.Min.x + 7, er.Max.x - 7, &out, number ? 32 : 255,
                                   number ? numberFilter : nullptr);
            if (te == TextEdit::Commit) {
                const Path p = m_editing;
                m_editing = {};
                if (auto s = blk::setField(m_history.current(), p, out)) edit(std::move(*s), &res);
            } else if (te == TextEdit::Cancel || te == TextEdit::Inactive) {
                m_editing = {};
            }
        }
    }
    ImGui::PopClipRect();

    // --- Palette ---
    dl->AddRectFilled(palette.Min, palette.Max, color::panel);
    dl->AddLine(ImVec2(palette.Max.x + 0.5f, palette.Min.y), ImVec2(palette.Max.x + 0.5f, palette.Max.y),
                color::border);
    // The category whose blocks are at the top of the list.
    size_t atTop = 0;
    for (size_t i = 0; i < catY.size(); i++)
        if (catY[i] <= m_paletteScroll + 1) atTop = i;
    for (size_t i = 0; i < cats.size(); i++) {
        const std::string name(cats[i]);
        ImGui::PushID(int(i));
        Hit h = interact("chip", chips[i]);
        ImGui::PopID();
        nameRect("blocks.category." + name, chips[i]);
        const bool on = i == atTop;
        dl->AddRectFilled(chips[i].Min, chips[i].Max,
                          on          ? color::active
                          : h.hovered ? color::hover
                                      : color::raised,
                          radius::pill);
        const float cy = chips[i].GetCenter().y;
        dl->AddCircleFilled(ImVec2(chips[i].Min.x + space::sm + 4, cy), 4, categoryColor(cats[i]));
        text(dl, ImVec2(chips[i].Min.x + space::sm + 8 + space::xs + 2, std::round(cy - type::caption * 0.5f - 1)),
             f.medium, type::caption, on ? color::text : color::textDim, name.c_str());
        if (h.clicked) {
            m_paletteScroll = catY[i];
            clampPalette();
        }
    }
    dl->AddLine(ImVec2(palette.Min.x, list.Min.y - 0.5f), ImVec2(palette.Max.x, list.Min.y - 0.5f), color::border);
    ImGui::PushClipRect(list.Min, list.Max, true);
    {
        const ImVec2 po = paletteOrigin();
        for (size_t i = 0; i < cats.size(); i++) {
            const float y = po.y + catY[i];
            const std::string name(cats[i]);
            dl->AddCircleFilled(ImVec2(list.Min.x + space::md + 6, y + 13), 4, categoryColor(cats[i]));
            text(dl, ImVec2(list.Min.x + space::md + 16, std::round(y + 13 - type::label * 0.5f - 1)), f.semibold,
                 type::label, color::textDim, name.c_str());
        }
        DrawOpts po2;
        if (paletteHit.hovered && !m_drag.on) {
            for (size_t i = 0; i < palL.stacks.size(); i++)
                if (screen(palL.stacks[i].rect, po).Contains(mouse)) {
                    Path p;
                    p.stack = int(i);
                    p.steps = {{'b', 0}};
                    po2.hovered = p;
                }
        }
        drawLayout(dl, palL, po, po2);
        for (size_t i = 0; i < palL.stacks.size(); i++) {
            const ImRect sr = screen(palL.stacks[i].rect, po);
            if (sr.Min.y >= list.Min.y && sr.Max.y <= list.Max.y) nameRect("blocks.palette." + palItems[i].name, sr);
        }
    }
    ImGui::PopClipRect();
    // Dragging canvas blocks over the palette: letting go deletes them.
    if (m_drag.on && m_drag.fromCanvas && palette.Contains(mouse)) {
        dl->AddRectFilled(palette.Min, palette.Max, rgb(0xef5a6f, 28));
        const char* what = "Drop to delete";
        const ImVec2 ts = measure(f.medium, type::body, what);
        const float iw = measure(f.medium, type::icon, icon::trash).x;
        const float x = std::round(palette.GetCenter().x - (iw + space::sm + ts.x) * 0.5f), y = palette.GetCenter().y;
        text(dl, ImVec2(x, y - type::icon * 0.5f - 1), f.medium, type::icon, color::bad, icon::trash);
        text(dl, ImVec2(x + iw + space::sm, y - type::body * 0.5f - 1), f.medium, type::body, color::text, what);
    }

    drawColumn(dl, column, &res);

    // The dragged blocks, over everything in the tab.
    if (m_drag.on) {
        splash::BlockScript one;
        one.stacks.push_back({0, 0, m_drag.fragment.blocks});
        const blk::Layout fl = blk::layout(one, tw, m);
        ImGui::PushClipRect(r.Min, status.Min.y > r.Min.y ? ImVec2(r.Max.x, status.Min.y) : r.Max, true);
        drawLayout(dl, fl, mouse - m_drag.grab, DrawOpts{});
        ImGui::PopClipRect();
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    } else if (opts.hovered.stack >= 0 || (paletteHit.hovered && !popup)) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    // --- A field's list: buttons, variables, objects, sounds, cutscenes ---
    if (!m_picking.empty()) {
        const splash::Block* pb = blk::blockAt(m_history.current(), m_picking);
        const splash::BlockSpec* ps = pb ? splash::findBlockSpec(pb->op) : nullptr;
        const splash::BlockField kind = m_pickPlayer ? splash::BlockField::None
                                        : ps         ? ps->field
                                                     : splash::BlockField::None;
        // The player's list: "any" (a hat's) and 1 to 8, stored as setPlayer keeps them.
        std::string value = pb ? pb->field : std::string();
        if (m_pickPlayer && pb)
            value = pb->player.empty() ? (ps && ps->kind == splash::BlockKind::Hat ? "any" : "1") : pb->player;
        std::vector<std::string> all;
        const char* title = "Button";
        const char* ic = icon::gamepad;
        ImU32 col = blocks::input;
        if (m_pickPlayer) {
            title = "Player";
            ic = icon::users;
            if (ps) all = blk::playerChoices(*ps);
        }
        switch (kind) {
            case splash::BlockField::Button:
                for (std::string_view b : splash::blockButtons()) all.emplace_back(b);
                break;
            case splash::BlockField::Variable:
                title = "Variable";
                ic = icon::type;
                col = blocks::variables;
                for (const splash::BlockVariable& v : m_history.current().variables) all.push_back(v.name);
                break;
            case splash::BlockField::Object:
                title = "Object";
                ic = icon::box;
                col = blocks::objects;
                all.push_back("self");
                all.insert(all.end(), context.objects.begin(), context.objects.end());
                break;
            case splash::BlockField::Sound:
                title = "Sound";
                ic = icon::music;
                col = blocks::sound;
                all = context.sounds;
                break;
            case splash::BlockField::Cutscene:
                title = "Cutscene";
                ic = icon::camera;
                col = blocks::sound;
                all = context.cutscenes;
                break;
            case splash::BlockField::Light:
                title = "Light";
                ic = icon::lightbulb;
                col = blocks::objects;
                all = context.lights;
                break;
            case splash::BlockField::Emitter:
                title = "Particle emitter";
                ic = icon::zap;
                col = blocks::objects;
                all = context.emitters;
                break;
            case splash::BlockField::Trigger:
                title = "Trigger";
                ic = icon::box;
                col = blocks::objects;
                all = context.triggers;
                break;
            case splash::BlockField::Event:
                title = "Timeline event";
                ic = icon::play;
                col = blocks::events;
                all = context.events;
                break;
            case splash::BlockField::StringKey:
                title = "Key";
                ic = icon::type;
                col = blocks::strings;
                all = context.stringKeys;
                break;
            case splash::BlockField::UiText:
                title = "UI text";
                ic = icon::type;
                col = blocks::strings;
                all = context.uiTexts;
                break;
            case splash::BlockField::Device:
                title = "Device";
                for (std::string_view d : splash::blockDevices()) all.emplace_back(d);
                break;
            case splash::BlockField::Stick:
                title = "Stick axis";
                for (std::string_view a : splash::blockSticks()) all.emplace_back(a);
                break;
            default:
                break;
        }
        // What a row shows: a mouse button and a player in words, the rest as stored.
        auto shown = [&](const std::string& v) {
            if (m_pickPlayer) return v == "any" ? std::string("any player") : "player " + v;
            if (kind == splash::BlockField::Button) return splash::blockButtonLabel(v);
            return v;
        };
        // The value the field has, kept in the list when it is not one of them.
        const bool stray = !value.empty() && std::find(all.begin(), all.end(), value) == all.end();
        if (stray) all.insert(all.begin(), value);
        // What the search matches, the names it starts first.
        const std::string q = lower(m_pickQuery);
        std::vector<std::string> labels;
        for (const std::string& a : all)
            if (q.empty() || lower(shown(a)).find(q) != std::string::npos) labels.push_back(a);
        std::stable_partition(labels.begin(), labels.end(),
                              [&](const std::string& a) { return q.empty() || lower(shown(a)).rfind(q, 0) == 0; });
        std::vector<std::string> texts;
        for (const std::string& l : labels) texts.push_back(shown(l));
        std::vector<PickerItem> items;
        for (size_t li = 0; li < labels.size(); li++) {
            const std::string& l = labels[li];
            const bool odd = stray && l == value;
            const char* blurb =
                odd ? (kind == splash::BlockField::Variable    ? "Not a variable of this script"
                       : kind == splash::BlockField::Light     ? "Not a runtime light in this scene"
                       : kind == splash::BlockField::Emitter   ? "No particle emitter on an object of this name"
                       : kind == splash::BlockField::Trigger   ? "No Trigger on an object of this name"
                       : kind == splash::BlockField::Event     ? "Not one of this scene's Timeline events"
                       : kind == splash::BlockField::StringKey ? "Not in the string table"
                                                               : "Not in this scene")
                : l == "self" && kind == splash::BlockField::Object ? "The object this script is on"
                                                                    : "";
            items.push_back({odd ? icon::warning : ic, odd ? color::warn : col, texts[li].c_str(), blurb, nullptr});
        }
        // No runtime lights: say how to make one rather than show an empty list.
        // It cannot be picked, and sits past `labels` so no pick maps to it.
        const bool noLights = (kind == splash::BlockField::Light && context.lights.empty()) ||
                              (kind == splash::BlockField::Emitter && context.emitters.empty()) ||
                              (kind == splash::BlockField::Trigger && context.triggers.empty()) ||
                              (kind == splash::BlockField::Event && context.events.empty());
        if (noLights && kind == splash::BlockField::Light)
            items.push_back({icon::lightbulb, color::textFaint, kNoLights, nullptr,
                             "Turn on Runtime in a point light's inspector"});
        if (noLights && kind == splash::BlockField::Emitter)
            items.push_back(
                {icon::zap, color::textFaint, kNoEmitters, nullptr, "Add a Particle emitter component to an object"});
        if (noLights && kind == splash::BlockField::Trigger)
            items.push_back(
                {icon::box, color::textFaint, kNoTriggers, nullptr, "Add a Trigger component to an object"});
        if (noLights && kind == splash::BlockField::Event)
            items.push_back({icon::play, color::textFaint, kNoEvents, nullptr,
                             "Name one on a key of a Lua Event track in the Timeline"});
        ImVec2 at = mouse;
        if (const blk::BlockBox* b = curL.find(m_picking)) {
            const blk::Rect& w = m_pickPlayer ? b->player : b->field;
            at = ImVec2(o.x + w.x0, o.y + w.y1 + space::xs);
        }
        const int pick = picker(kPickId, at, noLights ? 300 : 240, title, &m_pickQuery, items);
        if (pick >= 0 && size_t(pick) < labels.size()) {
            const std::string& v = labels[size_t(pick)];
            if (auto ns = m_pickPlayer ? blk::setPlayer(m_history.current(), m_picking, v)
                                       : blk::setField(m_history.current(), m_picking, v))
                edit(std::move(*ns), &res);
            m_picking = {};
        }
        if (!ImGui::IsPopupOpen(kPickId)) m_picking = {};
    }

    // --- A colour field's picker: every change is the field's new "#RRGGBB" ---
    if (!m_colouring.empty()) {
        const splash::Block* cb = blk::blockAt(m_history.current(), m_colouring);
        int cr = 0, cg = 0, cbl = 0;
        if (cb) splash::parseBlockColor(cb->field, cr, cg, cbl);
        ImVec2 at = mouse;
        if (const blk::BlockBox* bx = curL.find(m_colouring))
            at = ImVec2(o.x + bx->field.x0, o.y + bx->field.y1 + space::xs);
        ImGui::SetNextWindowPos(at, ImGuiCond_Appearing);
        if (ImGui::BeginPopup(kColourId)) {
            float c[3] = {cr / 255.0f, cg / 255.0f, cbl / 255.0f};
            const ImVec2 pickAt = ImGui::GetCursorScreenPos();
            if (ImGui::ColorPicker3("##blockcolour", c,
                                    ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoAlpha |
                                        ImGuiColorEditFlags_PickerHueBar | ImGuiColorEditFlags_DisplayHex)) {
                char hex[8];
                std::snprintf(hex, sizeof hex, "#%02X%02X%02X", int(c[0] * 255 + 0.5f), int(c[1] * 255 + 0.5f),
                              int(c[2] * 255 + 0.5f));
                if (cb && cb->field != hex) {
                    if (auto ns = blk::setField(m_history.current(), m_colouring, hex)) edit(std::move(*ns), &res);
                    std::printf("blocks: colour %s\n", hex);
                }
            }
            nameRect("blocks.colourpicker",
                     ImRect(pickAt, pickAt + ImVec2(ImGui::GetItemRectSize().x, ImGui::GetItemRectSize().y)));
            ImGui::EndPopup();
        } else {
            m_colouring = {};
        }
    }

    // --- Status line: the Lua check, else the help of the block pointed at or selected ---
    if (!help && !m_selected.empty())
        if (const splash::Block* b = blk::blockAt(m_history.current(), m_selected)) help = splash::findBlockSpec(b->op);
    if (!m_gen.errors.empty()) help = nullptr;
    if (namedRectsOn()) {
        const std::string op = help ? std::string(help->op) : "none";
        if (op != m_helpReported) {
            std::printf("blocks: help %s\n", op.c_str());
            std::fflush(stdout);
            m_helpReported = op;
        }
    }
    dl->AddLine(ImVec2(status.Min.x, status.Min.y), ImVec2(status.Max.x, status.Min.y), color::border);
    {
        const float cy = status.GetCenter().y;
        const float x = status.Min.x + space::md;
        bool events = false;
        for (const splash::BlockStack& st : m_checked.stacks) {
            const splash::BlockSpec* s = st.blocks.empty() ? nullptr : splash::findBlockSpec(st.blocks[0].op);
            events = events || (s && s->kind == splash::BlockKind::Hat);
        }
        char right[64];
        std::snprintf(right, sizeof right, "%zu stack%s     Blocks", m_checked.stacks.size(),
                      m_checked.stacks.size() == 1 ? "" : "s");
        const ImVec2 rs = measure(f.regular, type::caption, right);
        text(dl, ImVec2(status.Max.x - space::md - rs.x, cy - rs.y * 0.5f), f.regular, type::caption, color::textFaint,
             right);
        std::string msg;
        ImU32 dot = color::good, col = color::textDim;
        if (!m_gen.errors.empty()) {
            msg = m_gen.errors[0];
            if (m_gen.errors.size() > 1) msg += "  (" + std::to_string(m_gen.errors.size() - 1) + " more)";
            dot = col = color::bad;
        } else if (help) {
            const std::string label = helpLabel(*help);
            msg = (label.empty() ? "" : label + ": ") + std::string(help->help);
            dot = color::textFaint;
        } else if (!events) {
            msg = "No events yet: nothing runs until a stack starts with an Events block";
            dot = color::textFaint;
        } else {
            msg = "Makes Lua for the PS1";
        }
        dl->AddCircleFilled(ImVec2(x + 4, cy), 4, dot);
        dl->PushClipRect(ImVec2(x, status.Min.y), ImVec2(status.Max.x - space::md * 2 - rs.x, status.Max.y), true);
        text(dl, ImVec2(x + 14, cy - type::caption * 0.5f - 1), f.regular, type::caption, col, msg.c_str());
        dl->PopClipRect();
    }
    ImGui::PopID();
    return res;
}

}  // namespace ui
