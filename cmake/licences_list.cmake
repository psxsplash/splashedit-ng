# The third-party licence table: one splashedit_licence() per dependency, each
# pointing at the dependency's OWN licence file. The About window (Licences) and
# THIRD_PARTY_LICENSES.txt, which the release archives ship, are generated from
# it at build time (cmake/GenerateLicences.cmake), verbatim.
# cmake/licences.cmake fails the configure when a FetchContent_Declare, a
# .gitmodules path or a compiled piece of support has no entry here: a new
# dependency needs one.
#
# Included after every FetchContent_MakeAvailable, so ${<name>_SOURCE_DIR} are
# set: the licence read is the one at the revision this build pinned.
#
# Copies under third_party/licences/ are for texts that are not in the tree at
# build time. Each is the upstream file, byte for byte; the file name carries
# where it came from (the check requires a fetched dependency's name to carry its
# GIT_TAG):
#   SDL3-release-3.4.16-LICENSE.txt  libsdl-org/SDL, tag release-3.4.16
#       (fa2c02bb6e21974a89ea9824bc53c9932abe5f9c), LICENSE.txt. SDL3 and
#       FreeType are only fetched when the system has no copy (the release builds
#       always fetch them), so the text cannot come from a source dir here.
#   freetype-VER-2-14-3-FTL.TXT  freetype/freetype, tag VER-2-14-3
#       (0a0221a1347e2f1e07c395263540026e9a0aa7c7), docs/FTL.TXT. FreeType is
#       dual-licensed FTL / GPL-2.0; the FTL is the one this software uses.
#   psxsplash-7aafc55-LICENSE  psxsplash/psxsplash, main at
#       7aafc55a21f349303f7c242cff0a70a0bee85af4, LICENSE. The release archives
#       ship the engine built from the repo's default branch (build.yml, `engine`).
#   pcsx-redux-0400513-LICENSE  pcsx-redux/pcsx-redux, main at
#       040051395f134ec97749fd0d8957099d45034534, LICENSE (GPL-2.0). The release
#       archives ship the latest dev build (build.yml, Package).
# Updating one: fetch the new file from
#   https://raw.githubusercontent.com/<repo>/<revision>/<path>
# and rename it. When SDL3 or FreeType's GIT_TAG changes the check fails until
# the copy is refreshed.

