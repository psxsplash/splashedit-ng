#include <algorithm>
#include <cmath>
#include <iterator>

#include "editor/blocks/edit_internal.hh"
#include "editor/blocks_edit.hh"

namespace editor::blk {

using splash::BlockField;
using splash::BlockSpec;
using splash::findBlockSpec;
using namespace detail;

// --- Layout -------------------------------------------------------------------

const BlockBox* Layout::find(const Path& p) const {
    for (const BlockBox& b : blocks)
        if (b.path == p) return &b;
    return nullptr;
}

namespace {

struct Tok {
    enum Kind { Text, Field, Arg, Player } kind;
    std::string text;
    int arg = -1;
    bool glue = false;  // no gap before it: the "?" of "%p?"
};

std::vector<std::string_view> labelParts(std::string_view label) {
    std::vector<std::string_view> parts;
    size_t start = 0;
    for (;;) {
        size_t bar = label.find('|', start);
        parts.push_back(label.substr(start, bar == std::string_view::npos ? std::string_view::npos : bar - start));
        if (bar == std::string_view::npos) break;
        start = bar + 1;
    }
    return parts;
}

std::vector<Tok> tokens(std::string_view part) {
    std::vector<Tok> out;
    size_t i = 0;
    while (i < part.size()) {
        while (i < part.size() && part[i] == ' ') i++;
        if (i >= part.size()) break;
        size_t e = part.find(' ', i);
        if (e == std::string_view::npos) e = part.size();
        std::string_view w = part.substr(i, e - i);
        i = e;
        // "%f?" and "%p?": the field or player with the punctuation after it, no gap between.
        if (w.size() > 2 && (w.substr(0, 2) == "%f" || w.substr(0, 2) == "%p") &&
            w.find_first_not_of("?.,!", 2) == std::string_view::npos) {
            out.push_back({w[1] == 'f' ? Tok::Field : Tok::Player, {}, -1});
            out.push_back({Tok::Text, std::string(w.substr(2)), -1, true});
        } else if (w == "%f")
            out.push_back({Tok::Field, {}, -1});
        else if (w == "%p")
            out.push_back({Tok::Player, {}, -1});
        else if (w.size() == 2 && w[0] == '%' && w[1] >= '1' && w[1] <= '9')
            out.push_back({Tok::Arg, {}, w[1] - '1'});
        else if (!out.empty() && out.back().kind == Tok::Text && !out.back().glue)
            out.back().text += " " + std::string(w);
        else
            out.push_back({Tok::Text, std::string(w), -1});
    }
    return out;
}

const char* placeholder(BlockField f) {
    switch (f) {
        case BlockField::Object:
            return "object";
        case BlockField::Variable:
            return "variable";
        case BlockField::Button:
            return "button";
        case BlockField::Sound:
            return "sound";
        case BlockField::Cutscene:
            return "cutscene";
        case BlockField::Light:
            return "light";
        case BlockField::Emitter:
            return "emitter";
        case BlockField::Trigger:
            return "trigger";
        case BlockField::Event:
            return "event";
        case BlockField::Key:
            return "name";
        case BlockField::StringKey:
            return "key";
        case BlockField::UiText:
            return "UI text";
        case BlockField::Device:
            return "device";
        case BlockField::Stick:
            return "axis";
        case BlockField::Color:
            return "colour";
        default:
            return "";
    }
}

struct Sz {
    float w = 0, h = 0;
};

struct Layouter {
    const TextWidth& tw;
    const Metrics& m;
    Layout* out = nullptr;

    bool reporterKind(BlockKind k) const { return k == BlockKind::Reporter || k == BlockKind::Boolean; }

    std::string fieldText(const Block& b, const BlockSpec* s, bool* ph) const {
        *ph = b.field.empty() && s && *placeholder(s->field);
        if (*ph) return placeholder(s->field);
        return s && s->field == BlockField::Button ? splash::blockButtonLabel(b.field) : b.field;
    }
    std::string playerText(const Block& b, const BlockSpec* s) const { return blk::playerText(b, s); }
    float wellW(const std::string& t) const { return std::max(m.slotW, std::ceil(tw(t)) + 2 * m.wellPad); }

