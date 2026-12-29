#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <set>
#include <stdexcept>

#include "blocks.hh"
#include "blocks/internal.hh"
#include "timelineevents.hh"
#include "triggernames.hh"

namespace splash {

using namespace blocks_detail;

namespace blocks_detail {

std::string luaString(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '\\':
                o += "\\\\";
                break;
            case '"':
                o += "\\\"";
                break;
            case '\n':
                o += "\\n";
                break;
            case '\t':
                o += "\\t";
                break;
            case '\r':
                o += "\\r";
                break;
            default:
                if (c < 0x20 || c == 0x7f)
                    o += "\\" + std::to_string(int(c));
                else
                    o += char(c);
        }
    }
    return o + "\"";
}

}  // namespace blocks_detail

namespace {

using K = BlockKind;
using F = BlockField;

// ---- Lua ----------------------------------------------------------------

// Lua 5.2 binary precedence, low to high; atoms are names, calls, literals.
enum Prec { Or = 1, And, Cmp, Concat, Add, Mul, Unary, Atom };

struct Expr {
    std::string s;
    int prec = Atom;
};

bool allDigits(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// -?digits or -?digits.digits. Returns false when text is not a number;
// err is set when it is one Lua cannot hold.
bool numberLiteral(const std::string& text, Expr& out, std::string& err) {
    std::string_view s = text;
    bool neg = !s.empty() && s[0] == '-';
    if (neg) s.remove_prefix(1);
    size_t dot = s.find('.');
    std::string_view ip = s.substr(0, dot), fp = dot == std::string_view::npos ? std::string_view() : s.substr(dot + 1);
    if (!allDigits(ip) || (dot != std::string_view::npos && !allDigits(fp))) return false;
    ip.remove_prefix(std::min(ip.find_first_not_of('0'), ip.size()));
    if (ip.size() > 10) {
        err = "number " + text + " is out of range";
        return true;
    }
    int64_t whole = ip.empty() ? 0 : std::stoll(std::string(ip));
    int64_t num = whole, den = 1;
    if (!fp.empty()) {
        if (fp.size() > 9) {
            err = "number " + text + " has more than 9 decimal places";
            return true;
        }
        if (whole > 524288) {
            err = "number " + text + " is out of range (decimals go from -524288 to 524287)";
            return true;
        }
        for (char c : fp) num = num * 10 + (c - '0'), den *= 10;
        int64_t g = std::gcd(num, den);
        if (g > 1) num /= g, den /= g;
    }
    if (neg) num = -num;
    if (den == 1) {
        if (num < -2147483647 || num > 2147483647) {
            err = "number " + text + " is out of range";
            return true;
        }
        out = {std::to_string(num), num < 0 ? int(Unary) : int(Atom)};
        return true;
    }
    if (num < -524288 || num > 524287) {
        err = "number " + text + " is out of range (decimals go from -524288 to 524287)";
        return true;
    }
    out = {"FixedPoint.new(" + std::to_string(num) + ") / " + std::to_string(den), Mul};
    return true;
}

Expr literal(const std::string& value, std::string& err) {
    Expr e;
    if (numberLiteral(value, e, err)) return e;
    if (value == "true" || value == "false") return {value, Atom};
    return {luaString(value), Atom};
}

std::string paren(const Expr& e, bool need) { return need ? "(" + e.s + ")" : e.s; }

Expr binary(const Expr& l, const char* op, int prec, const Expr& r) {
    bool right = prec == Concat;  // the one right-associative binary operator here
    return {paren(l, right ? l.prec <= prec : l.prec < prec) + " " + op + " " +
                paren(r, right ? r.prec < prec : r.prec <= prec),
            prec};
}

std::string pad(int depth) { return std::string(size_t(depth) * 4, ' '); }

struct Gen {
    std::set<std::string, std::less<>> vars;
    std::vector<std::string> errors;
    std::vector<std::string> loopVars;
    const Hat* hat = nullptr;
    std::string stopAt;  // where the current stack's first stop is
    bool usesWait = false;

    Expr nil() { return {"nil", Atom}; }
    void error(const std::string& at, const std::string& what) { errors.push_back(at + ": " + what); }

    static std::string where(const std::string& prefix, const char* what, size_t n, const Block& b) {
        return prefix + what + std::to_string(n) + " (" + (b.op.empty() ? "empty" : b.op) + ")";
    }

    // Checks the block's shape; null when it is unknown or the wrong kind.
    const BlockSpec* spec(const Block& b, const std::string& at, bool input) {
        if (b.op.empty()) {
            error(at, "empty block");
            return nullptr;
        }
        const BlockSpec* s = findBlockSpec(b.op);
        if (!s) {
            error(at, "unknown block");
            return nullptr;
        }
        bool reporter = s->kind == K::Reporter || s->kind == K::Boolean;
        if (s->kind == K::Hat) {
            error(at, "a hat block can only start a stack");
            return nullptr;
        }
        if (input && !reporter) {
            error(at, "a statement block cannot be an input");
            return nullptr;
        }
        if (!input && reporter) {
            error(at, "a reporter block cannot be a statement");
            return nullptr;
        }
        if (!b.player.empty() && !blockTakesPlayer(*s)) error(at, "has a player, but the block takes none");
        if (b.args.size() > size_t(s->args)) error(at, "too many inputs");
        if (b.bodies.size() > size_t(s->bodies)) error(at, "too many bodies");
        return s;
    }

    Expr input(const Block& b, size_t i, const std::string& at) {
        if (i >= b.args.size() || b.args[i].op.empty()) {
            error(at, "missing input " + std::to_string(i + 1));
            return nil();
        }
        return expr(b.args[i], where(at + ", ", "input ", i + 1, b.args[i]));
    }

    Expr object(const Block& b, const std::string& at) {
        if (b.field == "self") {
            if (!hat->self) error(at, "self is not available in " + std::string(hat->op));
            return {"self", Atom};
        }
        if (b.field.empty()) {
            error(at, "no object chosen");
            return nil();
        }
        return {"Entity.Find(" + luaString(b.field) + ")", Atom};
    }

    std::string button(const Block& b, const std::string& at) {
        if (b.field.empty())
            error(at, "no button chosen");
        else if (std::find(kButtons.begin(), kButtons.end(), b.field) == kButtons.end())
            error(at, "unknown button \"" + b.field + "\"");
        else
            return "Input." + b.field;
        return "nil";
    }

    // The block's player as a Lua number: empty is player 1.
    std::string player(const Block& b, const std::string& at) {
        if (b.player.empty()) return "1";
        if (b.player.size() == 1 && b.player[0] >= '1' && b.player[0] < '1' + kBlockPlayers) return b.player;
        error(at, "player \"" + b.player + "\" is not 1 to " + std::to_string(kBlockPlayers));
        return "1";
    }

    // A Persist key as a Lua string. The engine keeps 31 bytes of a key and
    // compares the whole one, so a longer key could be set but never read.
    std::string key(const Block& b, const std::string& at) {
        if (b.field.empty())
            error(at, "no name to remember it by");
        else if (b.field.size() > 31)
            error(at, "the name is longer than 31 bytes, more than the game keeps");
        return luaString(b.field);
    }

    // An emitter by its object's name: Particles.* take the name itself.
    std::string emitter(const Block& b, const std::string& at) {
        if (b.field.empty()) error(at, "no particle emitter chosen");
        return luaString(b.field);
    }

    // A trigger box by its object's name: the export gives scripts the indexes.
    std::string trigger(const Block& b, const std::string& at) {
        if (b.field.empty()) error(at, "no trigger chosen");
        return triggerBoxExpr(b.field);
    }

    std::string colour(const Block& b, const std::string& at) {
        int r = 0, g = 0, bl = 0;
        if (!parseBlockColor(b.field, r, g, bl))
            error(at, b.field.empty() ? "no colour chosen" : "not a colour: " + b.field);
        return std::to_string(r) + ", " + std::to_string(g) + ", " + std::to_string(bl);
    }

    std::string light(const Block& b, const std::string& at) {
        if (b.field.empty()) error(at, "no light chosen");
        return "Light.Find(" + luaString(b.field) + ")";
    }

    std::string variable(const Block& b, const std::string& at) {
        if (b.field.empty())
            error(at, "no variable chosen");
        else if (!vars.count(b.field))
            error(at, "undeclared variable \"" + b.field + "\"");
        return b.field.empty() ? "nil" : b.field;
    }

    Expr expr(const Block& b, const std::string& at) {
        const BlockSpec* s = spec(b, at, true);
        if (!s) return nil();
        const std::string& op = b.op;
        auto bin = [&](const char* lua, int prec) { return binary(input(b, 0, at), lua, prec, input(b, 1, at)); };
        if (op == "number") {
            Expr e;
            std::string err;
            if (!numberLiteral(b.field, e, err))
                error(at, b.field.empty() ? "no number" : "\"" + b.field + "\" is not a number");
            else if (!err.empty())
                error(at, err);
            else
                return e;
            return nil();
        }
        if (op == "text") return {luaString(b.field), Atom};
        if (op == "bool") {
            if (b.field != "true" && b.field != "false") {
                error(at, "\"" + b.field + "\" is not true or false");
                return nil();
            }
            return {b.field, Atom};
        }
        if (op == "var") return {variable(b, at), Atom};
        if (op == "add") return bin("+", Add);
        if (op == "sub") return bin("-", Add);
        if (op == "mul") return bin("*", Mul);
        if (op == "div") return bin("/", Mul);
        if (op == "mod") return bin("%", Mul);
        if (op == "join") return bin("..", Concat);
        if (op == "eq") return bin("==", Cmp);
        if (op == "lt") return bin("<", Cmp);
        if (op == "gt") return bin(">", Cmp);
        if (op == "and") return bin("and", And);
        if (op == "or") return bin("or", Or);
        if (op == "not") {
            Expr e = input(b, 0, at);
            return {"not " + paren(e, e.prec < Unary), Unary};
        }
        if (op == "random") {
            Expr a = input(b, 0, at), c = input(b, 1, at);
            return {"Random.Range(" + a.s + ", " + c.s + ")", Atom};
        }
        if (op == "button_held" || op == "button_pressed" || op == "button_released") {
            // A mouse button has R1's or L1's bit: true only when the player has a mouse.
            const bool mouse = b.field == "MOUSE_LEFT" || b.field == "MOUSE_RIGHT";
            // Player 1 holding a pad button keeps the Lua it always made.
            if (op == "button_held" && b.player.empty() && !mouse)
                return {"Input.IsHeldPlayer1(" + button(b, at) + ")", Atom};
            const char* fn = op == "button_held" ? "IsHeld" : op == "button_pressed" ? "IsPressed" : "IsReleased";
            const std::string p = player(b, at);
            const std::string call = std::string("Input.") + fn + "(" + p + ", " + button(b, at) + ")";
            if (mouse) return {"(Input.GetDevice(" + p + ") == \"mouse\" and " + call + ")", Atom};
            return {call, Atom};
        }
        // GetMouse and GetAnalog give x, y: the first in parentheses, the second through select.
        if (op == "mouse_x") return {"(Input.GetMouse(" + player(b, at) + "))", Atom};
        if (op == "mouse_y") return {"select(2, Input.GetMouse(" + player(b, at) + "))", Atom};
        if (op == "stick") {
            auto it = std::find(kSticks.begin(), kSticks.end(), b.field);
            if (it == kSticks.end()) {
                error(at, b.field.empty() ? "no stick axis chosen" : "unknown stick axis \"" + b.field + "\"");
                return nil();
            }
            const size_t k = size_t(it - kSticks.begin());
            const std::string call = "Input.GetAnalog(" + player(b, at) + ", " + (k >= 2 ? "1" : "0") + ")";
            return {k % 2 ? "select(2, " + call + ")" : "(" + call + ")", Atom};
        }
        if (op == "device_is") {
            if (std::find(kDevices.begin(), kDevices.end(), b.field) == kDevices.end()) {
                error(at, b.field.empty() ? "no device chosen" : "unknown device \"" + b.field + "\"");
                return nil();
            }
            return {"Input.GetDevice(" + player(b, at) + ") == " + luaString(b.field), Cmp};
        }
        if (op == "screen_fading") return {"Screen.IsFading()", Atom};
        if (op == "frame_count") return {"Timer.GetFrameCount()", Atom};
        // An unset key reads nil on the engine; 0 keeps = < > and maths working.
        if (op == "remembered") return {"(Persist.Get(" + key(b, at) + ") or 0)", Atom};
        if (op == "my_name") {
            if (!hat->self) error(at, "my name is not available in " + std::string(hat->op));
            return {"Actor.GetName(self)", Atom};
        }
        if (op == "event_number") {
            if (hat->op != "on_timeline_event") error(at, "the event's number is only there under a timeline event");
            return {"eventNumber", Atom};
        }
        if (op == "position_x" || op == "position_y" || op == "position_z")
            return {"Entity.GetPosition(" + object(b, at).s + ")." + op.substr(9), Atom};
        if (op == "in_trigger") return {"Trigger.IsInside(" + trigger(b, at) + ")", Atom};
        if (op == "in_range") return {"Interact.IsInside(" + object(b, at).s + ")", Atom};
        // nil (no such path) reads 0, so = < > keep working.
        if (op == "path_progress") return {"(Path.GetProgress(" + object(b, at).s + ") or 0)", Atom};
        if (op == "path_running") return {"Path.IsRunning(" + object(b, at).s + ")", Atom};
        // A literal key, so the export carries it (core/strings.cpp scans for these).
        if (op == "text_for_key") {
            if (b.field.empty()) error(at, "no key chosen");
            return {"Strings.Get(" + luaString(b.field) + ")", Atom};
        }
        if (op == "language") return {"Strings.Language()", Atom};
        error(at, "unknown block");
        return nil();
    }

    void line(std::string& out, int depth, const std::string& text) { out += pad(depth) + text + "\n"; }

    std::string loopVar(const std::string& at) {
        for (char c = 'i'; c <= 'z'; c++) {
            std::string v(1, c);
            if (!vars.count(v) && std::find(loopVars.begin(), loopVars.end(), v) == loopVars.end()) return v;
        }
        error(at, "repeat blocks nested too deep");
        return "_";
    }

    // Blocks numbered from `first` under `prefix` ("stack 2, " or "..., body 1, ").
    void statements(const std::vector<Block>& list, int depth, const std::string& prefix, size_t first,
                    std::string& out) {
        for (size_t i = 0; i < list.size(); i++) {
            const Block& b = list[i];
            std::string at = where(prefix, "block ", first + i, b);
            const BlockSpec* s = spec(b, at, false);
            if (!s) continue;
            const std::string& op = b.op;
            auto body = [&](size_t n, int d) {
                if (n < b.bodies.size())
                    statements(b.bodies[n], d, at + ", body " + std::to_string(n + 1) + ", ", 1, out);
            };
            if (op == "set_var") {
                std::string v = variable(b, at);
                line(out, depth, v + " = " + input(b, 0, at).s);
            } else if (op == "change_var") {
                std::string v = variable(b, at);
                const Block* a = b.args.empty() ? nullptr : &b.args[0];
                if (a && a->op == "number" && a->field.size() > 1 && a->field[0] == '-') {
                    Block pos = *a;
                    pos.field.erase(0, 1);
                    Expr e = expr(pos, where(at + ", ", "input ", 1, *a));
                    line(out, depth, v + " = " + binary({v, Atom}, "-", Add, e).s);
                } else {
                    line(out, depth, v + " = " + binary({v, Atom}, "+", Add, input(b, 0, at)).s);
                }
            } else if (op == "if" || op == "if_else") {
                line(out, depth, "if " + input(b, 0, at).s + " then");
                body(0, depth + 1);
                if (op == "if_else") {
                    line(out, depth, "else");
                    body(1, depth + 1);
                }
                line(out, depth, "end");
            } else if (op == "repeat") {
                std::string v = loopVar(at);
                line(out, depth, "for " + v + " = 1, " + input(b, 0, at).s + " do");
                loopVars.push_back(v);
                body(0, depth + 1);
                loopVars.pop_back();
                line(out, depth, "end");
            } else if (op == "while") {
                line(out, depth, "while " + input(b, 0, at).s + " do");
                body(0, depth + 1);
                line(out, depth, "end");
            } else if (op == "repeat_until") {
                Expr c = input(b, 0, at);
                line(out, depth, "while not " + paren(c, c.prec < Unary) + " do");
                body(0, depth + 1);
                line(out, depth, "end");
            } else if (op == "wait" || op == "wait_until") {
                if (!hat->self)
                    error(at, "wait only works in object scripts: the scene and trigger events get no frames");
                if (op == "wait") {
                    usesWait = true;
                    line(out, depth, "wait(" + input(b, 0, at).s + ")");
                } else {
                    Expr c = input(b, 0, at);
                    line(out, depth, "while not " + paren(c, c.prec < Unary) + " do");
                    line(out, depth + 1, "coroutine.yield()");
                    line(out, depth, "end");
                }
            } else if (op == "stop") {
                if (i + 1 < list.size()) error(at, "nothing can follow stop");
                if (stopAt.empty()) stopAt = at;
                line(out, depth, "return");
            } else if (op == "show" || op == "hide") {
                line(out, depth, "Entity.SetActive(" + object(b, at).s + (op == "show" ? ", true)" : ", false)"));
            } else if (op == "light_on" || op == "light_off") {
                line(out, depth, "Light.SetEnabled(" + light(b, at) + (op == "light_on" ? ", true)" : ", false)"));
            } else if (op == "particles_play" || op == "particles_stop") {
                line(
                    out, depth,
                    std::string(op == "particles_play" ? "Particles.Play(" : "Particles.Stop(") + emitter(b, at) + ")");
            } else if (op == "trigger_on" || op == "trigger_off") {
                line(out, depth,
                     "Trigger.SetEnabled(" + trigger(b, at) + (op == "trigger_on" ? ", true)" : ", false)"));
            } else if (op == "particles_burst") {
                const std::string e = emitter(b, at);
                line(out, depth, "Particles.Burst(" + e + ", " + input(b, 0, at).s + ")");
            } else if (op == "path_start" || op == "path_stop" || op == "camera_ride") {
                const char* fn = op == "path_start"  ? "Path.Start("
                                 : op == "path_stop" ? "Path.Stop("
                                                     : "Path.RideCamera(";
                line(out, depth, fn + object(b, at).s + ")");
            } else if (op == "path_set_progress") {
                const std::string o = object(b, at).s;
                line(out, depth, "Path.SetProgress(" + o + ", " + input(b, 0, at).s + ")");
            } else if (op == "camera_stop_ride") {
                line(out, depth, "Path.StopCamera()");
            } else if (op == "remember") {
                // Persist holds a Lua number, a whole one on the PS1: anything
                // else is kept as 0. Refuse the inputs that are never whole.
                const Block* v = b.args.empty() ? nullptr : &b.args[0];
                const BlockSpec* vs = v ? findBlockSpec(v->op) : nullptr;
                std::string k = key(b, at);
                Expr e = input(b, 0, at);
                const bool notWhole = v && vs &&
                                      (vs->kind == K::Boolean || v->op == "text" || v->op == "join" ||
                                       v->op == "my_name" || v->op.rfind("position_", 0) == 0 ||
                                       (v->op == "number" && e.s.find("FixedPoint") != std::string::npos));
                if (notWhole) error(at, "only whole numbers can be remembered");
                line(out, depth, "Persist.Set(" + k + ", " + e.s + ")");
            } else if (op == "move_by" || op == "go_to") {
                std::string o = object(b, at).s;
                Expr x = input(b, 0, at), y = input(b, 1, at), z = input(b, 2, at);
                std::string v = "Vec3.new(" + x.s + ", " + y.s + ", " + z.s + ")";
                if (op == "move_by") v = "Vec3.add(Entity.GetPosition(" + o + "), " + v + ")";
                line(out, depth, "Entity.SetPosition(" + o + ", " + v + ")");
            } else if (op == "play_sound" || op == "play_cutscene") {
                bool sound = op == "play_sound";
                if (b.field.empty()) error(at, sound ? "no sound chosen" : "no cutscene chosen");
                line(out, depth, (sound ? "Audio.Play(" : "Cutscene.Play(") + luaString(b.field) + ")");
            } else if (op == "load_scene") {
                line(out, depth, "Scene.Load(" + input(b, 0, at).s + ")");
            } else if (op == "play_cdda") {
                if (b.field != "true" && b.field != "false") error(at, "\"" + b.field + "\" is not true or false");
                line(out, depth, "Audio.PlayCDDA(" + input(b, 0, at).s + (b.field == "true" ? ", true)" : ", false)"));
            } else if (op == "stop_cdda") {
                line(out, depth, "Audio.StopCDDA()");
            } else if (op == "log") {
                line(out, depth, "Debug.Log(" + input(b, 0, at).s + ")");
            } else if (op == "set_language") {
                line(out, depth, "Strings.SetLanguage(" + input(b, 0, at).s + ")");
            } else if (op == "save_language") {
                line(out, depth, "Strings.Save()");
            } else if (op == "set_ui_text") {
                const size_t slash = b.field.find('/');
                if (slash == std::string::npos || slash == 0 || slash + 1 == b.field.size())
                    error(at, "no UI text chosen");
                const std::string cv = slash == std::string::npos ? b.field : b.field.substr(0, slash);
                const std::string el = slash == std::string::npos ? std::string() : b.field.substr(slash + 1);
                line(out, depth,
                     "UI.SetText(UI.FindElement(UI.FindCanvas(" + luaString(cv) + "), " + luaString(el) +
                         "), tostring(" + input(b, 0, at).s + "))");
            } else if (op == "fade_out" || op == "flash") {
                line(out, depth,
                     std::string(op == "fade_out" ? "Screen.FadeOut(" : "Screen.Flash(") + colour(b, at) + ", " +
                         input(b, 0, at).s + ")");
            } else if (op == "fade_in") {
                line(out, depth, "Screen.FadeIn(" + input(b, 0, at).s + ")");
            } else if (op == "shake" || op == "letterbox") {
                line(out, depth,
                     std::string(op == "shake" ? "Screen.Shake(" : "Screen.Letterbox(") + input(b, 0, at).s + ", " +
                         input(b, 1, at).s + ")");
            } else if (op == "trail_on" || op == "trail_off") {
                line(out, depth, op == "trail_on" ? "Screen.Trail(1)" : "Screen.Trail(0)");
            } else {
                error(at, "unknown block");
            }
        }
    }
};

struct Part {
    size_t stack;
    std::string code, stopAt;
    bool task = false;  // the stack waits, so it runs as a task
    int player = 0;     // a button hat's player filter, 0 for any
};

// Bodies of stacks sharing a hat, one after the other with a blank line
// between. A stop returns from the whole function, so it may only sit in
// the last of them.
std::string mergeParts(const std::vector<Part>& parts, Gen& g) {
    std::string out;
    for (size_t i = 0; i < parts.size(); i++) {
        if (!parts[i].stopAt.empty() && i + 1 < parts.size())
            g.error(parts[i].stopAt,
                    "stop would also skip stack " + std::to_string(parts[i + 1].stack) + ", which has the same hat");
        if (parts[i].code.empty()) continue;
        if (!out.empty()) out += "\n";
        out += parts[i].code;
    }
    return out;
}

}  // namespace

LuaGen blocksToLua(const BlockScript& script) {
    Gen g;
    std::string vars;
    for (size_t i = 0; i < script.variables.size(); i++) {
        const BlockVariable& v = script.variables[i];
        std::string at = "variable " + std::to_string(i + 1) + " (" + v.name + ")";
        std::string bad = blockNameError(v.name);
        if (!bad.empty())
            g.error(at, bad);
        else if (g.vars.count(v.name))
            g.error(at, "declared twice");
        std::string err;
        Expr e = literal(v.value, err);
        if (!err.empty()) g.error(at, err);
        g.vars.insert(v.name);
        vars += "local " + v.name + " = " + e.s + "\n";
    }

    // A stack whose blocks wait runs them as a task: a coroutine onUpdate
    // resumes every frame, so it runs alongside the hat's other stacks.
    auto waits = [](const std::vector<Block>& list, size_t from, auto& self) -> bool {
        for (size_t i = from; i < list.size(); i++) {
            if (list[i].op == "wait" || list[i].op == "wait_until") return true;
            for (const auto& body : list[i].bodies)
                if (self(body, 0, self)) return true;
        }
        return false;
    };
    std::vector<std::string> tasks;

    struct Function {
        std::string name, params, body;
        bool onlyForTasks = false;  // onUpdate with no stack of its own
    };
    std::vector<Function> functions;
    // psxsplash never calls onDestroy (no object is destroyed at runtime), so
    // the hat left the catalogue; a saved stack under it would otherwise be a
    // loose stack and vanish without a word.
    for (size_t si = 0; si < script.stacks.size(); si++) {
        const std::vector<Block>& blocks = script.stacks[si].blocks;
        if (!blocks.empty() && blocks[0].op == "on_destroy")
            g.error(Gen::where("stack " + std::to_string(si + 1) + ", ", "block ", 1, blocks[0]),
                    "\"when destroyed\" never runs, psxsplash does not destroy objects; move these blocks under "
                    "another event");
    }
    for (const Hat& hat : kHats) {
        g.hat = &hat;
        bool buttons = hat.op == "on_button_press" || hat.op == "on_button_release";
        const bool events = hat.op == "on_timeline_event";
        std::vector<std::string> eventNames;  // an arm each, in the order of their first stack
        std::vector<std::vector<Part>> arms(buttons ? kButtons.size() : events ? 0 : 1);
        bool any = false;
        for (size_t si = 0; si < script.stacks.size(); si++) {
            const std::vector<Block>& blocks = script.stacks[si].blocks;
            if (blocks.empty() || blocks[0].op != hat.op) continue;
            std::string prefix = "stack " + std::to_string(si + 1) + ", ";
            size_t arm = 0;
            Part p{si + 1, {}, {}, false, 0};
            if (buttons) {
                std::string at = Gen::where(prefix, "block ", 1, blocks[0]);
                auto it = std::find(kButtons.begin(), kButtons.end(), blocks[0].field);
                if (it == kButtons.end()) {
                    g.button(blocks[0], at);
                    continue;
                }
                arm = size_t(it - kButtons.begin());
                if (!blocks[0].player.empty()) p.player = std::stoi(g.player(blocks[0], at));
            } else if (events) {
                const std::string at = Gen::where(prefix, "block ", 1, blocks[0]);
                if (!isLuaName(blocks[0].field)) {
                    g.error(at, blocks[0].field.empty() ? "no event chosen"
                                                        : "\"" + blocks[0].field + "\" is not an event's name");
                    continue;
                }
                arm = size_t(std::find(eventNames.begin(), eventNames.end(), blocks[0].field) - eventNames.begin());
                if (arm == eventNames.size()) {
                    eventNames.push_back(blocks[0].field);
                    arms.emplace_back();
                }
            } else if (!blocks[0].player.empty()) {
                g.error(Gen::where(prefix, "block ", 1, blocks[0]), "has a player, but the block takes none");
            }
            g.stopAt.clear();
            p.task = waits(blocks, 1, waits);
            int depth = (buttons || events ? 2 : 1) + (p.player ? 1 : 0) + (p.task ? 1 : 0);
            g.statements(std::vector<Block>(blocks.begin() + 1, blocks.end()), depth, prefix, 2, p.code);
            p.stopAt = g.stopAt;
            arms[arm].push_back(std::move(p));
            any = true;
        }
        if (!any) {
            if (hat.op == "on_update") functions.push_back({std::string(hat.name), std::string(hat.params), {}, true});
            continue;
        }
        // The arm's stacks in order, each one that waits wrapped in its task,
        // then each with a player in a test of the callback's player; a stop
        // in a task ends only that task.
        auto armBody = [&](size_t a, int depth) {
            size_t count = 0, n = 0;
            for (const Part& p : arms[a]) count += p.task;
            for (Part& p : arms[a]) {
                const int d = depth + (p.player ? 1 : 0);
                if (p.task) {
                    std::string name(hat.name);
                    if (buttons) name += "_" + std::string(kButtons[a]);
                    if (events) name += "_" + eventNames[a];
                    if (count > 1) name += "_" + std::to_string(++n);
                    tasks.push_back(name);
                    p.code = pad(d) + "startTask(\"" + name + "\", function()\n" + p.code + pad(d) + "end)\n";
                    p.stopAt.clear();
                }
                if (p.player)
                    p.code = pad(depth) + "if byPlayer == " + std::to_string(p.player) + " then\n" + p.code +
                             pad(depth) + "end\n";
            }
            return mergeParts(arms[a], g);
        };
        std::string f;
        // The player comes third; named only when a stack asks for it, so a
        // script without one keeps the Lua it always had.
        bool byPlayer = false;
        if (buttons) {
            for (size_t b = 0; b < arms.size(); b++)
                for (const Part& p : arms[b]) byPlayer = byPlayer || p.player || b >= kPadButtons;
            // A mouse button has R1's or L1's bit, so its arms test the device too,
            // in a chain of their own after the pad's.
            for (size_t from : {size_t(0), kPadButtons}) {
                bool first = true;
                const size_t to = from ? arms.size() : kPadButtons;
                for (size_t b = from; b < to; b++) {
                    if (arms[b].empty()) continue;
                    f += pad(1) + (first ? "if" : "elseif") + " button == Input." + std::string(kButtons[b]);
                    f += std::string(b >= kPadButtons ? " and Input.GetDevice(byPlayer) == \"mouse\"" : "") + " then\n";
                    f += armBody(b, 2);
                    first = false;
                }
                if (!first) f += pad(1) + "end\n";
            }
        } else if (events) {
            for (size_t e = 0; e < arms.size(); e++)
                f += pad(1) + (e ? "elseif" : "if") + " eventId == TimelineEvents." + eventNames[e] + " then\n" +
                     armBody(e, 2);
            f += pad(1) + "end\n";
        } else {
            f += armBody(0, 1);
        }
        functions.push_back(
            {std::string(hat.name), std::string(hat.params) + (byPlayer ? ", byPlayer" : ""), f, false});
    }

    std::string helpers;
    if (!tasks.empty()) {
        helpers =
            "-- Blocks that wait run as tasks (coroutines); onUpdate resumes them every frame.\n"
            "local tasks = {}\n"
            "\n"
            "local function resumeTask(name, ...)\n"
            "    local ok, err = coroutine.resume(tasks[name], ...)\n"
            "    if coroutine.status(tasks[name]) == \"dead\" then\n"
            "        tasks[name] = nil\n"
            "    end\n"
            "    if not ok then\n"
            "        error(err, 0)\n"
            "    end\n"
            "end\n"
            "\n"
            "-- Starts fn as the task called name, unless that task is still waiting.\n"
            "local function startTask(name, fn)\n"
            "    if tasks[name] == nil then\n"
            "        tasks[name] = coroutine.create(fn)\n"
            "        resumeTask(name)\n"
            "    end\n"
            "end\n";
        if (g.usesWait)
            helpers +=
                "\n"
                "-- dt counts 4096 per 30fps frame, so a second is 30 * 4096. Always lets a frame pass.\n"
                "local function wait(seconds)\n"
                "    local left\n"
                "    if type(seconds) == \"table\" then\n"
                "        left = seconds._raw * 30  -- a FixedPoint keeps 4096 per unit in _raw\n"
                "    else\n"
                "        left = seconds * 122880\n"
                "    end\n"
                "    repeat\n"
                "        left = left - coroutine.yield()\n"
                "    until left <= 0\n"
                "end\n";
    }
    std::vector<std::string> texts;
    for (Function& fn : functions) {
        if (fn.name == "onUpdate") {
            std::string resumes;
            for (const std::string& t : tasks)
                resumes += pad(1) + "if tasks." + t + " then\n" + pad(2) + "resumeTask(\"" + t + "\", dt)\n" + pad(1) +
                           "end\n";
            if (!resumes.empty() && !fn.body.empty()) resumes += "\n";
            fn.body = resumes + fn.body;
            if (fn.onlyForTasks && tasks.empty()) continue;
        }
        texts.push_back("function " + fn.name + "(" + fn.params + ")\n" + fn.body + "end\n");
    }

    LuaGen out;
    out.lua = helpers;
    if (!helpers.empty() && !vars.empty()) out.lua += "\n";
    out.lua += vars;
    for (const std::string& t : texts) {
        if (!out.lua.empty()) out.lua += "\n";
        out.lua += t;
    }
    out.errors = std::move(g.errors);
    return out;
}

std::string blocksFileToLua(const std::string& json, const std::string& path) {
    LuaGen g = blocksToLua(parseBlocks(json, path));
    if (!g.errors.empty()) throw std::runtime_error(path + ": " + g.errors[0]);
    return g.lua;
}

}  // namespace splash