# splashedit-ng itself, and what its release archives ship beside the editor.
splashedit_licence(ID splashedit-ng NAME "splashedit-ng" URL "https://github.com/psxsplash/splashedit-ng"
    FILE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
splashedit_licence(ID psxsplash-engine NAME "psxsplash (engine, shipped in release archives)" URL "https://github.com/psxsplash/psxsplash"
    FILE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/licences/psxsplash-7aafc55-LICENSE")
splashedit_licence(ID pcsx-redux NAME "PCSX-Redux (emulator, shipped in release archives)" URL "https://github.com/pcsx-redux/pcsx-redux"
    FILE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/licences/pcsx-redux-0400513-LICENSE")

# FetchContent dependencies (ID = the FetchContent_Declare name).
splashedit_licence(ID imgui NAME "Dear ImGui" URL "https://github.com/ocornut/imgui"
    FILE "${imgui_SOURCE_DIR}/LICENSE.txt")
splashedit_licence(ID SDL3 NAME "SDL3" URL "https://libsdl.org"
    FILE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/licences/SDL3-release-3.4.16-LICENSE.txt")
splashedit_licence(ID freetype NAME "FreeType" URL "https://freetype.org"
    FILE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/licences/freetype-VER-2-14-3-FTL.TXT")
splashedit_licence(ID stb NAME "stb" URL "https://github.com/nothings/stb"
    FILE "${stb_SOURCE_DIR}/LICENSE")
splashedit_licence(ID nlohmann_json NAME "JSON for Modern C++" URL "https://github.com/nlohmann/json"
    FILE "${nlohmann_json_SOURCE_DIR}/LICENSE.MIT")
splashedit_licence(ID recastnavigation NAME "Recast Navigation" URL "https://github.com/recastnavigation/recastnavigation"
    FILE "${recastnavigation_SOURCE_DIR}/License.txt")
# psxlua has no licence file: its Lua 5.2 MIT notice is the comment at the end of src/lua.h.
splashedit_licence(ID psxlua NAME "psxlua (Lua 5.2)" URL "https://github.com/rixnobis/psxlua"
    FILE "${psxlua_SOURCE_DIR}/src/lua.h"
    EXTRACT "/\\*\\*\\*+[^/]*Copyright \\(C\\) 1994-2015 Lua\\.org([^/]|and/or)*\\*\\*\\*/")
splashedit_licence(ID dr_libs NAME "dr_libs" URL "https://github.com/mackron/dr_libs"
    FILE "${dr_libs_SOURCE_DIR}/LICENSE")
splashedit_licence(ID cgltf NAME "cgltf" URL "https://github.com/jkuhlmann/cgltf"
    FILE "${cgltf_SOURCE_DIR}/LICENSE")
splashedit_licence(ID ufbx NAME "ufbx" URL "https://github.com/ufbx/ufbx"
    FILE "${ufbx_SOURCE_DIR}/LICENSE")
splashedit_licence(ID meshoptimizer NAME "meshoptimizer" URL "https://github.com/zeux/meshoptimizer"
    FILE "${meshoptimizer_SOURCE_DIR}/LICENSE.md")
# Only lib/ is built, which is BSD 2-Clause; the repo's top LICENSE adds the GPL for programs/.
splashedit_licence(ID lz4 NAME "LZ4" URL "https://github.com/lz4/lz4"
    FILE "${lz4_SOURCE_DIR}/lib/LICENSE")
splashedit_licence(ID args NAME "args" URL "https://github.com/Taywee/args"
    FILE "${args_SOURCE_DIR}/LICENSE")
# Tests only (editor_tests is not shipped); listed anyway.
splashedit_licence(ID googletest NAME "GoogleTest (tests only)" URL "https://github.com/google/googletest"
    FILE "${googletest_SOURCE_DIR}/LICENSE")

# Git submodules (ID = the .gitmodules path) and the pieces of support that are compiled.
splashedit_licence(ID third_party/support NAME "pcsx-redux/support" URL "https://github.com/pcsx-redux/support"
    FILE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/support/LICENSE")
splashedit_licence(ID third_party/zlib NAME "zlib" URL "https://github.com/madler/zlib"
    FILE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/zlib/LICENSE")
splashedit_licence(ID third_party/support/third_party/fmt NAME "{fmt}" URL "https://github.com/fmtlib/fmt"
    FILE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/support/third_party/fmt/LICENSE")
splashedit_licence(ID third_party/support/third_party/iec-60908b NAME "iec-60908b" URL "https://github.com/pcsx-redux/iec-60908b"
    FILE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/support/third_party/iec-60908b/LICENSE")

# Bundled in assets/ (the licences sit beside the fonts).
splashedit_licence(ID font-inter NAME "Inter (font)" URL "https://github.com/rsms/inter"
    FILE "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Inter-LICENSE.txt")
splashedit_licence(ID font-lucide NAME "Lucide (icon font)" URL "https://lucide.dev"
    FILE "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Lucide-LICENSE.txt")

# What the coverage check would ask about and needs no entry of its own.
splashedit_no_licence(splashcore "ours")
splashedit_no_licence(splasheditdoc "ours")
splashedit_no_licence(recast "=recastnavigation")
splashedit_no_licence(stbvorbis "=stb")
splashedit_no_licence(zlib "=third_party/zlib")
splashedit_no_licence(fmt "=third_party/support/third_party/fmt")
splashedit_no_licence(support "=third_party/support")
splashedit_no_licence(Threads "the system's thread library, not shipped")
splashedit_no_licence(OpenGL "the system's driver, not shipped")
splashedit_no_licence(assets/brand "the project's own logo, icons and boot jingle")
splashedit_no_licence(templates "ours: made by make_templates")
splashedit_no_licence(examples "ours: made by make_example")