    Sz pieceSize(const Tok& t, const Block& b, const BlockSpec* s) const {
        if (t.kind == Tok::Text) return {std::ceil(tw(t.text)), m.text};
        if (t.kind == Tok::Field) {
            bool ph = false;
            return {wellW(fieldText(b, s, &ph)), m.slotH};
        }
        if (t.kind == Tok::Player) return {wellW(playerText(b, s)), m.slotH};
        if (t.arg >= 0 && size_t(t.arg) < b.args.size() && !b.args[size_t(t.arg)].op.empty())
            return measure(b.args[size_t(t.arg)]);
        return {m.slotW, m.slotH};
    }

    // Width and height of a label row.
    Sz rowSize(const std::vector<Tok>& toks, const Block& b, const BlockSpec* s, float padX, float minH,
               float padY) const {
        float w = 0, h = 0;
        for (size_t i = 0; i < toks.size(); i++) {
            Sz p = pieceSize(toks[i], b, s);
            w += p.w + (i && !toks[i].glue ? m.gap : 0);
            h = std::max(h, p.h);
        }
        return {w + 2 * padX, std::max(minH, h + 2 * padY)};
    }

    float padXOf(const BlockSpec* s) const {
        if (!s) return m.padX;
        if (s->kind == BlockKind::Boolean) return m.reporterPadX + 4;
        if (s->kind == BlockKind::Reporter) return m.reporterPadX;
        return m.padX;
    }

    Sz measureList(const std::vector<Block>& list) const {
        Sz z;
        for (const Block& b : list) {
            Sz s = measure(b);
            z.w = std::max(z.w, s.w);
            z.h += s.h;
        }
        return z;
    }

    Sz measure(const Block& b) const {
        const BlockSpec* s = findBlockSpec(b.op);
        if (b.op.empty()) return {m.slotW, m.slotH};
        if (isLiteral(b)) {
            bool ph = false;
            return {wellW(fieldText(b, s, &ph)), m.slotH};
        }
        if (!s) return {std::max(m.minW, std::ceil(tw(b.op)) + 2 * m.padX), m.row};
        std::vector<std::string_view> parts = labelParts(s->label);
        if (reporterKind(s->kind)) return rowSize(tokens(parts[0]), b, s, padXOf(s), m.slotH + 4, 2);
        Sz z;
        for (size_t k = 0; k < parts.size(); k++) {
            Sz r = rowSize(tokens(parts[k]), b, s, m.padX, m.row, m.padY);
            z.w = std::max(z.w, r.w);
            z.h += r.h;
        }
        z.w = std::max(z.w, m.minW);
        if (s->kind == BlockKind::Hat) z.h += m.hatTop;
        if (s->kind == BlockKind::CBlock) {
            for (int d = 0; d < s->bodies; d++) {
                const std::vector<Block> none;
                Sz body = measureList(size_t(d) < b.bodies.size() ? b.bodies[size_t(d)] : none);
                z.h += std::max(m.mouthMin, body.h);
            }
            z.h += m.arm;
            z.w = std::max(z.w, m.minW * 2);
        }
        return z;
    }

