#pragma once

// Helpers shared by the lua_editor model files. Not part of the public API.

#include <cctype>
#include <string>
#include <string_view>
#include <vector>

#include "editor/lua_editor.hh"

namespace editor::lua::detail {

inline bool isIdentStart(char c) { return std::isalpha((unsigned char)c) || c == '_'; }
inline bool isIdent(char c) { return std::isalnum((unsigned char)c) || c == '_'; }
inline bool isCont(char c) { return ((unsigned char)c & 0xc0) == 0x80; }
inline bool isSpace(char c) { return c == ' ' || c == '\t'; }

inline const char* const kKeywords[] = {"and",      "break",  "do",   "else", "elseif", "end",  "false", "for",
                                        "function", "goto",   "if",   "in",   "local",  "nil",  "not",   "or",
                                        "repeat",   "return", "then", "true", "until",  "while"};

inline bool isKeyword(std::string_view w) {
    for (const char* k : kKeywords)
        if (w == k) return true;
    return false;
}

std::vector<std::string> splitLines(std::string_view s);
std::string indentOf(const std::string& line);
std::string trim(const std::string& s);

struct Lex {
    std::string text;
    Pos pos;
    Tok kind;
};

std::vector<Lex> lexAll(const std::vector<std::string>& lines, Pos stop = Pos{1 << 30, 0});
bool isName(const Lex& t);
bool isOp(const Lex& t, const char* op);

}  // namespace editor::lua::detail
