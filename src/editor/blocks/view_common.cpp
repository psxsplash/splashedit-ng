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
namespace blk = editor::blk;
using blk::Path;

namespace blocks_detail {

ImU32 categoryColor(std::string_view c) {
    if (c == "Events") return blocks::events;
    if (c == "Control") return blocks::control;
    if (c == "Objects") return blocks::objects;
    if (c == "Sound and scenes") return blocks::sound;
    if (c == "Paths") return blocks::paths;
    if (c == "Variables") return blocks::variables;
    if (c == "Operators") return blocks::operators;
    if (c == "Input" || c == "Controllers") return blocks::input;
    if (c == "Text") return blocks::strings;
    if (c == "Screen") return blocks::screen;
    return blocks::debug;
}

ImRect screen(const blk::Rect& r, ImVec2 o) {
    return ImRect(ImVec2(o.x + r.x0, o.y + r.y0), ImVec2(o.x + r.x1, o.y + r.y1));
}

float textY(const ImRect& r, float size) { return std::round(r.GetCenter().y - size * 0.5f - 1); }

void hexagon(ImDrawList* dl, ImRect r, ImU32 col, bool fill = true, float thick = 1) {
    const float h = r.GetHeight() * 0.5f;
    const ImVec2 p[6] = {ImVec2(r.Min.x, r.Min.y + h), ImVec2(r.Min.x + h, r.Min.y), ImVec2(r.Max.x - h, r.Min.y),
                         ImVec2(r.Max.x, r.Min.y + h), ImVec2(r.Max.x - h, r.Max.y), ImVec2(r.Min.x + h, r.Max.y)};
    if (fill)
        dl->AddConvexPolyFilled(p, 6, col);
    else
        dl->AddPolyline(p, 6, col, ImDrawFlags_Closed, thick);
}

// An input well: an empty slot, a field, a literal.
void well(ImDrawList* dl, ImRect r, bool boolean, bool round, ImU32 edge) {
    if (boolean) {
        hexagon(dl, r, color::field);
        hexagon(dl, r, edge, false);
        return;
    }
    const float rad = round ? r.GetHeight() * 0.5f : radius::field;
    dl->AddRectFilled(r.Min, r.Max, color::field, rad);
    dl->AddRect(r.Min, r.Max, edge, rad);
}

// Corners another block touches are square: `f`'s corners without them.
ImDrawFlags trimCorners(ImDrawFlags f, const blk::BlockBox& b) {
    if (b.above) f &= ~(ImDrawFlags_RoundCornersTopLeft | ImDrawFlags_RoundCornersTopRight);
    if (b.below) f &= ~(ImDrawFlags_RoundCornersBottomLeft | ImDrawFlags_RoundCornersBottomRight);
    if (b.inBody) f &= ~(ImDrawFlags_RoundCornersTopLeft | ImDrawFlags_RoundCornersBottomLeft);
    return f;
}

// No corner flag at all means every corner to ImGui.
ImDrawFlags roundFlags(ImDrawFlags f) { return (f & ImDrawFlags_RoundCornersAll) ? f : ImDrawFlags_RoundCornersNone; }

void drawLayout(ImDrawList* dl, const blk::Layout& l, ImVec2 o, const DrawOpts& d) {
    Fonts& f = fonts();
    const float fs = type::label;
    for (const blk::BlockBox& b : l.blocks) {
        const ImRect rr = screen(b.rect, o);
        const bool hovered = !d.hovered.empty() && d.hovered == b.path;
        const ImU32 cat = categoryColor(b.category);
        if (b.op.empty()) {
            // An empty block in a list (a hand-edited file): a dashed hole.
            dl->AddRect(rr.Min, rr.Max, color::borderStrong, kBlockRadius, 0, 1.5f);
            continue;
        }
        const bool literal = b.op == "number" || b.op == "text" || b.op == "bool";
        if (literal) {
            const bool fieldHover = !d.hoveredField.empty() && d.hoveredField == b.path;
            well(dl, rr, b.op == "bool", b.op == "number",
                 fieldHover ? color::accentHover : lerpColor(color::borderStrong, cat, 0.55f));
            const blk::Piece& pc = b.pieces.front();
            const float tw = measure(f.medium, fs, pc.text.c_str()).x;
            text(dl, ImVec2(std::round(rr.GetCenter().x - tw * 0.5f), textY(rr, fs)), f.medium, fs, color::text,
                 pc.text.c_str());
        } else {
            const ImU32 fill = hovered ? lerpColor(cat, IM_COL32_WHITE, 0.08f) : cat;
            if (b.kind == splash::BlockKind::Boolean) {
                hexagon(dl, ImRect(rr.Min + ImVec2(0, 1), rr.Max + ImVec2(0, 1)), blocks::shadow);
                hexagon(dl, rr, fill);
            } else if (b.kind == splash::BlockKind::Reporter) {
                const float rad = rr.GetHeight() * 0.5f;
                dl->AddRectFilled(rr.Min + ImVec2(0, 1), rr.Max + ImVec2(0, 1), blocks::shadow, rad);
                dl->AddRectFilled(rr.Min, rr.Max, fill, rad);
            } else {
                const size_t n = b.parts.size();
                for (size_t k = 0; k < n; k++) {
                    const ImRect pr = screen(b.parts[k], o);
                    ImDrawFlags corners = ImDrawFlags_RoundCornersAll;
                    float rad = kBlockRadius;
                    if (b.kind == splash::BlockKind::CBlock) {
                        // Rows at even indices, the arm beside each mouth at odd ones, the bottom arm last.
                        if (k == n - 1)
                            corners = trimCorners(ImDrawFlags_RoundCornersBottom, b) | ImDrawFlags_RoundCornersTopRight;
                        else if (k % 2 == 1)
                            corners = ImDrawFlags_RoundCornersNone;
                        else if (k == 0)
                            corners = trimCorners(ImDrawFlags_RoundCornersTop, b) | ImDrawFlags_RoundCornersBottomRight;
                        else
                            corners = ImDrawFlags_RoundCornersRight;
                    } else {
                        corners = trimCorners(corners, b);
                    }
                    corners = roundFlags(corners);
                    if (k == n - 1)
                        dl->AddRectFilled(pr.Min + ImVec2(0, 2), pr.Max + ImVec2(0, 2), blocks::shadow, rad, corners);
                    if (b.kind == splash::BlockKind::Hat && k == 0) {
                        // The cap: a rounder top over the row.
                        const float mid = std::round(pr.Min.y + pr.GetHeight() * 0.5f);
                        dl->AddRectFilled(pr.Min, ImVec2(pr.Max.x, mid + 1), fill, 12, ImDrawFlags_RoundCornersTop);
                        dl->AddRectFilled(ImVec2(pr.Min.x, mid), pr.Max, fill, rad,
                                          roundFlags(trimCorners(ImDrawFlags_RoundCornersBottom, b)));
                    } else {
                        dl->AddRectFilled(pr.Min, pr.Max, fill, rad, corners);
                    }
                }
                // The seam under it, where the next block starts.
                const ImRect last = screen(b.parts.back(), o);
                dl->AddLine(ImVec2(last.Min.x + 3, last.Max.y - 0.5f), ImVec2(last.Max.x - 3, last.Max.y - 0.5f),
                            blocks::seam);
            }
            for (const blk::Piece& pc : b.pieces) {
                const ImRect r = screen(pc.rect, o);
                if (pc.kind == blk::Piece::Text) {
                    text(dl, ImVec2(r.Min.x, textY(r, fs)), f.medium, fs, blocks::text, pc.text.c_str());
                } else if (pc.kind == blk::Piece::Field) {
                    const bool fieldHover =
                        !d.hoveredField.empty() && d.hoveredField == b.path && d.hoveredPlayer == pc.player;
                    well(dl, r, false, false, fieldHover ? color::accentHover : lerpColor(color::border, cat, 0.35f));
                    const splash::BlockSpec* fs2 = splash::findBlockSpec(b.op);
                    int cr = 0, cg = 0, cb = 0;
                    if (!pc.player && fs2 && fs2->field == splash::BlockField::Color &&
                        splash::parseBlockColor(pc.text, cr, cg, cb)) {
                        // A colour: the well filled with it, the hex in black or white over it.
                        dl->AddRectFilled(r.Min + ImVec2(2, 2), r.Max - ImVec2(2, 2), IM_COL32(cr, cg, cb, 255), 3);
                        const bool light = cr * 299 + cg * 587 + cb * 114 > 140000;
                        text(dl, ImVec2(r.Min.x + 7, textY(r, fs)), f.medium, fs, light ? rgb(0x000000) : rgb(0xffffff),
                             pc.text.c_str());
                        continue;
                    }
                    const bool unknown = !pc.placeholder && !pc.player && d.unknown && d.unknown(b.op, pc.text);
                    text(dl, ImVec2(r.Min.x + 7, textY(r, fs)), f.medium, fs,
                         pc.placeholder ? color::textFaint
                         : unknown      ? color::warn
                                        : color::text,
                         pc.text.c_str());
                } else if (!pc.filled) {
                    well(dl, r, blk::booleanSlot(b.op, pc.arg), false, lerpColor(color::border, cat, 0.35f));
                }
            }
        }
        if (!d.selected.empty() && d.selected == b.path) {
            const float rad = b.kind == splash::BlockKind::Reporter ? rr.GetHeight() * 0.5f : kBlockRadius;
            dl->AddRect(rr.Min - ImVec2(2, 2), rr.Max + ImVec2(2, 2), color::accent, rad + 2, ImDrawFlags_None, 2.0f);
        }
        if (d.names) {
            const std::string ps = b.path.str();
            nameRect("blocks.block." + ps, rr);
            for (size_t i = 0; i < b.slots.size(); i++)
                if (b.slots[i].w() > 0) nameRect("blocks.slot." + ps + "." + std::to_string(i), screen(b.slots[i], o));
            if (b.hasField) nameRect("blocks.field." + ps, screen(b.field, o));
            if (b.hasPlayer) nameRect("blocks.player." + ps, screen(b.player, o));
        }
    }
}

// The pointer's block: a literal in an input moves with the block it sits in.
Path dragOwner(const splash::BlockScript& s, Path p) {
    const splash::Block* b = blk::blockAt(s, p);
    if (b && blk::isLiteral(*b) && !p.steps.empty() && p.steps.back().kind == 'a') p = p.parent();
    return p;
}

// A block's label as the status line shows it before its help: fields and
// inputs as "...", the labels of a C block's later bodies after " ... ";
// empty when the label is only the field (a literal, a variable).
std::string helpLabel(const splash::BlockSpec& s) {
    std::string out;
    for (size_t i = 0; i < s.label.size(); i++) {
        const char c = s.label[i];
        if (c == '%' && i + 1 < s.label.size()) {
            out += "...";
            i++;
        } else if (c == '|') {
            out += " ... ";
        } else {
            out += c;
        }
    }
    return out == "..." ? std::string() : out;
}

int numberFilter(ImGuiInputTextCallbackData* d) {
    const ImWchar c = d->EventChar;
    return (c >= '0' && c <= '9') || c == '.' || c == '-' ? 0 : 1;
}

const char* const kKinds[3] = {"Number", "True-false", "Text"};
int valueKind(const std::string& v) {
    if (v == "true" || v == "false") return 1;
    size_t i = (!v.empty() && v[0] == '-') ? 1 : 0;
    bool digit = false, dot = false;
    for (; i < v.size(); i++) {
        if (v[i] >= '0' && v[i] <= '9')
            digit = true;
        else if (v[i] == '.' && !dot)
            dot = true;
        else
            return 2;
    }
    return digit ? 0 : 2;
}

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return out;
}

}  // namespace blocks_detail

