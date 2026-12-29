#include <cmath>
#include <cstdlib>
#include <cstring>

#include "unity_import_internal.h"

namespace splash::unity {

// ---- YNode ----

const YNode* YNode::find(std::string_view key) const {
    if (kind != Map) return nullptr;
    for (const auto& [k, v] : map)
        if (k == key) return &v;
    return nullptr;
}

YNode* YNode::find(std::string_view key) {
    if (kind != Map) return nullptr;
    for (auto& [k, v] : map)
        if (k == key) return &v;
    return nullptr;
}

const YNode& YNode::operator[](std::string_view key) const {
    static const YNode null;
    const YNode* n = find(key);
    return n ? *n : null;
}

YNode& YNode::set(std::string_view key, YNode value) {
    if (kind != Map) {
        *this = YNode();
        kind = Map;
    }
    if (YNode* n = find(key)) return *n = std::move(value);
    map.emplace_back(std::string(key), std::move(value));
    return map.back().second;
}

const std::string& YNode::str() const {
    static const std::string empty;
    return kind == Scalar ? scalar : empty;
}

double YNode::num(double fallback) const {
    if (kind != Scalar || scalar.empty()) return fallback;
    const char* s = scalar.c_str();
    char* end = nullptr;
    const double v = std::strtod(s, &end);
    return end == s ? fallback : v;
}

long long YNode::integer(long long fallback) const {
    if (kind != Scalar || scalar.empty()) return fallback;
    const char* s = scalar.c_str();
    char* end = nullptr;
    errno = 0;
    long long v = std::strtoll(s, &end, 10);
    if (end == s) return fallback;
    if (errno == ERANGE) v = (long long)std::strtoull(s, &end, 10);  // a uint64 past int64 (rgba, fileIDs)
    if (*end == '.' || *end == 'e' || *end == 'E') return (long long)std::llround(num(double(fallback)));
    return v;
}

bool YNode::flag(bool fallback) const {
    if (kind != Scalar || scalar.empty()) return fallback;
    if (scalar == "true" || scalar == "True") return true;
    if (scalar == "false" || scalar == "False") return false;
    return integer(fallback ? 1 : 0) != 0;
}

YNode YNode::scalarOf(std::string s) {
    YNode n;
    n.kind = Scalar;
    n.scalar = std::move(s);
    return n;
}

// ---- YAML parser ----

namespace {

std::string_view trimRight(std::string_view s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

}  // namespace

namespace detail {
std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    return trimRight(s);
}
}  // namespace detail

namespace {

// Folds a quoted scalar's raw line breaks as YAML does: one break is a space,
// each blank line a newline. `raw` holds the text between the quotes.
std::string unquote(std::string_view raw, char q) {
    std::string out;
    for (size_t i = 0; i < raw.size(); ++i) {
        char c = raw[i];
        if (c == '\n') {
            while (!out.empty() && (out.back() == ' ' || out.back() == '\t')) out.pop_back();
            int blanks = 0;
            size_t j = i + 1;
            for (;;) {
                size_t k = j;
                while (k < raw.size() && (raw[k] == ' ' || raw[k] == '\t')) ++k;
                if (k < raw.size() && raw[k] == '\n') {
                    ++blanks;
                    j = k + 1;
                } else {
                    j = k;
                    break;
                }
            }
            out += blanks ? std::string(size_t(blanks), '\n') : std::string(" ");
            i = j - 1;
            continue;
        }
        if (q == '\'') {
            if (c == '\'' && i + 1 < raw.size() && raw[i + 1] == '\'') ++i;
            out += c;
            continue;
        }
        if (c != '\\' || i + 1 >= raw.size()) {
            out += c;
            continue;
        }
        const char e = raw[++i];
        auto hex = [&](int digits) {
            unsigned v = 0;
            for (int d = 0; d < digits && i + 1 < raw.size(); ++d) {
                const char h = raw[++i];
                v = v * 16 + unsigned(h >= 'a' ? h - 'a' + 10 : h >= 'A' ? h - 'A' + 10 : h - '0');
            }
            // UTF-8
            if (v < 0x80)
                out += char(v);
            else if (v < 0x800) {
                out += char(0xC0 | (v >> 6));
                out += char(0x80 | (v & 0x3F));
            } else if (v < 0x10000) {
                out += char(0xE0 | (v >> 12));
                out += char(0x80 | ((v >> 6) & 0x3F));
                out += char(0x80 | (v & 0x3F));
            } else {
                out += char(0xF0 | (v >> 18));
                out += char(0x80 | ((v >> 12) & 0x3F));
                out += char(0x80 | ((v >> 6) & 0x3F));
                out += char(0x80 | (v & 0x3F));
            }
        };
        switch (e) {
            case 'n':
                out += '\n';
                break;
            case 't':
                out += '\t';
                break;
            case 'r':
                out += '\r';
                break;
            case '0':
                out += '\0';
                break;
            case 'x':
                hex(2);
                break;
            case 'u':
                hex(4);
                break;
            case 'U':
                hex(8);
                break;
            case '\n':  // an escaped line break joins the lines
                while (i + 1 < raw.size() && (raw[i + 1] == ' ' || raw[i + 1] == '\t')) ++i;
                break;
            default:
                out += e;
                break;
        }
    }
    return out;
}

// Where the quoted scalar starting at s[0] closes, npos while it runs on.
size_t closingQuote(std::string_view s) {
    const char q = s[0];
    for (size_t i = 1; i < s.size(); ++i) {
        if (q == '"' && s[i] == '\\') {
            ++i;
            continue;
        }
        if (s[i] == q) {
            if (q == '\'' && i + 1 < s.size() && s[i + 1] == '\'') {
                ++i;
                continue;
            }
            return i;
        }
    }
    return std::string_view::npos;
}

struct FlowParser {
    std::string_view s;
    size_t p = 0;
    void ws() {
        while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\n' || s[p] == '\r')) ++p;
    }
    std::string quoted() {
        const size_t end = closingQuote(s.substr(p));
        const char q = s[p];
        if (end == std::string_view::npos) {
            std::string v = unquote(s.substr(p + 1), q);
            p = s.size();
            return v;
        }
        std::string v = unquote(s.substr(p + 1, end - 1), q);
        p += end + 1;
        return v;
    }
    // A plain scalar up to `stops` at this nesting level.
    std::string plain(const char* stops) {
        const size_t a = p;
        while (p < s.size() && !std::strchr(stops, s[p])) ++p;
        return std::string(trim(s.substr(a, p - a)));
    }
    YNode value() {
        ws();
        if (p >= s.size()) return {};
        if (s[p] == '{') return mapping();
        if (s[p] == '[') return sequence();
        if (s[p] == '"' || s[p] == '\'') return YNode::scalarOf(quoted());
        std::string v = plain(",}]");
        return v.empty() ? YNode() : YNode::scalarOf(std::move(v));
    }
    YNode mapping() {
        YNode n;
        n.kind = YNode::Map;
        ++p;
        for (;;) {
            ws();
            if (p >= s.size()) break;
            if (s[p] == '}') {
                ++p;
                break;
            }
            if (s[p] == ',') {
                ++p;
                continue;
            }
            std::string key;
            if (s[p] == '"' || s[p] == '\'')
                key = quoted();
            else {
                const size_t a = p;
                while (p < s.size() && s[p] != ',' && s[p] != '}' &&
                       !(s[p] == ':' && (p + 1 >= s.size() || s[p + 1] == ' ' || s[p + 1] == ',' || s[p + 1] == '}')))
                    ++p;
                key = std::string(trim(s.substr(a, p - a)));
            }
            ws();
            YNode v;
            if (p < s.size() && s[p] == ':') {
                ++p;
                ws();
                if (p < s.size() && s[p] != ',' && s[p] != '}') v = value();
            }
            n.map.emplace_back(std::move(key), std::move(v));
        }
        return n;
    }
    YNode sequence() {
        YNode n;
        n.kind = YNode::Seq;
        ++p;
        for (;;) {
            ws();
            if (p >= s.size()) break;
            if (s[p] == ']') {
                ++p;
                break;
            }
            if (s[p] == ',') {
                ++p;
                continue;
            }
            n.seq.push_back(value());
        }
        return n;
    }
};

// Whether a flow value's brackets (outside quotes) are all closed.
bool flowBalanced(std::string_view s) {
    int depth = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '"' || c == '\'') {
            const size_t e = closingQuote(s.substr(i));
            if (e == std::string_view::npos) return false;
            i += e;
        } else if (c == '{' || c == '[')
            ++depth;
        else if (c == '}' || c == ']')
            --depth;
    }
    return depth <= 0;
}

