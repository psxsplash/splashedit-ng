// Splashpack writer: Scene IR -> .splashpack + .vram + .spu, as SplashEdit 2.4
// writes them (splashpack v25). See docs/splashpack-format.md.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "engine_info.hh"
#include "scene.hh"

namespace splash {

struct ExportOptions {
    VramSettings vram;
    // Parity testing only: export objects in this name order instead of the
    // canonical tree order (to reproduce a Unity export, whose order is the
    // unordered FindObjectsByType result). Names not listed keep tree order
    // after the listed ones.
    std::vector<std::string> objectOrder;
    // Store Lua scripts as psxlua bytecode (compileLua) instead of source.
    bool luaBytecode = false;
    // With luaBytecode: keep line numbers and local names, each chunk named by
    // its project path (Play, for the engine's Lua breakpoints). Costs pack
    // bytes; disc builds leave it off.
    bool luaDebugInfo = false;
    // A scene of a game that runs already (Play's live edit): what that game gave
    // away, ExportStats::unusedFeatures. A scene that needs some of it is an error.
    std::optional<uint32_t> unusedFeatures;
    // Build everything but write no files; ExportResult::stats still fills in.
    bool dryRun = false;
};

// A world streaming problem, for the editor to show with its fix.
enum class StreamProblem : uint8_t {
    NothingStreams,
    TooManyObjects,
    LargeRegion,
    UnevenRegions,
    TooManyNear,
    NoSaving,
    CdMusic,
    FarPopIn
};
struct StreamWarning {
    StreamProblem kind;
    std::string title, body;
};

// What one export puts on the console, in bytes unless noted.
// Ordering table size limits. The low end is Renderer::WORLD_DEPTH_MIN: the
// table must reach past the 2D bands. The exporter clamps overrides to these.
constexpr uint32_t kOtMin = 256, kOtMax = 65536;
// Spawn pools (psxsplash spawnpool.hh MAX_SPAWN_POOLS) and the copies the
// editor lets one object ask for.
constexpr int kMaxSpawnPools = 64;
constexpr int kMaxSpawnPoolCopies = 255;
// Objects one pack holds: the header counts them in a u16.
constexpr int kMaxObjects = 65535;
// Where the splashpack header has the word of unused features. 0 in a pack
// written alone: the engine keeps everything.
constexpr size_t kHeaderUnusedFeatures = 100;
// Splashpack header byte after the fog density (psxsplash renderFlags).
constexpr uint8_t kRenderFlagEdgeFade = 1;
// Bits 1-4: the scene's reverb preset (core/reverb.hh), bit 7: CD music feeds
// the reverb. Older engines ignore them.
constexpr uint8_t kRenderFlagReverbShift = 1, kRenderFlagReverbMask = 0x1E, kRenderFlagCdReverb = 0x80;
// .spu clip pad byte: bit 0 the clip feeds the reverb, bits 4-7 the preset
// whose work area psxsplash keeps free above the clips.
constexpr uint8_t kClipReverbSend = 1, kClipReserveShift = 4;

// What psxsplash loads for a song of the project (songSizes in disc.hh): `patterns` stays in main RAM while it
// plays, `samples` goes to sound RAM through main RAM.
struct SongSize {
    std::string name;
    size_t patterns = 0, samples = 0;
    bool operator==(const SongSize&) const = default;
};

struct ExportStats {
    // The engine the pack is for: its RAM is what the RAM meter offers. The
    // bundled engine's unless the export read the one it boots (exportDisc, Play).
    EngineInfo engine;
    // Fixed cameras whose bake went into the pack (v29 background table).
    int backgrounds = 0;
    struct BackgroundInfo {
        std::string object;
        int layerTiles = 0;    // cut from the bake (before the kBgMaxLayerTiles cap)
        int droppedTiles = 0;  // over the cap, left out
        int vramBytes = 0;     // the whole atlases its image columns and layer sheets sit in, and their CLUTs
        // Static meshes kept 3D because a script names them: (object, script).
        std::vector<std::pair<std::string, std::string>> keptForScripts;
    };
    std::vector<BackgroundInfo> backgroundInfo;
    size_t splashpackBytes = 0, vramFileBytes = 0, spuFileBytes = 0;
    // VRAM: display and draw buffers, texture atlases (each width x 256 at
    // 16 bits per texel), CLUTs and font sheets.
    size_t framebufferBytes = 0, atlasBytes = 0, clutBytes = 0, fontBytes = 0;
    size_t vramBytes() const { return framebufferBytes + atlasBytes + clutBytes + fontBytes; }
    // SPU RAM end address after psxsplash uploads every clip: the engine
    // starts at 0x1010 and rounds each clip's address and size up to 16 bytes.
    size_t spuEnd = 0;
    // The reverb preset with the largest work area the scene uses (scene,
    // rooms, trigger zones; 0 = none) and that work area: psxsplash keeps it
    // free at the top of SPU RAM, above the clips.
    int reverbPreset = 0;
    size_t reverbBytes = 0;
    int triangles = 0;
    // The mesh data in the splashpack, what it would take as 52-byte Tri
    // records, and how many objects have a compact mesh instead (compactmesh.hh).
    size_t meshBytes = 0, triBytes = 0;
    int compactMeshes = 0;
    // Most triangles that can be in view in one frame: every triangle of the
    // objects that do not stream plus streamDrawTris (the same worst case
    // bumpAllocatorNeed sizes the render buffer for). A shiny triangle counts
    // twice (its overlay is another textured triangle); in streamed objects,
    // streamDrawTris times their share of shiny triangles.
    uint64_t trianglesInView = 0;
    // Shine (v30): shiny triangles exported and the objects with a shine
    // record.
    uint64_t shineTriangles = 0;
    int shinyObjects = 0;
    // psxsplash render buffers. The *Need values are the exporter's worst case
    // for this scene; the plain ones are what the splashpack carries, which is
    // the scene's override when it has one. bumpAllocatorAuto is what it
    // carries without one: less than the worst case in a large scene.
    uint32_t orderingTableNeed = 0, bumpAllocatorNeed = 0, bumpAllocatorAuto = 0;
    uint32_t orderingTableSize = 0, bumpAllocatorSize = 0;
    // Set by exportBuild on scene 0 when a later scene of the build needs
    // more: the sizes the scene alone would have had (orderingTableSize and
    // bumpAllocatorSize then being the build's largest). 0 = not raised.
    uint32_t ownOrderingTableSize = 0, ownBumpAllocatorSize = 0;
    bool renderBuffersRaised() const { return ownOrderingTableSize || ownBumpAllocatorSize; }
    // Bytes psxsplash allocates for them: two ordering tables of size + 1
    // four-byte entries and two bump allocators.
    size_t rendererBytes() const { return 2 * (size_t(orderingTableSize) + 1) * 4 + 2 * size_t(bumpAllocatorSize); }
    // Triangle references in the BVH, as the header carries them.
    uint32_t bvhTriangleRefs = 0;
    // The BVH's nodes for the viewport, in node order (breadth first, so the
    // root is first and a parent comes before its children): world space
    // bounds, Y up, in the same frame as navOutlines. depth is 0 at the root,
    // tris is the node's triangle count (non-zero on leaves only). bvhDepth is
    // the deepest node's depth, 0 with no nodes.
    struct BvhBox {
        Vec3 lo, hi;
        int depth = 0;
        bool leaf = false;
        int tris = 0;
    };
    std::vector<BvhBox> bvhBoxes;
    // psxsplash's list of the triangles in view: a four-byte range for each leaf,
    // of which a tree has at most half its nodes, rounded up (Renderer::ReserveVisibleRanges).
    size_t visibleListBytes() const { return 4 * ((bvhBoxes.size() + 1) / 2); }
    int bvhDepth = 0;
    // Where each packed texture lands in VRAM (deduplicated, placement
    // order). x and clutX are in 16-bit words, absolute.
    struct TexturePlacement {
        std::string source;
        int bitDepth = 0;
        bool cutout = false;
        int width = 0, height = 0;
        int x = 0, y = 0;
        int clutX = 0, clutY = 0, clutLength = 0;  // clutLength 0: no CLUT (16 bpp)
    };
    std::vector<TexturePlacement> textures;
    // What occupies VRAM, as packing laid it out, in 16-bit words and lines
    // (VRAM is 1024 x 512): the two framebuffers, the column at x 960 kept
    // for fonts, the project's prohibited areas, each placed atlas, each CLUT
    // (one line, 16 or 256 words) and each font sheet. Filled on dry runs too,
    // and also when packing fails (with what did fit).
    enum class VramKind : uint8_t { Framebuffer, Reserved, Prohibited, Atlas4, Atlas8, Atlas16, Clut, Font };
    struct VramRect {
        VramKind kind;
        int x = 0, y = 0, w = 0, h = 0;
        std::string label;
    };
    std::vector<VramRect> vramMap;
    // Game objects in the file, streaming's cut pieces included. psxsplash
    // allocates per object when the scene loads (objectLoadBytes, budget.hh).
    int gameObjects = 0;
    // What the generated Strings library (core/strings.hh) keeps on the Lua
    // heap, an estimate (its bytecode is in splashpackBytes).
    size_t stringsLuaBytes = 0;
    // What psxsplash sizes its per-scene UI, collision and memory card
    // allocations by (budget.hh): the UI canvases and their elements the
    // splashpack writes, its Dynamic colliders, Trigger boxes and Hit boxes, and where a
    // script first saves to or loads from the card ("scripts/x.lua line 3:
    // MemCard.Save"; "" when none does).
    int uiCanvases = 0, uiElements = 0, colliders = 0, triggerBoxes = 0, hitBoxes = 0;
    std::string memCardUse;
    // Where a script of the scene starts a song (Music.Play): "file line N". Empty when none does.
    // One asked for in the frame that also loads another scene starts there, and is counted here.
    std::string musicPlay;
    // The first script with a number with a point in it (compileLua), which the
    // engine has to know (EngineInfo::luaDecimals); empty when there is none.
    std::string luaDecimals;
    // Of kOptionalFeatures, what this scene needs, and what the whole game
    // doesn't. exportBuild sets the second and writes it into every pack: the
    // engine gives those features' memory to the heap.
    uint32_t features = 0, unusedFeatures = 0;
    // The project's songs. The export leaves this empty; who shows the meters fills it in.
    std::vector<SongSize> songs;

