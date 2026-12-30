#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>

#include "blocks.hh"
#include "editor/blocks_view.hh"
#include "editor/lua_editor.hh"
#include "editor/lua_editor_view.hh"
#include "editor/lua_editor_view/internal.hh"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui {

using namespace theme;
namespace lua = editor::lua;
using namespace lua_view;
namespace lua_view {

// --- Drawing helpers ----------------------------------------------------------

ImU32 tokColor(lua::Tok k) {
    switch (k) {
        case lua::Tok::Keyword:
            return code::keyword;
        case lua::Tok::Constant:
            return code::constant;
        case lua::Tok::Function:
            return code::function;
        case lua::Tok::Api:
            return code::api;
        case lua::Tok::ApiMember:
            return code::apiMember;
        case lua::Tok::Number:
            return code::number;
        case lua::Tok::String:
            return code::string;
        case lua::Tok::Comment:
            return code::comment;
        case lua::Tok::Operator:
            return code::op;
        case lua::Tok::Error:
            return color::bad;
        default:
            return color::text;
    }
}

// Where the cards may go: the script editor's panel, so none covers the
// inspector beside it. Set by ScriptTabs::draw.
ImRect g_cardBounds;

// A card on top of everything: a signature in the code font, then wrapped
// docs. `arg` (from 0) brightens that parameter. Drawn above `at` when
// `above`, else below; kept inside g_cardBounds. With `beside` (the
// completion list) it goes right of that, else left, else under or over it.
// Returns its rect.
ImRect infoCard(ImVec2 at, bool above, const std::string& sig, const std::string& doc, int arg, const ImRect* beside) {
    Fonts& f = fonts();
    ImFont* mono = f.mono ? f.mono : f.regular;
    ImRect bounds = g_cardBounds;
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    if (bounds.GetWidth() <= 0 || bounds.GetHeight() <= 0) bounds = ImRect(ImVec2(0, 0), d);
    bounds.ClipWithFull(ImRect(ImVec2(space::xs, space::xs), d - ImVec2(space::xs, space::xs)));
    // Narrow panels wrap the docs sooner.
    const float wrap = std::max(160.0f, std::min(420.0f, bounds.GetWidth() - space::md * 2 - 2));
    ImVec2 ss = mono->CalcTextSizeA(type::code, FLT_MAX, 0, sig.c_str());
    ImVec2 ds = doc.empty() ? ImVec2(0, 0) : f.regular->CalcTextSizeA(type::label, FLT_MAX, wrap, doc.c_str());
    float w = std::max(ss.x, ds.x) + space::md * 2, h = ss.y + (doc.empty() ? 0 : ds.y + space::sm) + space::sm * 2;
    ImRect r(ImVec2(at.x, above ? at.y - h : at.y), ImVec2(at.x + w, above ? at.y : at.y + h));
    if (beside && r.Max.x > bounds.Max.x) {
        const float gap = 6;
        if (beside->Min.x - gap - w >= bounds.Min.x) {
            r.Min.x = beside->Min.x - gap - w, r.Max.x = beside->Min.x - gap;
        } else {
            // No room on either side: under the list, else over it.
            r.Min.x = beside->Min.x, r.Max.x = beside->Min.x + w;
            const float y = beside->Max.y + gap + h <= bounds.Max.y ? beside->Max.y + gap : beside->Min.y - gap - h;
            r.Min.y = y, r.Max.y = y + h;
        }
    }
    float sx = std::min(0.0f, bounds.Max.x - r.Max.x);
    sx = std::max(sx, bounds.Min.x - (r.Min.x + sx));
    r.Min.x += sx, r.Max.x += sx;
    float sy = std::min(0.0f, bounds.Max.y - r.Max.y);
    sy = std::max(sy, bounds.Min.y - (r.Min.y + sy));
    r.Min.y += sy, r.Max.y += sy;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(r.Min + ImVec2(0, 2), r.Max + ImVec2(0, 4), rgb(0x000000, 70), radius::card);
    dl->AddRectFilled(r.Min, r.Max, color::active, radius::card);
    dl->AddRect(r.Min, r.Max, color::borderStrong, radius::card);
    ImVec2 p = r.Min + ImVec2(space::md, space::sm);
    // The current argument of a call stands out.
    size_t a = std::string::npos, b = std::string::npos;
    if (arg >= 0) {
        size_t open = sig.find('(');
        if (open != std::string::npos) {
            int n = 0, depth = 0;
            size_t start = open + 1;
            for (size_t i = open + 1; i < sig.size(); ++i) {
                char c = sig[i];
                if (c == '(' || c == '{' || c == '[')
                    ++depth;
                else if ((c == ')' || c == '}' || c == ']') && depth > 0)
                    --depth;
                else if ((c == ',' && depth == 0) || (c == ')' && depth == 0)) {
                    if (n == arg) {
                        a = start;
                        b = i;
                        break;
                    }
                    ++n;
                    start = i + 1;
                    if (c == ')') break;
                }
            }
            while (a != std::string::npos && a < b && sig[a] == ' ') ++a;
        }
    }
    if (a != std::string::npos && a < b) {
        float x = p.x;
        auto part = [&](size_t from, size_t to, ImU32 col) {
            dl->AddText(mono, type::code, ImVec2(x, p.y), col, sig.c_str() + from, sig.c_str() + to);
            x += mono->CalcTextSizeA(type::code, FLT_MAX, 0, sig.c_str() + from, sig.c_str() + to).x;
        };
        part(0, a, color::textDim);
        float x0 = x;
        part(a, b, color::accentHover);
        dl->AddLine(ImVec2(x0, p.y + ss.y + 1), ImVec2(x, p.y + ss.y + 1), color::accent);
        part(b, sig.size(), color::textDim);
    } else {
        dl->AddText(mono, type::code, p, code::function, sig.c_str());
    }
    if (!doc.empty())
        dl->AddText(f.regular, type::label, ImVec2(p.x, p.y + ss.y + space::sm), color::text, doc.c_str(), nullptr,
                    wrap);
    return r;
}

std::string signatureOf(const lua::Lookup& l) {
    if (l.api) return l.api->signature;
    if (l.def) {
        if (!l.def->signature.empty()) return l.def->signature;
        const char* what = l.def->kind == lua::DefKind::Parameter ? "parameter "
                           : l.def->kind == lua::DefKind::Global  ? "global "
                                                                  : "local ";
        return what + l.def->name;
    }
    return std::string();
}

std::string docOf(const lua::Lookup& l) {
    if (l.api) return l.api->doc;
    if (l.def) return "Defined on line " + std::to_string(l.def->pos.line + 1) + ".";
    return std::string();
}

void squiggle(ImDrawList* dl, float x0, float x1, float y, ImU32 col) {
    const float step = 3;
    std::vector<ImVec2> pts;
    for (float x = x0; x <= x1 + 0.01f; x += step)
        pts.push_back(ImVec2(x, y + ((int)((x - x0) / step) % 2 ? 1.5f : -1.0f)));
    if (pts.size() >= 2) dl->AddPolyline(pts.data(), (int)pts.size(), col, 0, 1.2f);
}

// --- The editor ---------------------------------------------------------------

void openCompletion(ScriptTabs::Tab& t, bool forced, const BlocksView::Context& scene) {
    t.compForced = forced;
    t.comp = lua::complete(t.script.buffer.lines(), t.script.buffer.cursor(), forced,
                           {{"TimelineEvents", scene.events}, {"TriggerBoxes", scene.triggers}});
    t.compOpen = !t.comp.items.empty();
    t.compSel = 0;
    t.compTop = 0;
    t.compRevision = t.script.buffer.revision();
    t.compCursor = t.script.buffer.cursor();
}

void acceptCompletion(ScriptTabs::Tab& t) {
    const lua::Completion& c = t.comp.items[t.compSel];
    std::string text = c.label;
    // An event handler completes to its parameter list.
    if (c.kind == lua::ItemKind::Callback && c.api) {
        std::string sig = c.api->signature;
        if (sig.compare(0, 9, "function ") == 0) text = sig.substr(9);
    }
    t.script.buffer.replace(t.comp.from, t.script.buffer.cursor(), text);
    t.compOpen = false;
}

void gotoDefinition(ScriptTabs::Tab& t, lua::Pos p, double now) {
    lua::Buffer& b = t.script.buffer;
    lua::Lookup l = lua::lookup(b.lines(), p);
    if (l.def) {
        std::string name = l.def->name;
        size_t dot = name.find_last_of(".:");
        if (dot != std::string::npos) name = name.substr(dot + 1);
        b.select(l.def->pos, lua::Pos{l.def->pos.line, l.def->pos.col + (int)name.size()});
        t.reveal = t.revealCenter = true;
        t.flashLine = l.def->pos.line;
        t.flashAt = now;
        t.peek = nullptr;
    } else if (l.api) {
        t.peek = l.api;
        t.peekAt = l.start;
    }
}

const char* kindBadge(lua::ItemKind k, ImU32* col) {
    switch (k) {
        case lua::ItemKind::Keyword:
            *col = code::keyword;
            return "k";
        case lua::ItemKind::Local:
            *col = color::text;
            return "v";
        case lua::ItemKind::Function:
            *col = code::function;
            return "f";
        case lua::ItemKind::ApiTable:
            *col = code::api;
            return "T";
        case lua::ItemKind::ApiFunction:
            *col = code::apiMember;
            return "f";
        case lua::ItemKind::ApiConstant:
            *col = code::constant;
            return "c";
        case lua::ItemKind::Callback:
            *col = color::good;
            return "e";
        case lua::ItemKind::Field:
            *col = color::textDim;
            return ".";
    }
    *col = color::text;
    return "?";
}

}  // namespace lua_view

}  // namespace ui