struct Line {
    int indent = 0;
    std::string_view text;  // without the indent and trailing spaces; empty for a blank line
};

// `key: rest` or `key:` on a line: the key and the rest (trimmed), or nullopt.
std::optional<std::pair<std::string, std::string_view>> keyOf(std::string_view t) {
    if (t.empty() || t[0] == '{' || t[0] == '[' || t[0] == '#') return std::nullopt;
    if (t[0] == '"' || t[0] == '\'') {
        const size_t e = closingQuote(t);
        if (e == std::string_view::npos || e + 1 >= t.size() || t[e + 1] != ':') return std::nullopt;
        if (e + 2 < t.size() && t[e + 2] != ' ') return std::nullopt;
        return std::make_pair(unquote(t.substr(1, e - 1), t[0]), trim(t.substr(e + 2)));
    }
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] == ':' && (i + 1 == t.size() || t[i + 1] == ' '))
            return std::make_pair(std::string(trim(t.substr(0, i))), trim(t.substr(i + 1)));
    }
    return std::nullopt;
}

bool isSeqItem(std::string_view t) { return t == "-" || (t.size() >= 2 && t[0] == '-' && t[1] == ' '); }

struct BlockParser {
    std::vector<Line> L;
    size_t i = 0;

    void skipBlank() {
        while (i < L.size() && L[i].text.empty()) ++i;
    }
    YNode node() {
        skipBlank();
        if (i >= L.size()) return {};
        return isSeqItem(L[i].text) ? seq(L[i].indent) : map(L[i].indent);
    }
    // A value whose first text, `rest`, was on the line just taken (at `indent`).
    YNode value(std::string_view rest, int indent) {
        if (rest[0] == '{' || rest[0] == '[') {
            std::string acc(rest);
            while (!flowBalanced(acc) && i < L.size() && (L[i].text.empty() || L[i].indent > indent)) {
                acc += ' ';
                acc += L[i++].text;
            }
            FlowParser fp{acc};
            return fp.value();
        }
        if (rest[0] == '"' || rest[0] == '\'') {
            std::string acc(rest);
            while (closingQuote(acc) == std::string_view::npos && i < L.size()) {
                acc += '\n';
                acc += L[i++].text;
            }
            FlowParser fp{acc};
            return YNode::scalarOf(fp.quoted());
        }
        if (rest[0] == '|' || rest[0] == '>') {
            const bool literal = rest[0] == '|';
            std::string acc;
            bool first = true;
            while (i < L.size() && (L[i].text.empty() || L[i].indent > indent)) {
                if (!first) acc += literal || L[i].text.empty() ? '\n' : ' ';
                acc += L[i++].text;
                first = false;
            }
            if (rest.find('-') == std::string_view::npos) acc += '\n';
            return YNode::scalarOf(std::move(acc));
        }
        std::string acc(rest);
        while (i < L.size() && !L[i].text.empty() && L[i].indent > indent) {
            acc += ' ';
            acc += L[i++].text;
        }
        return YNode::scalarOf(std::string(trimRight(acc)));
    }
    YNode seq(int indent) {
        YNode out;
        out.kind = YNode::Seq;
        for (;;) {
            skipBlank();
            if (i >= L.size() || L[i].indent != indent || !isSeqItem(L[i].text)) break;
            const std::string_view whole = L[i].text;
            std::string_view rest = whole.size() > 1 ? whole.substr(2) : std::string_view();
            size_t lead = 0;
            while (lead < rest.size() && rest[lead] == ' ') ++lead;
            rest = trimRight(rest.substr(lead));
            const int restIndent = indent + 2 + int(lead);
            if (rest.empty()) {
                ++i;
                skipBlank();
                if (i < L.size() && L[i].indent > indent)
                    out.seq.push_back(node());
                else
                    out.seq.emplace_back();
                continue;
            }
            if (isSeqItem(rest) || keyOf(rest)) {
                // A mapping (or sequence) that starts on the dash line: read it as if the dash were indent.
                L[i].indent = restIndent;
                L[i].text = rest;
                out.seq.push_back(isSeqItem(rest) ? seq(restIndent) : map(restIndent));
                continue;
            }
            ++i;
            out.seq.push_back(value(rest, indent));
        }
        return out;
    }
    YNode map(int indent) {
        YNode out;
        out.kind = YNode::Map;
        for (;;) {
            skipBlank();
            if (i >= L.size()) break;
            const Line& l = L[i];
            if (l.indent < indent) break;
            if (l.indent > indent) {  // nothing it can belong to: skipped
                ++i;
                continue;
            }
            if (isSeqItem(l.text)) break;
            auto kv = keyOf(l.text);
            ++i;
            if (!kv) continue;
            YNode v;
            if (kv->second.empty()) {
                skipBlank();
                if (i < L.size() && L[i].indent > indent)
                    v = node();
                else if (i < L.size() && L[i].indent == indent && isSeqItem(L[i].text))
                    v = seq(indent);
            } else {
                v = value(kv->second, indent);
            }
            out.map.emplace_back(std::move(kv->first), std::move(v));
        }
        return out;
    }
};