    // Nav bake (Player or Navigation object). psxsplash only hands the camera
    // to the player when the scene has nav regions; with none it is a free
    // camera that ignores the pad.
    bool navWanted = false;  // the scene has a Player or Navigation object
    int navRegions = 0;
    int navPortals = 0;                           // one per direction: a shared edge counts once for each side
    float navCellSize = 0, navCellSizeAsked = 0;  // metres
    float navMaxPlaneError = 0;                   // the bake's Max plane error, metres
    float navExtentX = 0, navExtentZ = 0;         // walkable geometry, metres

    // World streaming (SceneSettings::streamWorld). All zero when the scene
    // does not stream. Distances and bounds are PS1 fixed point (4096 = one
    // GTE unit, gteScaling world units).
    int streamRegions = 0;
    int streamedObjects = 0;     // objects whose triangles live in the .geo file
    int streamSplitObjects = 0;  // extra game objects made by cutting big meshes at region edges
    int streamSlots = 0, streamSlotsWanted = 0;
    uint32_t streamSlotBytes = 0;
    int32_t streamLoadRadius = 0;
    int64_t streamRegionSize = 0;
    size_t streamedTriBytes = 0;  // what those triangles would take in RAM without streaming
    uint64_t streamDrawTris = 0;  // most of them within the draw distance at once (render buffer sizing)
    size_t streamTableBytes = 0, geoFileBytes = 0;
    std::vector<std::array<int32_t, 4>> streamRegionBounds;  // minX, minZ, maxX, maxZ
    std::vector<float> streamRegionFloor;                    // per region, its lowest point in world units (Y up)
    // Each baked nav region's outline, in world metres (Y up), for the viewport.
    std::vector<std::vector<Vec3>> navOutlines;
    // Each baked nav region's facts for the inspector, in navOutlines order.
    struct NavPortalInfo {
        int neighbor = 0;
        float heightDelta = 0;  // metres
        Vec3 a, b;              // the shared edge, world metres, Y on this region's floor plane
    };
    struct NavRegionInfo {
        Vec3 centroid;                             // XZ = vertex average, Y on the region's floor plane
        float planeA = 0, planeB = 0, planeD = 0;  // floor Y = A*X + B*Z + D, metres
        float floorY = 0;                          // centroid.y
        // Index into rooms, -1 for none. When navIslands is set the scene has
        // no Room objects and this is the region's connectivity island.
        int room = -1;
        int surface = 0;  // 0 flat, 1 ramp, 2 stairs
        bool platform = false;
        bool terrain = false;  // the engine reads the floor from the heightmap terrain, not the plane
        // Bit j: the edge from outline vertex j to j+1 lets the player walk
        // off (a platform's boundary, or inside a walk-off zone).
        uint8_t walkoffEdges = 0;
        // Largest distance of the region's ground samples from its floor
        // plane, metres (NavRegion::maxPlaneDeviation).
        float planeDeviation = 0;
        std::vector<NavPortalInfo> portals;
    };
    std::vector<NavRegionInfo> navInfo;
    int shadows = 0;                   // shadow records written (v28 when not 0)
    int spawnPools = 0;                // spawn pool records written (v35 when not 0)
    uint32_t spawnPoolTableBytes = 0;  // the table and its names
    // Terrains the console draws from their grid: cells per side, their bytes
    // in the pack and the most quads a frame draws of them.
    struct TerrainInfo {
        std::string name;
        int cells;
        uint32_t bytes;
        int quads;
        int object;  // depth-first index in the scene
    };
    std::vector<TerrainInfo> terrains;
    // Terrains exported as a mesh for want of something their grid needs.
    struct TerrainMesh {
        int object;
        std::string why;
    };
    std::vector<TerrainMesh> terrainMeshes;
    // Particle emitters written (v32 when not 0) and their pools: the most
    // particles alive at once (the sum of Max particles), the heap block
    // psxsplash allocates for them when the scene loads (counted in the RAM
    // meter) and the render buffer bytes they can take a frame (in
    // bumpAllocatorNeed).
    int particleEmitters = 0, particleMax = 0;
    uint32_t particlePoolBytes = 0, particleBumpBytes = 0;
    bool navIslands = false;
    // The scene's GTE scaling (metres per GTE unit) and the player height the
    // header carries, in PS1 units: where psxsplash puts the eye above the
    // nav floor (Build > Performance Map turns floor points into eye points).
    float gteScaling = 1.f;
    int playerHeightPsx = 0;
    // Nav walk-off zones on active objects, in flatten order: the boundary
    // edges each one opened (an edge inside two counts for the first).
    struct WalkoffInfo {
        std::string object;  // the object's name
        int flatIndex = 0;   // its index in flatten(scene)
        int edges = 0;
    };
    std::vector<WalkoffInfo> walkoffZones;
    // Agents on active objects, in flatten order (the agent record order).
    struct AgentInfo {
        std::string object;  // the object's name
        int flatIndex = 0;   // its index in flatten(scene)
        int gameObject = 0;  // its game object index
        int waypoints = 0;   // waypoints written (at most 8)
        size_t bytes = 0;    // 28-byte record + 12 per waypoint
        // The skin clip index written per state (kAgentStateNames order), 0xFF = none.
        std::array<uint8_t, kAgentStates> clips{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    };
    std::vector<AgentInfo> agents;

