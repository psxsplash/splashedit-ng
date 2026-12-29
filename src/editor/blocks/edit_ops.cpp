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

// --- Edits ------------------------------------------------------------------------

std::optional<Taken> takeStack(const BlockScript& s, const Path& p) {
    if (!blockAt(s, p)) return std::nullopt;
    Taken t;
    t.rest = s;
    if (p.steps.back().kind == 'a') {
        Block* b = blockAt(t.rest, p);
        t.fragment.blocks.push_back(std::move(*b));
        *b = Block{};
        return t;
    }
    std::vector<Block>* list = listOf(t.rest, p);
    const size_t i = size_t(p.steps.back().index);
    t.fragment.blocks.assign(std::make_move_iterator(list->begin() + std::ptrdiff_t(i)),
                             std::make_move_iterator(list->end()));
    list->erase(list->begin() + std::ptrdiff_t(i), list->end());
    if (p.steps.size() == 1 && i == 0) t.rest.stacks.erase(t.rest.stacks.begin() + p.stack);
    return t;
}

std::optional<BlockScript> deleteFragment(const BlockScript& s, const Path& p) {
    std::optional<Taken> t = takeStack(s, p);
    if (!t) return std::nullopt;
    return std::move(t->rest);
}

namespace {

BlockKind kindOf(const Block& b) {
    const BlockSpec* s = findBlockSpec(b.op);
    return s ? s->kind : BlockKind::Statement;
}

bool statementKind(BlockKind k) { return k == BlockKind::Statement || k == BlockKind::CBlock; }

// Input `arg` of the block at p can take `r`.
bool slotTakes(const BlockScript& s, const Path& p, int arg, const Block& r) {
    const Block* b = blockAt(s, p);
    if (!b) return false;
    const BlockSpec* spec = findBlockSpec(b->op);
    const BlockSpec* rs = findBlockSpec(r.op);
    if (!spec || !rs || arg < 0 || arg >= spec->args) return false;
    if (rs->kind != BlockKind::Reporter && rs->kind != BlockKind::Boolean) return false;
    // A variable may hold true or false: it goes where a condition does.
    return !booleanSlot(b->op, arg) || rs->kind == BlockKind::Boolean || r.op == "var";
}

}  // namespace

bool canDrop(const BlockScript& s, const BlockStack& f, const Target& t) {
    if (f.blocks.empty() || t.kind == Target::None) return false;
    if (t.kind == Target::Canvas) return true;
    const BlockSpec* top = findBlockSpec(f.blocks[0].op);
    if (!top) return false;
    const bool endsStop = f.blocks.back().op == "stop";
    auto looseStatementStack = [&](int si) {
        if (si < 0 || size_t(si) >= s.stacks.size() || s.stacks[size_t(si)].blocks.empty()) return false;
        return statementKind(kindOf(s.stacks[size_t(si)].blocks[0]));
    };
    switch (top->kind) {
        case BlockKind::Hat:
            return t.kind == Target::StackTop && t.path.steps.empty() && looseStatementStack(t.path.stack) && !endsStop;
        case BlockKind::Statement:
        case BlockKind::CBlock: {
            for (size_t i = 1; i < f.blocks.size(); i++)
                if (!statementKind(kindOf(f.blocks[i]))) return false;
            if (t.kind == Target::StackTop)
                return t.path.steps.empty() && looseStatementStack(t.path.stack) && !endsStop;
            if (t.kind == Target::After) {
                const Block* b = blockAt(s, t.path);
                if (!b || !t.path.inList() || b->op == "stop") return false;
                BlockKind k = kindOf(*b);
                if (k == BlockKind::Reporter || k == BlockKind::Boolean) return false;
                if (k == BlockKind::Hat && t.path.steps.size() != 1) return false;
                const std::vector<Block>* list = listAt(s, t.path.stack, t.path.steps, t.path.steps.size() - 1);
                const bool below = list && size_t(t.path.steps.back().index) + 1 < list->size();
                return !(endsStop && below);
            }
            if (t.kind == Target::BodyTop) {
                const Block* b = blockAt(s, t.path);
                const BlockSpec* bs = b ? findBlockSpec(b->op) : nullptr;
                if (!bs || bs->kind != BlockKind::CBlock || t.index < 0 || t.index >= bs->bodies) return false;
                const bool below = size_t(t.index) < b->bodies.size() && !b->bodies[size_t(t.index)].empty();
                return !(endsStop && below);
            }
            return false;
        }
        case BlockKind::Reporter:
        case BlockKind::Boolean:
            return f.blocks.size() == 1 && t.kind == Target::Slot && slotTakes(s, t.path, t.index, f.blocks[0]);
    }
    return false;
}

std::optional<BlockScript> dropReporter(const BlockScript& s, const Block& reporter, const Path& p, int arg, float x,
                                        float y) {
    if (!slotTakes(s, p, arg, reporter)) return std::nullopt;
    BlockScript r = s;
    Block* b = blockAt(r, p);
    const BlockSpec* spec = findBlockSpec(b->op);
    if (b->args.size() < size_t(spec->args)) b->args.resize(size_t(spec->args));
    Block old = std::move(b->args[size_t(arg)]);
    b->args[size_t(arg)] = reporter;
    if (!old.op.empty() && !isLiteral(old)) r.stacks.push_back({x, y, {std::move(old)}});
    return r;
}

