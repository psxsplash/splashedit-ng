// engineInfo on stamped engines (the info block at 0x780), unstamped ones (read
// from their strings) and truncated ones.
#include "test_helpers.hh"

using namespace edtest;

namespace {

using splash::EngineInfo;
using splash::EngineKind;

constexpr size_t kBlock = 0x780;
constexpr uint32_t kHeapStart = 0x800a1230;
constexpr uint32_t kHeapEnd = 0x801f0000;
constexpr uint32_t kStackReserve = 0x4000;
constexpr uint32_t kPcdrvNetBit = 2;

void put(std::vector<uint8_t>& v, size_t at, uint32_t value, int bytes) {
    for (int i = 0; i < bytes; i++) v[at + i] = uint8_t(value >> (8 * i));
}

void putText(std::vector<uint8_t>& v, size_t at, std::string_view s) { std::memcpy(v.data() + at, s.data(), s.size()); }

// A PS-X EXE of `size` bytes with `body` past the first sector, where the
// block does not overlap it.
std::vector<uint8_t> unstamped(const std::string& body = {}, size_t size = 4096) {
    std::vector<uint8_t> v(size, 0);
    putText(v, 0, "PS-X EXE");
    if (!body.empty()) putText(v, 2048, body);
    return v;
}

// The same with the info block, its bytes laid out here and not through the
// parser's own types.
std::vector<uint8_t> stamped(uint8_t loader, uint32_t features = 0, const std::string& body = {}) {
    std::vector<uint8_t> v = unstamped(body);
    putText(v, kBlock + 0x00, "NGTB");
    put(v, kBlock + 0x04, 1, 2);     // version
    put(v, kBlock + 0x06, 0x80, 2);  // block length
    put(v, kBlock + 0x08, kHeapStart, 4);
    put(v, kBlock + 0x0c, kHeapEnd, 4);
    put(v, kBlock + 0x10, kStackReserve, 4);
    putText(v, kBlock + 0x20, "PSXSPLSH");
    put(v, kBlock + 0x28, 1, 2);  // tag version
    put(v, kBlock + 0x2a, loader, 1);
    put(v, kBlock + 0x2c, features, 4);
    put(v, kBlock + 0x30, 30, 2);  // oldest splashpack
    put(v, kBlock + 0x32, 31, 2);  // newest splashpack
    return v;
}

bool hasBundledHeap(const EngineInfo& info) {
    return info.heapStart == splash::kEngineHeapStart && info.heapTop == splash::kEngineHeapTop;
}

}  // namespace

TEST(EngineInfo, stampedLoaderKind) {
    CHECK(splash::engineInfo(stamped(0)).kind == EngineKind::Pcdrv);
    CHECK(splash::engineInfo(stamped(1)).kind == EngineKind::Cdrom);
    CHECK(splash::engineInfo(stamped(2)).kind == EngineKind::Archive);
    // The block wins over what the strings would say.
    CHECK(splash::engineInfo(stamped(0, 0, "FileLoader: archive of")).kind == EngineKind::Pcdrv);
    CHECK(splash::engineInfo(stamped(1, 0, "FileLoader: archive of")).kind == EngineKind::Cdrom);
    CHECK(splash::engineInfo(stamped(2, 0, "scene_%d.splashpack")).kind == EngineKind::Archive);
}

TEST(EngineInfo, stampedFeaturesAndHeap) {
    CHECK(splash::engineInfo(stamped(1, kPcdrvNetBit)).pcdrvNet);
    CHECK(!splash::engineInfo(stamped(1, ~kPcdrvNetBit, "probe:net")).pcdrvNet);
    const EngineInfo info = splash::engineInfo(stamped(0));
    CHECK(info.heapStart == kHeapStart && info.heapTop == kHeapEnd);
    // An engine whose boot logo goes to the heap says how much that is.
    CHECK(info.givenBack == 0 && info.ramCapacity() == kHeapEnd - kHeapStart);
    std::vector<uint8_t> exe = stamped(0);
    put(exe, kBlock + 0x3c, 48744, 4);
    CHECK(splash::engineInfo(exe).ramCapacity() == kHeapEnd - kHeapStart + 48744);
    // And what a game gets for a feature it doesn't use: its bit number << 24 | bytes.
    put(exe, kBlock + 0x40, 26 << 24 | 14632, 4);
    put(exe, kBlock + 0x44, 1 << 24 | 39856, 4);
    const EngineInfo gives = splash::engineInfo(exe);
    CHECK(gives.ramCapacity() == kHeapEnd - kHeapStart + 48744 && gives.optional.size() == 2);
    CHECK(gives.ramCapacity(splash::kFeatureMusic) == kHeapEnd - kHeapStart + 48744 + 14632);
    CHECK(gives.ramCapacity(splash::kOptionalFeatures) == kHeapEnd - kHeapStart + 48744 + 14632 + 39856);
}