    // Skinned meshes, in skin table order. bytes is the skin's 12-byte table
    // entry plus its whole data block (alignment padding included); a clip's
    // bytes run from its name length byte through its last matrix.
    struct SkinClipInfo {
        std::string name;
        int fps = 0;
        int frames = 0;
        size_t bytes = 0;
        bool loop = false;  // starts over when it ends; else holds its last frame
    };
    struct SkinInfo {
        std::string object;
        int bones = 0;
        size_t triangles = 0;
        size_t bytes = 0;
        std::vector<SkinClipInfo> clips;
    };
    std::vector<SkinInfo> skins;
    std::vector<StreamWarning> streamWarnings;  // also in ExportResult::warnings, as one line each

    // Pairs of objects psxsplash draws in the wrong order somewhere the camera
    // can be, worst first (core/sortcheck.hh): `behind` covers `front`, which
    // is nearer. `share` is the part of the screen it gets wrong at the worst
    // of the `sortViews` poses looked from; that pose in world units and radians.
    struct SortError {
        std::string behind, front;
        float share = 0;
        int views = 0;
        bool crossing = false;  // their meshes cut through each other; looked at for the big ones only
        // Longest edges of the two triangles there, world units. The front one
        // loses because its farthest corner is farther than the back one's.
        float behindEdge = 0, frontEdge = 0;
        Vec3 eye;
        float yaw = 0, pitch = 0;
        int warning = -1;  // its line in the export's own warnings, -1 for none
    };
    std::vector<SortError> sortErrors;
    int sortViews = 0;