    // Lays out one label row at x, y; pieces go into `box`, inputs to place later into `args`.
    void placeRow(const std::vector<Tok>& toks, const Block& b, const BlockSpec* s, float x, float y, float h,
                  float padX, BlockBox& box, std::vector<std::pair<int, Rect>>& args) const {
        float cx = x + padX;
        for (size_t i = 0; i < toks.size(); i++) {
            if (i && !toks[i].glue) cx += m.gap;
            Sz p = pieceSize(toks[i], b, s);
            Piece pc;
            pc.rect = {cx, y + std::round((h - p.h) * 0.5f), cx + p.w, y + std::round((h - p.h) * 0.5f) + p.h};
            if (toks[i].kind == Tok::Text) {
                pc.kind = Piece::Text;
                pc.text = toks[i].text;
            } else if (toks[i].kind == Tok::Player) {
                pc.kind = Piece::Field;
                pc.player = true;
                pc.text = playerText(b, s);
                box.hasPlayer = true;
                box.player = pc.rect;
            } else if (toks[i].kind == Tok::Field) {
                pc.kind = Piece::Field;
                pc.text = fieldText(b, s, &pc.placeholder);
                box.hasField = true;
                box.field = pc.rect;
            } else {
                pc.kind = Piece::Slot;
                pc.arg = toks[i].arg;
                pc.filled = size_t(pc.arg) < b.args.size() && !b.args[size_t(pc.arg)].op.empty();
                if (size_t(pc.arg) >= box.slots.size()) box.slots.resize(size_t(pc.arg) + 1);
                box.slots[size_t(pc.arg)] = pc.rect;
                if (pc.filled) args.push_back({pc.arg, pc.rect});
            }
            box.pieces.push_back(pc);
            cx += p.w;
        }
    }

    // Places `b` with its top left at x, y; returns its height.
    float place(const Block& b, const Path& path, float x, float y, int depth) {
        const BlockSpec* s = findBlockSpec(b.op);
        Sz z = measure(b);
        BlockBox box;
        box.path = path;
        box.op = b.op;
        box.kind = s ? s->kind : (b.op.empty() ? BlockKind::Reporter : BlockKind::Statement);
        box.category = s ? s->category : std::string_view();
        box.rect = {x, y, x + z.w, y + z.h};
        box.depth = depth;
        std::vector<std::pair<int, Rect>> args;
        std::vector<std::pair<int, float>> bodies;  // body, top
        if (b.op.empty()) {
            box.parts.push_back(box.rect);
        } else if (isLiteral(b)) {
            box.parts.push_back(box.rect);
            box.hasField = true;
            box.field = box.rect;
            Piece pc;
            pc.kind = Piece::Field;
            pc.rect = box.rect;
            pc.text = fieldText(b, s, &pc.placeholder);
            box.pieces.push_back(pc);
        } else if (!s) {
            box.parts.push_back(box.rect);
            Piece pc;
            pc.text = b.op;
            pc.rect = {x + m.padX, y + (z.h - m.text) * 0.5f, x + z.w - m.padX, y + (z.h + m.text) * 0.5f};
            box.pieces.push_back(pc);
        } else {
            std::vector<std::string_view> parts = labelParts(s->label);
            float cy = y;
            if (s->kind == BlockKind::Hat) cy += m.hatTop;
            for (size_t k = 0; k < parts.size(); k++) {
                std::vector<Tok> toks = tokens(parts[k]);
                bool rep = reporterKind(s->kind);
                Sz r =
                    rep ? rowSize(toks, b, s, padXOf(s), m.slotH + 4, 2) : rowSize(toks, b, s, m.padX, m.row, m.padY);
                float rowTop = k == 0 ? y : cy;  // a hat's first row takes in its cap
                box.parts.push_back({x, rowTop, x + z.w, cy + r.h});
                placeRow(toks, b, s, x, cy, r.h, padXOf(s), box, args);
                cy += r.h;
                if (s->kind == BlockKind::CBlock && int(k) < s->bodies) {
                    const std::vector<Block> none;
                    Sz body = measureList(k < b.bodies.size() ? b.bodies[k] : none);
                    float mh = std::max(m.mouthMin, body.h);
                    box.mouths.push_back({x + m.mouthIndent, cy, x + z.w, cy + mh});
                    // The arm left of the mouth is the block's own.
                    box.parts.push_back({x, cy, x + m.mouthIndent, cy + mh});
                    if (k < b.bodies.size()) bodies.push_back({int(k), cy});
                    cy += mh;
                }
            }
            if (s->kind == BlockKind::CBlock) {
                // Bodies past the label's parts (a label without enough '|').
                while (int(box.mouths.size()) < s->bodies) {
                    box.mouths.push_back({x + m.mouthIndent, cy, x + z.w, cy + m.mouthMin});
                    box.parts.push_back({x, cy, x + m.mouthIndent, cy + m.mouthMin});
                    cy += m.mouthMin;
                }
                box.parts.push_back({x, cy, x + z.w, cy + m.arm});
            }
            if (box.slots.size() < size_t(s->args)) box.slots.resize(size_t(s->args));
        }
        out->blocks.push_back(std::move(box));
        for (const auto& [i, r] : args) place(b.args[size_t(i)], path.then('a', i), r.x0, r.y0, depth + 1);
        for (const auto& [d, top] : bodies)
            placeList(b.bodies[size_t(d)], path.then('d', d), x + m.mouthIndent, top, depth + 1);
        return z.h;
    }