// A script with a number with a point needs an engine that says it loads them.
TEST(EngineInfo, luaDecimals) {
    const EngineInfo now = splash::engineInfo(stamped(2, 1u << 25));
    const EngineInfo before = splash::engineInfo(stamped(2, ~(1u << 25)));
    CHECK(now.luaDecimals && !before.luaDecimals && !splash::engineInfo(unstamped()).luaDecimals);
    CHECK(splash::luaDecimalsNote(now, "a.ps-exe", "scripts/door.lua").empty());
    CHECK(splash::luaDecimalsNote(before, "a.ps-exe", "").empty());
    const std::string note = splash::luaDecimalsNote(before, "a.ps-exe", "scripts/door.lua");
    CHECK(note.rfind("a.ps-exe can't load scripts/door.lua: ", 0) == 0);

    bool decimals = true;
    splash::compileLua("local x = 1 / 2", "a.lua", false, &decimals);
    CHECK(!decimals);
    splash::compileLua("return function() return function(v) return v + 0.5 end end", "a.lua", false, &decimals);
    CHECK(decimals);
}

// The block's heap end has the stack reserve already out, so it is not taken off again.
TEST(EngineInfo, stampedStackReserve) {
    const EngineInfo info = splash::engineInfo(stamped(0));
    CHECK(info.ramCapacity() == kHeapEnd - kHeapStart);
}

TEST(EngineInfo, stampedNewestSplashpack) {
    const EngineInfo info =
        splash::engineInfo(stamped(0, 0, "Scene is newer than this engine (splashpack v31 newest)"));
    CHECK(info.newestSplashpack == 31);
}

// The block has no field for it, and the disc export patches this byte for a
// single speed disc.
TEST(EngineInfo, stampedReadSpeedTag) {
    const EngineInfo info = splash::engineInfo(stamped(0, 0, "psxsplash disc read speed 2"));
    CHECK(info.readSpeedTag == size_t(2048));
}

TEST(EngineInfo, unstamped) {
    const std::string nul(1, '\0');
    const std::string body = "scene_%d.splashpack" + nul + "probe:net" + nul +
                             "Scene is newer than this engine (splashpack v29 newest)" + nul +
                             "psxsplash disc read speed 2";
    const EngineInfo info = splash::engineInfo(unstamped(body));
    CHECK(info.kind == EngineKind::Pcdrv && info.pcdrvNet && info.newestSplashpack == 29);
    CHECK(info.readSpeedTag == 2048 + body.find("psxsplash disc read speed 2"));
    CHECK(hasBundledHeap(info));

    const EngineInfo bare = splash::engineInfo(unstamped());
    CHECK(bare.kind == EngineKind::Cdrom && !bare.pcdrvNet && !bare.newestSplashpack && !bare.readSpeedTag);
    CHECK(hasBundledHeap(bare));
}

// A block that is not quite one is ignored: the strings are read instead, and
// none of its values are taken.
TEST(EngineInfo, unrecognisedBlockReadsAsUnstamped) {
    struct Spoil {
        const char* what;
        size_t at;
    };
    for (const Spoil& s : {Spoil{"signature", 0x00}, Spoil{"signature end", 0x03}, Spoil{"version", 0x04},
                           Spoil{"id", 0x20}, Spoil{"id end", 0x27}, Spoil{"tag version", 0x28}}) {
        SCOPED_TRACE(s.what);
        std::vector<uint8_t> v = stamped(2, kPcdrvNetBit, "scene_%d.splashpack");
        v[kBlock + s.at] ^= 0x40;
        const EngineInfo info = splash::engineInfo(v);
        CHECK(info.kind == EngineKind::Pcdrv && !info.pcdrvNet);
        CHECK(hasBundledHeap(info));
    }
}

// The block ends at 2048, the least an exe can be: any cut into it leaves no
// exe, and none of the block is taken.
TEST(EngineInfo, truncated) {
    const std::vector<uint8_t> whole = stamped(2, kPcdrvNetBit);
    for (size_t size :
         {size_t(0), size_t(7), size_t(8), kBlock, kBlock + 4, kBlock + 0x20, kBlock + 0x34, size_t(2047)}) {
        SCOPED_TRACE(size);
        // A copy of just that many bytes, so reading past them is out of bounds.
        const std::vector<uint8_t> cut(whole.begin(), whole.begin() + size);
        const EngineInfo info = splash::engineInfo(cut);
        CHECK(info.kind == EngineKind::NotExe && !info.pcdrvNet);
        CHECK(hasBundledHeap(info));
    }
    const std::vector<uint8_t> least(whole.begin(), whole.begin() + 2048);
    const EngineInfo info = splash::engineInfo(least);
    CHECK(info.kind == EngineKind::Archive && info.pcdrvNet && info.heapStart == kHeapStart &&
          info.heapTop == kHeapEnd);
}