    // Rooms and portals (Room objects). Empty when the scene has none, and
    // then psxsplash renders static geometry through the BVH.
    struct RoomSummary {
        std::string name;
        int triRefs = 0, cells = 0, portals = 0;
    };
    std::vector<RoomSummary> rooms;  // real rooms in room order; the catch-all is not listed
    int roomCatchAllTris = 0, roomPortals = 0;
    size_t roomBlockOffset = 0;  // byte offset of the room block in the splashpack, 0 = none

    // Sprite sheets in scene (table) order; empty when the scene has none.
    struct SpriteSheetInfo {
        std::string name;
        int bitDepth = 4;
        int cellW = 0, cellH = 0, cols = 0, rows = 0;
        int anims = 0;
    };
    std::vector<SpriteSheetInfo> spriteSheets;
    int spriteAnims = 0;
    // The sprite table from its first sheet record through the last name's NUL.
    size_t spriteTableBytes = 0;
    // The tilemap chunk (header, cells, objects); bytes 0 when the scene has none.
    struct TilemapInfo {
        int width = 0, height = 0, tileW = 0, tileH = 0, sheet = 0, objects = 0;
        size_t bytes = 0;
    };
    TilemapInfo tilemap;
    // UI Image and textured Triangle elements in canvas order (the loading
    // canvas is not listed): the sprite sheet a sheet-backed one shows a cell
    // of (empty = a plain image) and that cell.
    struct UiImageInfo {
        std::string canvas, element, sheet;
        int cell = 0;
        bool triangle = false;
    };
    std::vector<UiImageInfo> uiImages;

