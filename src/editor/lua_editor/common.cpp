#include <cctype>

#include "editor/lua_editor.hh"
#include "editor/lua_editor/internal.hh"

namespace editor::lua {

using namespace detail;

namespace detail {

std::vector<std::string> splitLines(std::string_view s) {
    std::vector<std::string> out(1);
    for (char c : s) {
        if (c == '\n')
            out.emplace_back();
        else if (c != '\r')
            out.back() += c;
    }
    return out;
}

}  // namespace detail

int columnOf(const std::string& line, int col) {
    int c = 0;
    for (int i = 0; i < col && i < (int)line.size(); ++i) {
        if (line[i] == '\t')
            c = (c / Buffer::kTab + 1) * Buffer::kTab;
        else if (!isCont(line[i]))
            ++c;
    }
    return c;
}

int byteAt(const std::string& line, int column) {
    int c = 0, i = 0;
    while (i < (int)line.size()) {
        int w = line[i] == '\t' ? (c / Buffer::kTab + 1) * Buffer::kTab - c : 1;
        // Past the middle of a character, the column is after it.
        if (c + w > column) return (column - c) * 2 >= w && w > 1 ? i + 1 : i;
        c += w;
        ++i;
        while (i < (int)line.size() && isCont(line[i])) ++i;
    }
    return (int)line.size();
}

namespace detail {

std::string indentOf(const std::string& line) {
    size_t n = 0;
    while (n < line.size() && isSpace(line[n])) ++n;
    return line.substr(0, n);
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

}  // namespace detail

}  // namespace editor::lua
