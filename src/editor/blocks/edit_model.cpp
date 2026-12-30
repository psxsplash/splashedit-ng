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

// --- Paths -------------------------------------------------------------------

std::string Path::str() const {
    std::string s = "s" + std::to_string(stack);
    for (const Step& st : steps) s += std::string(".") + st.kind + std::to_string(st.index);
    return s;
}

Path Path::then(char kind, int index) const {
    Path p = *this;
    p.steps.push_back({kind, index});
    return p;
}

Path Path::parent() const {
    if (steps.empty()) return {};
    Path p = *this;
    if (p.steps.back().kind == 'a') {
        p.steps.pop_back();
        return p;
    }
    p.steps.pop_back();
    if (p.steps.empty()) return {};
    if (p.steps.back().kind == 'd') p.steps.pop_back();
    return p;
}

Path parsePath(std::string_view s) {
    Path p;
    size_t i = 0;
    auto number = [&](int* out) {
        size_t start = i;
        long v = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9' && i - start < 6) v = v * 10 + (s[i++] - '0');
        *out = int(v);
        return i > start;
    };
    if (s.empty() || s[0] != 's') return {};
    i = 1;
    int stack = 0;
    if (!number(&stack)) return {};
    p.stack = stack;
    while (i < s.size()) {
        if (s[i] != '.' || i + 1 >= s.size()) return {};
        char k = s[i + 1];
        if (k != 'b' && k != 'a' && k != 'd') return {};
        i += 2;
        int n = 0;
        if (!number(&n)) return {};
        p.steps.push_back({k, n});
    }
    return p;
}

namespace detail {

// The list a path leads to: the stack's own list, or a body ('d' last).
const std::vector<Block>* listAt(const BlockScript& s, int stack, const std::vector<Step>& steps, size_t count) {
    if (stack < 0 || size_t(stack) >= s.stacks.size()) return nullptr;
    const std::vector<Block>* list = &s.stacks[size_t(stack)].blocks;
    const Block* b = nullptr;
    for (size_t k = 0; k < count; k++) {
        const Step& st = steps[k];
        if (st.index < 0) return nullptr;
        size_t i = size_t(st.index);
        if (st.kind == 'b') {
            if (!list || i >= list->size()) return nullptr;
            b = &(*list)[i];
            list = nullptr;
        } else if (st.kind == 'a') {
            if (!b || i >= b->args.size()) return nullptr;
            b = &b->args[i];
        } else {
            if (!b || i >= b->bodies.size()) return nullptr;
            list = &b->bodies[i];
            b = nullptr;
        }
    }
    return list;
}

}  // namespace detail

const Block* blockAt(const BlockScript& s, const Path& p) {
    if (p.steps.empty() || p.steps.back().kind == 'd') return nullptr;
    // The last step from the list or block before it.
    const Step& last = p.steps.back();
    if (last.index < 0) return nullptr;
    if (last.kind == 'b') {
        const std::vector<Block>* list = listAt(s, p.stack, p.steps, p.steps.size() - 1);
        return list && size_t(last.index) < list->size() ? &(*list)[size_t(last.index)] : nullptr;
    }
    Path up = p;
    up.steps.pop_back();
    const Block* owner = blockAt(s, up);
    return owner && size_t(last.index) < owner->args.size() ? &owner->args[size_t(last.index)] : nullptr;
}

Block* blockAt(BlockScript& s, const Path& p) {
    return const_cast<Block*>(blockAt(static_cast<const BlockScript&>(s), p));
}

namespace detail {
std::vector<Block>* listOf(BlockScript& s, const Path& p) {
    // The list holding the block at p ('b' last).
    if (!p.inList()) return nullptr;
    return const_cast<std::vector<Block>*>(listAt(s, p.stack, p.steps, p.steps.size() - 1));
}
}  // namespace detail

bool isLiteral(const Block& b) { return b.op == "number" || b.op == "text" || b.op == "bool"; }

bool booleanSlot(std::string_view op, int arg) {
    if (op == "if" || op == "if_else" || op == "while" || op == "repeat_until" || op == "wait_until" || op == "not")
        return arg == 0;
    if (op == "and" || op == "or") return arg == 0 || arg == 1;
    return false;
}

Block newBlock(std::string_view op) {
    Block b;
    b.op = std::string(op);
    const BlockSpec* spec = findBlockSpec(op);
    if (!spec) return b;
    switch (spec->field) {
        case BlockField::Object:
            b.field = "self";
            break;
        case BlockField::Button:
            b.field = "CROSS";
            break;
        case BlockField::Bool:
            b.field = "true";
            break;
        case BlockField::Number:
            b.field = "0";
            break;
        case BlockField::Device:
            b.field = "mouse";
            break;
        case BlockField::Stick:
            b.field = "left x";
            break;
        case BlockField::Color:
            b.field = op == "flash" ? "#FFFFFF" : "#000000";
            break;
        default:
            break;
    }
    auto num = [](const char* v) { return Block{"number", v, {}, {}}; };
    auto txt = [](const char* v) { return Block{"text", v, {}, {}}; };
    for (int i = 0; i < spec->args; i++) {
        if (booleanSlot(op, i))
            b.args.push_back(Block{});
        else if (op == "log" || op == "join" || op == "load_scene")
            b.args.push_back(txt(""));
        else if (op == "set_language")
            b.args.push_back(txt("en"));
        else if (op == "set_ui_text")
            b.args.push_back(txt(""));
        else if (op == "change_var" || op == "wait")
            b.args.push_back(num("1"));
        else if (op == "repeat")
            b.args.push_back(num("10"));
        else if (op == "play_cdda")
            b.args.push_back(num("2"));
        else if (op == "random")
            b.args.push_back(num(i == 0 ? "1" : "10"));
        else if (op == "fade_out" || op == "fade_in" || op == "flash")
            b.args.push_back(num("30"));
        else if (op == "shake")
            b.args.push_back(num(i == 0 ? "8" : "15"));
        else if (op == "letterbox")
            b.args.push_back(num(i == 0 ? "24" : "15"));
        else
            b.args.push_back(num("0"));
    }
    b.bodies.resize(size_t(spec->bodies));
    return b;
}

// --- Undo -------------------------------------------------------------------------

bool History::commit(BlockScript next) {
    if (next == m_now) return false;
    m_past.push_back(std::move(m_now));
    if (m_past.size() > kMax) m_past.erase(m_past.begin());
    m_now = std::move(next);
    m_future.clear();
    return true;
}

bool History::undo() {
    if (m_past.empty()) return false;
    m_future.push_back(std::move(m_now));
    m_now = std::move(m_past.back());
    m_past.pop_back();
    return true;
}

bool History::redo() {
    if (m_future.empty()) return false;
    m_past.push_back(std::move(m_now));
    m_now = std::move(m_future.back());
    m_future.pop_back();
    return true;
}

void History::reset(BlockScript s) {
    m_past.clear();
    m_future.clear();
    m_now = std::move(s);
}

}  // namespace editor::blk