    size_t streamPoolBytes() const { return size_t(streamSlots) * streamSlotBytes; }
    // Negative when streaming costs more RAM than it frees.
    long long streamRamSaved() const {
        return (long long)streamedTriBytes - (long long)streamPoolBytes() - (long long)streamTableBytes;
    }
};

// With streaming on and no fog, the automatic draw distance (ordering table
// size), in GTE units: SplashEdit 2.4's default ordering table.
constexpr uint32_t kStreamDrawDistance = 8192;

// The fog density (1..10, whole numbers) whose far wall, 20000 / density depth
// units, is at or nearer than `distance`: the thinnest fog that hides the edge
// of the draw distance. Below 2000 even density 10 ends past it.
inline int fogDensityWithin(uint32_t distance) {
    if (distance == 0) return 10;
    return std::clamp(int((20000 + distance - 1) / distance), 1, 10);
}

struct ExportResult {
    std::vector<std::string> errors;
    std::vector<std::string> warnings;
    ExportStats stats;
    bool ok() const { return errors.empty(); }
};

// The scene has a Player or Navigation object but the bake found nowhere to
// stand, so psxsplash leaves the camera at the origin and ignores the pad.
inline std::string navEmptyWarning() {
    return "The player can't walk: the nav bake found no ground to stand on, so the game keeps the camera at the "
           "origin "
           "and ignores the controller. Give the floor or terrain a Static collider, and make it flat enough and wider "
           "than the player.";
}

// The scene has agents but no nav regions: psxsplash ticks agents only with
// nav regions loaded, so they stand still and sense nothing. `name` is the
// agent's object when there is one, else empty.
inline std::string agentNoNavWarning(const std::string& name) {
    return (name.empty() ? std::string("The agents") : "Agent '" + name + "'") +
           " can't move: the scene has no nav regions and the game only runs agents on them. Add a Player or "
           "Navigation "
           "component and give the floor a Static collider.";
}

// The player walks into furniture `shell` through `cover`, which has no collider;
// `more` other pieces are the same.
inline std::string walkInWarning(const std::string& shell, const std::string& cover, size_t more) {
    return "The player can walk into '" + shell + "' through '" + cover + "', which has no collider" +
           (more ? ", and into " + std::to_string(more) + " more like it" : std::string()) + ". Give '" + cover +
           "' a Static collider" + (more ? ", and the others theirs." : ".");
}

// Set when the bake ran with bigger cells than the scene asks for.
inline bool navCoarsened(const ExportStats& s) { return s.navCellSize > s.navCellSizeAsked * 1.001f; }

// Problems with a scene's memory card settings that export reports, one line
// each saying how to fix it, for the inspector to show as they are typed. Only
// checks an enabled config, and not the icon files (export loads those).
void checkMemCard(const MemCardSettings& mc, std::vector<std::string>& errors, std::vector<std::string>& warnings);

// psxsplash's sprite pools (SPRITE_MAX_SHEETS, SPRITE_MAX_ANIMS).
constexpr int kMaxSpriteSheets = 16, kMaxSpriteAnims = 64;
constexpr size_t kMaxLoadingAnims = 4;  // images that move on a loading screen
// A sprite sheet texture's size in texels, or nullopt with `error` set when
// it cannot be read (no texture, missing file).
struct SpriteTextureSize {
    int width = 0, height = 0;
    std::string error;  // non-empty: the size is unknown
};
// Problems with the scene's sprite sheets that export refuses, one line each
// saying how to fix it, before VRAM packing (the texture-page check needs the
// packed position and is export's alone). `sizeOf` gives each sheet's
// texture size. Also used by the inspector to show them as they are typed.
void checkSpriteSheets(const std::vector<SpriteSheet>& sheets,
                       const std::function<SpriteTextureSize(const SpriteSheet&)>& sizeOf,
                       std::vector<std::string>& errors, std::vector<std::string>& warnings);
// Sprite.SetFacingFromYaw(sprite, "walk_n", n, yaw) plays the animation d
// places after walk_n in the table for direction d, d = 0 centred on yaw 0 and
// counting the way yaw increases. Measured on psxsplash with the default camera
// (looking +Z): at yaw 0 an object's forward (+Z) is the camera's, so n is
// its back to the camera, s faces it, e faces +X. A direction set is n = 4 or 8 animations
// named base_<suffix> with these suffixes in this order, one after another in
// one sheet; empty for any other n.
const std::vector<std::string>& spriteDirectionSuffixes(int n);
// Warnings (one line each, also part of checkSpriteSheets) for animations
// named base_<suffix> with those suffixes that are not such a set: missing a
// direction, out of order, or not one after another in the table.
void checkSpriteDirectionSets(const std::vector<SpriteSheet>& sheets, std::vector<std::string>& warnings);
// The check export runs once a sheet's texture is packed at texel u0, v0 of
// its texture page: psxsplash steps through the cells with 8-bit texture
// coordinates from there, so the whole width x height grid must lie inside the
// page's 256 x 256. Empty when it does. (The packer's atlases are one page
// wide and tall, so today this only guards against a packer change.)
std::string spriteSheetPageError(const std::string& name, int u0, int v0, int width, int height);

// psxsplash's tile object pool (TILE_MAX_OBJECTS).
constexpr int kMaxTileObjects = 128;
// One object tile lifted out of the map: psxsplash's 6-byte TileObject.
struct TileObjectRecord {
    uint8_t kind = 0, id = 0;
    uint16_t x = 0, y = 0;
    bool operator==(const TileObjectRecord&) const = default;
};
// A tilemap as the splashpack stores it, read from psxsplash's tilesystem.cpp
// and SplashEdit's PSXTilemapExporter.Flatten: 2 bytes a cell, row-major,
// {tileset cell (0xFF: nothing drawn), flags (bit 0: walkable)}; an empty cell
// or one painted with a hole brush (cell -1) or a missing brush is {0xFF, 0}.
// Each painted cell whose brush has a kind other than 0 is an object, in
// reading order; a brush id of -1 numbers each kind 1, 2, 3 in that order.
struct FlatTilemap {
    std::vector<uint8_t> cells;
    std::vector<TileObjectRecord> objects;
};
FlatTilemap flattenTilemap(const Tilemap& t);
// Problems with the scene's tilemap that export refuses, one line each saying
// how to fix it. `sheetCells(i)` is scene sprite sheet i's cell count, or -1
// when it is not known (its own problems are checkSpriteSheets'). Also used by
// the inspector to show them as they are typed.
void checkTilemap(const Tilemap& t, const std::vector<SpriteSheet>& sheets,
                  const std::function<int(size_t)>& sheetCells, std::vector<std::string>& errors);
// The scene sprite sheet a tilemap draws from, or -1.
int tilesetIndex(const Tilemap& t, const std::vector<SpriteSheet>& sheets);

// One agent as the splashpack stores it: the 28-byte SPLASHPACKAgentV2
// record and its waypoints (fp12 x, -y, z: Y down like every engine position,
// which the engine's nav lookups need). `skinClips` is the object's skin clip
// count (0 without a skin); state clips past it are written as none (0xFF).
// A walking speed in m/s as the pack holds it: whole raw units per 30 fps frame
// (0.73 m/s each at GTE scaling 100) and, signed, the sixteenths of one (-8 to
// 7) that rounding to them left. An engine that does not know the sixteenths
// walks at the whole units.
struct PackSpeed {
    uint16_t whole = 0;
    int sixteenths = 0;
};
PackSpeed packSpeed(float metresPerSecond, float gte);

struct AgentRecord {
    std::array<uint8_t, 28> bytes{};
    std::vector<std::array<int32_t, 3>> waypoints;
};
AgentRecord agentRecord(const AgentComponent& a, uint16_t gameObjectIndex, int skinClips, float gte);
// The agent states it stays in for a while (Idle, Patrol, Seek, Flee, Wander):
// a clip that plays once there stops on its last frame.
inline bool agentStateHolds(int s) { return s == 0 || s == 1 || s == 2 || s == 3 || s == 5; }
// A skin clip as loaded from its .anim: its name and whether it loops.
struct AgentClipLoop {
    std::string name;
    bool loop = false;
};
// What exporting `o`'s agent component warns about, one line each: more than 8
// waypoints, a field of view outside (0, 360], state clips without a skin or
// past its clips, and, given the skin's clips as loaded (`clips`, in skin
// order; empty skips it), a held state (agentStateHolds) on a clip that plays
// once. Empty without an agent.
std::vector<std::string> agentWarnings(const Object& o, const std::vector<AgentClipLoop>& clips = {});
// Bytes the agent takes in the splashpack: 28 + 12 per waypoint written.
inline size_t agentBytes(const AgentComponent& a) {
    return 28 + 12 * std::min<size_t>(a.waypoints.size(), size_t(kAgentMaxWaypoints));
}

// Where a UI position track on `e` starts, in the keys' units (the scene
// file's): psxsplash's CutscenePlayer starts the track from the element's
// resolved screen position (UISystem::getPosition: the anchor's pixel plus the
// offset, clamped at 0), and writeSequences adds the anchor's rounding
// correction to every key, so this is that position less the correction.
std::array<int, 2> uiPositionTrackStart(const UIElement& e, const VramSettings& vs = {});

// The Trigger boxes the splashpack writes, in record order: the objects with
// a Trigger that are exported (on, under parents that are on), depth-first
// pre-order as flatten walks them. A box's position in this list is the index
// psxsplash passes to onTriggerEnter(index) and onTriggerExit(index); the
// inspector shows it under the Trigger.
std::vector<const FlatObject*> exportedTriggers(const std::vector<FlatObject>& flat);
// `object`'s index in exportedTriggers(flatten(scene)), or -1 when it has no
// Trigger or is not exported.
int exportedTriggerIndex(const Scene& scene, const Object* object);
// psxsplash's CollisionSystem::MAX_TRIGGER_BOXES: boxes past it are not
// registered and never fire.
constexpr int kEngineTriggerBoxes = 32;
// psxsplash's HitBoxes::MAX, the same for Hit boxes.
constexpr int kEngineHitBoxes = 128;
// The Problems entry of a 640x480 scene whose textures did not fit beside its
// frame buffer: what is left of VRAM and what to cut.
struct PsxTexture;
std::string hiresVramProblem(const std::vector<PsxTexture*>& textures);

// `projectRoot` resolves the project-relative asset paths in the scene.
// `out` is the .splashpack path; .vram and .spu are written next to it.
ExportResult exportSplashpack(const Scene& scene, const std::filesystem::path& projectRoot,
                              const std::filesystem::path& out, const ExportOptions& options = {});

// The scenes of one build, the game's scene_<i> (it boots in scene 0), each
// written to out(i), a .splashpack path (.vram, .spu, .geo and .loading
// beside it): prefab instances resolved from their files, the loader pack
// written when the scene has a loading canvas. One result per scene, in order.
// psxsplash allocates its render buffers once, from the first scene it loads
// (scene 0: Renderer::Configure), and aborts on any later scene whose
// splashpack asks for a larger ordering table or bump allocator. So with more
// than one scene, scene 0 is written with the per-field largest of the build
// (its stats' own* fields then say what it had alone); a single scene is
// written as exportSplashpack writes it.
// Each pack's word of unused features is set last, as it is the same in all.
std::vector<ExportResult> exportBuild(const std::vector<const Scene*>& scenes, const std::filesystem::path& projectRoot,
                                      const std::function<std::filesystem::path(size_t)>& out,
                                      const ExportOptions& options = {});

// The loader pack (psxsplash LoadingScreen, "LP" version 2 to 4): the canvas named
// by scene.settings.loadingCanvas with its image atlases, CLUTs and font
// sheets, drawn by psxsplash while the scene loads. `out` is the .loading
// path. With no loadingCanvas nothing is written and an old `out` is removed;
// a name that matches no canvas is an error. See docs/splashpack-format.md.
ExportResult exportLoaderPack(const Scene& scene, const std::filesystem::path& projectRoot,
                              const std::filesystem::path& out, const ExportOptions& options = {});

// The vertex colours the exporter writes for `object`'s mesh, in mesh vertex
// order, 0..1 per channel (the shipped byte is the value * 255, truncated).
// Material colour on untextured submeshes is not included. Baked meshes get
// every enabled light; on a runtime-lit mesh the console adds the runtime
// lights itself, which this approximates by baking them too. `ambient` is
// the scene's (SceneSettings::ambient), the start of every Baked sum.
std::vector<Vec3> exportVertexColors(const std::vector<FlatObject>& flat, const FlatObject& object, const Mesh& mesh,
                                     const std::array<float, 3>& ambient);

// The normals a mesh with smoothNormals on is lit with, in the bake or per vertex on the console: each averaged
// over the vertices at exactly the same position.
std::vector<Vec3> smoothNormals(const Mesh& m);

// The scene's network id as the header stores it: FNV-1a over the low byte
// of each UTF-16 unit of `id` (what Unity writes), 0 when `id` is empty, so
// the engine derives one from the scene index and object count.
uint32_t hashSceneId(const std::string& id);

}  // namespace splash
