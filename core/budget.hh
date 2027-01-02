// The console's memory budgets, for the editor's meters, from what an export
// actually produces (ExportStats).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine_info.hh"
#include "reverb.hh"
#include "splashpack.hh"

namespace splash {

struct Budget {
    size_t used = 0, capacity = 1;
    float fraction() const { return float(double(used) / double(capacity)); }
};

constexpr size_t kVramCapacity = 1024 * 512 * 2;
constexpr size_t kSpuRamCapacity = 512 * 1024;
// The engine heap the RAM meter offers a scene is the engine's own
// (ExportStats::engine, EngineInfo::ramCapacity in engine_info.hh).

// psxsplash-docs components/objects.md: "roughly 1000-2000 visible triangles
// per frame at 30fps". The top of that range is the meter's capacity.
constexpr size_t kVisibleTriangleGuide = 2000;

// The meters' colour bands, shared by the meter widget and the scripted
// status bar lines: under 75% good, under 90% warn, else bad.
enum class BudgetBand { Good, Warn, Bad };
inline BudgetBand budgetBandOf(float fraction) {
    return fraction < 0.75f ? BudgetBand::Good : fraction < 0.9f ? BudgetBand::Warn : BudgetBand::Bad;
}
inline const char* budgetBand(float fraction) {
    switch (budgetBandOf(fraction)) {
        case BudgetBand::Good:
            return "good";
        case BudgetBand::Warn:
            return "warn";
        default:
            return "bad";
    }
}

inline Budget vramBudget(const ExportStats& s) { return {s.vramBytes(), kVramCapacity}; }
// A song's samples sit right under the largest reverb work area, whatever reverb the scene has, so a scene
// load never moves them (SONG_CEILING in psxsplash's audiomanager.hh). The meters take the project's largest
// song: it may be playing when any scene loads.
constexpr size_t kSongReverbBytes = 0x18040;
inline const SongSize* largestSong(const ExportStats& s, size_t SongSize::*what) {
    const auto it = std::max_element(s.songs.begin(), s.songs.end(),
                                     [&](const SongSize& a, const SongSize& b) { return a.*what < b.*what; });
    return it == s.songs.end() ? nullptr : &*it;
}
inline size_t songSpuBytes(const ExportStats& s) {
    const SongSize* song = largestSong(s, &SongSize::samples);
    return song ? (song->samples + 63) & ~size_t(63) : 0;
}
// What the top of sound RAM is kept free for.
inline size_t spuTopBytes(const ExportStats& s) { return s.songs.empty() ? s.reverbBytes : kSongReverbBytes; }
inline Budget spuBudget(const ExportStats& s) { return {s.spuEnd + songSpuBytes(s) + spuTopBytes(s), kSpuRamCapacity}; }
// The clips and the reverb work area above them do not both fit: psxsplash
// would refuse the clips that reach into the work area.
inline bool reverbOverflowsSpu(const ExportStats& s) {
    return s.reverbBytes && s.spuEnd + s.reverbBytes > kSpuRamCapacity;
}
inline std::string reverbSpuWarning(const ExportStats& s) {
    const ReverbPreset& p = kReverbPresets[s.reverbPreset];
    int fits = 0;  // the largest preset that would fit
    for (int i = 1; i < kReverbPresetCount; i++)
        if (s.spuEnd + kReverbPresets[i].workAreaBytes <= kSpuRamCapacity &&
            kReverbPresets[i].workAreaBytes > kReverbPresets[fits].workAreaBytes)
            fits = i;
    return std::string("SPU RAM: the sound clips end at ") + std::to_string(s.spuEnd / 1024) + " KB and the " +
           p.label + " reverb needs " + std::to_string(p.workAreaBytes / 1024) + " KB above them, " +
           std::to_string((s.spuEnd + p.workAreaBytes) / 1024) + " of " + std::to_string(kSpuRamCapacity / 1024) +
           " KB: psxsplash would drop the clips that reach into it. Shrink the " + p.label + " reverb" +
           (fits ? " to " + std::string(kReverbPresets[fits].label) + " or smaller, or shorten the clips."
                 : std::string(": no preset fits beside these clips, shorten them."));
}
inline Budget triangleBudget(const ExportStats& s) { return {size_t(s.trianglesInView), kVisibleTriangleGuide}; }
// What psxsplash allocates for each game object when a scene loads, none of
// it in the splashpack. Measured on psxsplash 669fb6b in pcsx-redux, printing
// the heap break (psyqo_heap_end) and lua_gc(LUA_GCCOUNT) through
// SceneManager::InitializeScene, on streamed scenes of 276, 398, 545 and 1257
// game objects:
// - initializeAgentStates sizes m_agentStates to every object plus the
//   player, agent or not: the heap grew 224.4-224.9 bytes per object there.
// - Lua::RegisterGameObject makes two tables per object (96 bytes each
//   between registry resizes, 276 vs 398 objects) and two registry entries
//   keyed on the object. The registry's hash part doubles as it fills, about
//   23 KB per doubling at 1024 -> 2048 entries; while it resizes the old part
//   is still live, hence the 3/2.
// - Everything else that load allocates (the Lua state with the engine's
//   bindings and the scripts, the parsed object lists) left 50-54 KB unexplained
//   on those scenes; kEngineLoadBytes is that with margin.
// The 1257-object scene ran Lua out of memory where the old meter read 1.03 MB.
constexpr size_t kAgentStateBytes = 224;
constexpr size_t kLuaObjectBytes = 96;
constexpr size_t kLuaRegistryNodeBytes = 24;
constexpr size_t kEngineLoadBytes = 64 * 1024;

inline size_t luaRegistryPeakBytes(size_t objects) {
    size_t nodes = 1;
    while (nodes < 2 * objects) nodes *= 2;
    return nodes * kLuaRegistryNodeBytes * 3 / 2;
}

// The per-object part, which merging objects shrinks.
inline size_t objectLoadBytes(const ExportStats& s) {
    const size_t n = size_t(std::max(s.gameObjects, 0));
    return (n + 1) * kAgentStateBytes + n * kLuaObjectBytes + luaRegistryPeakBytes(n);
}

// What psxsplash allocates per scene for its UI, collision and memory card
// (psxsplash#169; before it all three were static, in the BSS below the heap,
// used or not). Each is sizeof of the engine's structs on the PS1:
// - UISystem::loadFromSplashpack: one block, a UICanvas (16 bytes) per canvas
//   and per element a UIElement (108) and its PendingText slot (12), at most
//   24 canvases and 256 elements; nothing without canvases.
// - CollisionSystem::init: with any Dynamic collider, the SpatialGrid (512
//   cells of 36 bytes) and 32 CollisionResults (20 each), then a CollisionData
//   (52) per collider; a TriggerBoxData (28) and a TriggerPair (8) per Trigger
//   box; per Hit box a HitBox (56), an Entry (8) and two bits per Hit box of the
//   scene. At most 64 colliders, 32 boxes and 128 hit boxes; nothing with none.
// - MemoryCardManager: the 16 KB save buffer, from the scene's first
//   MemCard.Save or MemCard.Load (ExportStats::memCardUse) until it unloads.
constexpr size_t kUiCanvasBytes = 16;
constexpr size_t kUiElementBytes = 108 + 12;
constexpr int kEngineUiCanvases = 24, kEngineUiElements = 256;
constexpr size_t kCollisionGridBytes = 512 * 36 + 32 * 20;
constexpr size_t kColliderBytes = 52;
constexpr size_t kTriggerBoxBytes = 28 + 8;
constexpr int kEngineColliders = 64;
constexpr size_t kMemCardBufferBytes = 16384;

inline size_t uiPoolBytes(const ExportStats& s) {
    const int canvases = std::clamp(s.uiCanvases, 0, kEngineUiCanvases);
    if (!canvases) return 0;
    return size_t(canvases) * kUiCanvasBytes + size_t(std::clamp(s.uiElements, 0, kEngineUiElements)) * kUiElementBytes;
}
inline size_t collisionBytes(const ExportStats& s) {
    const int colliders = std::clamp(s.colliders, 0, kEngineColliders);
    const int boxes = std::clamp(s.triggerBoxes, 0, kEngineTriggerBoxes);
    const size_t hits = size_t(std::clamp(s.hitBoxes, 0, kEngineHitBoxes));
    return (colliders ? kCollisionGridBytes + size_t(colliders) * kColliderBytes : 0) +
           size_t(boxes) * kTriggerBoxBytes + hits * (56 + 8 + 2 * 4 * ((hits + 31) / 32));  // HitBoxes::bytesFor
}
inline size_t memCardBytes(const ExportStats& s) { return s.memCardUse.empty() ? 0 : kMemCardBufferBytes; }

// What Auto gives the primitive buffer. psxsplash leaves out the triangles that
// do not fit a frame and goes on, so room for all of the world at once is only
// kept for a small scene, which a camera can take in whole; of the rest, half:
// what faces away or is off screen is never drawn. The busiest view of 3,000
// and 5,500 triangle levels took 28% and 25% of room for all.
// The engine keeps an eighth of the buffer free of world triangles for what is
// drawn after them (`after`), which has to fit there.
inline uint32_t bumpAllocatorAuto(uint64_t need, uint64_t world, uint64_t after) {
    constexpr uint64_t kWhole = 64 * 1024;
    const uint64_t spare = world > kWhole ? (world - kWhole) / 2 : 0;
    const uint64_t n = std::min(need, std::max(need - spare, 8 * after));
    return uint32_t(std::min<uint64_t>((n + 3) & ~uint64_t(3), UINT32_MAX));
}

// Renderer::Configure allocates two ordering tables and two bump allocators
// on the heap, sized from the splashpack (ExportStats::rendererBytes), and the
// frustum culling output, one entry per BVH triangle reference. LoadScene
// reads the .vram and .spu files into the heap one at a time and frees each
// before the .splashpack, which stays resident, so the peak is the largest of
// the three. A streamed scene adds its slots (WorldStreamer::init). Then come
// the per-object allocations above and the rest of what loading makes.
// The localised strings the scene carries stay on the Lua heap
// (stringsLuaHeapBytes, measured in Redux). Particle emitters take one block
// for their pools (ExportStats::particlePoolBytes). UI, collision and the
// memory card buffer are above. Each part is a line of the RAM meter's
// tooltip; ramBudget is their sum.
struct RamPart {
    const char* name;
    size_t bytes;
};
// A song keeps its patterns on the heap while it plays, through scene loads. Starting one takes room for its
// samples too, on the way to sound RAM, once the scene has loaded: by then the .vram and .spu files are gone.
inline size_t songRamBytes(const ExportStats& s) {
    size_t most = 0;
    const size_t freed = std::max({s.splashpackBytes, s.vramFileBytes, s.spuFileBytes}) - s.splashpackBytes;
    for (const SongSize& song : s.songs) {
        const size_t start = s.musicPlay.empty() || song.samples < freed ? 0 : song.samples - freed;
        most = std::max(most, song.patterns + start);
    }
    return most;
}
inline std::vector<RamPart> ramParts(const ExportStats& s) {
    return {{"Scene files", std::max({s.splashpackBytes, s.vramFileBytes, s.spuFileBytes})},
            {"Song", songRamBytes(s)},
            {"Renderer buffers", s.rendererBytes()},
            {"Visible triangles", s.visibleListBytes()},
            {"Streaming slots", s.streamPoolBytes()},
            {"Objects", objectLoadBytes(s)},
            {"Engine and Lua", kEngineLoadBytes},
            {"Strings", s.stringsLuaBytes},
            {"Particles", s.particlePoolBytes},
            {"UI", uiPoolBytes(s)},
            {"Collision", collisionBytes(s)},
            {"Memory card", memCardBytes(s)}};
}
inline Budget ramBudget(const ExportStats& s) {
    size_t used = 0;
    for (const RamPart& p : ramParts(s)) used += p.bytes;
    return {used,
            std::max<size_t>(1, s.engine.ramCapacity(s.unusedFeatures))};  // 1: Budget's least, as fraction() divides
}

// True when the scene does not fit and would without its per-object cost:
// the object count, not the geometry, is what to cut.
inline bool objectsBindRam(const ExportStats& s) {
    const Budget b = ramBudget(s);
    return b.used > b.capacity && b.used - objectLoadBytes(s) <= b.capacity;
}

// The problem and its fix, for the inspector and the export's warnings.
inline std::string objectRamWarning(const ExportStats& s) {
    const Budget b = ramBudget(s);
    std::string cut = s.streamSplitObjects ? " (" + std::to_string(s.streamSplitObjects) +
                                                 " of them pieces streaming cut from big meshes)"
                                           : "";
    return std::to_string(s.gameObjects) + " objects" + cut + " take " + std::to_string(objectLoadBytes(s) / 1024) +
           " KB of RAM when the scene loads, about 0.4 KB each however small, and the scene needs " +
           std::to_string(b.used / 1024) + " of " + std::to_string(b.capacity / 1024) +
           " KB. Merge props that never move and have no script into one mesh per area.";
}

}  // namespace splash