std::vector<Line> linesOf(std::string_view text) {
    std::vector<Line> out;
    size_t a = 0;
    while (a <= text.size()) {
        size_t b = text.find('\n', a);
        if (b == std::string_view::npos) b = text.size();
        std::string_view l = trimRight(text.substr(a, b - a));
        int ind = 0;
        while (size_t(ind) < l.size() && l[size_t(ind)] == ' ') ++ind;
        out.push_back({ind, l.substr(size_t(ind))});
        if (b == text.size()) break;
        a = b + 1;
    }
    return out;
}

}  // namespace

YNode parseFlow(std::string_view text) {
    FlowParser fp{text};
    return fp.value();
}

std::vector<YDoc> parseYaml(std::string_view text) {
    std::vector<YDoc> docs;
    std::vector<Line> lines = linesOf(text);
    // Split at "--- " headers.
    std::vector<std::pair<YDoc, std::vector<Line>>> parts;
    bool any = false;
    for (const Line& l : lines) {
        if (l.indent == 0 && (l.text.starts_with("--- ") || l.text == "---")) {
            any = true;
            YDoc d;
            std::string_view h = l.text.substr(3);
            if (size_t u = h.find("!u!"); u != std::string_view::npos)
                d.classId = std::atoi(std::string(h.substr(u + 3)).c_str());
            if (size_t a = h.find('&'); a != std::string_view::npos) {
                size_t e = a + 1;
                while (e < h.size() && h[e] != ' ') ++e;
                d.fileId = std::strtoll(std::string(h.substr(a + 1, e - a - 1)).c_str(), nullptr, 10);
            }
            d.stripped = h.find(" stripped") != std::string_view::npos;
            parts.emplace_back(std::move(d), std::vector<Line>{});
            continue;
        }
        if (l.indent == 0 && l.text.starts_with("%")) continue;
        if (!any) {
            if (parts.empty()) parts.emplace_back(YDoc{}, std::vector<Line>{});
        }
        parts.back().second.push_back(l);
    }
    for (auto& [d, ls] : parts) {
        BlockParser bp{std::move(ls)};
        YNode top = bp.node();
        if (any && top.kind == YNode::Map && !top.map.empty()) {
            d.type = top.map.front().first;
            d.body = std::move(top.map.front().second);
        } else {
            d.body = std::move(top);
        }
        docs.push_back(std::move(d));
    }
    return docs;
}