std::optional<BlockScript> dropStack(const BlockScript& s, const BlockStack& f, const Target& t, Path* placed) {
    if (!canDrop(s, f, t)) return std::nullopt;
    BlockScript r = s;
    Path at;
    switch (t.kind) {
        case Target::Canvas:
            r.stacks.push_back({t.x, t.y, f.blocks});
            at.stack = int(r.stacks.size()) - 1;
            at.steps = {{'b', 0}};
            break;
        case Target::After: {
            std::vector<Block>* list = listOf(r, t.path);
            const int i = t.path.steps.back().index + 1;
            list->insert(list->begin() + i, f.blocks.begin(), f.blocks.end());
            at = t.path;
            at.steps.back().index = i;
            break;
        }
        case Target::BodyTop: {
            Block* b = blockAt(r, t.path);
            const BlockSpec* bs = findBlockSpec(b->op);
            if (b->bodies.size() < size_t(bs->bodies)) b->bodies.resize(size_t(bs->bodies));
            std::vector<Block>& body = b->bodies[size_t(t.index)];
            body.insert(body.begin(), f.blocks.begin(), f.blocks.end());
            at = t.path.then('d', t.index).then('b', 0);
            break;
        }
        case Target::StackTop: {
            BlockStack& st = r.stacks[size_t(t.path.stack)];
            st.blocks.insert(st.blocks.begin(), f.blocks.begin(), f.blocks.end());
            st.x = t.x;
            st.y = t.y;
            at.stack = t.path.stack;
            at.steps = {{'b', 0}};
            break;
        }
        case Target::Slot: {
            std::optional<BlockScript> d = dropReporter(s, f.blocks[0], t.path, t.index, t.x, t.y);
            if (!d) return std::nullopt;
            r = std::move(*d);
            at = t.path.then('a', t.index);
            break;
        }
        case Target::None:
            return std::nullopt;
    }
    if (placed) *placed = at;
    return r;
}

std::string playerText(const Block& b, const BlockSpec* s) {
    if (s && s->kind == BlockKind::Hat) return b.player.empty() ? "anyone" : "player " + b.player;
    return b.player.empty() ? "1" : b.player;
}

std::vector<std::string> playerChoices(const BlockSpec& s) {
    std::vector<std::string> out;
    if (s.kind == BlockKind::Hat) out.push_back("any");
    for (int i = 1; i <= splash::kBlockPlayers; i++) out.push_back(std::to_string(i));
    return out;
}

std::optional<BlockScript> setPlayer(const BlockScript& s, const Path& p, const std::string& value) {
    const Block* b = blockAt(s, p);
    const BlockSpec* spec = b ? findBlockSpec(b->op) : nullptr;
    if (!spec || !splash::blockTakesPlayer(*spec)) return std::nullopt;
    const std::vector<std::string> ok = playerChoices(*spec);
    if (std::find(ok.begin(), ok.end(), value) == ok.end()) return std::nullopt;
    BlockScript r = s;
    // The default is stored as nothing: any player for a hat, player 1 for the rest.
    blockAt(r, p)->player = value == (spec->kind == BlockKind::Hat ? "any" : "1") ? std::string() : value;
    return r;
}

std::optional<BlockScript> setField(const BlockScript& s, const Path& p, const std::string& value) {
    const Block* b = blockAt(s, p);
    const BlockSpec* spec = b ? findBlockSpec(b->op) : nullptr;
    if (!spec || spec->field == BlockField::None) return std::nullopt;
    BlockScript r = s;
    blockAt(r, p)->field = value;
    return r;
}

Target findTarget(const BlockScript& s, const Layout& l, const BlockStack& f, float fx, float fy, const TextWidth& tw,
                  const Metrics& m, float radius) {
    Target best;
    if (f.blocks.empty()) return best;
    const BlockSpec* top = findBlockSpec(f.blocks[0].op);
    if (!top) return best;
    const float fh = stackSize(f, tw, m).second;
    float bestD = radius;
    auto offer = [&](const Target& t, float ax, float ay, float px, float py) {
        const float d = std::hypot(ax - px, ay - py);
        if (d > bestD || !canDrop(s, f, t)) return;
        bestD = d;
        best = t;
    };
    if (top->kind == BlockKind::Reporter || top->kind == BlockKind::Boolean) {
        for (const BlockBox& b : l.blocks)
            for (size_t i = 0; i < b.slots.size(); i++) {
                const Rect& r = b.slots[i];
                if (r.w() <= 0) continue;
                Target t{Target::Slot, b.path, int(i), r.x0 + 24, b.rect.y1 + 16};
                offer(t, r.x0, r.y0 + r.h() * 0.5f, fx, fy + fh * 0.5f);
            }
        return best;
    }
    // Over a loose stack: the fragment's bottom meets the stack's top.
    for (const StackBox& sb : l.stacks) {
        Path p;
        p.stack = sb.stack;
        offer(Target{Target::StackTop, p, 0, sb.rect.x0, sb.rect.y0 - fh}, sb.rect.x0, sb.rect.y0, fx, fy + fh);
    }
    if (top->kind == BlockKind::Hat) return best;
    for (const BlockBox& b : l.blocks) {
        if (b.path.inList()) offer(Target{Target::After, b.path, 0, 0, 0}, b.rect.x0, b.rect.y1, fx, fy);
        for (size_t d = 0; d < b.mouths.size(); d++)
            offer(Target{Target::BodyTop, b.path, int(d), 0, 0}, b.mouths[d].x0, b.mouths[d].y0, fx, fy);
    }
    return best;
}

}  // namespace editor::blk