using namespace blocks_detail;

void BlocksView::reset(splash::BlockScript s) {
    m_history.reset(std::move(s));
    m_drag = {};
    m_press = {};
    m_selected = m_editing = m_picking = m_colouring = {};
}

bool BlocksView::commit(splash::BlockScript s) {
    if (!m_history.commit(std::move(s))) return false;
    m_drag = {};
    m_press = {};
    m_selected = m_editing = m_picking = m_colouring = {};
    return true;
}

bool BlocksView::edit(splash::BlockScript s, Result* out) {
    if (!m_history.commit(std::move(s))) return false;
    out->ops.push_back({Result::Op::Edit, splash::saveBlocks(m_history.current())});
    return true;
}

bool BlocksView::known(splash::BlockField f, const std::string& value, const Context& c) const {
    auto in = [&](const std::vector<std::string>& v) { return std::find(v.begin(), v.end(), value) != v.end(); };
    switch (f) {
        case splash::BlockField::Variable:
            for (const splash::BlockVariable& v : m_history.current().variables)
                if (v.name == value) return true;
            return false;
        case splash::BlockField::Object:
            return value == "self" || in(c.objects);
        case splash::BlockField::Sound:
            return in(c.sounds);
        case splash::BlockField::Cutscene:
            return in(c.cutscenes);
        case splash::BlockField::Light:
            return in(c.lights);
        case splash::BlockField::Emitter:
            return in(c.emitters);
        case splash::BlockField::Trigger:
            return in(c.triggers);
        case splash::BlockField::Event:
            return in(c.events);
        case splash::BlockField::StringKey:
            return in(c.stringKeys);
        case splash::BlockField::UiText:
            return in(c.uiTexts);
        case splash::BlockField::Device:
            return std::find(splash::blockDevices().begin(), splash::blockDevices().end(), value) !=
                   splash::blockDevices().end();
        case splash::BlockField::Stick:
            return std::find(splash::blockSticks().begin(), splash::blockSticks().end(), value) !=
                   splash::blockSticks().end();
        default:
            return true;
    }
}

}  // namespace ui