Ref refOf(const YNode& n) {
    Ref r;
    if (n.kind != YNode::Map) return r;
    r.fileId = n["fileID"].integer(0);
    r.guid = n["guid"].str();
    r.type = int(n["type"].integer(0));
    return r;
}

std::array<uint8_t, 4> unpackRgba(uint32_t v) {
    return {uint8_t(v & 0xFF), uint8_t((v >> 8) & 0xFF), uint8_t((v >> 16) & 0xFF), uint8_t((v >> 24) & 0xFF)};
}

std::array<float, 4> colorOf(const YNode& n, std::array<float, 4> fallback) {
    if (n.kind != YNode::Map) return fallback;
    if (const YNode* p = n.find("rgba")) {
        const auto c = unpackRgba(uint32_t(p->integer(0)));
        return {c[0] / 255.f, c[1] / 255.f, c[2] / 255.f, c[3] / 255.f};
    }
    return {float(n["r"].num(fallback[0])), float(n["g"].num(fallback[1])), float(n["b"].num(fallback[2])),
            float(n["a"].num(fallback[3]))};
}

std::vector<int32_t> hexInts(std::string_view hex) {
    std::vector<int32_t> out;
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i + 8 <= hex.size(); i += 8) {
        uint32_t v = 0;
        bool ok = true;
        for (int b = 0; b < 4; ++b) {
            const int hi = nib(hex[i + size_t(b) * 2]), lo = nib(hex[i + size_t(b) * 2 + 1]);
            if (hi < 0 || lo < 0) ok = false;
            v |= uint32_t((hi << 4) | lo) << (8 * b);
        }
        if (!ok) break;
        out.push_back(int32_t(v));
    }
    return out;
}

}  // namespace splash::unity