    // `owner` is the list's path (a stack's: no steps; a body: 'd' last).
    float placeList(const std::vector<Block>& list, const Path& owner, float x, float y, int depth) {
        float cy = y;
        const bool body = !owner.steps.empty();
        for (size_t i = 0; i < list.size(); i++) {
            const size_t at = out->blocks.size();
            cy += place(list[i], owner.then('b', int(i)), x, cy, depth);
            BlockBox& b = out->blocks[at];
            b.above = i > 0 || body;
            b.below = i + 1 < list.size() || body;
            b.inBody = body;
        }
        return cy - y;
    }
};

}  // namespace

Layout layout(const BlockScript& s, const TextWidth& tw, const Metrics& m) {
    Layout l;
    Layouter L{tw, m, &l};
    for (size_t si = 0; si < s.stacks.size(); si++) {
        const BlockStack& st = s.stacks[si];
        const size_t first = l.blocks.size();
        Path root;
        root.stack = int(si);
        float h = L.placeList(st.blocks, root, st.x, st.y, 0);
        StackBox sb;
        sb.stack = int(si);
        float w = 0;
        for (size_t k = first; k < l.blocks.size(); k++) w = std::max(w, l.blocks[k].rect.x1 - st.x);
        sb.rect = {st.x, st.y, st.x + w, st.y + h};
        sb.bottomX = st.x;
        sb.bottomY = st.y + h;
        const BlockSpec* top = st.blocks.empty() ? nullptr : findBlockSpec(st.blocks[0].op);
        sb.hat = top && top->kind == BlockKind::Hat;
        l.stacks.push_back(sb);
    }
    return l;
}

std::pair<float, float> stackSize(const BlockStack& st, const TextWidth& tw, const Metrics& m) {
    BlockScript one;
    one.stacks.push_back({0, 0, st.blocks});
    Layout l = layout(one, tw, m);
    return {l.stacks[0].rect.w(), l.stacks[0].rect.h()};
}

Hit hitTest(const Layout& l, float x, float y) {
    for (size_t k = l.blocks.size(); k-- > 0;) {
        const BlockBox& b = l.blocks[k];
        bool on = false;
        for (const Rect& r : b.parts) on = on || r.contains(x, y);
        if (!on) continue;
        Hit h;
        h.path = b.path;
        if (b.hasPlayer && b.player.contains(x, y)) {
            h.kind = Hit::Field;
            h.player = true;
            return h;
        }
        if (b.hasField && b.field.contains(x, y)) {
            h.kind = Hit::Field;
            return h;
        }
        for (const Piece& p : b.pieces)
            if (p.kind == Piece::Slot && !p.filled && p.rect.contains(x, y)) {
                h.kind = Hit::Slot;
                h.slot = p.arg;
                return h;
            }
        h.kind = Hit::Block;
        return h;
    }
    return {};
}

}  // namespace editor::blk
