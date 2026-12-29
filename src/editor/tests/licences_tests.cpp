#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>

#include "editor/licences.hh"

// The generated third-party licence table (cmake/licences_list.cmake): an entry for
// every dependency the release ships or builds with, none with an empty name,
// URL or text, and the texts byte for byte what the licence files hold.
namespace {

std::string slurp(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    // A Windows checkout may have CRLF; the table holds the text with LF.
    std::string t = s.str();
    std::string out;
    for (size_t i = 0; i < t.size(); i++)
        if (!(t[i] == '\r' && i + 1 < t.size() && t[i + 1] == '\n')) out += t[i];
    return out;
}

const editor::LicenceEntry* find(const std::string& name) {
    for (const editor::LicenceEntry& e : editor::licences())
        if (name == e.name) return &e;
    return nullptr;
}

}  // namespace

TEST(Licences, EveryExpectedEntryIsThere) {
    const char* expected[] = {"splashedit-ng",
                              "psxsplash (engine, shipped in release archives)",
                              "PCSX-Redux (emulator, shipped in release archives)",
                              "Dear ImGui",
                              "SDL3",
                              "FreeType",
                              "stb",
                              "JSON for Modern C++",
                              "Recast Navigation",
                              "psxlua (Lua 5.2)",
                              "dr_libs",
                              "cgltf",
                              "ufbx",
                              "meshoptimizer",
                              "LZ4",
                              "args",
                              "GoogleTest (tests only)",
                              "pcsx-redux/support",
                              "zlib",
                              "{fmt}",
                              "iec-60908b",
                              "Inter (font)",
                              "Lucide (icon font)"};
    for (const char* n : expected) EXPECT_NE(find(n), nullptr) << "no licence entry for " << n;
    EXPECT_EQ(editor::licences().size(), sizeof(expected) / sizeof(expected[0])) << "an entry the test does not know";
}

TEST(Licences, NoEntryIsEmpty) {
    std::set<std::string> names;
    for (const editor::LicenceEntry& e : editor::licences()) {
        EXPECT_TRUE(names.insert(e.name).second) << "twice: " << e.name;
        EXPECT_GT(std::string(e.name).size(), 0u);
        EXPECT_EQ(std::string(e.url).rfind("https://", 0), 0u) << e.name;
        EXPECT_GT(e.size, 100u) << e.name << " has next to no text";
        EXPECT_EQ(std::string(e.text).size(), e.size) << e.name << " has an embedded NUL";
    }
}

TEST(Licences, TextsAreTheFilesVerbatim) {
    const std::filesystem::path src = SPLASHEDIT_SOURCE_DIR;
    EXPECT_EQ(find("splashedit-ng")->view(), slurp(src / "LICENSE"));
    EXPECT_EQ(find("Inter (font)")->view(), slurp(src / "assets" / "fonts" / "Inter-LICENSE.txt"));
    EXPECT_EQ(find("Lucide (icon font)")->view(), slurp(src / "assets" / "fonts" / "Lucide-LICENSE.txt"));
    EXPECT_EQ(find("zlib")->view(), slurp(src / "third_party" / "zlib" / "LICENSE"));
    EXPECT_EQ(find("SDL3")->view(), slurp(src / "third_party" / "licences" / "SDL3-release-3.4.16-LICENSE.txt"));
    // psxlua's text is the notice at the end of lua.h.
    const std::string lua = std::string(find("psxlua (Lua 5.2)")->view());
    EXPECT_NE(lua.find("Permission is hereby granted"), std::string::npos);
    EXPECT_NE(lua.find("Copyright (C) 1994-2015 Lua.org, PUC-Rio"), std::string::npos);
}
