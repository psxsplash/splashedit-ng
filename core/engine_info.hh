// What the editor knows about a psxsplash build (a .ps-exe): which loader it
// has, what it can do, and the RAM a scene gets on it. Read from the engine
// file the build actually boots, and carried by the export (ExportStats::engine)
// to the disc writer, Play and the RAM meter.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace splash {

// The heap of the engine SplashEdit bundles, psxsplash.ps-exe, which a disc
// and a PCdrv run boot alike (psxsplash-cdrom.ps-exe is the same bytes). It
// starts at __heap_start in psxsplash.elf. An engine stamped with the header
// info block (nugget doc/psexe-header.md) says its own heap; these are for one
// without it, whose header does not (psyqo leaves b_addr/b_size zero, and
// t_addr + t_size ends before the BSS), so it is written here, from what the
// engine prints at boot ("Current heap start"). The engine job in .github/workflows/build.yml fails when the
// built engine's __heap_start is another (tools/engineheapcheck.sh). The
// -nologo builds start about 48 KB lower and fit more; the -perf and -rooms
// debug builds start up to about 6 KB higher. psxsplash#169 took 70976 bytes
// of UI, collision and memory card buffers out of the BSS (0x800c4850 before)
// and allocates them per scene: uiPoolBytes, collisionBytes, memCardBytes.
constexpr uint32_t kEngineHeapStart = 0x800d34a8;
// How many bytes at the top of RAM the engine leaves to the stack: its
// __stack_reserve (its Makefile and xmake.lua).
constexpr size_t kEngineStackReserve = 0x8000;
// psyqo's allocator hands out nothing past this. The stack reserve is already
// out, as in the info block, whose heap end is 8 bytes higher (0x801f8000).
constexpr uint32_t kEngineHeapTop = 0x801ffff8 - kEngineStackReserve;
// What the RAM meter offers a scene.
constexpr size_t kEngineRamCapacity = kEngineHeapTop - kEngineHeapStart;

// Features of psxsplash whose memory goes to the heap in a game that doesn't
// use them: their bits in the engine tag's features, and in the splashpack
// header's word for them (ExportStats::unusedFeatures).
constexpr uint32_t kFeatureNet = 1u << 1, kFeatureSprites = 1u << 3, kFeatureSkin = 1u << 4, kFeatureCutscene = 1u << 5,
                   kFeatureMemCard = 1u << 8, kFeatureAgents = 1u << 10, kFeatureShadows = 1u << 12,
                   kFeatureParticles = 1u << 15, kFeatureMovie = 1u << 16, kFeatureMusic = 1u << 26,
                   kFeatureTerrain = 1u << 27;
constexpr uint32_t kOptionalFeatures = kFeatureNet | kFeatureSprites | kFeatureSkin | kFeatureCutscene |
                                       kFeatureMemCard | kFeatureAgents | kFeatureShadows | kFeatureParticles |
                                       kFeatureMovie | kFeatureMusic | kFeatureTerrain;
// "music, networking" for the bits set.
std::string featureNames(uint32_t features);

// Which loader the build has: a CD-ROM build, a PCdrv build, an archive build
// (it prints "FileLoader: archive of"), or not a PS-X EXE at all.
enum class EngineKind { NotExe, Cdrom, Pcdrv, Archive };

struct EngineInfo {
    EngineKind kind = EngineKind::NotExe;
    // "probe:net": the build can reach a server over PCDRV tcp:// (psxsplash#121).
    bool pcdrvNet = false;
    // It loads Lua bytecode with a number with a point in it: bit 25 of the
    // tag's features. Without it such a script stops with a load error.
    bool luaDecimals = true;
    // The newest splashpack version it reads, from its "Scene is newer than
    // this engine (splashpack vN" message; none when it predates that check.
    std::optional<int> newestSplashpack;
    // Where "psxsplash disc read speed 2" is in the file, the byte a disc with
    // single speed patches; none for a build from before single speed.
    std::optional<size_t> readSpeedTag;
    // Its heap, and so the RAM a scene gets: from the info block, else the
    // bundled engine's. heapTop has the stack reserve already out.
    uint32_t heapStart = kEngineHeapStart;
    uint32_t heapTop = kEngineHeapTop;
    // What the heap gets of the engine's image before the first scene loads: the
    // boot logo's 48 KB, from the tag. Lua's objects fill it, so it counts in full.
    uint32_t givenBack = 0;

    // What the heap gets for each feature a game doesn't use, from the tag: its
    // bit and the bytes. Empty for an engine that keeps everything.
    std::vector<std::pair<uint32_t, uint32_t>> optional;

    size_t optionalBytes(uint32_t unused) const {
        size_t n = 0;
        for (const auto& [bit, bytes] : optional) n += unused & bit ? bytes : 0;
        return n;
    }
    // For a game that doesn't use `unused`.
    size_t ramCapacity(uint32_t unused = 0) const {
        return heapTop > heapStart ? heapTop - heapStart + givenBack + optionalBytes(unused) : 0;
    }
};

// From the engine's bytes. A file under 2048 bytes or without the "PS-X EXE"
// magic is NotExe; its strings are still looked for. An exe with the info
// block and psxsplash's tag in its header gives its loader, PCdrv network
// support, heap and newest splashpack from there (the read speed tag is always
// searched for). Of any other exe: archive when it has the archive loader's
// string (it also has the PCdrv names, which it keys its files by), else PCdrv
// when it has the PCdrv names, else CD-ROM: that build's own strings are not
// asked for, so an exe with none is one too.
EngineInfo engineInfo(const std::vector<uint8_t>& exe);
// From a file; one that cannot be read gives the defaults (NotExe, nothing found).
EngineInfo engineInfo(const std::filesystem::path& exe);

// What is wrong on this engine, the file called `exe`, with a script that has a
// number with a point in it (`script`, ExportStats::luaDecimals); empty when
// nothing is.
std::string luaDecimalsNote(const EngineInfo& info, const std::string& exe, const std::string& script);

}  // namespace splash
